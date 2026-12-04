package main

import (
	"encoding/json"
	"io"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
)

func previewRegistry(t *testing.T, b *Bridge) []byte {
	t.Helper()
	b.registryPath = filepath.Join(t.TempDir(), "Appinfo.json")
	raw := []byte(`{"AppInfo":[{"Id":"arcglass-launcher","URL":"http://127.0.0.1:8088/"}]}`)
	if e := os.WriteFile(b.registryPath, raw, 0600); e != nil {
		t.Fatal(e)
	}
	return raw
}
func TestNativePreviewDisabledAndMalformedInputsHaveNoAttempt(t *testing.T) {
	b := NewBridge("", 0, nil, "", "", "")
	b.registryPath = "/not-used"
	if r := b.openNativePreview(strings.Repeat("ab", 16)); r["ok"] != false || !strings.Contains(toStr(r["error"]), "disabled") {
		t.Fatal(r)
	}
	b.nativePreviewEnabled = true
	previewRegistry(t, b)
	for _, session := range []string{"", strings.Repeat("a", 31), strings.Repeat("a", 33), strings.Repeat("AB", 16), strings.Repeat("gg", 16), "http://127.0.0.1:18772/"} {
		if r := b.openNativePreview(session); r["ok"] != false {
			t.Fatal("bad session", session, r)
		}
	}
	if b.nativePreviewUsed {
		t.Fatal("invalid input consumed a launch attempt")
	}
}
func TestNativePreviewPublishesOneOwnedFixedURLWithoutRegistryWrite(t *testing.T) {
	b, _, reader := transportBridge(t)
	b.nativePreviewEnabled = true
	raw := previewRegistry(t, b)
	received := make(chan map[string]any, 1)
	go func() {
		_, p, e := readPacket(reader)
		if e != nil {
			received <- nil
			return
		}
		topic, body, e := parsePublish(0x30, p)
		var m map[string]any
		if e != nil || topic != "/remoteapp/tv/ui_service/test/actions/launchapp" || json.Unmarshal(body, &m) != nil {
			received <- nil
			return
		}
		received <- m
	}()
	session := strings.Repeat("ab", 16)
	var wg sync.WaitGroup
	results := make(chan map[string]any, 2)
	for i := 0; i < 2; i++ {
		wg.Add(1)
		go func() { defer wg.Done(); results <- b.openNativePreview(session) }()
	}
	wg.Wait()
	close(results)
	successes := 0
	for r := range results {
		if r["ok"] == true {
			successes++
		}
	}
	if successes != 1 {
		t.Fatal("duplicate launch", successes)
	}
	m := <-received
	if m["appId"] != "arcglass-launcher" || m["name"] != "ArcGlass" || m["url"] != "http://127.0.0.1:18772/"+session+"/" || m["urlType"] != "1" || m["storeType"] != "custom" {
		t.Fatal(m)
	}
	after, e := os.ReadFile(b.registryPath)
	if e != nil || string(after) != string(raw) {
		t.Fatal("registry changed", e)
	}
}
func TestNativePreviewFailedTransportCannotAutomaticallyRetry(t *testing.T) {
	b := NewBridge("", 0, nil, "", "", "")
	b.nativePreviewEnabled = true
	previewRegistry(t, b)
	session := strings.Repeat("ab", 16)
	if r := b.openNativePreview(session); r["ok"] != false {
		t.Fatal(r)
	}
	if r := b.openNativePreview(session); r["ok"] != false || !strings.Contains(toStr(r["error"]), "already used") {
		t.Fatal("retry", r)
	}
}
func TestNativePreviewRejectsChangedRegisteredIdentity(t *testing.T) {
	b := NewBridge("", 0, nil, "", "", "")
	b.nativePreviewEnabled = true
	previewRegistry(t, b)
	for _, raw := range []string{`{"AppInfo":[]}`, `{"AppInfo":[{"Id":"launcher","URL":"http://127.0.0.1:8088/"}]}`, `{"AppInfo":[{"Id":"arcglass-launcher","URL":"http://example.com/"}]}`} {
		os.WriteFile(b.registryPath, []byte(raw), 0600)
		if r := b.openNativePreview(strings.Repeat("ab", 16)); r["ok"] != false || b.nativePreviewUsed {
			t.Fatal(r)
		}
	}
}
func TestNativePreviewHTTPBoundary(t *testing.T) {
	b := NewBridge("", 0, nil, "", "", "")
	h := NewHandler(b, "", []string{"http://127.0.0.1:8088"})
	cases := []struct {
		method, path, origin, content, body string
		status                              int
	}{
		{"GET", "/api/native-preview", "http://127.0.0.1:8088", "application/json", "", 405},
		{"POST", "/api/native-preview", "", "application/json", `{}`, 403},
		{"POST", "/api/native-preview", "https://evil.invalid", "application/json", `{}`, 403},
		{"POST", "/api/native-preview?url=evil", "http://127.0.0.1:8088", "application/json", `{}`, 400},
		{"POST", "/api/native-preview", "http://127.0.0.1:8088", "text/plain", `{}`, 400},
		{"POST", "/api/native-preview", "http://127.0.0.1:8088", "application/json", `{"url":"http://example.com/"}`, 400},
		{"POST", "/api/native-preview", "http://127.0.0.1:8088", "application/json", `{} {}`, 400},
		{"POST", "/api/native-preview", "http://127.0.0.1:8088", "application/json", strings.Repeat("x", 129), 400},
	}
	for _, c := range cases {
		r := httptest.NewRequest(c.method, "http://127.0.0.1:18770"+c.path, strings.NewReader(c.body))
		r.RemoteAddr = "127.0.0.1:1000"
		r.Header.Set("Origin", c.origin)
		r.Header.Set("Content-Type", c.content)
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		if w.Code != c.status {
			t.Fatalf("%s %q: %d %s", c.method, c.path, w.Code, w.Body.String())
		}
	}
	r := httptest.NewRequest("POST", "http://127.0.0.1:18770/api/native-preview", strings.NewReader(`{"session":"`+strings.Repeat("ab", 16)+`"}`))
	r.RemoteAddr = "127.0.0.1:1000"
	r.Header.Set("Origin", "http://127.0.0.1:8088")
	r.Header.Set("Content-Type", "application/json")
	w := httptest.NewRecorder()
	h.ServeHTTP(w, r)
	raw, _ := io.ReadAll(w.Result().Body)
	var result map[string]any
	if json.Unmarshal(raw, &result) != nil || result["ok"] != false {
		t.Fatal("default enabled", string(raw))
	}
}
func TestNativePreviewEnabledHTTPUsesExistingTransport(t *testing.T) {
	b, _, reader := transportBridge(t)
	b.nativePreviewEnabled = true
	previewRegistry(t, b)
	payload := make(chan map[string]any, 1)
	go func() {
		_, p, e := readPacket(reader)
		if e != nil {
			payload <- nil
			return
		}
		_, body, e := parsePublish(0x30, p)
		var m map[string]any
		if e != nil || json.Unmarshal(body, &m) != nil {
			payload <- nil
			return
		}
		payload <- m
	}()
	h := NewHandler(b, "", []string{"http://127.0.0.1:18770"})
	session := strings.Repeat("cd", 16)
	r := httptest.NewRequest("POST", "http://127.0.0.1:18770/api/native-preview", strings.NewReader(`{"session":"`+session+`"}`))
	r.RemoteAddr = "127.0.0.1:2000"
	r.Header.Set("Origin", "http://127.0.0.1:18770")
	r.Header.Set("Content-Type", "application/json")
	w := httptest.NewRecorder()
	h.ServeHTTP(w, r)
	var result map[string]any
	if w.Code != 200 || json.Unmarshal(w.Body.Bytes(), &result) != nil || result["ok"] != true || result["status"] != "requested" {
		t.Fatal(w.Code, w.Body.String())
	}
	m := <-payload
	if m["url"] != "http://127.0.0.1:18772/"+session+"/" || m["appId"] != "arcglass-launcher" {
		t.Fatal(m)
	}
}
