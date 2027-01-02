package main

import (
	"context"
	"errors"
	"io"
	"log"
	"math"
	"os"
	"os/exec"
	"runtime"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"syscall"
	"time"
)

const (
	tick        = 50 * time.Millisecond
	musicTick   = 25 * time.Millisecond
	frameMaxAge = time.Second
	viewerAge   = 3 * time.Second
	testAge     = 5 * time.Second
)

// heard is one loudness record that waits for the light delay.
type heard struct {
	at     time.Time
	levels [bands]byte
}

type engine struct {
	mu        sync.Mutex
	cfg       config
	path      string
	dirty     bool
	frame     []byte
	frameAt   time.Time
	fps       int
	sound     music
	soundAt   time.Time
	pending   []heard
	rhythm    beat
	flashed   time.Time
	test      bool
	screenOff bool      // the TV's backlight is off
	viewer    time.Time // last request from the settings page
	leds      []led
	view      []rgb // smoothed colours
	shown     []rgb // the same with the music applied, before brightness
	untuned   []rgb // colours before tuning, for the drawing
	live      bool
	boardOK   bool
	boardMsg  string

	device     func() string
	captureCmd []string
	audioCmd   []string
	bootDelay  time.Duration

	lights    lights // current output: serial board or WLED strip
	lightsKey string // "serial|path" or "wled|ip:port"; changing it reopens the output
}

// lights is anything that can show a colour frame on LEDs.
type lights interface {
	send(colors []byte) error
	close()
}

func newEngine(path string, captureCmd []string, device func() string) *engine {
	cfg, err := loadConfig(path)
	if err != nil {
		log.Printf("settings file ignored, using defaults: %v", err)
	}
	// The strip setup wins over whatever the settings file says: it lives in
	// its own file that only /api/setup rewrites.
	s := loadSetup(path)
	cfg.Corner, cfg.Clockwise, cfg.Sides = s.Corner, s.Clockwise, s.Sides
	cfg.Lan = s.Lan
	return &engine{cfg: cfg, path: path, captureCmd: captureCmd, device: device,
		bootDelay: 2 * time.Second, boardMsg: "Looking for the output"}
}

func (e *engine) set(c config) error {
	if err := c.validate(); err != nil {
		return err
	}
	setup := e.current()
	// The strip setup (corner, direction, LED counts and which sides are on)
	// cannot come from /api/config: stale tabs used to wipe the orientation
	// while only the counts survived.
	c.Corner, c.Clockwise, c.Sides = setup.Corner, setup.Clockwise, setup.Sides
	// The bind address is equally setup-owned: a stale tab posting /api/config
	// must not flip what the page shows while the supervisor binds elsewhere.
	c.Lan = setup.Lan
	e.mu.Lock()
	defer e.mu.Unlock()
	e.cfg, e.dirty = c, true
	return nil
}

// setSetup changes only the strip setup, from the dedicated page controls.
// It persists to its own file; the settings page cannot touch it through
// /api/config.
func (e *engine) setSetup(corner string, clockwise bool, sides [4]side, lan bool) error {
	c := e.current()
	c.Corner, c.Clockwise, c.Sides, c.Lan = corner, clockwise, sides, lan
	if err := c.validate(); err != nil {
		return err
	}
	e.mu.Lock()
	e.cfg, e.dirty = c, true
	e.mu.Unlock()
	addr := "127.0.0.1"
	if lan {
		addr = "0.0.0.0"
	}
	if err := os.WriteFile(strings.TrimSuffix(e.path, ".json")+".bind", []byte(addr), 0644); err != nil {
		return err
	}
	if err := c.save(strings.TrimSuffix(e.path, ".json") + "-setup.json"); err != nil {
		return err
	}
	// Change takes effect immediately: the supervisor restarts within two
	// seconds with the new bind address; exiting now makes it instant.
	// Only under the supervisor (AMBILIGHT_SUPERVISOR=1): tests and the
	// tile service must not die on a config save.
	if os.Getenv("AMBILIGHT_SUPERVISOR") == "1" {
		time.Sleep(100 * time.Millisecond)
		os.Exit(0)
	}
	return nil
}

// current returns a copy of the settings. Callers must not hold the lock.
func (e *engine) current() config {
	e.mu.Lock()
	defer e.mu.Unlock()
	return e.cfg
}

func (e *engine) saveIfDirty() {
	e.mu.Lock()
	c, dirty := e.cfg, e.dirty
	e.dirty = false
	e.mu.Unlock()
	if !dirty {
		return
	}
	if err := c.save(e.path); err != nil {
		log.Printf("saving settings: %v", err)
	}
}

// watched reports whether the settings page is open. Call with mu held.
func (e *engine) watched() bool { return time.Since(e.viewer) < viewerAge }

func (e *engine) testing() bool { return e.test && time.Since(e.viewer) < testAge }

func (e *engine) wantCapture() bool {
	e.mu.Lock()
	defer e.mu.Unlock()
	picture := e.cfg.Mode == "screen" || e.cfg.Mode == "music" && e.cfg.Style == "picture"
	return picture && e.active()
}

func (e *engine) wantSound() bool {
	e.mu.Lock()
	defer e.mu.Unlock()
	return e.cfg.Mode == "music" && e.active()
}

// active reports whether the lights need the TV at all. Call with mu held.
func (e *engine) active() bool {
	return !e.screenOff && e.cfg.On && !e.testing() && (e.boardOK || e.watched())
}

func (e *engine) musical() bool {
	e.mu.Lock()
	defer e.mu.Unlock()
	return e.cfg.Mode == "music"
}

// step computes the next frame. ok is false when nothing should be sent, and
// the board then goes dark by itself after one second.
func (e *engine) step() (data []byte, ok bool) {
	e.mu.Lock()
	defer e.mu.Unlock()
	if e.test && !e.testing() {
		e.test = false
	}
	for len(e.pending) > 0 && time.Since(e.pending[0].at) >= time.Duration(e.cfg.Delay)*time.Millisecond {
		e.sound.update(e.pending[0].levels[:])
		e.pending = e.pending[1:]
	}
	// The delay also moves predicted beats, in both directions.
	at := time.Now().Add(seconds(lightLag) - time.Duration(e.cfg.Delay)*time.Millisecond)
	e.sound.predicted = e.rhythm.period > 0
	if e.cfg.Mode == "music" && e.rhythm.due(at, e.flashed) {
		e.flashed = at
		e.sound.flash()
	}
	leds := layout(e.cfg)
	if len(leds) != len(e.leds) {
		e.view = nil
	}
	e.leds = leds
	picture := time.Since(e.frameAt) <= frameMaxAge
	musical := e.cfg.Mode == "music" && !e.test
	missing := e.cfg.Mode == "screen" && !e.test && !picture || musical && time.Since(e.soundAt) > frameMaxAge
	if len(leds) == 0 || e.screenOff || !(e.cfg.On || e.test) || missing {
		wasLive := e.live
		e.live, e.view, e.shown = false, nil, make([]rgb, len(leds))
		// One black frame turns the strip off at once.
		return make([]byte, 3*len(leds)), wasLive && len(leds) > 0
	}
	colours := e.cfg
	if musical && (e.cfg.Style != "picture" || !picture) {
		colours.Mode = "color" // also when the picture cannot be captured
	}
	want := target(colours, leds, e.frame, e.test)
	if e.live && len(e.view) == len(want) && !e.test {
		keep := float64(e.cfg.Smoothing) / 100
		if musical {
			keep = math.Sqrt(keep) // twice as many steps per second
		}
		for i := range want {
			for c := range want[i] {
				want[i][c] += (e.view[i][c] - want[i][c]) * keep
			}
		}
	}
	e.view, e.shown, e.untuned, e.live = want, want, raw(colours, leds, e.frame, e.test), true
	if musical {
		e.shown = e.sound.apply(e.cfg, leds, want)
	}
	return toBytes(e.shown, e.cfg.Brightness), true
}

func (e *engine) setBoard(ok bool, msg string) {
	e.mu.Lock()
	defer e.mu.Unlock()
	if msg != e.boardMsg {
		log.Print(msg)
	}
	e.boardOK, e.boardMsg = ok, msg
}

func sleep(ctx context.Context, d time.Duration) bool {
	select {
	case <-ctx.Done():
		return false
	case <-time.After(d):
		return true
	}
}

// outputKey returns "" while the configured output cannot be used at all.
// Call with mu held.
func (e *engine) outputKey() string {
	switch {
	case e.cfg.Output == "serial" && e.cfg.SerialPath != "":
		return "serial|" + e.cfg.SerialPath
	case e.cfg.Output == "serial":
		return "serial|auto"
	case e.cfg.Output == "wled" && e.cfg.WLEDIP != "":
		return "wled|" + e.cfg.WLEDIP + ":" + strconv.Itoa(e.cfg.WLEDPort)
	}
	return ""
}

func connectedMsg(key string) string {
	if strings.HasPrefix(key, "wled|") {
		return "WLED at " + key[len("wled|"):]
	}
	return "LED board connected"
}

// closeLights shuts the current output. Callers must not hold the lock.
func (e *engine) closeLights() lights {
	e.mu.Lock()
	out := e.lights
	e.lights, e.lightsKey = nil, ""
	e.mu.Unlock()
	if out != nil {
		out.close()
	}
	return out
}

// output owns the output device (USB board or WLED strip) and paces all frames.
func (e *engine) output(ctx context.Context) {
	var retry time.Time
	refused := 0
	ticker := time.NewTicker(musicTick)
	defer ticker.Stop()
	for odd := false; ; odd = !odd {
		select {
		case <-ctx.Done():
			if out := e.closeLights(); out != nil {
				e.mu.Lock()
				n := e.cfg.total()
				e.mu.Unlock()
				if n > 0 {
					out.send(make([]byte, 3*n))
				}
			}
			return
		case <-ticker.C:
		}
		if odd && !e.musical() {
			continue
		}
		e.mu.Lock()
		cfg, key := e.cfg, e.outputKey()
		e.mu.Unlock()
		if key == "" {
			e.closeLights()
			e.setBoard(false, "Choose an output below: a USB board or a WLED strip (its address)")
			continue
		}
		if e.lights != nil && key != e.lightsKey {
			e.closeLights()
		}
		if e.lights == nil && time.Now().After(retry) {
			retry = time.Now().Add(2 * time.Second)
			switch {
			case cfg.Output == "serial":
				path := cfg.SerialPath
				if path == "" {
					path = e.device()
				}
				if path == "" {
					e.setBoard(false, "LED board not found. Plug it into the TV's USB port")
				} else if nb, err := openBoard(path); err != nil {
					e.setBoard(false, "Cannot open the LED board: "+err.Error())
				} else {
					// Opening the port restarts an Arduino; let its bootloader finish.
					if !sleep(ctx, e.bootDelay) {
						nb.close()
						return
					}
					nb.drain()
					e.mu.Lock()
					e.lights, e.lightsKey = nb, key
					e.mu.Unlock()
					refused = 0
					e.setBoard(true, "LED board connected")
				}
			case cfg.Output == "wled":
				if w, err := openWLED(cfg.WLEDIP, cfg.WLEDPort); err != nil {
					e.setBoard(false, "Cannot reach the WLED strip: "+err.Error())
				} else {
					e.mu.Lock()
					e.lights, e.lightsKey = w, key
					e.mu.Unlock()
					e.setBoard(true, connectedMsg(key))
				}
			}
		}
		data, ok := e.step()
		if e.lights == nil || !ok {
			continue
		}
		switch err := e.lights.send(data); {
		case err == nil:
			refused = 0
			e.setBoard(true, connectedMsg(e.lightsKey))
		case errors.Is(err, errRefused):
			if refused++; refused >= 5 {
				e.setBoard(true, "The LED board refuses this number of LEDs. It needs the newer firmware")
			}
		default:
			e.closeLights()
			retry = time.Now().Add(time.Second)
			log.Printf("output: %v", err)
			e.setBoard(false, "The lights stopped answering")
		}
	}
}

// capture reads the picture while it is needed.
func (e *engine) capture(ctx context.Context) {
	buf, count, since := make([]byte, frameSize), 0, time.Now()
	e.keepRunning(ctx, e.captureCmd, e.wantCapture, func(r io.Reader) error {
		if _, err := io.ReadFull(r, buf); err != nil {
			return err
		}
		e.mu.Lock()
		defer e.mu.Unlock()
		old := e.frame
		e.frame, e.frameAt = buf, time.Now()
		if count++; time.Since(since) >= time.Second {
			e.fps, count, since = count, 0, time.Now()
		}
		if old == nil {
			old = make([]byte, frameSize)
		}
		buf = old
		return nil
	})
}

// listen reads the loudness of the TV's sound while it is needed.
func (e *engine) listen(ctx context.Context) {
	record := make([]byte, bands)
	var rhythm tempo
	var last time.Time
	e.keepRunning(ctx, e.audioCmd, e.wantSound, func(r io.Reader) error {
		if _, err := io.ReadFull(r, record); err != nil {
			return err
		}
		now := time.Now()
		if now.Sub(last) > frameMaxAge {
			rhythm = tempo{}
		}
		last = now
		rhythm.update(record, now) // outside the lock: takes a few milliseconds
		e.mu.Lock()
		defer e.mu.Unlock()
		e.rhythm = rhythm.beat()
		if time.Since(e.soundAt) > frameMaxAge {
			e.sound, e.pending = music{}, nil
		}
		e.soundAt = time.Now()
		e.pending = append(e.pending, heard{e.soundAt, [bands]byte(record)})
		return nil
	})
}

// keepRunning keeps one helper process running while want is true. read takes
// one record from its output.
func (e *engine) keepRunning(ctx context.Context, argv []string, want func() bool, read func(io.Reader) error) {
	runtime.LockOSThread() // Pdeathsig follows the thread that started the child
	for ctx.Err() == nil {
		if !want() {
			sleep(ctx, 100*time.Millisecond)
			continue
		}
		code := runOnce(ctx, argv, want, read)
		// 3: one capture failed after a good run. A new process works at once.
		if code != 3 && want() {
			sleep(ctx, time.Second)
		}
	}
}

func runOnce(ctx context.Context, argv []string, want func() bool, read func(io.Reader) error) int {
	cmd := exec.Command(argv[0], argv[1:]...)
	cmd.SysProcAttr = &syscall.SysProcAttr{Pdeathsig: syscall.SIGTERM}
	cmd.Env = append(os.Environ(), "LD_LIBRARY_PATH="+captureLibraries)
	out, err := cmd.StdoutPipe()
	if err == nil {
		err = cmd.Start()
	}
	if err != nil {
		log.Printf("%s: %v", argv[0], err)
		return -1
	}
	done := make(chan struct{})
	var last atomic.Int64 // time of the last record
	last.Store(time.Now().UnixNano())
	go func() { // stops the child when it is not needed or hangs
		var stopAt time.Time
		for {
			select {
			case <-done:
				return
			case <-time.After(100 * time.Millisecond):
			}
			stop := ctx.Err() != nil || !want() || time.Since(time.Unix(0, last.Load())) > 5*time.Second
			if stop && stopAt.IsZero() {
				stopAt = time.Now()
				cmd.Process.Signal(syscall.SIGTERM)
			} else if !stopAt.IsZero() && time.Since(stopAt) > 2*time.Second {
				cmd.Process.Kill()
			}
		}
	}()
	for read(out) == nil {
		last.Store(time.Now().UnixNano())
	}
	cmd.Wait()
	close(done)
	return cmd.ProcessState.ExitCode()
}
