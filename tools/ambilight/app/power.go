package main

import (
	"bytes"
	"context"
	"io"
	"log"
	"os"
	"time"
)

// The TV keeps running for five minutes after the power key, and its sysfs
// backlight file never changes. The vendor log is the signal that does follow
// the panel: tvmain writes one of these when it switches the backlight.
var (
	powerSource  = []byte("powerdevicefunctions.cpp")
	backlightOff = []byte("Switch backlight off")
	backlightOn  = []byte("Switch backlight on")
)

func (e *engine) setScreen(off bool) {
	e.mu.Lock()
	defer e.mu.Unlock()
	if e.screenOff != off {
		e.screenOff = off
		log.Printf("TV screen off: %v", off)
	}
}

// logTail follows a log file across rotation and truncation.
type logTail struct {
	path string
	f    *os.File
	off  int64
	rest []byte
}

// read passes every complete new line to line.
func (t *logTail) read(line func([]byte)) {
	if t.f != nil {
		if st, err := t.f.Stat(); err == nil && st.Size() < t.off {
			t.off, t.rest = 0, nil
		}
		t.drain(line)
	}
	now, err := os.Stat(t.path)
	if err != nil {
		return
	}
	if t.f != nil {
		if st, err := t.f.Stat(); err == nil && os.SameFile(st, now) {
			return
		}
		t.drain(line) // lines written just before the rotation
		t.f.Close()
		t.f = nil
	}
	if f, err := os.Open(t.path); err == nil {
		t.f, t.off, t.rest = f, 0, nil
		t.drain(line)
	}
}

func (t *logTail) drain(line func([]byte)) {
	buf := make([]byte, 64<<10)
	for {
		n, err := t.f.ReadAt(buf, t.off)
		t.off += int64(n)
		t.rest = append(t.rest, buf[:n]...)
		for {
			i := bytes.IndexByte(t.rest, '\n')
			if i < 0 {
				break
			}
			line(t.rest[:i])
			t.rest = t.rest[i+1:]
		}
		if len(t.rest) > 64<<10 {
			t.rest = nil
		}
		if err != nil || n == 0 {
			if err != nil && err != io.EOF {
				log.Printf("power log: %v", err)
			}
			return
		}
	}
}

// power switches the lights off and on with the TV screen. The log gates the
// lights only on firmwares that log both backlight events: some only ever
// write "Switch backlight off" at boot and stay silent when the panel comes
// on, and there the log must be ignored — the missing picture already turns
// the strip black. Without a usable log the screen counts as on.
func (e *engine) power(ctx context.Context, path string) {
	off, seenOn := false, false
	line := func(l []byte) {
		if !bytes.Contains(l, powerSource) {
			return
		}
		if bytes.Contains(l, backlightOff) {
			off = true
		} else if bytes.Contains(l, backlightOn) {
			off, seenOn = false, true
		}
	}
	sync := func() {
		if seenOn {
			e.setScreen(off)
		}
	}
	// After a service restart the last switch may be in the rotated file.
	old := logTail{path: path + ".1"}
	old.read(line)
	if old.f != nil {
		old.f.Close()
	}
	t := logTail{path: path}
	for {
		t.read(line)
		sync()
		if !sleep(ctx, 100*time.Millisecond) {
			return
		}
	}
}
