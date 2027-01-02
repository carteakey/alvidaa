package main

import (
	"bytes"
	"context"
	"encoding/binary"
	"encoding/json"
	"fmt"
	"io"
	"math"
	"math/rand"
	"net"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"syscall"
	"testing"
	"time"
	"unsafe"
)

func TestLayoutCoversEveryLEDAndStartsAtTheCorner(t *testing.T) {
	c := defaults()
	c.Sides = [4]side{{4, true}, {3, true}, {5, true}, {2, true}}
	// Side and clockwise index of the LED next to the DI end.
	want := map[string]led{
		"tl true": {top, 0, 4}, "tr true": {right, 0, 3}, "br true": {bottom, 0, 5}, "bl true": {left, 0, 2},
		"tl false": {left, 1, 2}, "tr false": {top, 3, 4}, "br false": {right, 2, 3}, "bl false": {bottom, 4, 5},
	}
	for corner := range corners {
		for _, cw := range []bool{true, false} {
			c.Corner, c.Clockwise = corner, cw
			leds, seen := layout(c), map[led]bool{}
			for _, l := range leds {
				seen[l] = true
			}
			if len(leds) != 14 || len(seen) != 14 {
				t.Errorf("%s %v: %d LEDs, %d distinct", corner, cw, len(leds), len(seen))
			}
			if leds[0] != want[fmt.Sprint(corner, " ", cw)] {
				t.Errorf("%s %v starts at %+v", corner, cw, leds[0])
			}
		}
	}
}

func quadrantFrame() []byte { // left half red, right half blue, top 9 rows green
	f := make([]byte, frameSize)
	for y := 0; y < frameH; y++ {
		for x := 0; x < frameW; x++ {
			c := 0
			if x >= frameW/2 {
				c = 2
			}
			if y < 9 {
				c = 1
			}
			f[3*(y*frameW+x)+c] = 200
		}
	}
	return f
}

func TestTargetSamplesTheRightEdges(t *testing.T) {
	c := defaults()
	c.Sides = [4]side{{2, true}, {10, true}, {2, true}, {10, true}}
	got := target(c, layout(c), quadrantFrame(), false)
	for i, want := range map[int]rgb{0: {0, 200, 0}, 11: {0, 0, 200}, 12: {0, 0, 200}, 13: {200, 0, 0}, 14: {200, 0, 0}, 23: {0, 200, 0}} {
		for ch := range want {
			if d := got[i][ch] - want[ch]; d > 1e-6 || d < -1e-6 {
				t.Errorf("LED %d = %v, want %v", i+1, got[i], want)
				break
			}
		}
	}
	c.Sides[bottom].On = false
	got = target(c, layout(c), quadrantFrame(), false)
	if len(got) != 24 || got[12] != (rgb{}) || got[13] != (rgb{}) || got[14] == (rgb{}) {
		t.Error("bottom side must be dark while the numbering stays the same")
	}
}

func TestCropRemovesBlackBars(t *testing.T) {
	// Top and bottom black bars; red picture between them.
	f := make([]byte, frameSize)
	for y := 20; y < 70; y++ {
		for x := 0; x < frameW; x++ {
			p := f[3*(y*frameW+x):]
			p[0] = 200 // red centre strip
		}
	}
	c := defaults()
	c.Crop = true
	c.Sides = [4]side{{8, true}, {0, true}, {0, true}, {0, true}}
	leds := layout(c)
	got := target(c, leds, f, false)
	for i := range got {
		if got[i][0] < 150 || got[i][1] > 40 || got[i][2] > 40 {
			t.Errorf("auto crop missed the bars: LED %d = %v", i, got[i])
		}
	}
	c.Crop = false
	got = target(c, leds, f, false)
	if got[0][0] > 60 {
		t.Error("without crop the top LEDs must see the black bar", got[0])
	}
}

func TestCropMapsTheRealArea(t *testing.T) {
	// Left third red, middle green, right third blue; black bars top/bottom.
	f := make([]byte, frameSize)
	for y := 20; y < 70; y++ {
		for x := 0; x < frameW; x++ {
			p := f[3*(y*frameW+x):]
			switch {
			case x < 40:
				p[0] = 200
			case x < 120:
				p[1] = 200
			default:
				p[2] = 200
			}
		}
	}
	c := defaults()
	c.CropTop = 25 // crop one quarter from the top, bottom, left and right
	c.CropBottom = 25
	c.CropLeft = 25
	c.CropRight = 25
	c.Sides = [4]side{{4, true}, {0, true}, {0, true}, {0, true}}
	leds := layout(c)
	got := target(c, leds, f, false)
	for i := range got {
		if got[i][1] < 150 || got[i][0] > 40 || got[i][2] > 40 {
			t.Errorf("manual crop missed the green area: LED %d = %v", i, got[i])
		}
	}
	c.CropTop, c.CropBottom, c.CropLeft, c.CropRight = 0, 0, 0, 0
	got = target(c, leds, f, false)
	if got[0][1] > 40 {
		t.Error("without crop LED 0 samples the leftmost red column", got[0])
	}
}

func TestColourAdjustment(t *testing.T) {
	c := defaults()
	c.BlackFloor = 10 // about 25 out of 255
	if v := c.adjust(rgb{8, 8, 8}); v != (rgb{}) {
		t.Error("below the black floor must be off", v)
	}
	if v := c.adjust(rgb{40, 40, 40}); v[0] < 30 {
		t.Error("above the black floor must survive", v)
	}
	c.WhiteCap = 50
	if v := c.adjust(rgb{255, 255, 255}); v[0] < 120 || v[0] > 135 {
		t.Error("white cap must scale peaks down", v)
	}
	c = defaults()
	c.GainR, c.GainB = 200, 0
	if v := c.adjust(rgb{100, 100, 100}); v[0] < 190 || v[2] != 0 {
		t.Error("gain must correct each channel", v)
	}
	c = defaults()
	c.Gamma = 2
	if v := c.adjust(rgb{64, 64, 64}); v[0] < 110 || v[0] > 145 {
		t.Error("gamma 2 must brighten midtones", v)
	}
	c.Gamma = 0.5
	if v := c.adjust(rgb{64, 64, 64}); v[0] < 10 || v[0] > 20 {
		t.Error("gamma 0.5 must darken midtones", v)
	}
	if v := c.adjust(rgb{}); v != (rgb{}) {
		t.Error("black must stay black", v)
	}
}

func TestAdvancedSettingsValidate(t *testing.T) {
	c := defaults()
	c.Gamma = 0.49
	if err := c.validate(); err == nil {
		t.Error("gamma below 0.5 must be refused")
	}
	c.Gamma = 2.6
	if err := c.validate(); err == nil {
		t.Error("gamma above 2.5 must be refused")
	}
	c = defaults()
	c.Gamma = 0.5
	if c.Gamma != 0.5 || c.validate() != nil {
		t.Error("gamma 0.5 must be accepted")
	}
	c = defaults()
	c.CropTop = 51
	if err := c.validate(); err == nil {
		t.Error("crop above 50% must be refused")
	}
	c = defaults()
	c.WhiteCap = 101
	if err := c.validate(); err == nil {
		t.Error("white cap above 100% must be refused")
	}
	c = defaults()
	c.GainR = 301
	if err := c.validate(); err == nil {
		t.Error("gain above 300% must be refused")
	}
}

func TestSaturate(t *testing.T) {
	in := rgb{200, 100, 50}
	if grey := saturate(in, 0); grey[0]-grey[2] > 1e-9 {
		t.Error("0% must be grey", grey)
	}
	if v := saturate(in, 200); v[0] <= 200 || v[2] >= 50 {
		t.Error("200% must be more vivid", v)
	}
}

func TestSettingsFile(t *testing.T) {
	path := filepath.Join(t.TempDir(), "config.json")
	c := defaults()
	c.Sides[bottom] = side{0, false}
	if err := c.save(path); err != nil {
		t.Fatal(err)
	}
	if got, err := loadConfig(path); err != nil || got != c {
		t.Fatalf("%+v %v", got, err)
	}
	os.WriteFile(path, []byte(`{"brightness":900}`), 0o600)
	if got, err := loadConfig(path); err == nil || got != defaults() {
		t.Fatal("a damaged file must give the defaults")
	}
	c = defaults()
	for i := range c.Sides {
		c.Sides[i].Count = 100
	}
	if c.validate() == nil {
		t.Fatal("400 LEDs must be refused")
	}
}

func record(level byte, bass byte) []byte {
	r := bytes.Repeat([]byte{level}, bands)
	for i := 0; i < bassBands; i++ {
		r[i] = bass
	}
	return r
}

func brightest(c []rgb) (v float64) {
	for _, x := range c {
		v = max(v, x[0], x[1], x[2])
	}
	return v
}

func TestMusic(t *testing.T) {
	c := defaults()
	c.Mode, c.Style = "music", "pulse"
	leds := layout(c)
	base := make([]rgb, len(leds))
	for i := range base {
		base[i] = rgb{200, 200, 200}
	}
	// A drum twice per second must be visible at any volume.
	for _, loud := range []byte{230, 120} {
		var m music
		high, low := 0.0, 255.0
		for i := 0; i < 47*8; i++ {
			r := record(loud-50, loud-50)
			if i%24 < 3 {
				r = record(loud-50, loud)
			}
			m.update(r)
			if v := brightest(m.apply(c, leds, base)); i > 47*4 {
				high, low = max(high, v), min(low, v)
			}
		}
		if high < 150 || low > 50 {
			t.Errorf("level %d: pulse between %.0f and %.0f", loud, low, high)
		}
	}
	// Hits every 0.34 s, but only every second one has bass: 88 flashes per
	// minute, on the bass.
	var fast music
	beats, first := 0, 47*4
	for i := 0; i < 47*24; i++ {
		r := record(100, 170)
		if i%16 < 4 {
			copy(r[8:], bytes.Repeat([]byte{170}, 8))
		}
		if i%32 < 4 {
			copy(r, bytes.Repeat([]byte{220}, bassBands))
		}
		fast.update(r)
		if fast.since == 0 && i >= first {
			beats++
			if i%32 != 0 {
				t.Errorf("beat at record %d", i)
			}
		}
	}
	if beats != 29 && beats != 30 {
		t.Errorf("%d flashes, want 29 or 30", beats)
	}
	// Silence falls back to a faint glow in every style.
	var m music
	m.update(record(255, 255))
	for i := 0; i < 47*3; i++ {
		m.update(record(0, 0))
	}
	for _, style := range []string{"picture", "pulse", "spectrum", "disco"} {
		c.Style = style
		if v := brightest(m.apply(c, leds, base)); v > 45 {
			t.Errorf("%s in silence: %.0f", style, v)
		}
	}
	// Bass lights the bottom, treble the top, and sides that are off stay dark.
	c.Style, c.Sides[left].On = "spectrum", false
	for i := 0; i < 20; i++ {
		m.update(append(bytes.Repeat([]byte{230}, 3), make([]byte, bands-3)...))
	}
	got, sum := m.apply(c, leds, base), [4]float64{}
	for i, l := range leds {
		sum[l.side] = max(sum[l.side], got[i][0], got[i][1], got[i][2])
	}
	if sum[bottom] < 200 || sum[top] > 20 || sum[left] != 0 {
		t.Error("spectrum by side", sum)
	}
}

func TestDisco(t *testing.T) {
	c := defaults()
	c.Mode, c.Style, c.Sides[left].On = "music", "disco", false
	if err := c.validate(); err != nil {
		t.Fatal(err)
	}
	leds := layout(c)
	var m music
	m.predicted = true
	was := 0.0
	for b := 0; b < 32; b++ {
		m.update(record(200, 200))
		m.loud = 1
		m.flash()
		for i, h := range m.disco.hues {
			if math.Abs(near(h-m.disco.hues[(i+1)%6], 1)) <= 0.15 {
				t.Fatalf("beat %d: equal neighbours %v", b, m.disco.hues)
			}
		}
		got := m.apply(c, leds, make([]rgb, len(leds)))
		for i, l := range leds {
			if v := brightest(got[i : i+1]); (l.side == left) != (v == 0) || l.side != left && v < 120 {
				t.Fatalf("beat %d: LED %d has brightness %.0f", b, i, v)
			}
		}
		for i := 0; i < 28; i++ {
			m.update(record(200, 200))
		}
		want := was + 1
		if b/8%2 == 1 {
			want = was - 1
		}
		if m.disco.goal != want || math.Abs(m.disco.turn-want) > 0.05 {
			t.Fatalf("beat %d: turned from %.2f to %.2f", b, was, m.disco.turn)
		}
		was = want
	}
	// The ring moves clockwise and the path around the TV has no gaps.
	d := disco{hues: [6]float64{0, 0.3, 0.6, 0, 0.3, 0.6}}
	before := d.colour(led{top, 4, 48}) // 1.5 of 50
	d.turn = 1.0 / 6                    // 1.39 of 50, about 4 LEDs
	if after := d.colour(led{top, 8, 48}); after != before {
		t.Error("the ring does not turn clockwise", before, after)
	}
	d.turn = 1
	if d.colour(led{top, 4, 48}) == before {
		t.Error("the ring does not turn")
	}
	if a, b := around(led{left, 8, 9}), around(led{top, 0, 16}); a < 0.98 || b > 0.02 {
		t.Error("ends of the ring", a, b)
	}
}

func TestFreshInstallSetupMerge(t *testing.T) {
	dir := t.TempDir()
	cfgPath := filepath.Join(dir, "config.json")
	os.WriteFile(cfgPath, []byte(`{"sides":[{"count":42,"on":true},{"count":25,"on":true},{"count":44,"on":true},{"count":25,"on":true}],"corner":"br","clockwise":false}`), 0644)
	// no config-setup.json: a fresh install falls back to the strip layout of
	// config.json instead of wiping it with defaults() (90 LEDs default ring)
	e := newEngine(cfgPath, nil, nil)
	s := e.state()
	if s.Config.Sides[0].Count != 42 || s.Config.Corner != "br" || s.Config.Clockwise {
		t.Error("fresh install lost the config layout:", s.Config.Sides[0].Count, s.Config.Corner, s.Config.Clockwise)
	}
}

func TestConfigCannotFlipLanOrLayout(t *testing.T) {
	dir := t.TempDir()
	e := newEngine(filepath.Join(dir, "config.json"), nil, nil)
	sides := [4]side{{3, true}, {3, true}, {3, true}, {3, true}}
	// defaults() is lan=true; first setup flips to lan=false → rebind.
	if rebind, err := e.setSetup("br", false, sides, false); err != nil || !rebind {
		t.Fatal("first setup should rebind:", rebind, err)
	}
	// Layout-only change, same lan: no rebind, the app stays alive.
	if rebind, err := e.setSetup("tl", true, sides, false); err != nil || rebind {
		t.Fatal("layout-only change should not rebind:", rebind, err)
	}
	// A stale tab posts a full config trying to flip setup-owned fields.
	c := e.current()
	c.Lan, c.Corner = true, "br"
	if err := e.set(c); err != nil {
		t.Fatal(err)
	}
	got := e.current()
	if got.Lan || got.Corner != "tl" {
		t.Errorf("/api/config overwrote setup-owned fields: lan=%v corner=%q", got.Lan, got.Corner)
	}
	if b, err := os.ReadFile(filepath.Join(dir, "config.bind")); err != nil || string(b) != "127.0.0.1" {
		t.Errorf("config.bind = %q (%v); want 127.0.0.1", b, err)
	}
}

func TestMusicWithoutPictureOrSound(t *testing.T) {
	e := newEngine(filepath.Join(t.TempDir(), "config.json"), nil, nil)
	e.cfg.Mode, e.cfg.Color = "music", "#0000ff"
	e.sound.update(record(200, 200))
	e.soundAt = time.Now()
	if d, ok := e.step(); !ok || d[0] != 0 || d[2] < 20 {
		t.Error("no picture must use the fixed colour", ok, d[:3])
	}
	// The light delay holds a record back, then uses it.
	e.cfg.Delay = 60
	e.sound, e.soundAt = music{}, time.Now()
	e.pending = []heard{{e.soundAt, [bands]byte(record(200, 200))}}
	if e.step(); e.sound.started {
		t.Error("record used before the delay")
	}
	time.Sleep(70 * time.Millisecond)
	if e.step(); !e.sound.started || len(e.pending) != 0 {
		t.Error("record not used after the delay")
	}
	e.soundAt = time.Now().Add(-2 * frameMaxAge)
	if d, ok := e.step(); !ok || brightest([]rgb{{float64(d[0]), float64(d[1]), float64(d[2])}}) != 0 {
		t.Error("no sound must be dark", ok, d[:3])
	}
}

// play feeds a made-up song whose first beat is at position 5.3 and returns the
// distance of each predicted beat to the true one in seconds.
func play(t *testing.T, bpm float64, hits func(i int) float64) (r tempo, off float64) {
	start, period := time.Now(), 60*recordRate/bpm
	for i := 0; i < 47*12; i++ {
		r.update(record(120, byte(120+hits(i))), start.Add(seconds(float64(i+1)/recordRate)+time.Duration(i%3)*4*time.Millisecond))
	}
	if b := r.beat(); b.period > 0 {
		off = near((b.first.Sub(start).Seconds()*recordRate-5.3), period) / recordRate
	}
	return r, off
}

func TestTempo(t *testing.T) {
	for _, bpm := range []float64{75, 89, 100, 120, 136} {
		period := 60 * recordRate / bpm
		r, off := play(t, bpm, func(i int) float64 { // a decaying drum on every beat
			since := math.Mod(float64(i)-5.3+period+0.5, period)
			return max(0, 100-since*20)
		})
		if got := 60 * recordRate / max(r.period, 1); math.Abs(got-bpm) > 0.8 || math.Abs(off) > 0.025 {
			t.Errorf("%.0f bpm: found %.1f, %.0f ms off", bpm, got, off*1000)
		}
	}
	random := rand.New(rand.NewSource(1))
	level := 0.0
	r, _ := play(t, 100, func(int) float64 {
		if level *= 0.7; random.Float64() < 0.08 {
			level = 100
		}
		return level
	})
	t.Logf("random hits: period %.1f", r.period)
	if r, _ := play(t, 100, func(int) float64 { return 0 }); r.period != 0 {
		t.Error("a steady tone has no beat")
	}
	b := beat{time.Now(), 500 * time.Millisecond}
	flashes, last := 0, time.Time{}
	for ms := -2000; ms < 2000; ms += 25 {
		if now := b.first.Add(time.Duration(ms) * time.Millisecond); b.due(now, last) {
			flashes, last = flashes+1, now
			if near(float64(ms), 500) != 0 {
				t.Errorf("flash at %d ms", ms)
			}
		}
	}
	if flashes != 8 {
		t.Errorf("%d flashes, want 8", flashes)
	}
}

// fakeBoard speaks the firmware's protocol on a pseudo terminal.
type fakeBoard struct {
	mu     sync.Mutex
	last   []byte
	frames int
	bad    int
	limit  int
}

func (b *fakeBoard) run(t *testing.T) string {
	m, err := os.OpenFile("/dev/ptmx", os.O_RDWR|syscall.O_NOCTTY, 0)
	if err != nil {
		t.Skip("no pseudo terminals")
	}
	t.Cleanup(func() { m.Close() })
	var n, unlock int32
	raw, _ := m.SyscallConn()
	raw.Control(func(fd uintptr) {
		syscall.Syscall(syscall.SYS_IOCTL, fd, syscall.TIOCSPTLCK, uintptr(unsafe.Pointer(&unlock)))
		syscall.Syscall(syscall.SYS_IOCTL, fd, syscall.TIOCGPTN, uintptr(unsafe.Pointer(&n)))
	})
	name := fmt.Sprintf("/dev/pts/%d", n)
	hold, err := os.OpenFile(name, os.O_RDWR|syscall.O_NOCTTY, 0) // keeps the pty open between clients
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { hold.Close() })
	go func() {
		head := make([]byte, 6)
		for {
			if _, err := io.ReadFull(m, head); err != nil {
				return
			}
			count := int(binary.BigEndian.Uint16(head[4:]))
			body := make([]byte, 3*count+2)
			if _, err := io.ReadFull(m, body); err != nil {
				return
			}
			data := body[:3*count]
			reply := byte(6)
			b.mu.Lock()
			if string(head[:4]) != "ALV1" || !bytes.Equal(encode(data)[6+3*count:], body[3*count:]) {
				b.bad++
				reply = 0x15
			} else if count > b.limit {
				reply = 0x15
			} else {
				b.last, b.frames = data, b.frames+1
			}
			b.mu.Unlock()
			m.Write([]byte{reply})
		}
	}()
	return name
}

func (b *fakeBoard) wait(t *testing.T, what string, ok func([]byte) bool) {
	t.Helper()
	for end := time.Now().Add(4 * time.Second); time.Now().Before(end); time.Sleep(10 * time.Millisecond) {
		b.mu.Lock()
		done := b.last != nil && ok(b.last)
		b.mu.Unlock()
		if done {
			return
		}
	}
	b.mu.Lock()
	defer b.mu.Unlock()
	t.Fatalf("%s: board has %d frames, last %d bytes: %.24x", what, b.frames, len(b.last), b.last)
}

func about(got byte, want int) bool { return int(got) >= want-2 && int(got) <= want+2 }

func TestServiceDrivesTheBoard(t *testing.T) {
	dir := t.TempDir()
	os.WriteFile(filepath.Join(dir, "frame"), bytes.Repeat([]byte{200, 100, 0}, frameW*frameH), 0o600)
	script := filepath.Join(dir, "capture")
	// Fails with 3 after 10 frames, as the TV's capture does from time to time.
	os.WriteFile(script, []byte("#!/bin/sh\necho run >> "+dir+"/runs\ni=0\nwhile [ $i -lt 10 ]; do cat "+dir+"/frame; sleep .05; i=$((i+1)); done\nexit 3\n"), 0o700)
	b := &fakeBoard{limit: 300}
	port := b.run(t)
	e := newEngine(filepath.Join(dir, "config.json"), []string{script}, func() string { return port })
	e.bootDelay = 0
	levels := filepath.Join(dir, "levels")
	os.WriteFile(levels, []byte("#!/bin/sh\nwhile :; do printf '%016d' 0 | tr 0 '\\310'; sleep .02; done\n"), 0o700)
	e.audioCmd = []string{levels}
	ctx, cancel := context.WithCancel(context.Background())
	var wg sync.WaitGroup
	for _, f := range []func(context.Context){e.output, e.capture, e.listen, func(ctx context.Context) { e.power(ctx, filepath.Join(dir, "log")) }} {
		wg.Add(1)
		go func() { defer wg.Done(); f(ctx) }()
	}
	server := httptest.NewServer(e.handler())
	defer server.Close()
	post := func(path string, v any) int {
		body, _ := json.Marshal(v)
		r, err := http.Post(server.URL+path, "application/json", bytes.NewReader(body))
		if err != nil {
			t.Fatal(err)
		}
		r.Body.Close()
		return r.StatusCode
	}
	all := func(r, g, bl int) func([]byte) bool {
		return func(d []byte) bool {
			for i := 0; i < len(d); i += 3 {
				if !about(d[i], r) || !about(d[i+1], g) || !about(d[i+2], bl) {
					return false
				}
			}
			return len(d) > 0
		}
	}
	b.wait(t, "picture at 50%", func(d []byte) bool { return len(d) == 3*(28+16+30+16) && all(100, 50, 0)(d) })

	b.mu.Lock()
	start := b.frames
	b.mu.Unlock()
	time.Sleep(1500 * time.Millisecond) // spans several capture failures
	b.mu.Lock()
	sent, lit := b.frames-start, all(100, 50, 0)(b.last)
	b.mu.Unlock()
	if runs, _ := os.ReadFile(filepath.Join(dir, "runs")); sent < 24 || !lit || bytes.Count(runs, []byte("\n")) < 3 {
		t.Fatalf("capture restarts must not interrupt the lights: %d frames, lit %v, runs %q", sent, lit, runs)
	}

	c := defaults()
	c.Mode, c.Color, c.Brightness = "color", "#ff0080", 100
	c.Sides = [4]side{{3, true}, {2, true}, {3, false}, {2, true}}
	// The strip setup only goes through /api/setup; /api/config keeps it.
	if code := post("/api/setup", map[string]any{"corner": "tl", "clockwise": true,
		"sidesTop": 3, "sidesRight": 2, "sidesBottom": 3, "sidesLeft": 2,
		"sidesOn": []bool{true, true, false, true}}); code != 200 {
		t.Fatal(code)
	}
	if code := post("/api/config", c); code != 200 {
		t.Fatal(code)
	}
	b.wait(t, "fixed colour, bottom off, 10 LEDs", func(d []byte) bool {
		return len(d) == 30 && all(255, 0, 128)(d[:15]) && all(0, 0, 0)(d[15:24]) && all(255, 0, 128)(d[24:])
	})
	// Colours of the picture, dimmed by the music. The helper reports a steady tone.
	m := c
	m.Mode, m.Style = "music", "picture"
	post("/api/config", m)
	b.wait(t, "music", func(d []byte) bool { return len(d) == 30 && about(d[0], 96) && about(d[1], 48) && d[15] == 0 })
	if !e.state().Sound {
		t.Error("sound not reported")
	}
	post("/api/config", c)
	b.wait(t, "fixed colour again", func(d []byte) bool { return all(255, 0, 128)(d[:15]) })
	vendor := func(text string) {
		f, _ := os.OpenFile(filepath.Join(dir, "log"), os.O_CREATE|os.O_APPEND|os.O_WRONLY, 0o600)
		f.WriteString("tvmain: port: powerdevicefunctions.cpp:198: " + text + "\n")
		f.Close()
	}
	// A firmware that signals both directions gates the lights; the panel was
	// on before this test switched it off.
	vendor("Switch backlight on")
	b.wait(t, "TV on before shutdown", func(d []byte) bool { return all(255, 0, 128)(d[:15]) })
	vendor("Switch backlight off")
	b.wait(t, "TV off, fixed colour", all(0, 0, 0))
	vendor("Switch backlight on")
	b.wait(t, "TV on again", func(d []byte) bool { return all(255, 0, 128)(d[:15]) })
	post("/api/test", map[string]bool{"on": true})
	b.wait(t, "side test", func(d []byte) bool {
		return len(d) == 30 && bytes.Equal(d[:6], []byte{255, 255, 255, 255, 0, 0}) && bytes.Equal(d[15:18], []byte{0, 0, 255})
	})
	post("/api/test", map[string]bool{"on": false})
	c.On = false
	post("/api/config", c)
	b.wait(t, "off", all(0, 0, 0))
	time.Sleep(150 * time.Millisecond)
	b.mu.Lock()
	idle := b.frames
	b.mu.Unlock()
	time.Sleep(300 * time.Millisecond)
	b.mu.Lock()
	if b.frames != idle || b.bad != 0 {
		t.Errorf("off must stop sending: %d -> %d, bad %d", idle, b.frames, b.bad)
	}
	b.limit = 5
	b.mu.Unlock()
	c.On = true
	post("/api/config", c)
	for end := time.Now().Add(3 * time.Second); !strings.Contains(e.state().Board, "refuses"); time.Sleep(20 * time.Millisecond) {
		if time.Now().After(end) {
			t.Fatal("old firmware must be reported: ", e.state().Board)
		}
	}

	c.Brightness = 0
	if code := post("/api/config", c); code != 400 {
		t.Error("invalid settings accepted", code)
	}
	for name, change := range map[string]func(*http.Request){
		// Cross-site requests are rejected even from a foreign host; LAN
		// devices with no Origin header (browser same-origin GET, curl,
		// the TV itself) stay allowed.
		"foreign origin":   func(r *http.Request) { r.Header.Set("Origin", "http://example.com") },
		"origin from host": func(r *http.Request) { r.Header.Set("Origin", "http://example.com"); r.Host = "example.com:8871" },
		"form post":        func(r *http.Request) { r.Header.Set("Content-Type", "text/plain") },
		"origin host mismatch": func(r *http.Request) {
			r.Header.Set("Origin", "http://"+strings.Split(server.URL, "://")[1])
			r.Host = "example.com:8871"
		},
	} {
		r, _ := http.NewRequest("POST", server.URL+"/api/test", strings.NewReader(`{"on":true}`))
		r.Header.Set("Content-Type", "application/json")
		change(r)
		res, err := http.DefaultClient.Do(r)
		if err != nil {
			t.Fatal(err)
		}
		res.Body.Close()
		if res.StatusCode < 400 {
			t.Errorf("%s accepted: %d", name, res.StatusCode)
		}
	}
	b.mu.Lock()
	b.limit = 300
	b.mu.Unlock()
	cancel()
	wg.Wait()
	b.wait(t, "dark after shutdown", all(0, 0, 0))
}

func TestPowerFollowsTheVendorLog(t *testing.T) {
	path := filepath.Join(t.TempDir(), "log.txt")
	on, off := "x powerdevicefunctions.cpp:157:startDevice(): Switch backlight on\n", "x powerdevicefunctions.cpp:198:stopDevice(): Switch backlight off\n"
	add := func(s string) {
		f, _ := os.OpenFile(path, os.O_CREATE|os.O_APPEND|os.O_WRONLY, 0o600)
		f.WriteString(s)
		f.Close()
	}
	os.WriteFile(path+".1", []byte(on+off), 0o600) // switched off before the service started
	e := newEngine(filepath.Join(t.TempDir(), "c"), nil, func() string { return "" })
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan struct{})
	go func() { e.power(ctx, path); close(done) }()
	defer func() { cancel(); <-done }()
	want := func(what string, off bool) {
		t.Helper()
		for i := 0; i < 100; i++ {
			e.mu.Lock()
			got := e.screenOff
			e.mu.Unlock()
			if got == off {
				return
			}
			time.Sleep(10 * time.Millisecond)
		}
		t.Fatal(what)
	}
	want("state from the rotated file", true)
	add("noise\n" + on)
	want("log appears", false)
	add(off[:30])
	time.Sleep(150 * time.Millisecond)
	add(off[30:])
	want("line written in two parts", true)
	add(on)
	want("on", false)
	add(off)
	os.Rename(path, path+".1")
	add("new file\n")
	want("last line before a rotation", true)
	add(on)
	want("after a rotation", false)
	add(off)
	want("off", true)
	os.WriteFile(path, []byte(on), 0o600)
	want("truncated in place", false)
	add("other.cpp: Switch backlight off\n")
	time.Sleep(250 * time.Millisecond)
	want("lines from elsewhere are ignored", false)
}

func TestWLEDOutput(t *testing.T) {
	conn, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Skip("no UDP loopback:", err)
	}
	defer conn.Close()
	port := conn.LocalAddr().(*net.UDPAddr).Port

	dir := t.TempDir()
	c := defaults()
	c.Output, c.WLEDIP, c.WLEDPort = "wled", "127.0.0.1", port
	c.Mode, c.Color, c.Brightness = "color", "#00ff00", 100
	c.Sides = [4]side{{2, true}, {0, true}, {0, true}, {0, true}}
	if err := c.save(filepath.Join(dir, "config.json")); err != nil {
		t.Fatal(err)
	}
	e := newEngine(filepath.Join(dir, "config.json"), nil, nil)
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	done := make(chan struct{})
	go func() { e.output(ctx); close(done) }()

	packet := make([]byte, 2+3*2)
	conn.SetReadDeadline(time.Now().Add(4 * time.Second))
	if _, err := conn.Read(packet); err != nil {
		t.Fatal("no DRGB packet arrived:", err)
	}
	if packet[0] != 2 || packet[1] != wledTimeout {
		t.Errorf("header %v, want DRGB with timeout %d", packet[:2], wledTimeout)
	}
	if want := []byte{0, 255, 0, 0, 255, 0}; !bytes.Equal(packet[2:], want) {
		t.Errorf("colours %v, want %v", packet[2:], want)
	}
	for end := time.Now().Add(3 * time.Second); !strings.Contains(e.state().Board, "WLED at 127.0.0.1"); time.Sleep(10 * time.Millisecond) {
		if time.Now().After(end) {
			t.Fatal("status:", e.state().Board)
		}
	}
	// A changed address must reopen the output, and stopping must close it.
	c.WLEDPort = port + 1
	if err := e.set(c); err != nil {
		t.Fatal(err)
	}
	cancel()
	<-done
	if e.lights != nil {
		t.Error("the output must be closed after shutdown")
	}
	c.Output = "wled"
	c.WLEDIP = "not-an-ip"
	if err := c.validate(); err == nil {
		t.Error("a bad WLED address must be refused")
	}
}
