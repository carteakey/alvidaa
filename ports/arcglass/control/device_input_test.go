package main

import (
	"context"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestDeviceInputOnlyDeliversToCurrentWaitingDocument(t *testing.T) {
	ready := make(chan struct{}, 4)
	s := &deviceSite{docs: map[string]uint64{"current": 2, "old": 1}, active: 2,
		foreground: func() bool { return true }, event: func(string, any) { ready <- struct{}{} }}
	if s.requestSources() {
		t.Fatal("queued input without a listener")
	}
	request := func(id, origin string, ctx context.Context) *httptest.ResponseRecorder {
		r := httptest.NewRequest("POST", devicePageOrigin+"/device/input", strings.NewReader(`{"document":"`+id+`"}`)).WithContext(ctx)
		r.RemoteAddr = "127.0.0.1:45000"
		r.Header.Set("Origin", origin)
		r.Header.Set("Content-Type", "application/json")
		w := httptest.NewRecorder()
		s.ServeHTTP(w, r)
		return w
	}
	for _, tc := range []struct {
		id, origin string
		code       int
	}{{"old", devicePageOrigin, 409}, {"missing", devicePageOrigin, 409}, {"current", "https://example.org", 403}} {
		if w := request(tc.id, tc.origin, context.Background()); w.Code != tc.code {
			t.Fatalf("bad request accepted: %d", w.Code)
		}
	}
	result := make(chan *httptest.ResponseRecorder, 1)
	go func() { result <- request("current", devicePageOrigin, context.Background()) }()
	select {
	case <-ready:
	case <-time.After(time.Second):
		t.Fatal("listener did not register")
	}
	if !s.requestSources() {
		t.Fatal("current INPUT not delivered")
	}
	w := <-result
	if w.Code != 200 || w.Body.String() != `{"action":"sources"}` {
		t.Fatalf("unexpected action %d %s", w.Code, w.Body.String())
	}
	if s.requestSources() {
		t.Fatal("input retained after listener exited")
	}
	// A replacement document cannot receive an old document's queued action.
	go func() { result <- request("current", devicePageOrigin, context.Background()) }()
	<-ready
	s.mu.Lock()
	s.active = 3
	s.mu.Unlock()
	if s.requestSources() {
		t.Fatal("delivered to replaced document")
	}
	s.mu.Lock()
	s.inputWaiter <- true
	s.mu.Unlock()
	if w = <-result; w.Code != 409 {
		t.Fatal("replacement received stale action")
	}
	// Cancellation releases the only listener, allowing a later focus visit.
	s.mu.Lock()
	s.active = 2
	s.mu.Unlock()
	ctx, cancel := context.WithCancel(context.Background())
	go func() { result <- request("current", devicePageOrigin, ctx) }()
	<-ready
	cancel()
	<-result
	if s.requestSources() {
		t.Fatal("cancelled listener retained")
	}
}
