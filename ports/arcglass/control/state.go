package main

import (
	"context"
	"crypto/rand"
	"crypto/tls"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"log"
	"net/http"
	"net/url"
	"os"
	"strings"
	"sync"
	"sync/atomic"
	"time"
)

type inboxMsg struct {
	suffix  string
	payload any
}

// Bridge owns the single MQTT session and the state the overlay renders.
type Bridge struct {
	addr                  string
	port                  int
	tlsConf               *tls.Config
	keysDir               string
	tokens                string // tokens.json path
	cfgPath               string
	credentialStore       *privateCredentialStore
	credentialFailed      chan error
	credentialCancel      context.CancelFunc
	credentialFailureOnce sync.Once
	credentialBroken      atomic.Bool
	clientFactory         func(string, *tls.Config, string, string, string) *Client

	mc      *Client
	hub     *Hub
	started time.Time

	askMu sync.Mutex
	inbox chan inboxMsg

	stateMu                      sync.RWMutex
	state                        map[string]any
	stateAt                      time.Time
	connectedAt                  time.Time
	done                         chan struct{}
	allowRefresh                 bool
	rejected                     chan byte
	registryPath                 string
	previewMu                    sync.Mutex
	nativePreviewEnabled         bool
	nativePreviewUsed            bool
	nativePreviewRetainedEnabled bool
	nativePreviewReturnEnabled   bool
	nativePreviewReturnUsed      bool
	nativePreviewSession         string

	appPositions func() ([]stockAppPosition, error)
	appsMu       sync.Mutex
	cacheMu      sync.Mutex
	apps         []map[string]any
	appsAt       time.Time
	sources      []map[string]any
}

func NewBridge(addr string, port int, tlsConf *tls.Config, keysDir, tokensPath, cfgPath string) *Bridge {
	return &Bridge{
		addr:             addr,
		port:             port,
		tlsConf:          tlsConf,
		keysDir:          keysDir,
		tokens:           tokensPath,
		cfgPath:          cfgPath,
		hub:              NewHub(),
		inbox:            make(chan inboxMsg, 64),
		started:          time.Now(),
		rejected:         make(chan byte, 1),
		credentialFailed: make(chan error, 1),
		registryPath:     "/APPS/websdk/Appinfo.json",
		appPositions:     readAppPositions,
	}
}

func (b *Bridge) config() Config { return loadConfig(b.cfgPath) }

func (b *Bridge) sessionTokens() (Tokens, error) {
	if b.credentialStore != nil {
		if b.credentialBroken.Load() {
			return nil, fmt.Errorf("private credentials require reconciliation")
		}
		return b.credentialStore.Snapshot()
	}
	tokens := loadTokens(b.tokens)
	if tokens == nil || str(tokens, "_client_id") == "" || str(tokens, "_username") == "" || str(tokens, "accesstoken") == "" {
		return nil, fmt.Errorf("paired credentials unavailable")
	}
	return tokens, nil
}

func (b *Bridge) device() (string, string, string) {
	tokens, err := b.sessionTokens()
	if err != nil {
		return "", "", ""
	}
	return str(tokens, "_client_id"), str(tokens, "_username"), str(tokens, "accesstoken")
}

func (b *Bridge) failPrivateCredentials() {
	b.credentialBroken.Store(true)
	b.credentialFailureOnce.Do(func() {
		select {
		case b.credentialFailed <- fmt.Errorf("private credential state unavailable; explicit reconciliation required"):
		default:
		}
		if b.credentialCancel != nil {
			b.credentialCancel()
		}
	})
}
func (b *Bridge) makeClient(id, user, pass string) *Client {
	if b.clientFactory != nil {
		return b.clientFactory(b.addr, b.tlsConf, id, user, pass)
	}
	return NewClient(b.addr, b.tlsConf, id, user, pass)
}

func (b *Bridge) Start(ctx context.Context) error {
	b.done = make(chan struct{})
	runCtx, cancel := context.WithCancel(ctx)
	b.credentialCancel = cancel
	tokens, err := b.sessionTokens()
	if err != nil {
		cancel()
		close(b.done)
		if b.credentialStore != nil {
			b.failPrivateCredentials()
		}
		return err
	}
	b.mc = b.makeClient(str(tokens, "_client_id"), str(tokens, "_username"), str(tokens, "accesstoken"))
	if b.credentialStore != nil {
		b.mc.BeforeConnect = func() error {
			current, e := b.sessionTokens()
			if e != nil {
				b.failPrivateCredentials()
				return e
			}
			b.mc.SetCreds(str(current, "_username"), str(current, "accesstoken"))
			return nil
		}
	}
	b.mc.OnConnect = b.onConnect
	b.mc.OnMessage = b.onMessage
	b.mc.OnReject = func(rc byte) bool {
		if !b.allowRefresh {
			if b.credentialStore != nil {
				cancel()
			}
			select {
			case b.rejected <- rc:
			default:
			}
			return false
		}
		log.Printf("mqtt: rejected (rc=%d) — refreshing tokens", rc)
		if err := b.refreshTokens(runCtx); err != nil {
			log.Printf("mqtt: token refresh failed: %v", err)
			if b.credentialStore != nil {
				b.failPrivateCredentials()
			}
			return false
		}
		current, err := b.sessionTokens()
		if err != nil {
			if b.credentialStore != nil {
				b.failPrivateCredentials()
			}
			return false
		}
		b.mc.SetCreds(str(current, "_username"), str(current, "accesstoken"))
		return true
	}
	go func() { defer close(b.done); defer cancel(); b.mc.Run(runCtx) }()
	return nil
}

func (b *Bridge) onConnect(c *Client) {
	b.stateMu.Lock()
	b.connectedAt = time.Now()
	b.stateMu.Unlock()
	base := "/remoteapp/mobile/" + c.ClientID + "/"
	err := c.Subscribe([]string{
		base + "ui_service/data/state",
		base + "ui_service/data/gettvstate",
		base + "ui_service/data/sourcelist",
		base + "ui_service/data/applist",
		base + "ui_service/data/launchapp",
		base + "platform_service/data/tokenissuance",
		base + "platform_service/data/gettoken",
		"/remoteapp/mobile/broadcast/ui_service/state",
	})
	if err != nil {
		log.Printf("mqtt: subscribe: %v", err)
		return
	}
	b.hub.Broadcast(b.status("connection"))
}

func (b *Bridge) onMessage(topic string, payload []byte) {
	suffix := topic
	if i := strings.LastIndex(topic, "/"); i >= 0 {
		suffix = topic[i+1:]
	}
	var p any
	if len(payload) > 0 {
		if err := json.Unmarshal(payload, &p); err != nil {
			p = string(payload)
		}
	}
	select {
	case b.inbox <- inboxMsg{suffix: suffix, payload: p}:
	default:
	}

	m, ok := p.(map[string]any)
	if !ok || (suffix != "state" && suffix != "gettvstate") {
		return
	}
	st, ok := m["statetype"].(string)
	if !ok {
		return
	}
	b.stateMu.Lock()
	b.state = m
	b.stateAt = time.Now()
	b.stateMu.Unlock()
	_ = st
	b.hub.Broadcast(b.status("tvstate"))
}

func (b *Bridge) call(service, action string, payload any) error {
	var body []byte
	if payload != nil {
		if s, ok := payload.(string); ok {
			body = []byte(s)
		} else {
			var err error
			if body, err = json.Marshal(payload); err != nil {
				return err
			}
		}
	}
	if b.mc == nil {
		return fmt.Errorf("control transport unavailable")
	}
	topic := fmt.Sprintf("/remoteapp/tv/%s/%s/actions/%s", service, b.mc.ClientID, action)
	return b.mc.Publish(topic, body)
}

func (b *Bridge) drain() {
	for {
		select {
		case <-b.inbox:
		default:
			return
		}
	}
}

// ask publishes an action and waits for the first reply of the wanted shape.
func (b *Bridge) ask(service, action string, payload any, isList bool, timeout time.Duration) (any, error) {
	b.askMu.Lock()
	defer b.askMu.Unlock()
	b.drain()
	if err := b.call(service, action, payload); err != nil {
		return nil, err
	}
	deadline := time.After(timeout)
	for {
		select {
		case m := <-b.inbox:
			_, isSlice := m.payload.([]any)
			if m.suffix == action && isList == isSlice {
				return m.payload, nil
			}
		case <-deadline:
			return nil, fmt.Errorf("no answer for %s/%s", service, action)
		}
	}
}

func (b *Bridge) appsList() []map[string]any {
	return b.appsWithin(time.Minute)
}

func (b *Bridge) appsWithin(maxAge time.Duration) []map[string]any {
	b.appsMu.Lock()
	defer b.appsMu.Unlock()
	b.cacheMu.Lock()
	fresh := b.apps == nil || time.Since(b.appsAt) > maxAge
	b.cacheMu.Unlock()
	if fresh {
		_, _ = b.fetchApps(6 * time.Second)
	}
	b.cacheMu.Lock()
	defer b.cacheMu.Unlock()
	return b.apps
}

// The caller holds appsMu so a background refresh cannot overtake a confirmed edit.
func (b *Bridge) fetchApps(timeout time.Duration) ([]map[string]any, error) {
	value, err := b.ask("ui_service", "applist", nil, true, timeout)
	if err != nil {
		return nil, err
	}
	list := toMapList(value)
	b.cacheMu.Lock()
	b.apps, b.appsAt = list, time.Now()
	b.cacheMu.Unlock()
	return list, nil
}

func (b *Bridge) sourcesList() []map[string]any {
	if v, err := b.ask("ui_service", "sourcelist", nil, true, 6*time.Second); err == nil {
		b.cacheMu.Lock()
		if list := toMapList(v); len(list) > 0 || b.sources == nil {
			b.sources = list
		}
		b.cacheMu.Unlock()
	}
	b.cacheMu.Lock()
	defer b.cacheMu.Unlock()
	return b.sources
}

func toMapList(v any) []map[string]any {
	raw, ok := v.([]any)
	if !ok {
		return nil
	}
	out := make([]map[string]any, 0, len(raw))
	for _, item := range raw {
		if m, ok := item.(map[string]any); ok {
			out = append(out, m)
		}
	}
	return out
}

func iconURL(app map[string]any) string {
	raw, _ := app["httpIcon"].(string)
	const marker = "iconDownload"
	if strings.HasPrefix(raw, "data:image") && strings.Contains(raw, marker) {
		return strings.SplitN(raw, marker, 2)[1]
	}
	if strings.HasPrefix(raw, "http") {
		return raw
	}
	return ""
}

// Use the raster bytes already supplied by the TV. Opening an app grid never
// downloads the provider's external icon URL.
func appThumbnail(a map[string]any) (string, string) {
	raw, _ := a["httpIcon"].(string)
	raw, _, _ = strings.Cut(raw, "iconDownload")
	prefix, data, ok := strings.Cut(raw, ";base64,")
	if !ok || len(data) < 16 || len(data) > 256*1024 {
		return "", ""
	}
	switch prefix {
	case "data:image/png", "data:image/jpeg", "data:image/webp":
		return data, strings.TrimPrefix(prefix, "data:")
	}
	return "", ""
}

func homeApps(apps []map[string]any) []map[string]any {
	result := make([]map[string]any, 0, len(apps))
	seen := make(map[string]bool)
	for _, a := range apps {
		name := strings.TrimSpace(str(a, "name"))
		if a["appId"] == nil || name == "" {
			continue
		}
		id := fmt.Sprint(a["appId"])
		if id == "" || len(id) > 128 || seen[id] {
			continue
		}
		seen[id] = true
		icon, _ := appThumbnail(a)
		result = append(result, map[string]any{"appId": id, "name": name, "hasThumbnail": icon != ""})
	}
	return result
}

func (b *Bridge) cachedAppIcon(id string) ([]byte, string) {
	b.cacheMu.Lock()
	apps := b.apps
	b.cacheMu.Unlock()
	for _, a := range apps {
		if a["appId"] == nil || fmt.Sprint(a["appId"]) != id {
			continue
		}
		raw, mime := appThumbnail(a)
		data, err := base64.StdEncoding.DecodeString(raw)
		if err == nil && len(data) > 0 && http.DetectContentType(data) == mime {
			return data, mime
		}
		break
	}
	return nil, ""
}

func (b *Bridge) visibleApps() []map[string]any {
	cfg := b.config()
	only := map[string]bool{}
	for _, o := range cfg.Only {
		if s := strings.TrimSpace(strings.ToLower(o)); s != "" {
			only[s] = true
		}
	}
	hidden := map[string]bool{}
	for _, h := range cfg.Hidden {
		hidden[strings.TrimSpace(strings.ToLower(h))] = true
	}
	rename := map[string]string{}
	for k, v := range cfg.Rename {
		rename[strings.ToLower(k)] = v
	}
	out := []map[string]any{}
	for _, a := range b.appsList() {
		name, _ := a["name"].(string)
		if name == "" {
			continue
		}
		key := strings.ToLower(strings.TrimSpace(name))
		if len(only) > 0 && !only[key] {
			continue
		}
		if len(only) == 0 && hidden[key] {
			continue
		}
		entry := map[string]any{"name": name}
		if r, ok := rename[key]; ok {
			entry["name"] = r
		}
		// appId is what the CLI and any scripting consumer needs; the page
		// only reads name and icon, so this is additive.
		if id, ok := a["appId"]; ok {
			entry["appId"] = id
		}
		if iconURL(a) != "" {
			entry["icon"] = fmt.Sprintf("/icon/%v", a["appId"])
		}
		out = append(out, entry)
	}
	return out
}

var virtualSources = map[string]string{"AirPlay": "AirPlay", "AnyviewCast": "Screen Sharing"}

func (b *Bridge) visibleSources() []map[string]any {
	return b.presentSources(b.sourcesList())
}
func (b *Bridge) presentSources(sources []map[string]any) []map[string]any {
	cfg := b.config()
	out := []map[string]any{}
	present := map[string]bool{}
	for _, s := range sources {
		id := fmt.Sprint(s["sourceid"])
		name, _ := s["sourcename"].(string)
		display, _ := s["displayname"].(string)
		// Q0721 reports the attached HDMI device separately from the port label.
		// Use the name for display only; switching uses the original source record.
		if strings.HasPrefix(id, "HDMI") {
			device, _ := s["displayname2"].(string)
			if label := strings.TrimSpace(device); validSourceLabel(label) {
				display = label
			}
		}
		glyph := ""
		for k, v := range cfg.Inputs {
			if strings.EqualFold(k, name) {
				if v.Name != "" {
					display = v.Name
				}
				glyph = v.Glyph
			}
		}
		if display == "" {
			display = name
		}
		present[id] = true
		signal, signalKnown := signalFlag(s["has_signal"])
		active, activeKnown := signalFlag(s["is_signal"])
		out = append(out, map[string]any{"id": s["sourceid"], "name": display, "glyph": glyph, "signal": signal, "active": active, "signalKnown": signalKnown, "activeKnown": activeKnown})
	}
	for _, id := range []string{"AirPlay", "AnyviewCast"} {
		if !present[id] {
			out = append(out, map[string]any{"id": id, "name": virtualSources[id], "signal": false, "active": false, "signalKnown": false, "activeKnown": false})
		}
	}
	return out
}
func signalFlag(v any) (bool, bool) {
	s, ok := v.(string)
	if !ok || (s != "0" && s != "1") {
		return false, false
	}
	return s == "1", true
}
func commandError(err error) map[string]any         { return map[string]any{"ok": false, "error": err.Error()} }
func (b *Bridge) launch(name string) map[string]any { return b.launchApp("", name) }
func (b *Bridge) launchApp(id, name string) map[string]any {
	app, err := b.lookupApp(id, name)
	if err != nil {
		return commandError(err)
	}
	return b.publishApp(app)
}
func (b *Bridge) lookupApp(id, name string) (map[string]any, error) {
	id = strings.TrimSpace(id)
	want := strings.TrimSpace(name)
	if id == "" && want == "" {
		return nil, fmt.Errorf("app ID or name required")
	}
	apps := b.appsList()
	matches := []map[string]any{}
	for _, a := range apps {
		if id != "" && fmt.Sprint(a["appId"]) == id || id == "" && strings.EqualFold(fmt.Sprint(a["name"]), want) {
			matches = append(matches, a)
		}
	}
	if len(matches) == 0 && id == "" {
		for _, a := range apps {
			if strings.Contains(strings.ToLower(fmt.Sprint(a["name"])), strings.ToLower(want)) {
				matches = append(matches, a)
			}
		}
	}
	if len(matches) != 1 {
		return nil, fmt.Errorf("app missing or ambiguous")
	}
	return matches[0], nil
}
func (b *Bridge) publishApp(app map[string]any) map[string]any {
	b.hub.Broadcast(map[string]any{"t": "intent", "kind": "launch", "appId": app["appId"]})
	if err := b.call("ui_service", "launchapp", appPayload(app)); err != nil {
		b.hub.Broadcast(map[string]any{"t": "intent-result", "kind": "launch", "appId": app["appId"], "ok": false})
		return commandError(err)
	}
	return map[string]any{"ok": true, "status": "requested", "launched": app["name"], "appId": app["appId"]}
}
func appPayload(app map[string]any) map[string]any {
	out := map[string]any{}
	for _, k := range []string{"appId", "name", "url", "urlType", "storeType"} {
		if v, ok := app[k]; ok {
			out[k] = v
		}
	}
	return out
}
func (b *Bridge) launchHome(_ string) map[string]any { return b.launchApp("arcglass-launcher", "") }

// The app manager can retain a stale catalogue after custom registration.
// Accept only our exact owned entry and fixed loopback URL, never an open URL.
func (b *Bridge) registeredHomeURL() (*url.URL, error) {
	raw, err := os.ReadFile(b.registryPath)
	if err != nil {
		return nil, fmt.Errorf("ArcGlass registry unavailable")
	}
	var registry struct {
		AppInfo []struct {
			Id  string
			URL string
		}
	}
	if json.Unmarshal(raw, &registry) != nil {
		return nil, fmt.Errorf("invalid app registry")
	}
	found := ""
	count := 0
	for _, a := range registry.AppInfo {
		if a.Id == "arcglass-launcher" {
			found = a.URL
			count++
		}
	}
	u, err := url.Parse(found)
	if count != 1 || err != nil || u.Scheme != "http" || u.Host != "127.0.0.1:8088" || u.Path != "/" || u.RawQuery != "" || u.User != nil || u.Fragment != "" {
		return nil, fmt.Errorf("expected one registered loopback ArcGlass URL")
	}
	return u, nil
}
func (b *Bridge) openRegisteredHome(preview bool) map[string]any {
	u, err := b.registeredHomeURL()
	if err != nil {
		return commandError(err)
	}
	if preview {
		// A timed trial may reuse a document whose backend already fell back to
		// the helper. Give each explicit preview a fresh URL, preserving origin
		// and preferences. This is trial setup, never a native warm-return path.
		var nonce [12]byte
		if _, err := rand.Read(nonce[:]); err != nil {
			return commandError(fmt.Errorf("preview identity unavailable"))
		}
		q := url.Values{"control": {"local"}, "controlTrial": {hex.EncodeToString(nonce[:])}}
		u.RawQuery = q.Encode()
	}
	app := map[string]any{"appId": "arcglass-launcher", "name": "ArcGlass", "url": u.String(), "urlType": "1", "storeType": "custom"}
	b.hub.Broadcast(map[string]any{"t": "intent", "kind": "launch", "appId": "arcglass-launcher"})
	if err := b.call("ui_service", "launchapp", app); err != nil {
		return commandError(err)
	}
	return map[string]any{"ok": true, "status": "requested", "appId": "arcglass-launcher"}
}
func (b *Bridge) switchSource(id string) map[string]any {
	id = strings.TrimSpace(id)
	if id == "" {
		return commandError(fmt.Errorf("source ID required"))
	}
	var selected map[string]any
	for _, s := range b.sourcesList() {
		if fmt.Sprint(s["sourceid"]) == id || strings.EqualFold(fmt.Sprint(s["sourcename"]), id) {
			selected = s
			break
		}
	}
	if selected == nil {
		if name, ok := virtualSources[id]; ok {
			selected = map[string]any{"sourceid": id, "sourcename": name, "displayname": name}
		}
	}
	if selected == nil {
		return commandError(fmt.Errorf("source not found"))
	}
	b.hub.Broadcast(map[string]any{"t": "intent", "kind": "source", "sourceId": selected["sourceid"]})
	if err := b.call("ui_service", "changesource", selected); err != nil {
		b.hub.Broadcast(map[string]any{"t": "intent-result", "kind": "source", "ok": false})
		return commandError(err)
	}
	return map[string]any{"ok": true, "status": "requested", "switched": selected["displayname"], "sourceId": selected["sourceid"]}
}
func (b *Bridge) status(kind string) map[string]any {
	b.stateMu.RLock()
	defer b.stateMu.RUnlock()
	connected := b.mc != nil && b.mc.Connected()
	out := map[string]any{"ok": true, "connected": connected, "state": b.state["statetype"], "appId": b.state["appId"], "name": b.state["name"], "stateKnown": !b.stateAt.IsZero(), "stateCurrentConnection": connected && !b.stateAt.IsZero() && !b.stateAt.Before(b.connectedAt)}
	if kind != "" {
		out["t"] = kind
	}
	if !b.stateAt.IsZero() {
		out["stateAgeMs"] = time.Since(b.stateAt).Milliseconds()
	}
	return out
}
func (b *Bridge) snapshot() map[string]any {
	out := b.status("hello")
	cfg := b.config()
	out["autoSwitch"] = false
	out["shortcuts"] = validShortcuts(cfg.Shortcuts)
	out["apps"] = b.visibleApps()
	out["sources"] = b.visibleSources()
	return out
}

func validShortcuts(in []Shortcut) []map[string]any {
	out := []map[string]any{}
	for _, s := range in {
		if s.Name != "" && s.URL != "" {
			out = append(out, map[string]any{"name": s.Name, "url": s.URL})
		}
	}
	return out
}

// No automatic Home watcher: native menus can intentionally report stock Home.
// The existing supervised router remains the explicit lifecycle owner.

// refreshTokens replays the pairing refresh flow on a throwaway connection.
func (b *Bridge) refreshTokens(ctx context.Context) error {
	t, err := b.sessionTokens()
	if err != nil {
		return err
	}
	reply, err := b.requestPairRenewal(ctx, t)
	if err != nil {
		return err
	}
	return b.persistRefreshedTokens(t, reply)
}

func (b *Bridge) requestPairRenewal(ctx context.Context, t Tokens) (Tokens, error) {
	if str(t, "refreshtoken") == "" {
		return nil, fmt.Errorf("no refresh token")
	}

	id := str(t, "_client_id")
	rc := b.makeClient(id, str(t, "_username"), str(t, "refreshtoken"))
	if b.credentialStore != nil {
		rc.BeforeConnect = func() error {
			current, e := b.sessionTokens()
			if e != nil || str(current, "refreshtoken") != str(t, "refreshtoken") {
				b.failPrivateCredentials()
				return fmt.Errorf("private refresh snapshot changed")
			}
			return nil
		}
	}
	got := make(chan map[string]any, 1)
	rc.OnConnect = func(c *Client) {
		c.Subscribe([]string{
			fmt.Sprintf("/remoteapp/mobile/%s/platform_service/data/tokenissuance", id),
			fmt.Sprintf("/remoteapp/mobile/%s/platform_service/data/gettoken", id),
		})
		c.Publish(fmt.Sprintf("/remoteapp/tv/platform_service/%s/data/gettoken", id),
			[]byte(fmt.Sprintf(`{"refreshtoken":%q}`, str(t, "refreshtoken"))))
	}
	rc.OnMessage = func(topic string, payload []byte) {
		if b.credentialStore != nil && topic != fmt.Sprintf("/remoteapp/mobile/%s/platform_service/data/tokenissuance", id) && topic != fmt.Sprintf("/remoteapp/mobile/%s/platform_service/data/gettoken", id) {
			return
		}
		var m map[string]any
		if json.Unmarshal(payload, &m) == nil && str(m, "accesstoken") != "" {
			select {
			case got <- m:
			default:
			}
		}
	}
	rctx, cancel := context.WithCancel(ctx)
	defer cancel()
	done := make(chan struct{})
	go func() {
		defer close(done)
		if b.credentialStore != nil {
			rc.once(rctx)
		} else {
			rc.Run(rctx)
		}
	}()
	defer func() { cancel(); <-done }()

	var reply map[string]any
	select {
	case reply = <-got:
	case <-done:
		// Preserve an already-received valid issuance even when the peer closes
		// immediately afterward. Never redial the strict refresh connection.
		select {
		case reply = <-got:
		default:
			return nil, fmt.Errorf("refresh connection ended before persistence")
		}
	case <-ctx.Done():
		return nil, ctx.Err()
	case <-time.After(10 * time.Second):
		return nil, fmt.Errorf("refresh timed out")
	}
	return reply, nil
}

func (b *Bridge) persistRefreshedTokens(t, m Tokens) error {
	merged := Tokens{}
	for k, v := range t {
		merged[k] = v
	}
	for k, v := range m {
		merged[k] = v
	}
	merged["_profile"] = t["_profile"]
	merged["_username"] = t["_username"]
	merged["_client_id"] = t["_client_id"]
	if b.credentialStore != nil {
		if _, err := b.credentialStore.SaveTokens(merged); err != nil {
			b.failPrivateCredentials()
			return fmt.Errorf("private token persistence failed; reconciliation required")
		}
	} else if err := saveTokens(b.tokens, merged); err != nil {
		return err
	}
	log.Printf("mqtt: token refreshed")
	return nil
}
