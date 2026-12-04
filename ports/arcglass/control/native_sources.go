package main

// Own bounded read-only catalog codec. It does not expose setters, interpret
// observed active-input state as focus, or create another paired connection.
import (
	"context"
	"encoding/binary"
	"fmt"
	"net/http"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"
)

func validSourceLabel(s string) bool {
	if s == "" || len(s) > 127 || !utf8.ValidString(s) {
		return false
	}
	for _, r := range s {
		if r < 32 || r >= 127 && r <= 159 || r == 0x2028 || r == 0x2029 {
			return false
		}
	}
	return true
}
func encodeNativeSources(revision uint64, sources []map[string]any) ([]byte, error) {
	if revision == 0 || len(sources) > 32 {
		return nil, fmt.Errorf("invalid source snapshot")
	}
	data := make([]byte, 24+228*len(sources))
	copy(data, "AGS1")
	binary.BigEndian.PutUint64(data[8:], revision)
	binary.BigEndian.PutUint32(data[16:], uint32(len(sources)))
	seen := map[string]bool{}
	for i, s := range sources {
		id := fmt.Sprint(s["id"])
		name, ok := s["name"].(string)
		if !ok || !validSourceLabel(name) || !validNativeCommand(NativeCommand{Opcode: nativeSwitchSource, Token: 1, Epoch: 1, Revision: revision, Target: id}) || seen[id] {
			return nil, fmt.Errorf("invalid source identity/label")
		}
		seen[id] = true
		p := data[24+i*228:]
		copy(p, id)
		copy(p[96:], name)
		switch {
		case id == "TV":
			p[224] = 5
		case strings.HasPrefix(id, "HDMI"):
			p[224] = 1
		case id == "AV":
			p[224] = 2
		case id == "AirPlay" || id == "AnyviewCast":
			p[224] = 3
		case id == "MusicSharing":
			p[224] = 4
		}
		p[225] = 1
		for n, key := range []string{"signalKnown", "signal", "activeKnown", "active"} {
			v, ok := s[key].(bool)
			if !ok {
				return nil, fmt.Errorf("invalid source flag")
			}
			if v {
				p[225] |= 1 << uint(n+1)
			}
		}
		if p[225]&4 != 0 && p[225]&2 == 0 || p[225]&16 != 0 && p[225]&8 == 0 {
			return nil, fmt.Errorf("inconsistent source flag")
		}
	}
	return data, nil
}
func (h *Handler) nativeSources(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "GET required", 405)
		return
	}
	query, err := strconv.ParseUint(r.URL.Query().Get("revision"), 10, 64)
	if err != nil || query == 0 || len(r.URL.Query()) != 1 || len(r.URL.Query()["revision"]) != 1 {
		http.Error(w, "one positive revision required", 400)
		return
	}
	sources, readErr := h.b.readNativeSources(r.Context())
	if readErr != nil {
		http.Error(w, "source list unavailable", 503)
		return
	}
	data, err := encodeNativeSources(query, sources)
	if err != nil {
		http.Error(w, "invalid source list", 503)
		return
	}
	w.Header().Set("Content-Type", "application/octet-stream")
	w.Header().Set("Content-Length", strconv.Itoa(len(data)))
	_, _ = w.Write(data)
}

// Do not stamp cached metadata with a new caller revision. This lane refuses
// an occupied discovery slot and accepts only a bounded post-request receipt.
// RemoteNow has no causal request ID; receipt is still observation, not focus.
func (b *Bridge) readNativeSources(ctx context.Context) ([]map[string]any, error) {
	if b.mc == nil || !b.mc.Connected() || ctx.Err() != nil || !b.askMu.TryLock() {
		return nil, fmt.Errorf("source transport busy/unavailable")
	}
	defer b.askMu.Unlock()
	b.drain()
	if err := b.call("ui_service", "sourcelist", nil); err != nil {
		return nil, err
	}
	timer := time.NewTimer(700 * time.Millisecond)
	defer timer.Stop()
	for {
		select {
		case <-ctx.Done():
			return nil, ctx.Err()
		case <-timer.C:
			return nil, fmt.Errorf("source receipt deadline")
		case msg := <-b.inbox:
			if msg.suffix != "sourcelist" {
				continue
			}
			raw, ok := msg.payload.([]any)
			if !ok {
				return nil, fmt.Errorf("invalid source reply")
			}
			list := toMapList(raw)
			if len(list) != len(raw) || !b.mc.Connected() {
				return nil, fmt.Errorf("invalid source receipt")
			}
			return b.presentSources(list), nil
		}
	}
}
