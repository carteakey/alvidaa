package main

import (
	"encoding/json"
	"io"
	"log"
	"net"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

// The first control host is loopback-only. Browser callers must have an
// explicitly allowed Origin; command GETs without Origin are also refused.
// Local diagnostic clients can read state without an Origin. This is not
// authentication against other native processes on the same TV.
type Handler struct {
	b           *Bridge
	assets      string
	origins     map[string]bool
	statsMu     sync.Mutex
	webRequests map[string]int
	nativeWeb   *nativeWebHost
}

func NewHandler(b *Bridge, assets string, origins []string) *Handler {
	h := &Handler{b: b, assets: assets, origins: map[string]bool{}, webRequests: map[string]int{}}
	for _, o := range origins {
		h.origins[o] = true
	}
	return h
}
func (h *Handler) json(w http.ResponseWriter, v any) {
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(v)
}
func (h *Handler) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	host, _, err := net.SplitHostPort(r.Host)
	if err != nil {
		host = r.Host
	}
	if host != "localhost" {
		ip := net.ParseIP(host)
		if ip == nil || !ip.IsLoopback() {
			http.Error(w, "local host required", 403)
			return
		}
	}
	peer, _, err := net.SplitHostPort(r.RemoteAddr)
	if err != nil || net.ParseIP(peer) == nil || !net.ParseIP(peer).IsLoopback() {
		http.Error(w, "local client required", 403)
		return
	}
	origin := r.Header.Get("Origin")
	if origin != "" && !h.origins[origin] {
		http.Error(w, "origin refused", 403)
		return
	}
	w.Header().Set("Cache-Control", "no-store")
	w.Header().Set("X-Content-Type-Options", "nosniff")
	w.Header().Set("Vary", "Origin")
	if origin != "" {
		w.Header().Set("Access-Control-Allow-Origin", origin)
	}
	if r.Method == http.MethodOptions {
		if origin == "" {
			http.Error(w, "origin required", 403)
			return
		}
		w.Header().Set("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
		w.Header().Set("Access-Control-Allow-Headers", "Content-Type")
		w.WriteHeader(204)
		return
	}
	if r.Method != "GET" && r.Method != "POST" {
		http.Error(w, "method refused", 405)
		return
	}
	command := r.URL.Path == "/api/launch" || r.URL.Path == "/api/source" || r.URL.Path == "/api/home" || r.URL.Path == "/api/native-preview" || r.URL.Path == "/api/native-preview-return" || r.URL.Path == "/api/native-preview-retained-return" || r.URL.Path == "/ws"
	command = command || r.URL.Path == "/api/app-order"
	if command && origin == "" {
		http.Error(w, "origin required", 403)
		return
	}
	if strings.Contains(r.UserAgent(), "Chrome/") && origin != "" {
		h.statsMu.Lock()
		h.webRequests[r.URL.Path]++
		h.statsMu.Unlock()
	}
	if h.nativeWeb != nil {
		mutation := command || r.URL.Path == "/api/native-exit" || r.URL.Path == "/api/native-report" || r.URL.Path == "/api/native-test-exit"
		if mutation && !h.nativeWeb.commandAllowed(r) {
			http.Error(w, "finite native web operation refused", 403)
			return
		}
		switch r.URL.Path {
		case "/api/native-test-exit":
			ctx, cancel := nativeWebCommandContext(r)
			defer cancel()
			if err := h.nativeWeb.finishTestYouTube(ctx); err != nil {
				h.json(w, commandError(err))
			} else {
				h.json(w, map[string]any{"ok": true, "status": "requested", "appId": "3"})
			}
			return
		case "/api/native-report":
			h.nativeWeb.report(w, r)
			return
		case "/api/native-exit":
			h.json(w, map[string]any{"ok": true, "status": "exiting"})
			if h.nativeWeb.exit != nil {
				h.nativeWeb.exit()
			}
			return
		}
		if h.nativeWeb.serveAsset(w, r) {
			return
		}
	}
	switch r.URL.Path {
	case "/api/state":
		h.json(w, h.b.status(""))
	case "/api/health":
		h.statsMu.Lock()
		counts := map[string]int{}
		for k, v := range h.webRequests {
			counts[k] = v
		}
		h.statsMu.Unlock()
		h.json(w, map[string]any{"ok": true, "version": version, "mqtt": h.b.mc != nil && h.b.mc.Connected(), "clients": h.b.hub.Count(), "webRequests": counts})
	case "/api/app-icon":
		data, mime := h.b.cachedAppIcon(r.URL.Query().Get("appId"))
		if len(data) == 0 {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Content-Type", mime)
		w.Header().Set("X-Content-Type-Options", "nosniff")
		_, _ = w.Write(data)
	case "/api/app-order":
		h.appOrder(w, r)
	case "/api/apps":
		if r.URL.Query().Get("view") == "home" {
			apps := h.b.appsWithin(2 * time.Second)
			h.json(w, map[string]any{"ok": apps != nil, "apps": homeApps(apps)})
			return
		}
		h.json(w, map[string]any{"ok": true, "apps": h.b.visibleApps()})
	case "/api/native-sources":
		h.nativeSources(w, r)
	case "/api/sources":
		sources := h.b.visibleSources()
		h.b.cacheMu.Lock()
		known := h.b.sources != nil
		h.b.cacheMu.Unlock()
		h.json(w, map[string]any{"ok": h.b.mc != nil && h.b.mc.Connected() && known, "sources": sources, "error": map[bool]string{true: "", false: "source list unavailable"}[known]})
	case "/api/launch":
		if h.nativeWeb != nil && h.nativeWeb.retained {
			ctx, cancel := nativeWebCommandContext(r)
			defer cancel()
			if err := h.nativeWeb.handoffYouTube(ctx, h.b); err != nil {
				h.json(w, commandError(err))
			} else {
				h.json(w, map[string]any{"ok": true, "status": "requested", "appId": "3", "launched": "YouTube"})
			}
			return
		}
		h.json(w, h.b.launchApp(r.URL.Query().Get("appId"), r.URL.Query().Get("name")))
	case "/api/home":
		h.json(w, h.b.openRegisteredHome(r.URL.Query().Get("preview") == "1"))
	case "/api/native-preview", "/api/native-preview-return", "/api/native-preview-retained-return":
		if r.Method != http.MethodPost {
			http.Error(w, "POST required", 405)
			return
		}
		if r.URL.RawQuery != "" || r.Header.Get("Content-Type") != "application/json" {
			http.Error(w, "invalid preview request", 400)
			return
		}
		raw, err := io.ReadAll(io.LimitReader(r.Body, 129))
		if err != nil || len(raw) > 128 {
			http.Error(w, "preview request too large", 400)
			return
		}
		var request struct {
			Session string `json:"session"`
		}
		decoder := json.NewDecoder(strings.NewReader(string(raw)))
		decoder.DisallowUnknownFields()
		if decoder.Decode(&request) != nil || decoder.Decode(new(any)) != io.EOF {
			http.Error(w, "invalid preview request", 400)
			return
		}
		if r.URL.Path == "/api/native-preview-retained-return" {
			h.json(w, h.b.returnRetainedNativePreview(request.Session))
		} else if r.URL.Path == "/api/native-preview-return" {
			h.json(w, h.b.returnNativePreview(request.Session))
		} else {
			h.json(w, h.b.openNativePreview(request.Session))
		}
	case "/api/source":
		h.json(w, h.b.switchSource(r.URL.Query().Get("id")))
	case "/ws":
		h.serveWS(w, r)
	default:
		if strings.HasPrefix(r.URL.Path, "/api/") || r.Method != "GET" {
			http.NotFound(w, r)
			return
		}
		h.serveStatic(w, r)
	}
}
func (h *Handler) serveWS(w http.ResponseWriter, r *http.Request) {
	conn, err := upgrade(w, r)
	if err != nil {
		http.Error(w, "websocket upgrade refused", 400)
		return
	}
	h.b.hub.Add(conn)
	defer func() { h.b.hub.Remove(conn); conn.Close() }()
	if conn.SendText(mustJSON(h.b.snapshot())) != nil {
		return
	}
	for {
		raw, err := conn.ReadText()
		if err != nil {
			return
		}
		var m map[string]any
		if json.Unmarshal(raw, &m) != nil {
			continue
		}
		var result map[string]any
		switch m["t"] {
		case "launch":
			result = h.b.launchApp(toStr(m["appId"]), toStr(m["name"]))
		case "source":
			result = h.b.switchSource(toStr(m["id"]))
		default:
			result = commandError(io.ErrUnexpectedEOF)
		}
		if conn.SendText(mustJSON(result)) != nil {
			return
		}
	}
}
func mustJSON(v any) []byte {
	b, err := json.Marshal(v)
	if err != nil {
		return []byte(`{"ok":false}`)
	}
	return b
}
func toStr(v any) string { s, _ := v.(string); return s }
func (h *Handler) serveStatic(w http.ResponseWriter, r *http.Request) {
	if h.assets == "" {
		http.NotFound(w, r)
		return
	}
	root, err := filepath.EvalSymlinks(h.assets)
	if err != nil {
		http.NotFound(w, r)
		return
	}
	root, err = filepath.Abs(root)
	if err != nil {
		http.NotFound(w, r)
		return
	}
	full := filepath.Join(root, filepath.FromSlash(filepath.Clean("/"+r.URL.Path)))
	if st, err := os.Stat(full); err == nil && st.IsDir() {
		full = filepath.Join(full, "index.html")
	}
	full, err = filepath.EvalSymlinks(full)
	if err != nil || !strings.HasPrefix(full, root+string(os.PathSeparator)) {
		http.NotFound(w, r)
		return
	}
	f, err := os.Open(full)
	if err != nil {
		http.NotFound(w, r)
		return
	}
	defer f.Close()
	st, err := f.Stat()
	if err != nil || !st.Mode().IsRegular() {
		http.NotFound(w, r)
		return
	}
	http.ServeContent(w, r, st.Name(), st.ModTime(), f)
}
func validOrigin(s string) bool {
	u, e := url.Parse(s)
	return e == nil && u.Scheme == "http" && u.Host != "" && u.User == nil && u.Path == "" && u.RawQuery == "" && u.Fragment == ""
}
func logServeError(err error) {
	if err != nil && err != http.ErrServerClosed {
		log.Printf("http: %v", err)
	}
}
