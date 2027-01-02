// SPDX-License-Identifier: MIT
// On-TV Ambilight: captures the screen, drives the LED board and serves the
// settings page on loopback.
package main

import (
	"context"
	_ "embed"
	"encoding/hex"
	"encoding/json"
	"flag"
	"io"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"strings"
	"sync"
	"syscall"
	"time"
)

const captureLibraries = "/usr/local/lib/:/opt/lib:/lib:/basic/lib:/vendor/lib:/vendor/lib/appipc:" +
	"/vendor/lib/utopia:/vendor/lib/utopia/mi_ipc_client:/vendor/lib/directfb:/mslib"

//go:embed index.html
var page []byte

type state struct {
	Config   config   `json:"config"`
	Defaults config   `json:"defaults"`
	Total    int      `json:"total"`
	MaxTotal int      `json:"maxTotal"`
	MaxSide  int      `json:"maxSide"`
	BoardOK  bool     `json:"boardOk"`
	Board    string   `json:"board"`
	Picture  bool     `json:"picture"`
	Sound    bool     `json:"sound"`
	BPM      int      `json:"bpm"`
	FPS      int      `json:"fps"`
	Test     bool     `json:"test"`
	Layout   [][3]int `json:"layout"` // side, clockwise index, side count
	Colors   string   `json:"colors"`
	Raw      string   `json:"raw"`
}

func (e *engine) state() state {
	e.mu.Lock()
	defer e.mu.Unlock()
	e.viewer = time.Now()
	s := state{Config: e.cfg, Defaults: defaults(), Total: e.cfg.total(), MaxTotal: maxTotal, MaxSide: maxPerSide,
		BoardOK: e.boardOK, Board: e.boardMsg, Picture: time.Since(e.frameAt) < frameMaxAge, Sound: time.Since(e.soundAt) < frameMaxAge, FPS: e.fps, Test: e.test,
		Layout: [][3]int{}}
	if s.Sound && e.rhythm.period > 0 {
		s.BPM = int(time.Minute.Seconds()/e.rhythm.period.Seconds() + 0.5)
	}
	for _, l := range e.leds {
		s.Layout = append(s.Layout, [3]int{l.side, l.index, l.count})
	}
	s.Colors = hex.EncodeToString(toBytes(e.shown, 100))
	// The drawing shows the colours before tuning so the tuned strip can be
	// compared against the untuned reference.
	if e.untuned == nil {
		s.Raw = s.Colors
	} else {
		s.Raw = hex.EncodeToString(toBytes(e.untuned, 100))
	}
	return s
}

func (e *engine) handler() http.Handler {
	mux := http.NewServeMux()
	reply := func(w http.ResponseWriter) {
		w.Header().Set("Content-Type", "application/json")
		w.Header().Set("Cache-Control", "no-store")
		json.NewEncoder(w).Encode(e.state())
	}
	mux.HandleFunc("GET /{$}", func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		w.Header().Set("Cache-Control", "no-store")
		w.Write(page)
	})
	mux.HandleFunc("GET /api/state", func(w http.ResponseWriter, r *http.Request) { reply(w) })
	// LAN access toggle: which address the server binds on the next start.
	// Written by /api/setup (config.bind); the supervisor reads it on start.
	mux.HandleFunc("POST /api/config", func(w http.ResponseWriter, r *http.Request) {
		var c config
		if !decode(w, r, &c) {
			return
		}
		if err := e.set(c); err != nil {
			http.Error(w, err.Error(), http.StatusBadRequest)
			return
		}
		reply(w)
	})
	mux.HandleFunc("POST /api/test", func(w http.ResponseWriter, r *http.Request) {
		var body struct{ On bool }
		if !decode(w, r, &body) {
			return
		}
		e.mu.Lock()
		e.test, e.viewer = body.On, time.Now()
		e.mu.Unlock()
		reply(w)
	})
	mux.HandleFunc("POST /api/setup", func(w http.ResponseWriter, r *http.Request) {
		var b struct {
			Corner     string `json:"corner"`
			Clockwise  bool   `json:"clockwise"`
			SidesTop   int    `json:"sidesTop"`
			SidesRight int    `json:"sidesRight"`
			SidesBottom int   `json:"sidesBottom"`
			SidesLeft  int    `json:"sidesLeft"`
			SidesOn    []bool `json:"sidesOn"`
			Lan        bool   `json:"lan"`
		}
		if !decode(w, r, &b) {
			return
		}
		if _, ok := corners[b.Corner]; !ok {
			http.Error(w, "bad corner", http.StatusBadRequest)
			return
		}
		sides := [4]side{{b.SidesTop, true}, {b.SidesRight, true}, {b.SidesBottom, true}, {b.SidesLeft, true}}
		for i, on := range b.SidesOn {
			if i < 4 {
				sides[i].On = on
			}
		}
		rebind, err := e.setSetup(b.Corner, b.Clockwise, sides, b.Lan)
		if err != nil {
			http.Error(w, err.Error(), http.StatusBadRequest)
			return
		}
		reply(w)
		// Rebind only when the LAN setting actually changed: layout tweaks keep
		// the app alive (calibration needs live feedback). Flush the reply before
		// dying so the client sees the new state; the supervisor restarts us with
		// the new bind within ~2s. Only under the supervisor: tests and the
		// tile service must not die on a config save.
		if rebind && os.Getenv("AMBILIGHT_SUPERVISOR") == "1" {
			http.NewResponseController(w).Flush()
			os.Exit(0)
		}
	})
	// Cross-site pages must not reach the settings: reject any Origin header
	// that does not match the request Host (same-origin policy). Requests with
	// no Origin header (same-origin GETs, curl, LAN devices) are allowed, so
	// the settings page can be opened from any device on the local network.
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		origin := r.Header.Get("Origin")
		if origin != "" && origin != "http://"+r.Host {
			http.Error(w, "forbidden", http.StatusForbidden)
			return
		}
		// DNS-rebinding: the Origin check alone is satisfied by an attacker that
		// rebinds a hostname to the TV. Only literal IPs (or localhost) may talk
		// to the settings server.
		host := r.Host
		if strings.HasPrefix(host, "[") {
			if j := strings.Index(host, "]"); j >= 0 { host = host[:j+1] }
		} else if i := strings.LastIndex(host, ":"); i >= 0 { host = host[:i] }
		if !isIPLiteral(host) {
			http.Error(w, "forbidden", http.StatusForbidden)
			return
		}
		mux.ServeHTTP(w, r)
	})
}

// isIPLiteral reports whether host is a literal IP address (or localhost),
// the only hosts allowed to reach the settings server. This blocks
// DNS-rebinding: an attacker domain rebinds to the TV's IP but its Host
// header would be a hostname, which ParseIP rejects.
func isIPLiteral(host string) bool {
	if host == "localhost" { return true }
	host = strings.Trim(host, "[]") // bracketed IPv6, e.g. [::1]
	return net.ParseIP(host) != nil
}

func decode(w http.ResponseWriter, r *http.Request, into any) bool {
	if r.Header.Get("Content-Type") != "application/json" {
		http.Error(w, "JSON only", http.StatusUnsupportedMediaType)
		return false
	}
	d := json.NewDecoder(io.LimitReader(r.Body, 4096))
	d.DisallowUnknownFields()
	if err := d.Decode(into); err != nil {
		http.Error(w, "bad request", http.StatusBadRequest)
		return false
	}
	return true
}

func main() {
	addr := flag.String("addr", "127.0.0.1:8871", "listen address")
	path := flag.String("config", "config.json", "settings file")
	capture := flag.String("capture", "./hui-capture", "capture program")
	captureArgs := flag.String("capture-args", "", "extra arguments for the capture program, space separated")
	audio := flag.String("audio", "./audio-levels", "program that reports the loudness of the TV's sound")
	serial := flag.String("serial", "", "serial port (default: find the CH340 board)")
	powerLog := flag.String("power-log", "/var/log/log.txt", "vendor log that shows the backlight switching")
	flag.Parse()
	log.SetFlags(log.LstdFlags)

	device := findBoard
	if *serial != "" {
		device = func() string { return *serial }
	}
	captureCmd := []string{*capture, "--stream", "0"}
	captureCmd = append(captureCmd, strings.Fields(*captureArgs)...)
	e := newEngine(*path, captureCmd, device)
	e.audioCmd = []string{*audio}
	listener, err := net.Listen("tcp", *addr)
	if err != nil {
		log.Fatal(err)
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	var wg sync.WaitGroup
	for _, f := range []func(context.Context){e.output, e.capture, e.listen, func(ctx context.Context) { e.power(ctx, *powerLog) }} {
		wg.Add(1)
		go func() { defer wg.Done(); f(ctx) }()
	}
	server := &http.Server{Handler: e.handler(), ReadHeaderTimeout: 5 * time.Second}
	go server.Serve(listener)
	log.Printf("Ambilight ready on http://%s/", *addr)
	for sleep(ctx, time.Second) {
		e.saveIfDirty() // at most one write per second while a key is held
	}
	server.Close()
	wg.Wait()
	e.saveIfDirty()
}
