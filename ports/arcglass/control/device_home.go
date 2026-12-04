package main

import (
	"bytes"
	"context"
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"runtime/debug"
	"sort"
	"strings"
	"sync"
	"syscall"
	"time"
)

const devicePageOrigin = "http://127.0.0.1:8088"
const deviceAPIOrigin = "http://127.0.0.1:18770"

var deviceDigest = regexp.MustCompile("^[0-9a-f]{64}$")
var deviceArt = regexp.MustCompile("^(icons|wallpapers)/([A-Za-z0-9_-]+/)*[A-Za-z0-9_.-]+[.](png|jpe?g|svg|webp)$")

type deviceAsset struct {
	SHA   string `json:"sha"`
	Bytes int64  `json:"bytes"`
}
type wallpaperFrame struct {
	Name      string  `json:"name"`
	Width     int     `json:"width"`
	Height    int     `json:"height"`
	At        float64 `json:"at"`
	NextFrame float64 `json:"nextFrame"`
}
type deviceFrameProfile struct {
	Wall           *wallpaperFrame `json:"wall,omitempty"`
	ViewportWidth  int             `json:"viewportWidth"`
	ViewportHeight int             `json:"viewportHeight"`
	PixelRatio     float64         `json:"pixelRatio"`

	ResponseClockUs int64   `json:"responseClockUs"`
	RequestStart    float64 `json:"requestStart"`
	ResponseStart   float64 `json:"responseStart"`
	ResponseEnd     float64 `json:"responseEnd"`
	DOMInteractive  float64 `json:"domInteractive"`
	DOMReady        float64 `json:"domReady"`
	ScriptStart     float64 `json:"scriptStart"`
	DockFocus       float64 `json:"dockFocus"`
	Visible         float64 `json:"visible"`
	FocusedFrame    float64 `json:"focusedFrame"`
	ContentPaint    float64 `json:"contentPaint"`
	BannerCount     int     `json:"bannerCount"`
	BannersReady    int     `json:"bannersReady"`
	BannersEnd      float64 `json:"bannersEnd"`
	GridEnd         float64 `json:"gridEnd"`
	PreviewEnd      float64 `json:"previewEnd"`
	WallpaperEnd    float64 `json:"wallpaperEnd"`
}
type deviceView struct {
	Profile   *deviceFrameProfile `json:"profile,omitempty"`
	Document  string              `json:"document"`
	Event     string              `json:"event"`
	Selection string              `json:"selection"`
	Dock      []string            `json:"dock,omitempty"`
	Slot      int                 `json:"slot"`
	Nuvio     int                 `json:"nuvio"`
	Youtube   int                 `json:"youtube"`
	Stremio   int                 `json:"stremio"`
	Tiles     int                 `json:"tiles"`
	Apps      int                 `json:"apps"`
	DockIDs   []string            `json:"dockIds,omitempty"`
	AppIDs    []string            `json:"appIds,omitempty"`
	PageMs    float64             `json:"pageMs"`
	PaintMs   float64             `json:"paintMs"`
}
type deviceTileLaunch func(context.Context, string, string, func() bool) (map[string]any, error)

type frostLayer struct {
	SHA  string `json:"sha256"`
	JPEG []byte `json:"jpeg"`
	ETag string `json:"-"`
}

type deviceSite struct {
	frost         map[string]frostLayer
	residency     string // HTML cache policy during a finite residency trial
	launchTile    deviceTileLaunch
	appIcon       func(string) ([]byte, string)
	launching     sync.Mutex
	packaged, art string
	page          []byte
	assets        map[string]deviceAsset
	mu            sync.Mutex
	next, active  uint64
	docs          map[string]uint64
	inputDocument uint64
	inputWaiter   chan bool
	foreground    func() bool
	event         func(string, any)
}
type deviceHosts struct {
	page, api *http.Server
	sources   func() bool
}

func (h *deviceHosts) close() { h.page.Close(); h.api.Close() }

func prepareDeviceHome() error {
	if err := prepareNativeProcess(); err != nil {
		return err
	}
	for resource, limit := range map[int]syscall.Rlimit{
		syscall.RLIMIT_CORE: {Cur: 0, Max: 0}, syscall.RLIMIT_NOFILE: {Cur: 96, Max: 96},
	} {
		if err := syscall.Setrlimit(resource, &limit); err != nil {
			return err
		}
	}
	debug.SetMemoryLimit(40 << 20)
	return nil
}
func devicePageFile(name string) bool {
	switch name {
	case "index.html", "device-host.js", "source-picker.js", "wallpaper-picker.js", "wallpaper-frost.json":
		return true
	}
	return false
}
func openDeviceSite(base, art, digest string, event func(string, any)) (*deviceSite, error) {
	if !deviceDigest.MatchString(digest) {
		return nil, errors.New("invalid app manifest digest")
	}
	raw, err := os.ReadFile(filepath.Join(base, "assets.json"))
	if err != nil || len(raw) > 65536 || fmt.Sprintf("%x", sha256.Sum256(raw)) != digest {
		return nil, errors.New("full launcher manifest mismatch")
	}
	s := &deviceSite{packaged: filepath.Join(base, "web"), art: art, event: event, docs: make(map[string]uint64)}
	if err = json.Unmarshal(raw, &s.assets); err != nil || len(s.assets) > 512 {
		return nil, errors.New("bad full launcher manifest")
	}
	for k, v := range s.assets {
		if (!devicePageFile(k) && !deviceArt.MatchString(k)) || !deviceDigest.MatchString(v.SHA) || v.Bytes <= 0 || v.Bytes > 8<<20 {
			return nil, errors.New("unexpected launcher asset")
		}
	}
	var errPage error
	s.page, errPage = s.read("index.html")
	if errPage != nil {
		return nil, errPage
	}
	const marker = "__ARCGLASS_DOCUMENT_NONCE__"
	if bytes.Contains(s.page, []byte(marker)) || bytes.Count(s.page, []byte("<head>")) != 1 {
		return nil, errors.New("unexpected full page header")
	}
	for _, name := range []string{"device-host.js", "source-picker.js", "wallpaper-picker.js"} {
		js, e := s.read(name)
		if e != nil {
			return nil, e
		}
		if bytes.Contains(bytes.ToLower(js), []byte("</script")) {
			return nil, errors.New("unexpected script terminator")
		}
		tag := []byte("<script>" + string(js) + "</script>")
		if name == "device-host.js" {
			head := []byte("<head>\n<meta name=\"arcglass-document\" content=\"" + marker + "\">")
			s.page = bytes.Replace(s.page, []byte("<head>"), append(head, tag...), 1)
		} else {
			ref := []byte("<script src=\"" + name + "\"></script>")
			if bytes.Count(s.page, ref) != 1 {
				return nil, errors.New("expected full launcher scripts")
			}
			s.page = bytes.Replace(s.page, ref, tag, 1)
		}
	}
	if _, ok := s.assets["wallpaper-frost.json"]; ok {
		data, err := s.read("wallpaper-frost.json")
		if err != nil {
			return nil, err
		}
		var layers map[string]frostLayer
		if len(data) > 1<<20 || json.Unmarshal(data, &layers) != nil {
			return nil, errors.New("invalid wallpaper layers")
		}
		s.frost = make(map[string]frostLayer)
		var names []string
		for name, layer := range layers {
			asset, ok := s.assets["wallpapers/"+name]
			if !ok || asset.SHA != layer.SHA || filepath.Base(name) != name || len(layer.JPEG) < 4 || len(layer.JPEG) > 65536 || !bytes.HasPrefix(layer.JPEG, []byte{0xff, 0xd8}) || !bytes.HasSuffix(layer.JPEG, []byte{0xff, 0xd9}) {
				continue
			}
			layer.ETag = fmt.Sprintf(`"%x"`, sha256.Sum256(layer.JPEG))
			s.frost[name] = layer
			names = append(names, name)
		}
		sort.Strings(names)
		if len(names) > 0 {
			// Manifest names accept only safe artwork path characters. A small list
			// lets the page use its original renderer whenever a derivative is stale.
			meta := `<head><meta name="arcglass-frost" content="` + strings.Join(names, " ") + `">`
			s.page = bytes.Replace(s.page, []byte("<head>"), []byte(meta), 1)
		}
	}
	return s, nil
}
func (s *deviceSite) read(name string) ([]byte, error) {
	a, ok := s.assets[name]
	if !ok {
		return nil, os.ErrNotExist
	}
	root := s.art
	if devicePageFile(name) {
		root = s.packaged
	}
	p := filepath.Join(root, filepath.FromSlash(name))
	real, err := filepath.EvalSymlinks(p)
	if err != nil || real != p {
		return nil, errors.New("launcher path changed")
	}
	f, err := os.OpenFile(p, os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_NONBLOCK, 0)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	st, e := f.Stat()
	if e != nil || !st.Mode().IsRegular() || st.Size() != a.Bytes {
		return nil, errors.New("launcher asset size changed")
	}
	raw, e := io.ReadAll(io.LimitReader(f, a.Bytes+1))
	if e != nil || int64(len(raw)) != a.Bytes || fmt.Sprintf("%x", sha256.Sum256(raw)) != a.SHA {
		return nil, errors.New("launcher asset digest changed")
	}
	return raw, nil
}
func deviceLocal(r *http.Request, host string) bool {
	peer, _, err := net.SplitHostPort(r.RemoteAddr)
	return err == nil && peer == "127.0.0.1" && r.Host == host
}

// Lifecycle diagnostics never grant foreground or change the active document.
func (s *deviceSite) lifecycle(w http.ResponseWriter, r *http.Request) {
	if s.residency == "" {
		http.NotFound(w, r)
		return
	}
	if r.Method != "POST" || r.Header.Get("Origin") != devicePageOrigin || r.Header.Get("Content-Type") != "application/json" {
		http.Error(w, "local page required", 403)
		return
	}
	var msg struct {
		Document string
		Phase    string
		PageMs   float64
	}
	dec := json.NewDecoder(http.MaxBytesReader(w, r.Body, 300))
	dec.DisallowUnknownFields()
	if dec.Decode(&msg) != nil || dec.Decode(new(any)) != io.EOF || msg.PageMs < 0 {
		http.Error(w, "invalid lifecycle report", 400)
		return
	}
	switch msg.Phase {
	case "hidden", "visible", "hidden-timer", "pagehide-cached", "pagehide-uncached", "pageshow-restored", "pageshow":
	default:
		http.Error(w, "invalid lifecycle phase", 400)
		return
	}
	s.mu.Lock()
	id, known := s.docs[msg.Document]
	s.mu.Unlock()
	if !known {
		http.Error(w, "unknown document", 409)
		return
	}
	s.event("lifecycle", map[string]any{"document": id, "phase": msg.Phase, "pageMs": msg.PageMs})
	w.WriteHeader(204)
}

func (s *deviceSite) report(w http.ResponseWriter, r *http.Request) {
	if r.Method != "POST" || r.Header.Get("Origin") != devicePageOrigin || r.Header.Get("Content-Type") != "application/json" {
		http.Error(w, "local page required", 403)
		return
	}
	var v deviceView
	dec := json.NewDecoder(http.MaxBytesReader(w, r.Body, 2048))
	dec.DisallowUnknownFields()
	if dec.Decode(&v) != nil || dec.Decode(new(any)) != io.EOF || (v.Event != "ready" && v.Event != "focus" && v.Event != "paint" && v.Event != "profile") || v.Tiles < 0 || v.Tiles > 40 || v.Apps < 0 || v.Apps > 8192 ||
		(v.Tiles == 0 && (v.Slot != -1 || v.Apps != 0)) || (v.Tiles > 0 && (v.Slot < 0 || v.Slot >= v.Tiles)) || v.Nuvio < -1 || v.Nuvio >= v.Tiles || v.Youtube < -1 || v.Youtube >= v.Tiles || v.Stremio < -1 || v.Stremio >= v.Tiles || v.PageMs < 0 || v.PaintMs < 0 ||
		!validDockLabel(v.Selection) || v.Dock != nil && (len(v.Dock) != v.Tiles || v.Slot >= 0 && v.Dock[v.Slot] != v.Selection) {
		http.Error(w, "invalid dock report", 400)
		return
	}
	if !validViewIDs(v.DockIDs, v.Tiles) || !validViewIDs(v.AppIDs, v.Apps) {
		http.Error(w, "invalid app identities", http.StatusBadRequest)
		return
	}
	for _, label := range v.Dock {
		if !validDockLabel(label) {
			http.Error(w, "invalid dock label", 400)
			return
		}
	}
	if (v.Event == "profile") != (v.Profile != nil) || v.Profile != nil && s.residency == "" {
		http.Error(w, "unexpected performance profile", 400)
		return
	}
	s.mu.Lock()
	seq, ok := s.docs[v.Document]
	if !ok || seq < s.active || (v.Event != "ready" && seq != s.active) {
		s.mu.Unlock()
		http.Error(w, "previous view", 409)
		return
	}
	s.active = seq
	s.mu.Unlock()
	if v.Profile != nil {
		s.event("profile", map[string]any{"document": seq, "page": v.Profile})
		w.WriteHeader(204)
		return
	}
	s.event("view", map[string]any{"document": seq, "event": v.Event, "selection": v.Selection, "dock": v.Dock, "slot": v.Slot, "nuvio": v.Nuvio, "youtube": v.Youtube, "stremio": v.Stremio, "tiles": v.Tiles, "apps": v.Apps, "dockIds": v.DockIDs, "appIds": v.AppIDs, "pageMs": v.PageMs, "paintMs": v.PaintMs})
	w.WriteHeader(204)
}

func validViewIDs(ids []string, count int) bool {
	if ids == nil {
		return true
	}
	if len(ids) != count {
		return false
	}
	for _, id := range ids {
		if id == "" || len(id) > 128 {
			return false
		}
	}
	return true
}

func validDockLabel(label string) bool {
	switch label {
	case "Nuvio", "Stremio", "YouTube", "Apple TV", "Netflix", "Spotify", "other":
		return true
	}
	return false
}

// An OK press belongs to the visible document. On Q0721 the broker can report
// "other" while this document still receives trusted remote navigation.
func (s *deviceSite) openTile(w http.ResponseWriter, r *http.Request) {
	reply := func(code int, v any) {
		w.Header().Set("Content-Type", "application/json")
		w.WriteHeader(code)
		_ = json.NewEncoder(w).Encode(v)
	}
	refuse := func(code int, reason string) { reply(code, map[string]any{"ok": false, "error": reason}) }
	if r.Method != http.MethodPost || r.Header.Get("Origin") != devicePageOrigin ||
		r.Header.Get("Content-Type") != "application/json" {
		refuse(403, "Use the ArcGlass tile on the TV")
		return
	}
	var request struct {
		Document string
		Name     string
		AppID    string `json:"appId"`
	}
	dec := json.NewDecoder(http.MaxBytesReader(w, r.Body, 768))
	dec.DisallowUnknownFields()
	if dec.Decode(&request) != nil || dec.Decode(new(any)) != io.EOF || (request.AppID == "") == (strings.TrimSpace(request.Name) == "") || len(request.Name) > 128 || len(request.AppID) > 128 {
		refuse(400, "Invalid app selection")
		return
	}
	// The first OK may arrive before the two-frame readiness report.
	// Only a newer served document can supersede the active one.
	s.mu.Lock()
	if sequence := s.docs[request.Document]; sequence == s.next && sequence > s.active {
		s.active = sequence
	}
	s.mu.Unlock()
	current := func() bool {
		s.mu.Lock()
		defer s.mu.Unlock()
		seq, ok := s.docs[request.Document]
		return ok && seq == s.active
	}
	if !current() {
		refuse(409, "This launcher page is no longer active")
		return
	}
	if !s.launching.TryLock() {
		refuse(409, "Another app is opening")
		return
	}
	defer s.launching.Unlock()
	if s.launchTile == nil {
		refuse(503, "The on-TV controller is unavailable")
		return
	}
	result, err := s.launchTile(r.Context(), request.AppID, request.Name, current)
	if err != nil {
		refuse(409, err.Error())
		return
	}
	reply(200, result)
}

// Deliver only to the currently waiting, active document. No command survives
// a closed picker page, foreground visit, or document replacement.
func (s *deviceSite) requestSources() bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.inputWaiter == nil || s.inputDocument != s.active {
		return false
	}
	select {
	case s.inputWaiter <- true:
		return true
	default:
		return false
	}
}
func (s *deviceSite) input(w http.ResponseWriter, r *http.Request) {
	if r.Method != "POST" || r.Header.Get("Origin") != devicePageOrigin || r.Header.Get("Content-Type") != "application/json" {
		http.Error(w, "local page required", 403)
		return
	}
	var msg struct{ Document string }
	dec := json.NewDecoder(http.MaxBytesReader(w, r.Body, 128))
	dec.DisallowUnknownFields()
	if dec.Decode(&msg) != nil || dec.Decode(new(any)) != io.EOF {
		http.Error(w, "invalid document", 400)
		return
	}
	if s.foreground == nil || !s.foreground() {
		http.Error(w, "active launcher required", 409)
		return
	}
	ch := make(chan bool, 1)
	s.mu.Lock()
	id, ok := s.docs[msg.Document]
	if !ok || id == 0 || id != s.active || s.inputWaiter != nil {
		s.mu.Unlock()
		http.Error(w, "inactive document", 409)
		return
	}
	s.inputDocument = id
	s.inputWaiter = ch
	s.mu.Unlock()
	s.event("input-ready", id)
	cancelled := false
	defer func() {
		s.mu.Lock()
		if s.inputWaiter == ch {
			s.inputWaiter = nil
			if cancelled {
				s.event("input-closed", id)
			}
		}
		s.mu.Unlock()
	}()
	timer := time.NewTimer(4 * time.Second)
	defer timer.Stop()
	select {
	case <-ch:
		s.mu.Lock()
		current := s.active == id
		s.mu.Unlock()
		if !current || !s.foreground() {
			http.Error(w, "foreground changed", 409)
			return
		}
		w.Header().Set("Content-Type", "application/json")
		io.WriteString(w, `{"action":"sources"}`)
	case <-r.Context().Done():
		cancelled = true
	case <-timer.C:
		w.WriteHeader(204)
	}
}

func (s *deviceSite) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	if !deviceLocal(r, "127.0.0.1:8088") || (r.URL.RawQuery != "" && r.URL.Path != "/device/app-icon") {
		http.NotFound(w, r)
		return
	}
	w.Header().Set("X-Content-Type-Options", "nosniff")
	w.Header().Set("Cache-Control", "no-store")
	if r.URL.Path == "/device/input" {
		s.input(w, r)
		return
	}
	if r.URL.Path == "/device/app-icon" && r.Method == http.MethodGet && s.appIcon != nil {
		query := r.URL.Query()
		id := query.Get("appId")
		if len(query) != 1 || len(query["appId"]) != 1 || id == "" || len(id) > 128 {
			http.NotFound(w, r)
			return
		}
		data, mime := s.appIcon(id)
		if len(data) == 0 {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Content-Type", mime)
		w.Header().Set("X-Content-Type-Options", "nosniff")
		w.Header().Set("Cache-Control", "private, max-age=60")
		_, _ = w.Write(data)
		return
	}
	if r.URL.Path == "/device/launch" {
		s.openTile(w, r)
		return
	}
	if r.URL.Path == "/device/lifecycle" {
		s.lifecycle(w, r)
		return
	}
	if r.URL.Path == "/device/focus" {
		s.report(w, r)
		return
	}
	if r.Method != "GET" {
		http.Error(w, "GET required", 405)
		return
	}
	name := strings.TrimPrefix(r.URL.Path, "/")
	if name == "" {
		name = "index.html"
	}
	if strings.HasPrefix(name, "frost/") {
		layer, ok := s.frost[strings.TrimPrefix(name, "frost/")]
		if !ok {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Cache-Control", "private, max-age=300")
		w.Header().Set("ETag", layer.ETag)
		if r.Header.Get("If-None-Match") == layer.ETag {
			w.WriteHeader(http.StatusNotModified)
			return
		}
		w.Header().Set("Content-Type", "image/jpeg")
		w.Write(layer.JPEG)
		return
	}
	if name == "wallpaper-frost.json" {
		http.NotFound(w, r)
		return
	}
	asset, ok := s.assets[name]
	if !ok {
		http.NotFound(w, r)
		return
	}
	if name != "index.html" {
		tag := `"` + asset.SHA + `"`
		w.Header().Set("ETag", tag)
		w.Header().Set("Cache-Control", "private, max-age=300")
		if r.Header.Get("If-None-Match") == tag {
			w.WriteHeader(304)
			return
		}
	}
	raw := s.page
	if name != "index.html" {
		var err error
		raw, err = s.read(name)
		if err != nil {
			http.Error(w, "launcher asset unavailable", 503)
			return
		}
	}
	if name == "index.html" {
		var id [16]byte
		if _, err := rand.Read(id[:]); err != nil {
			http.Error(w, "view unavailable", 503)
			return
		}
		nonce := hex.EncodeToString(id[:])
		s.mu.Lock()
		s.next++
		seq := s.next
		s.docs[nonce] = seq
		for k, gen := range s.docs {
			if gen+3 < s.next {
				delete(s.docs, k)
			}
		}
		s.mu.Unlock()
		if s.residency != "" {
			w.Header().Set("Cache-Control", s.residency)
			raw = bytes.Replace(raw, []byte("<head>"), []byte("<head><meta name=\"arcglass-residency\" content=\"1\">"), 1)
			s.event("document-served", seq)
			if stamp := deviceResponseMicros(); stamp > 0 {
				w.Header().Set("Server-Timing", fmt.Sprintf("arc;desc=\"%d\"", stamp))
			}
		}
		raw = bytes.Replace(raw, []byte("__ARCGLASS_DOCUMENT_NONCE__"), []byte(nonce), 1)
		w.Header().Set("Content-Security-Policy", "default-src 'self'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; connect-src 'self' "+deviceAPIOrigin+"; object-src 'none'; frame-ancestors 'none'")
	}
	kinds := map[string]string{".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".svg": "image/svg+xml", ".webp": "image/webp"}
	w.Header().Set("Content-Type", kinds[strings.ToLower(filepath.Ext(name))])
	w.Header().Set("Content-Length", fmt.Sprint(len(raw)))
	_, _ = w.Write(raw)
}
func startDeviceHome(digest, residency string, bridge *Bridge, event func(string, any), foreground func() bool, launch deviceTileLaunch) (*deviceHosts, error) {
	exe, err := os.Executable()
	if err != nil {
		return nil, err
	}
	site, err := openDeviceSite(filepath.Dir(exe), filepath.Join(filepath.Dir(exe), "web"), digest, event)
	if err != nil {
		return nil, err
	}
	site.residency = residency
	site.foreground = foreground
	site.launchTile = launch
	site.appIcon = bridge.cachedAppIcon
	api := NewHandler(bridge, "", []string{devicePageOrigin})
	handler := http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if !deviceLocal(r, "127.0.0.1:18770") {
			http.NotFound(w, r)
			return
		}
		switch r.URL.Path {
		case "/api/quick-settings":
			if r.Header.Get("Origin") != devicePageOrigin || r.Method != "POST" || !foreground() {
				http.Error(w, "active launcher required", 403)
				return
			}
			w.Header().Set("Access-Control-Allow-Origin", devicePageOrigin)
			w.Header().Set("Cache-Control", "no-store")
			event("settings", "menu")
			api.json(w, map[string]any{"ok": true, "status": "requested"})
		case "/api/launch", "/api/source", "/api/app-order":
			if !foreground() {
				if r.Header.Get("Origin") == devicePageOrigin {
					w.Header().Set("Access-Control-Allow-Origin", devicePageOrigin)
				}
				w.Header().Set("Content-Type", "application/json")
				w.WriteHeader(http.StatusConflict)
				api.json(w, map[string]any{"ok": false, "error": "ArcGlass is not the reported foreground app"})
				return
			}
			api.ServeHTTP(w, r)
		case "/api/health", "/api/sources", "/api/apps":
			api.ServeHTTP(w, r)
		default:
			http.NotFound(w, r)
		}
	})
	page, err := net.Listen("tcp4", "127.0.0.1:8088")
	if err != nil {
		return nil, err
	}
	ctl, err := net.Listen("tcp4", "127.0.0.1:18770")
	if err != nil {
		page.Close()
		return nil, err
	}
	server := func(h http.Handler) *http.Server {
		return &http.Server{Handler: h, ReadHeaderTimeout: 3 * time.Second, ReadTimeout: 5 * time.Second, WriteTimeout: 10 * time.Second, IdleTimeout: 15 * time.Second, MaxHeaderBytes: 4096}
	}
	hosts := &deviceHosts{page: server(site), api: server(handler), sources: site.requestSources}
	go hosts.page.Serve(page)
	go hosts.api.Serve(ctl)
	return hosts, nil
}
