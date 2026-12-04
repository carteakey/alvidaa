package main

import (
	"bytes"
	"context"
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestNativeWebRendererIdentities(t *testing.T) {
	for _, digest := range []string{
		"5c994fde696fb26560d55bc36abd713a4131f9d75e92828968478dd5937a2cf5",
		"b58bbab387ab0d144abc0129b17ef5fca68c3eefdd34bd688efc4c26730f1aaa",
	} {
		if !reviewedRenderer(digest) || reviewedRenderer(digest[:32]) {
			t.Fatalf("renderer review must match the complete digest %s", digest)
		}
	}
	if reviewedRenderer("") || reviewedRenderer(strings.Repeat("0", 64)) {
		t.Fatal("unreviewed renderer was accepted")
	}
}

func nativeWebTestHandler() (*Handler, *nativeWebHost) {
	b := NewBridge("", 0, nil, "", "", "")
	b.apps = []map[string]any{{"appId": "3", "name": "YouTube"}}
	b.appsAt = time.Now()
	h := NewHandler(b, "", []string{"http://127.0.0.1:8088"})
	n := &nativeWebHost{session: strings.Repeat("a", 24), appID: "3", output: io.Discard,
		assets: map[string]nativeWebAsset{"/": {body: []byte("sealed page"), mime: "text/html"}}}
	h.nativeWeb = n
	return h, n
}
func nativeWebRequest(h *Handler, method, path, session string) *httptest.ResponseRecorder {
	r := httptest.NewRequest(method, "http://127.0.0.1:8088"+path, strings.NewReader("{}"))
	r.RemoteAddr = "127.0.0.1:40000"
	r.Header.Set("Origin", "http://127.0.0.1:8088")
	if session != "" {
		r.Header.Set("X-ArcGlass-Session", session)
	}
	w := httptest.NewRecorder()
	h.ServeHTTP(w, r)
	return w
}
func TestNativeWebScopeRefusesOtherCommandsWithoutBrokerActivity(t *testing.T) {
	for _, path := range []string{"/api/launch?appId=1", "/api/launch?name=YouTube",
		"/api/launch?appId=3&appId=1", "/api/launch?appId=3&name=other",
		"/api/source?id=TV", "/api/home", "/api/native-preview", "/api/native-preview-return", "/api/native-test-exit", "/ws"} {
		h, n := nativeWebTestHandler()
		w := nativeWebRequest(h, "POST", path, n.session)
		if w.Code != 403 || n.launchUsed {
			t.Fatalf("scope bypass %s: %d used=%v", path, w.Code, n.launchUsed)
		}
	}
}
func TestNativeWebLaunchIsPostSessionBoundAndSingleUse(t *testing.T) {
	h, n := nativeWebTestHandler()
	for _, request := range []struct{ method, token string }{{"GET", n.session}, {"POST", ""}, {"POST", strings.Repeat("b", 24)}} {
		w := nativeWebRequest(h, request.method, "/api/launch?appId=3", request.token)
		if w.Code != 403 || n.launchUsed {
			t.Fatal("unauthorized launch was consumed", w.Code)
		}
	}
	w := nativeWebRequest(h, "POST", "/api/launch?appId=3", n.session)
	if w.Code != 200 || !n.launchUsed || !strings.Contains(w.Body.String(), `"ok":false`) {
		t.Fatal("authorized offline dispatch did not reach the existing backend", w.Code, w.Body.String())
	}
	if w = nativeWebRequest(h, "POST", "/api/launch?appId=3", n.session); w.Code != 403 {
		t.Fatal("launch replay allowed")
	}
}
func TestNativeWebExitCancelsOnlyTheOwnedServiceAndAssetsAreWhitelisted(t *testing.T) {
	h, n := nativeWebTestHandler()
	exits := 0
	n.exit = func() { exits++ }
	if w := nativeWebRequest(h, "POST", "/api/native-exit", ""); w.Code != 403 || exits != 0 {
		t.Fatal("unauthorized exit")
	}
	if w := nativeWebRequest(h, "POST", "/api/native-exit", n.session); w.Code != 200 || exits != 1 {
		t.Fatal("owned exit was not requested")
	}
	if w := nativeWebRequest(h, "GET", "/", n.session); w.Code != 200 || w.Body.String() != "sealed page" {
		t.Fatal("sealed page unavailable")
	}
	if w := nativeWebRequest(h, "GET", "/tokens.json", n.session); w.Code != 404 {
		t.Fatal("non-whitelisted file exposed")
	}
}
func TestNativeWebReportsAreBoundedAndDoNotExecuteCommands(t *testing.T) {
	h, n := nativeWebTestHandler()
	var output bytes.Buffer
	n.output = &output
	r := httptest.NewRequest("POST", "http://127.0.0.1:8088/api/native-report", strings.NewReader(`{"event":"ready","snapshot":{"prepares":1}}`))
	r.RemoteAddr = "127.0.0.1:40000"
	r.Header.Set("Origin", "http://127.0.0.1:8088")
	r.Header.Set("X-ArcGlass-Session", n.session)
	w := httptest.NewRecorder()
	h.ServeHTTP(w, r)
	if w.Code != 204 || n.reports != 1 || !strings.Contains(output.String(), "native-web-report") {
		t.Fatal("report lost")
	}
	w = nativeWebRequest(h, http.MethodPost, "/api/native-report", n.session)
	if w.Code != 400 || n.launchUsed {
		t.Fatal("unrecognized report accepted as an operation")
	}
}
func TestNativeWebOptionsRequireExactLoopbackPackSessionAndApp(t *testing.T) {
	pack := "/var/local/arcglass-local-demo-" + strings.Repeat("a", 24)
	if err := nativeWebOptions(pack, "3", strings.Repeat("b", 24)); err != nil {
		t.Fatal(err)
	}
	for _, args := range [][3]string{{"/var/local/launcher", "3", strings.Repeat("b", 24)},
		{pack, "1", strings.Repeat("b", 24)}, {pack, "3", "bad"}} {
		if nativeWebOptions(args[0], args[1], args[2]) == nil {
			t.Fatal("invalid web trial options accepted")
		}
	}
}
func TestNativeWebControlProbeCannotServeGraphicsAssets(t *testing.T) {
	h, n := nativeWebTestHandler()
	n.assets["/arcglass.wasm"] = nativeWebAsset{body: []byte("module")}
	n.controlOnly()
	if w := nativeWebRequest(h, "GET", "/", n.session); w.Code != 200 || !strings.Contains(w.Body.String(), "No graphics context") {
		t.Fatal("inert probe unavailable")
	}
	if w := nativeWebRequest(h, "GET", "/arcglass.wasm", n.session); w.Code != 404 {
		t.Fatal("control probe exposed a graphics module")
	}
}

func TestNativeWebRetainedHandoffAndTestExitAreScopedSingleUse(t *testing.T) {
	h, n := nativeWebTestHandler()
	n.enableRetained()
	var output bytes.Buffer
	n.output = &output
	calls := 0
	n.source.http.Transport = sourceRoundTrip(func(r *http.Request) (*http.Response, error) {
		calls++
		body := `{"ret":true,"code":0,"msg":0}`
		if r.Method == "GET" {
			body = `{"ret":true,"code":0,"msg":{"appStack":["arcglass-launcher:browserType:main"]}}`
			if n.launchAcknowledged {
				body = `{"ret":true,"code":0,"msg":{"appStack":["arcglass-launcher:browserType:main","Youtube:nativeType:main"]}}`
			}
		} else {
			raw, _ := io.ReadAll(r.Body)
			var payload struct {
				Args struct {
					Value []string `json:"value"`
				} `json:"args"`
			}
			if json.Unmarshal(raw, &payload) != nil || len(payload.Args.Value) != 3 {
				t.Fatal("source command missing")
			}
			var command map[string]any
			_ = json.Unmarshal([]byte(payload.Args.Value[2]), &command)
			if command["id"] != "3" {
				t.Fatal("native target escaped test app")
			}
		}
		return &http.Response{StatusCode: 200, Body: io.NopCloser(strings.NewReader(body))}, nil
	})
	if w := nativeWebRequest(h, "POST", "/api/native-test-exit", n.session); w.Code != 403 || calls != 0 {
		t.Fatal("exit before accepted launch")
	}
	if w := nativeWebRequest(h, "POST", "/api/launch?appId=3", n.session); w.Code != 200 || !strings.Contains(w.Body.String(), `"ok":true`) || !n.launchAcknowledged {
		t.Fatal("native handoff not acknowledged")
	}
	if w := nativeWebRequest(h, "POST", "/api/native-test-exit", ""); w.Code != 403 || n.testExitUsed {
		t.Fatal("unauthorized exit consumed")
	}
	if w := nativeWebRequest(h, "POST", "/api/native-test-exit", n.session); w.Code != 200 || !strings.Contains(w.Body.String(), `"ok":true`) {
		t.Fatal("controlled child exit failed")
	}
	if calls != 4 || strings.Count(output.String(), "native-source-command") != 2 {
		t.Fatal("unexpected command/getter count")
	}
	if w := nativeWebRequest(h, "POST", "/api/native-test-exit", n.session); w.Code != 403 || calls != 4 {
		t.Fatal("test exit replay")
	}
}

func TestNativeWebRetainedExitIdentifiesFailedStep(t *testing.T) {
	for _, tc := range []struct {
		method, wantError string
		wantCalls         int
	}{
		{http.MethodGet, "read foreground before YouTube exit: finite source transport timed out", 1},
		{http.MethodPost, "send YouTube exit request: finite source transport timed out", 2},
	} {
		t.Run(tc.method, func(t *testing.T) {
			h, n := nativeWebTestHandler()
			n.enableRetained()
			n.launchAcknowledged = true
			calls := 0
			n.source.http.Transport = sourceRoundTrip(func(r *http.Request) (*http.Response, error) {
				calls++
				if r.Method == tc.method {
					return nil, context.DeadlineExceeded
				}
				body := `{"ret":true,"code":0,"msg":{"appStack":["arcglass-launcher:browserType:main","Youtube:nativeType:main"]}}`
				return &http.Response{StatusCode: 200, Body: io.NopCloser(strings.NewReader(body))}, nil
			})
			w := nativeWebRequest(h, "POST", "/api/native-test-exit", n.session)
			var response struct {
				OK    bool
				Error string
			}
			if json.Unmarshal(w.Body.Bytes(), &response) != nil || response.OK || response.Error != tc.wantError || calls != tc.wantCalls {
				t.Fatalf("exit response %s after %d calls", w.Body.String(), calls)
			}
			if replay := nativeWebRequest(h, "POST", "/api/native-test-exit", n.session); replay.Code != http.StatusForbidden || calls != tc.wantCalls {
				t.Fatal("failed exit was replayed")
			}
		})
	}
}

func TestNativeWebRetainedExitRefusesChangedNativeStack(t *testing.T) {
	h, n := nativeWebTestHandler()
	n.enableRetained()
	n.launchAcknowledged = true
	posts := 0
	n.source.http.Transport = sourceRoundTrip(func(r *http.Request) (*http.Response, error) {
		if r.Method == "POST" {
			posts++
		}
		return &http.Response{StatusCode: 200, Body: io.NopCloser(strings.NewReader(`{"ret":true,"code":0,"msg":{"appStack":["206:uiAppType:main"]}}`))}, nil
	})
	w := nativeWebRequest(h, "POST", "/api/native-test-exit", n.session)
	if !strings.Contains(w.Body.String(), `"ok":false`) || posts != 0 {
		t.Fatal("native command sent outside controlled excursion")
	}
}
