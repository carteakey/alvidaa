package main

import (
	"bufio"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

// A real MQTT byte stream through net.Pipe exercises Bridge.ask itself,
// including interleaved replies, rather than reimplementing its matcher.
func transportBridge(t *testing.T) (*Bridge, net.Conn, *bufio.Reader) {
	t.Helper()
	a, z := net.Pipe()
	b := NewBridge("", 0, nil, "", "", "")
	b.mc = NewClient("", nil, "test", "", "")
	b.mc.conn = a
	b.mc.up.Store(true)
	t.Cleanup(func() { a.Close(); z.Close() })
	return b, z, bufio.NewReader(z)
}
func primeApps(b *Bridge) {
	b.apps = []map[string]any{{"appId": "arcglass-launcher", "name": "ArcGlass", "url": "http://127.0.0.1:8088/"}, {"appId": "yt", "name": "YouTube"}, {"appId": "old", "name": "Home"}}
	b.appsAt = time.Now()
}
func TestAskCorrelatesActualTopic(t *testing.T) {
	b, _, reader := transportBridge(t)
	go func() {
		_, _, _ = readPacket(reader)
		b.onMessage("/x/sourcelist", []byte(`[{"sourceid":"HDMI1"}]`))
		b.onMessage("/x/state", []byte(`{"statetype":"app","appId":"yt"}`))
		b.onMessage("/x/applist", []byte(`[{"appId":"yt"}]`))
	}()
	got, err := b.ask("ui_service", "applist", nil, true, time.Second)
	if err != nil || toMapList(got)[0]["appId"] != "yt" {
		t.Fatalf("reply mismatch: %v %v", got, err)
	}
}
func TestStateIdentityAndReconnectFreshness(t *testing.T) {
	b, _, _ := transportBridge(t)
	b.connectedAt = time.Now()
	b.onMessage("/x/state", []byte(`{"statetype":"app","appId":"yt","name":"YouTube"}`))
	got := b.status("")
	if got["connected"] != true || got["appId"] != "yt" || got["stateCurrentConnection"] != true {
		t.Fatal(got)
	}
	b.connectedAt = time.Now().Add(time.Second)
	if b.status("")["stateCurrentConnection"] != false {
		t.Fatal("reconnect must mark previous notification stale")
	}
	b.mc.up.Store(false)
	if b.status("")["connected"] != false {
		t.Fatal("disconnected transport reported ready")
	}
}
func readServerFrame(t *testing.T, r *bufio.Reader) map[string]any {
	t.Helper()
	h, p, err := readPacket(r)
	if err != nil || h != 0x81 {
		t.Fatalf("event frame: %x %v", h, err)
	}
	var m map[string]any
	if json.Unmarshal(p, &m) != nil {
		t.Fatal("bad JSON")
	}
	return m
}
func TestLaunchIdentityIntentAndTruthfulDispatch(t *testing.T) {
	b, peer, reader := transportBridge(t)
	primeApps(b)
	a, z := net.Pipe()
	defer a.Close()
	defer z.Close()
	b.hub.Add(&WSConn{conn: a})
	events := make(chan map[string]any, 1)
	go func() { events <- readServerFrame(t, bufio.NewReader(z)) }()
	payload := make(chan map[string]any, 1)
	go func() {
		_, p, e := readPacket(reader)
		if e != nil {
			return
		}
		_, raw, _ := parsePublish(0x30, p)
		var m map[string]any
		json.Unmarshal(raw, &m)
		payload <- m
	}()
	if r := b.launchHome("Home"); r["ok"] != true || r["status"] != "requested" {
		t.Fatal(r)
	}
	if e := <-events; e["kind"] != "launch" || e["appId"] != "arcglass-launcher" {
		t.Fatal(e)
	}
	if p := <-payload; p["appId"] != "arcglass-launcher" {
		t.Fatal(p)
	}
	// Disconnect the observer before testing failure.
	a.Close()
	z.Close()
	peer.Close()
	if r := b.launch("YouTube"); r["ok"] != false {
		t.Fatal("failed publish reported success", r)
	}
	if r := b.launch(""); r["ok"] != false {
		t.Fatal("empty name selected an arbitrary app")
	}
}
func TestSourcesKeepActiveAndSignalDistinct(t *testing.T) {
	b, _, reader := transportBridge(t)
	go func() {
		_, _, _ = readPacket(reader)
		b.onMessage("/x/sourcelist", []byte(`[{"sourceid":"HDMI1","displayname":"HDMI1","has_signal":"0","is_signal":"1"}]`))
	}()
	s := b.visibleSources()
	if len(s) != 3 || s[0]["signal"] != false || s[0]["active"] != true {
		t.Fatal(s)
	}
	if s[1]["id"] != "AirPlay" || s[2]["id"] != "AnyviewCast" || s[1]["signalKnown"] != false {
		t.Fatal(s)
	}
}
func TestHTTPOriginHostAndAssetBoundaries(t *testing.T) {
	b := NewBridge("", 0, nil, "", "", "")
	root := t.TempDir()
	os.WriteFile(filepath.Join(root, "index.html"), []byte("launcher"), 0o600)
	secret := filepath.Join(t.TempDir(), "tokens.json")
	os.WriteFile(secret, []byte("private"), 0o600)
	os.Symlink(secret, filepath.Join(root, "leak.json"))
	h := NewHandler(b, root, []string{"http://127.0.0.1:8088"})
	for _, tc := range []struct {
		path, origin, host string
		code               int
	}{{"/api/state", "", "127.0.0.1:8770", 200}, {"/api/source?id=HDMI1", "", "127.0.0.1:8770", 403}, {"/api/state", "http://evil.invalid", "127.0.0.1:8770", 403}, {"/api/state", "", "evil.invalid", 403}, {"/ws", "", "127.0.0.1:8770", 403}, {"/leak.json", "", "127.0.0.1:8770", 404}, {"/", "", "127.0.0.1:8770", 200}} {
		req := httptest.NewRequest("GET", "http://"+tc.host+tc.path, nil)
		req.RemoteAddr = "127.0.0.1:4567"
		if tc.origin != "" {
			req.Header.Set("Origin", tc.origin)
		}
		rr := httptest.NewRecorder()
		h.ServeHTTP(rr, req)
		if rr.Code != tc.code {
			t.Fatalf("%s origin %q host %q: %d", tc.path, tc.origin, tc.host, rr.Code)
		}
	}
}
func TestTokenSaveIsPrivateAndRetainsUnknownFields(t *testing.T) {
	p := filepath.Join(t.TempDir(), "tokens.json")
	want := Tokens{"_client_id": "test", "vendor-extra": "keep"}
	if e := saveTokens(p, want); e != nil {
		t.Fatal(e)
	}
	if loadTokens(p)["vendor-extra"] != "keep" {
		t.Fatal("lost field")
	}
	s, _ := os.Stat(p)
	if s.Mode().Perm() != 0o600 {
		t.Fatal(s.Mode())
	}
}
func TestClientCancellationClosesSession(t *testing.T) {
	broker := newFakeBroker(t, 0)
	defer broker.close()
	c := NewClient(broker.ln.Addr().String(), nil, "test", "", "")
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan struct{})
	go func() { defer close(done); c.Run(ctx) }()
	select {
	case <-broker.connected:
	case <-time.After(time.Second):
		t.Fatal("not connected")
	}
	cancel()
	select {
	case <-done:
	case <-time.After(time.Second):
		t.Fatal("session survived cancellation")
	}
}
func TestMalformedMQTTLengthRejected(t *testing.T) {
	_, _, err := readPacket(bufio.NewReader(strings.NewReader("\x30\x80\x80\x80\x80")))
	if err == nil || err == io.EOF {
		t.Fatal(err)
	}
}

func TestRegisteredHomeRefusesOtherTargets(t *testing.T) {
	b, _, reader := transportBridge(t)
	b.registryPath = filepath.Join(t.TempDir(), "Appinfo.json")
	for _, target := range []string{"http://evil.invalid/", "http://127.0.0.1:8088/other", "http://127.0.0.1:8088/?url=evil"} {
		raw, _ := json.Marshal(map[string]any{"AppInfo": []map[string]any{{"Id": "arcglass-launcher", "URL": target}}})
		os.WriteFile(b.registryPath, raw, 0o600)
		if b.openRegisteredHome(false)["ok"] != false {
			t.Fatal("accepted arbitrary target", target)
		}
	}
	os.WriteFile(b.registryPath, []byte(`{"AppInfo":[{"Id":"arcglass-launcher","URL":"http://127.0.0.1:8088/"}]}`), 0o600)
	got := make(chan map[string]any, 3)
	go func() {
		for i := 0; i < 3; i++ {
			_, p, _ := readPacket(reader)
			_, raw, _ := parsePublish(0x30, p)
			var m map[string]any
			json.Unmarshal(raw, &m)
			got <- m
		}
	}()
	previous := ""
	for _, preview := range []bool{true, true, false} {
		if r := b.openRegisteredHome(preview); r["ok"] != true {
			t.Fatal(r)
		}
		m := <-got
		target := fmt.Sprint(m["url"])
		if m["appId"] != "arcglass-launcher" {
			t.Fatal(m)
		}
		if preview {
			u, err := url.Parse(target)
			if err != nil || u.Scheme != "http" || u.Host != "127.0.0.1:8088" || u.Path != "/" || u.Query().Get("control") != "local" || len(u.Query().Get("controlTrial")) != 24 || target == previous {
				t.Fatal("preview did not get a fresh fixed-origin identity", m)
			}
			previous = target
		} else if target != "http://127.0.0.1:8088/" {
			t.Fatal("ordinary Home changed", m)
		}
	}
}
