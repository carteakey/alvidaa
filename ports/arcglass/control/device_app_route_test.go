package main

import (
	"encoding/json"
	"fmt"
	"testing"
	"time"
)

func TestDeviceHomeFollowsInstalledAppsAcrossEntryPoints(t *testing.T) {
	installed := map[string]bool{"2568": true, "sidee_nuvio_linux": true, "1": true, "351": true, "2256": true, "new-app": true}
	for _, tc := range []struct{ state, raw, front string }{
		{"app", "3", "youtube"}, {"app", "\"3\"", "youtube"}, {"app", "\"arcglass-launcher\"", "arcglass"},
		{"app", "2568", "app:2568"}, {"app", "\"sidee_nuvio_linux\"", "app:sidee_nuvio_linux"},
		{"app", "1", "app:1"}, {"app", "\"351\"", "app:351"}, {"app", "\"2256\"", "app:2256"},
		{"app", "\"new-app\"", "app:new-app"}, {"app", "\"vendor-menu\"", "other"}, {"app", "{}", "other"},
		{"app", "null", "other"}, {"app", "1.5", "other"}, {"settings", "3", "other"}, {"source", "1", "other"},
		{"remote_launcher", "3", "stock"}, {"standby", "1", "other"},
	} {
		if got := (tvForeground{tc.state, json.RawMessage(tc.raw)}).screen(installed); got != tc.front {
			t.Errorf("%s/%s got %s, want %s", tc.state, tc.raw, got, tc.front)
		}
	}
	r := panelRoute{allApps: true}
	r.observe("app:2568")
	if r.armed {
		t.Fatal("claimed an app before the launcher was selected")
	}
	r.opened = true
	for _, front := range []string{"stock", "app:2568", "app:sidee_nuvio_linux", "app:1", "app:351", "app:2256", "app:new-app", "arcglass", "stock", "other", "youtube"} {
		r.observe(front)
		cmd := fmt.Sprintf("return %d", r.visit)
		if r.armed != externalApp(front) || r.permit("return") || r.permit(fmt.Sprintf("return %d", r.visit-1)) {
			t.Fatalf("%s armed improperly or accepted a stale press", front)
		}
		if r.permit(cmd) != externalApp(front) {
			t.Fatalf("%s lost its HOME decision", front)
		}
		r.observe(front)
		if r.permit(cmd) {
			t.Fatalf("%s reopened twice", front)
		}
	}
}

func TestYouTubeBackRequiresAnActualExitAndMatchingVisit(t *testing.T) {
	start := time.Unix(10, 0)
	begin := func() panelRoute {
		r := panelRoute{opened: true, allApps: true}
		r.observeAt("arcglass", start)
		r.observeAt("youtube", start)
		return r
	}
	r := begin()
	if r.back(r.visit, start) || r.observeAt("youtube", start.Add(time.Second)) || !r.armed {
		t.Fatal("BACK stole in-app navigation")
	}
	r.back(r.visit, start.Add(2*time.Second))
	if !r.observeAt("stock", start.Add(5*time.Second)) || r.observeAt("stock", start.Add(6*time.Second)) || r.back(r.visit-1, start.Add(5*time.Second)) {
		t.Fatal("wrong number of returns on a direct exit")
	}
	r = begin()
	v := r.visit
	if r.observeAt("stock", start) || !r.back(v, start.Add(10*time.Millisecond)) || r.back(v, start.Add(11*time.Millisecond)) {
		t.Fatal("out-of-order exit signal was not one-shot")
	}
	r = begin()
	v = r.visit
	r.observeAt("stock", start)
	if r.back(v, start.Add(time.Second)) {
		t.Fatal("late BACK redirected explicit stock Home")
	}
	r = begin()
	r.back(r.visit, start)
	if r.observeAt("stock", start.Add(youtubeExitWindow+time.Second)) {
		t.Fatal("expired BACK redirected stock")
	}
	for _, other := range []string{"arcglass", "app:1", "other"} {
		r = begin()
		v = r.visit
		r.back(v, start)
		r.observeAt(other, start)
		if r.observeAt("stock", start) || r.back(v, start) {
			t.Fatal("intervening foreground retained a BACK intent", other)
		}
	}
	r = begin()
	r.back(r.visit, start)
	if !r.permit(fmt.Sprintf("return %d", r.visit)) || r.observeAt("stock", start) {
		t.Fatal("physical HOME and BACK both claimed the same exit")
	}
}
