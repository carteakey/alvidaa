package main

import (
	"bufio"
	"context"
	"crypto/sha256"
	"crypto/tls"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"path/filepath"
	"regexp"
	"sync"
	"syscall"
	"time"
)

// Finite timing probes keep the original single-app route. Everyday use
// follows installed apps and pairs each remote press with a foreground visit.
type panelRoute struct {
	opened           bool
	armed            bool
	front            string
	allApps          bool
	visit, exitVisit uint64
	backAt, exitAt   time.Time
}

func (r *panelRoute) observe(front string) {
	r.observeAt(front, time.Now())
}

func (r *panelRoute) permit(command string) bool {
	switch command {
	case "open":
		if r.opened {
			return false
		}
		r.opened = true
	case "return":
		if !r.armed || r.allApps || r.front != "youtube" {
			return false
		}
		r.armed = false
	default:
		visit, ok := visitCommand(command, "return")
		if !ok || !r.allApps || !r.armed || r.visit != visit || !externalApp(r.front) {
			return false
		}
		r.armed = false
		r.backAt = time.Time{}
	}
	return true
}

// Keep the original file lock and pin the private inode under this TV's shared
// /var/local. Check the deployment fingerprint before contacting the broker.
func panelPairing(directory, digest string) (*privateCredentialStore, Tokens, *tls.Config, error) {
	parent, err := os.OpenFile(directory, os.O_RDONLY|syscall.O_DIRECTORY|syscall.O_NOFOLLOW|syscall.O_CLOEXEC, 0)
	if err != nil {
		return nil, nil, nil, errors.New("paired session directory unavailable")
	}
	info, err := parent.Stat()
	if err != nil {
		parent.Close()
		return nil, nil, nil, err
	}
	id, err := nativeIdentity(info)
	if err != nil || id.uid != uint32(os.Geteuid()) || !info.IsDir() || info.Mode().Perm() != 0700 {
		parent.Close()
		return nil, nil, nil, errors.New("paired session directory changed")
	}
	store, tokens, config, err := loadPrivateStore(fmt.Sprintf("/proc/self/fd/%d", parent.Fd()), parent, id, true)
	if err != nil {
		return nil, nil, nil, err
	}
	hash := sha256.New()
	for _, part := range [][32]byte{store.tokenHash, store.certHash, store.keyHash} {
		hash.Write(part[:])
	}
	if fmt.Sprintf("%x", hash.Sum(nil)) != digest {
		store.Close()
		return nil, nil, nil, errors.New("paired session fingerprint changed")
	}
	return store, tokens, config, nil
}

func runPanelHome(args []string, input io.Reader, output io.Writer) error {
	return runHomeSession(args, input, output, false)
}

func runHomeSession(args []string, input io.Reader, output io.Writer, device bool) error {
	n := 2
	if device {
		n = 3
	}
	residency := ""
	allApps := false
	if device && len(args) == n+1 {
		switch args[n] {
		case "app-returns":
			allApps = true
		case "resident-baseline", "trace":
			residency = "no-store"
		case "resident-cache":
			residency = "private, no-cache"
		default:
			return errors.New("unknown residency experiment")
		}
		args = args[:n]
	}
	if len(args) != n || !regexp.MustCompile(`^/var/local/arcglass-auth-[0-9a-f]{16}$`).MatchString(args[0]) ||
		!regexp.MustCompile(`^[0-9a-f]{64}$`).MatchString(args[1]) {
		return errors.New("expected a paired, owned Home session")
	}
	prepare := prepareNativeWebProcess
	if device {
		prepare = prepareDeviceHome
	}
	if err := prepare(); err != nil {
		return err
	}
	store, tokens, config, err := panelPairing(args[0], args[1])
	if err != nil {
		return err
	}
	defer store.Close()
	id := str(tokens, "_client_id")
	client := NewClient("127.0.0.1:36669", config, id, str(tokens, "_username"), str(tokens, "accesstoken"))
	client.liveOnly = true
	var ctx context.Context
	var cancel context.CancelFunc
	if device {
		ctx, cancel = context.WithCancel(context.Background())
	} else {
		ctx, cancel = context.WithTimeout(context.Background(), 60*time.Second)
	}
	defer cancel()
	paired := make(chan struct{})
	ended := make(chan struct{})
	var lock sync.Mutex
	route := panelRoute{allApps: allApps}
	enc := json.NewEncoder(output)
	var outputLock sync.Mutex
	event := func(kind string, value any) {
		outputLock.Lock()
		defer outputLock.Unlock()
		_ = enc.Encode(map[string]any{"event": kind, "value": value, "at": time.Now().UnixMilli()})
	}
	topics := []string{"/remoteapp/mobile/" + id + "/ui_service/data/state", "/remoteapp/mobile/broadcast/ui_service/state"}
	const registered = `{"appId":"arcglass-launcher","name":"ArcGlass","url":"http://127.0.0.1:8088/","urlType":"1","storeType":"custom"}`
	showLauncher := func(reason string) error {
		if err := client.Publish("/remoteapp/tv/ui_service/"+id+"/actions/launchapp", []byte(registered)); err != nil {
			return err
		}
		event("requested", reason)
		return nil
	}
	var sourceAction func() bool
	var bridge *Bridge
	// Bound to a single explicit tile request and one exact foreground reply.
	var tileID, tileLabel string
	var tileDeadline time.Time
	if device {
		bridge = NewBridge(client.Addr, 18770, config, args[0], filepath.Join(args[0], "tokens.json"), "")
		bridge.mc = client
		bridge.credentialStore = store
		if allApps && os.Getenv("ARCGLASS_ORDER_CHANNEL") == "1" {
			file := os.NewFile(4, "app-order")
			conn, err := net.FileConn(file)
			file.Close()
			if err != nil {
				return fmt.Errorf("app order channel: %w", err)
			}
			defer conn.Close()
			bridge.appPositions = func() ([]stockAppPosition, error) { return positionsFromChannel(conn) }
		}
		launchTile := func(ctx context.Context, appID, name string, current func() bool) (map[string]any, error) {
			app, err := bridge.lookupApp(appID, name)
			if err != nil {
				return nil, err
			}
			lock.Lock()
			defer lock.Unlock()
			if ctx.Err() != nil || !current() {
				return nil, errors.New("The selected launcher page has closed")
			}
			if fmt.Sprint(app["appId"]) == "284" {
				return nil, errors.New("Choose TV channels in Sources")
			}
			result := bridge.publishApp(app)
			if result["ok"] == true {
				id := fmt.Sprint(app["appId"])
				label := "other"
				switch app["name"] {
				case "YouTube":
					label = "YouTube"
				case "Nuvio Linux":
					label = "Nuvio"
				case "Stremio Lite":
					label = "Stremio"
				case "Netflix", "Apple TV":
					label = fmt.Sprint(app["name"])
				case "Spotify : Music & Podcasts":
					label = "Spotify"
				}
				tileID, tileLabel, tileDeadline = id, label, time.Now().Add(10*time.Second)
				event("tile-request", label)
			}
			return result, nil
		}
		host, err := startDeviceHome(args[2], residency, bridge, event, func() bool { lock.Lock(); defer lock.Unlock(); return route.front == "arcglass" }, launchTile)
		if err != nil {
			return err
		}
		sourceAction = host.sources
		defer host.close()
	}
	client.OnConnect = func(c *Client) {
		if device {
			bridge.onConnect(c)
			if allApps && bridge.call("ui_service", "applist", nil) != nil {
				cancel()
				return
			}
			if bridge.call("ui_service", "gettvstate", nil) != nil {
				cancel()
				return
			}
		} else {
			if c.Subscribe(topics) != nil {
				cancel()
				return
			}
		}
		lock.Lock()
		event("paired", "loopback")
		lock.Unlock()
		close(paired)
	}
	var available map[string]bool
	var latest tvForeground
	var lastLookup string
	var lookupAt time.Time
	var wake standbyReturn
	var lastStateType string
	stateTypeName := regexp.MustCompile(`^[a-z][a-z0-9_]{0,39}$`)
	client.OnMessage = func(topic string, payload []byte) {
		initialState := device && topic == "/remoteapp/mobile/"+id+"/ui_service/data/gettvstate"
		if device {
			bridge.onMessage(topic, payload)
		}
		lock.Lock()
		defer lock.Unlock()
		if allApps && topic == "/remoteapp/mobile/"+id+"/ui_service/data/applist" {
			var apps []tvForeground
			if len(payload) > 2<<20 || json.Unmarshal(payload, &apps) != nil || len(apps) == 0 {
				return
			}
			available = make(map[string]bool, len(apps))
			for _, app := range apps {
				if key := appIdentifier(app.App); key != "" {
					available[key] = true
				}
			}
			// The initial state and catalogue can arrive in either order.
			if latest.State == "" {
				return
			}
		} else if initialState || topic == topics[0] || topic == topics[1] {
			var v tvForeground
			if len(payload) > 8192 || json.Unmarshal(payload, &v) != nil || v.State == "" || initialState && latest.State != "" {
				return
			}
			latest = v
			// A newly installed app may be opened from stock before ArcGlass
			// refreshes its dock. Ask the existing client once for that visit.
			appID := appIdentifier(v.App)
			if allApps && v.State == "app" && appID != "" && v.screen(available) == "other" &&
				(appID != lastLookup || time.Since(lookupAt) > 15*time.Second) {
				lastLookup, lookupAt = appID, time.Now()
				if bridge.call("ui_service", "applist", nil) != nil {
					cancel()
					return
				}
			}
		} else {
			return
		}
		v := latest
		front := v.screen(available)
		if device && front == "arcglass" {
			route.opened = true
		}
		changed := front != route.front
		exitFromBack := false
		if changed {
			exitFromBack = route.observeAt(front, time.Now())
			event("foreground", front)
		}
		if device && allApps && (topic == topics[0] || topic == topics[1]) {
			// Catalogue refreshes and initial snapshots can repeat an old state.
			// Only live power events can request a return after standby.
			stateType := v.State
			if !stateTypeName.MatchString(stateType) {
				stateType = "unknown"
			}
			if stateType != lastStateType {
				event("tv-state", stateType)
				lastStateType = stateType
			}
			if route.opened && wake.observe(v.State, route.visit, time.Now()) {
				visit := route.visit
				time.AfterFunc(standbyStockSettle, func() {
					lock.Lock()
					defer lock.Unlock()
					if ctx.Err() != nil || route.visit != visit || !wake.takeStock(visit, route.front, time.Now()) {
						return
					}
					if err := showLauncher("standby-wake"); err != nil {
						event("standby-unavailable", "stock")
					}
				})
			}
		}
		matched := false
		if device && tileID != "" {
			if v.State == "app" && appIdentifier(v.App) == tileID && time.Now().Before(tileDeadline) {
				matched = true
				if !allApps && front == "youtube" && tileID == "3" {
					route.armed = true
				}
				event("tile-foreground", tileLabel)
			}
			if matched || front == "stock" || time.Now().After(tileDeadline) || (changed && v.State == "app" && front != "arcglass") {
				tileID = ""
			}
		}
		if device && route.armed && (changed || matched) {
			if allApps {
				event("arm", map[string]any{"front": front, "visit": route.visit})
			} else {
				event("arm", "youtube")
			}
		}
		if exitFromBack && showLauncher("exit-back") != nil {
			cancel()
		}
	}
	go func() {
		defer close(ended)
		if !device {
			client.once(ctx)
			return
		}
		rejected := false
		client.OnReject = func(code byte) bool {
			rejected = code == 4 || code == 5
			return false
		}
		client.once(ctx)
		if !rejected || ctx.Err() != nil {
			return
		}
		current, err := store.Snapshot()
		if err != nil {
			return
		}
		renewed, err := bridge.requestPairRenewal(ctx, current)
		if err != nil || str(renewed, "accesstoken") == "" {
			event("pair-renewal", "declined")
			return
		}
		client.OnReject = nil
		client.SetCreds(str(current, "_username"), str(renewed, "accesstoken"))
		event("pair-renewal", "issued")
		client.once(ctx)
	}()
	defer func() { cancel(); <-ended }()
	select {
	case <-paired:
	case <-ended:
		return errors.New("paired connection unavailable")
	case <-ctx.Done():
		return ctx.Err()
	}
	commands := make(chan string)
	go func() {
		defer close(commands)
		sc := bufio.NewScanner(input)
		sc.Buffer(make([]byte, 32), 32)
		for sc.Scan() {
			select {
			case commands <- sc.Text():
			case <-ctx.Done():
				return
			}
		}
	}()
	for {
		select {
		case command, ok := <-commands:
			if !ok || command == "close" {
				return nil
			}
			lock.Lock()
			if command == "sources" && device {
				ok := route.front == "arcglass" && sourceAction != nil && sourceAction()
				lock.Unlock()
				if ok {
					event("sources", "requested")
				} else {
					event("sources", "unavailable")
				}
				continue
			}
			if visit, back := visitCommand(command, "back"); allApps && back {
				if route.back(visit, time.Now()) && showLauncher("exit-back") != nil {
					lock.Unlock()
					return errors.New("could not return after app exit")
				}
				lock.Unlock()
				continue
			}
			showAfterStock := device && command == "open-selected" && route.opened && route.front == "stock"
			allowed := showAfterStock || (!device || command != "open" || route.front == "" || route.front == "stock") && route.permit(command)
			if allowed {
				reason := command
				if _, ok := visitCommand(command, "return"); ok {
					reason = "return"
				}
				err = showLauncher(reason)
			} else if _, ok := visitCommand(command, "return"); allApps && ok {
				event("stale", command)
				lock.Unlock()
				continue
			}
			lock.Unlock()
			if !allowed || err != nil {
				return fmt.Errorf("foreground changed or request unavailable")
			}
		case <-ended:
			return errors.New("paired session ended")
		case <-ctx.Done():
			return ctx.Err()
		}
	}
}
