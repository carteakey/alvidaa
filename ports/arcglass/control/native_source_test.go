package main

import (
	"context"
	"encoding/json"
	"io"
	"net/http"
	"strings"
	"testing"
)

type sourceRoundTrip func(*http.Request) (*http.Response, error)

func (f sourceRoundTrip) RoundTrip(r *http.Request) (*http.Response, error) { return f(r) }

func TestNativeSourceFixedCommands(t *testing.T) {
	for _, operation := range []nativeSourceOperation{nativeSourceYouTube, nativeSourceStopOwned, nativeSourceFinishYouTube} {
		raw, err := nativeSourcePayload(operation, 1700000000000)
		if err != nil {
			t.Fatal(err)
		}
		var payload struct {
			API  string `json:"api"`
			Args struct {
				Key   string   `json:"key"`
				Value []string `json:"value"`
			} `json:"args"`
		}
		if json.Unmarshal(raw, &payload) != nil || payload.API != "setbiz" || payload.Args.Key != "actionSourceSwitch" || len(payload.Args.Value) != 3 {
			t.Fatal("unreviewed source operation")
		}
		var command map[string]any
		if json.Unmarshal([]byte(payload.Args.Value[2]), &command) != nil {
			t.Fatal("command JSON")
		}
		if operation == nativeSourceYouTube {
			if command["id"] != "3" || command["pid"] != "arcglass-launcher" || command["launch_module"] != "arcglass-launcher" ||
				command["launch_source"] != "app#arcglass-launcher" || command["url"] != "source:youtube\r\nlaunch:menu\r\nurl:?launch=menu" || payload.Args.Value[1] != "4" {
				t.Fatal("caller-aware YouTube tuple changed")
			}
		} else if operation == nativeSourceStopOwned && (command["id"] != "arcglass-launcher" || command["appType"] != "browserType" || payload.Args.Value[1] != "5") {
			t.Fatal("owned stop escaped its page")
		} else if operation == nativeSourceFinishYouTube && (command["id"] != "3" || command["appType"] != "nativeType" || payload.Args.Value[1] != "5") {
			t.Fatal("test-child stop escaped YouTube")
		}
		if _, ok := command["source"]; ok {
			t.Fatal("physical source field")
		}
	}
	if _, err := nativeSourcePayload(255, 1); err == nil {
		t.Fatal("arbitrary operation accepted")
	}
}

func TestNativeSourceTransportBoundary(t *testing.T) {
	client := newNativeSourceClient()
	if client.http.Transport.(*http.Transport).Proxy != nil || client.http.CheckRedirect(nil, nil) != http.ErrUseLastResponse {
		t.Fatal("proxy or redirect enabled")
	}
	calls := 0
	client.http.Transport = sourceRoundTrip(func(r *http.Request) (*http.Response, error) {
		calls++
		if r.URL.Host != "127.0.0.1:9009" || r.URL.Path != "/service/basic/tvinfo" || r.URL.RawQuery != "" || r.Method != "POST" || r.Header.Get("Origin") != "http://127.0.0.1:8088" {
			t.Fatal("source transport escaped loopback JSON POST")
		}
		return &http.Response{StatusCode: 200, Body: io.NopCloser(strings.NewReader(`{"ret":true,"code":0,"msg":0}`))}, nil
	})
	if err := client.command(context.Background(), nativeSourceStopOwned); err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	if err := client.command(ctx, nativeSourceStopOwned); err == nil || calls != 1 {
		t.Fatal("cancelled command dispatched")
	}
}

func TestNativeSourceResponseRefusals(t *testing.T) {
	for _, body := range []string{`{"ret":true}`, `{"code":0}`, `{"ret":false,"code":0}`, `{"ret":true,"code":5}`, `[]`, `invalid`, strings.Repeat(" ", 4097)} {
		client := newNativeSourceClient()
		client.http.Transport = sourceRoundTrip(func(*http.Request) (*http.Response, error) {
			return &http.Response{StatusCode: 200, Body: io.NopCloser(strings.NewReader(body))}, nil
		})
		if err := client.command(context.Background(), nativeSourceStopOwned); err == nil {
			t.Fatalf("invalid envelope accepted: %.40s", body)
		}
	}
}

func TestNativeSourceControlledStack(t *testing.T) {
	for _, row := range []struct {
		stack string
		ok    bool
	}{
		{`["arcglass-launcher:browserType:main","Youtube:nativeType:main"]`, true},
		{`["Youtube:nativeType:main"]`, false},
		{`["Youtube:nativeType:main","arcglass-launcher:browserType:main"]`, false},
		{`["arcglass-launcher:browserType:main","Youtube:nativeType:main","206:uiAppType:main"]`, false},
	} {
		client := newNativeSourceClient()
		client.http.Transport = sourceRoundTrip(func(r *http.Request) (*http.Response, error) {
			if r.Method != "GET" || r.URL.Query().Get("api") != "appStack" {
				t.Fatal("unreviewed getter")
			}
			return &http.Response{StatusCode: 200, Body: io.NopCloser(strings.NewReader(`{"ret":true,"code":0,"msg":{"appStack":` + row.stack + `}}`))}, nil
		})
		if got := client.controlledYouTubeStack(context.Background()) == nil; got != row.ok {
			t.Fatal("unexpected excursion stack acceptance")
		}
	}
}

func TestNativeSourceStopFlagIsolation(t *testing.T) {
	if err := validateNativeSourceStopFlags([]string{"native-web-stop-owned-page"}); err != nil {
		t.Fatal(err)
	}
	for _, names := range [][]string{nil, {"keys"}, {"native-web-stop-owned-page", "keys"}, {"native-web-stop-owned-page", "lease"}, {"native-web-stop-owned-page", "version"}} {
		if validateNativeSourceStopFlags(names) == nil {
			t.Fatal("owned stop accepted service/startup options")
		}
	}
}
