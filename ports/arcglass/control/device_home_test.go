package main

import (
	"context"
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"net/http/httptest"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"testing"
)

func TestDeviceHomeServesFullPageAndAcksOnlyCurrentFocusedView(t *testing.T) {
	raw, err := os.MkdirTemp("", "arcglass-site-")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(raw) })
	base, err := filepath.EvalSymlinks(raw)
	if err != nil {
		t.Fatal(err)
	}
	web := filepath.Join(base, "web")
	if err = os.Mkdir(web, 0755); err != nil {
		t.Fatal(err)
	}
	contents := map[string]string{"index.html": "<html><head></head><body><div id=\"grid\"></div><script src=\"source-picker.js\"></script><script src=\"wallpaper-picker.js\"></script></body></html>", "device-host.js": "void 0;", "wallpaper-picker.js": "void 1;", "source-picker.js": "void 2;"}
	assets := map[string]deviceAsset{}
	for name, s := range contents {
		if err = os.WriteFile(filepath.Join(web, name), []byte(s), 0644); err != nil {
			t.Fatal(err)
		}
		assets[name] = deviceAsset{SHA: fmt.Sprintf("%x", sha256.Sum256([]byte(s))), Bytes: int64(len(s))}
	}
	b, err := json.Marshal(assets)
	if err != nil {
		t.Fatal(err)
	}
	if err = os.WriteFile(filepath.Join(base, "assets.json"), b, 0644); err != nil {
		t.Fatal(err)
	}
	calls := 0
	site, err := openDeviceSite(base, base, fmt.Sprintf("%x", sha256.Sum256(b)), func(string, any) { calls++ })
	if err != nil {
		t.Fatal(err)
	}
	req := func(method, path, host, origin, body string) *httptest.ResponseRecorder {
		r := httptest.NewRequest(method, devicePageOrigin+path, strings.NewReader(body))
		r.Host = host
		r.RemoteAddr = "127.0.0.1:41000"
		r.Header.Set("Origin", origin)
		r.Header.Set("Content-Type", "application/json")
		w := httptest.NewRecorder()
		site.ServeHTTP(w, r)
		return w
	}
	host := "127.0.0.1:8088"
	if w := req("GET", "/", "untrusted.example", "", ""); w.Code != 404 {
		t.Fatalf("unexpected host %d", w.Code)
	}
	if w := req("GET", "/session.json", host, "", ""); w.Code != 404 {
		t.Fatalf("private config %d", w.Code)
	}
	get := func() string {
		w := req("GET", "/", host, "", "")
		if w.Code != 200 || !strings.Contains(w.Body.String(), "<div id=\"grid\"></div>") || !strings.Contains(w.Header().Get("Content-Security-Policy"), "connect-src 'self' "+deviceAPIOrigin) {
			t.Fatalf("full page or loopback policy missing")
		}
		m := regexp.MustCompile("arcglass-document\" content=\"([0-9a-f]{32})").FindStringSubmatch(w.Body.String())
		if len(m) != 2 {
			t.Fatal("missing per-document identifier")
		}
		return m[1]
	}
	old, current := get(), get()
	report := func(id, origin string) int {
		v := deviceView{Document: id, Event: "ready", Selection: "Nuvio", Slot: 1, Nuvio: 1, Tiles: 6, Apps: 11}
		data, _ := json.Marshal(v)
		return req("POST", "/device/focus", host, origin, string(data)).Code
	}
	if report(current, "http://untrusted.example") != 403 || report(current, devicePageOrigin) != 204 || report(old, devicePageOrigin) != 409 || calls != 1 {
		t.Fatal("document report ordering or origin validation failed")
	}
	lifecycle := func(id, phase, origin string) int {
		body, _ := json.Marshal(map[string]any{"document": id, "phase": phase, "pageMs": 17})
		return req("POST", "/device/lifecycle", host, origin, string(body)).Code
	}
	if lifecycle(current, "hidden", devicePageOrigin) != 404 {
		t.Fatal("daily session unexpectedly collects lifecycle events")
	}
	site.residency = "private, no-cache"
	probe := req("GET", "/", host, "", "")
	if probe.Header().Get("Cache-Control") != "private, no-cache" || !strings.Contains(probe.Body.String(), "arcglass-residency") {
		t.Fatal("test did not serve the instrumented cache policy")
	}
	if lifecycle(old, "pagehide-uncached", devicePageOrigin) != 204 ||
		lifecycle(current, "made-up", devicePageOrigin) != 400 ||
		lifecycle("unknown", "hidden", devicePageOrigin) != 409 ||
		lifecycle(current, "hidden", "http://untrusted.example") != 403 {
		t.Fatal("lifecycle diagnostics accepted an invalid report or dropped a late pagehide")
	}
	if site.active != site.docs[current] {
		t.Fatal("lifecycle report reactivated an older page")
	}
	published := 0
	site.launchTile = func(_ context.Context, id, name string, current func() bool) (map[string]any, error) {
		if (name != "YouTube" && id != "app-42") || !current() {
			t.Fatal("wrong app or stale page")
		}
		published++
		return map[string]any{"ok": true}, nil
	}
	openTile := func(id, origin string) int {
		value, _ := json.Marshal(map[string]string{"document": id, "name": "YouTube"})
		return req("POST", "/device/launch", host, origin, string(value)).Code
	}
	if openTile(current, "http://untrusted.example") != 403 || openTile(old, devicePageOrigin) != 409 ||
		openTile(current, devicePageOrigin) != 200 || published != 1 {
		t.Fatal("tile dispatch must require the active, same-origin document")
	}
	byID, _ := json.Marshal(map[string]string{"document": current, "appId": "app-42"})
	if req("POST", "/device/launch", host, devicePageOrigin, string(byID)).Code != 200 || published != 2 {
		t.Fatal("stable ID did not reach the registered handler")
	}
	site.appIcon = func(id string) ([]byte, string) {
		if id == "app-42" {
			return []byte("local raster"), "image/png"
		}
		return nil, ""
	}
	if resp := req("GET", "/device/app-icon?appId=app-42", host, "", ""); resp.Code != 200 || resp.Body.String() != "local raster" {
		t.Fatal("cached icon unavailable")
	}
	if req("GET", "/device/app-icon?appId=app-42&appId=other", host, "", "").Code != 404 {
		t.Fatal("ambiguous icon request")
	}
	// A changed wallpaper must use the normal renderer. A valid layer is a
	// separate cached JPEG and never adds image bytes to the initial HTML.
	if req("GET", "/frost/river.jpg", host, "", "").Code != 404 {
		t.Fatal("an older package unexpectedly served a frost layer")
	}
	jpeg := []byte{0xff, 0xd8, 0x05, 0xff, 0xd9}
	artSum := fmt.Sprintf("%x", sha256.Sum256([]byte("wall")))
	assets["wallpapers/river.jpg"] = deviceAsset{SHA: artSum, Bytes: 4}
	assets["wallpapers/stale.jpg"] = deviceAsset{SHA: artSum, Bytes: 4}
	layers, err := json.Marshal(map[string]frostLayer{
		"river.jpg": {SHA: artSum, JPEG: jpeg}, "stale.jpg": {SHA: strings.Repeat("0", 64), JPEG: jpeg},
	})
	if err != nil {
		t.Fatal(err)
	}
	if err = os.WriteFile(filepath.Join(web, "wallpaper-frost.json"), layers, 0644); err != nil {
		t.Fatal(err)
	}
	assets["wallpaper-frost.json"] = deviceAsset{SHA: fmt.Sprintf("%x", sha256.Sum256(layers)), Bytes: int64(len(layers))}
	manifest, err := json.Marshal(assets)
	if err != nil {
		t.Fatal(err)
	}
	if err = os.WriteFile(filepath.Join(base, "assets.json"), manifest, 0644); err != nil {
		t.Fatal(err)
	}
	site, err = openDeviceSite(base, base, fmt.Sprintf("%x", sha256.Sum256(manifest)), func(string, any) {})
	if err != nil {
		t.Fatal(err)
	}
	layer := req("GET", "/frost/river.jpg", host, "", "")
	page := req("GET", "/", host, "", "").Body.String()
	if layer.Code != 200 || layer.Header().Get("Content-Type") != "image/jpeg" || layer.Header().Get("ETag") == "" || layer.Body.String() != string(jpeg) ||
		!strings.Contains(page, `name="arcglass-frost" content="river.jpg"`) || req("GET", "/frost/stale.jpg", host, "", "").Code != 404 || req("GET", "/wallpaper-frost.json", host, "", "").Code != 404 {
		t.Fatal("wallpaper selection, digest validation or separate image delivery failed")
	}
	if err = os.WriteFile(filepath.Join(web, "device-host.js"), []byte("void 9;"), 0644); err != nil {
		t.Fatal(err)
	}
	if req("GET", "/device-host.js", host, "", "").Code != 503 {
		t.Fatal("changed release file served")
	}
}

func TestHomeCatalogueUsesSourceOrderAndStableIDs(t *testing.T) {
	expected := []string{"3", "new", "other"}
	apps := []map[string]any{{"appId": float64(3), "name": "One"}, {"appId": "new", "name": "Same"}, {"appId": "other", "name": "Same"}, {"appId": "new", "name": "Duplicate ID"}, {"name": "Missing"}}
	got := homeApps(apps)
	if len(got) != len(expected) {
		t.Fatal(got)
	}
	for n, id := range expected {
		if got[n]["appId"] != id {
			t.Fatal(got)
		}
	}
	if len(homeApps(nil)) != 0 {
		t.Fatal("fabricated apps")
	}
}
