package main

import (
	"encoding/json"
	"net/http/httptest"
	"os"
	"strings"
	"sync"
	"testing"
)

func TestControlledNativeReturnIsDisabledWithoutInitialSuccessAndFreshNonce(t *testing.T) {
	b := NewBridge("", 0, nil, "", "", "")
	b.nativePreviewEnabled = true
	previewRegistry(t, b)
	session := strings.Repeat("ab", 16)
	for _, enabled := range []bool{false, true} {
		b.nativePreviewReturnEnabled = enabled
		if b.returnNativePreview(session)["ok"] != false || b.nativePreviewReturnUsed {
			t.Fatal("unprepared return")
		}
	}
	b.openNativePreview(session) // Failed transport consumes initial attempt.
	if b.returnNativePreview(strings.Repeat("cd", 16))["ok"] != false || b.nativePreviewReturnUsed {
		t.Fatal("failed initial send authorized return")
	}
}

func TestControlledNativeReturnIsOneSeparateAttemptOnSameTransport(t *testing.T) {
	b, _, reader := transportBridge(t)
	b.nativePreviewEnabled = true
	b.nativePreviewReturnEnabled = true
	raw := previewRegistry(t, b)
	received := make(chan map[string]any, 2)
	go func() {
		for i := 0; i < 2; i++ {
			_, p, e := readPacket(reader)
			if e != nil {
				received <- nil
				return
			}
			_, body, e := parsePublish(0x30, p)
			var m map[string]any
			if e != nil || json.Unmarshal(body, &m) != nil {
				received <- nil
				return
			}
			received <- m
		}
	}()
	initial := strings.Repeat("ab", 16)
	fresh := strings.Repeat("cd", 16)
	if b.openNativePreview(initial)["ok"] != true {
		t.Fatal("initial")
	}
	for _, invalid := range []string{initial, "", strings.Repeat("CD", 16), "http://127.0.0.1:18772/"} {
		if b.returnNativePreview(invalid)["ok"] != false || b.nativePreviewReturnUsed {
			t.Fatal("invalid return consumed", invalid)
		}
	}
	var wg sync.WaitGroup
	results := make(chan map[string]any, 2)
	for i := 0; i < 2; i++ {
		wg.Add(1)
		go func() { defer wg.Done(); results <- b.returnNativePreview(fresh) }()
	}
	wg.Wait()
	close(results)
	successes := 0
	for r := range results {
		if r["ok"] == true {
			successes++
		}
	}
	if successes != 1 {
		t.Fatal("duplicate controlled return", successes)
	}
	for _, session := range []string{initial, fresh} {
		m := <-received
		if m["appId"] != "arcglass-launcher" || m["url"] != "http://127.0.0.1:18772/"+session+"/" {
			t.Fatal(m)
		}
	}
	if b.openNativePreview(strings.Repeat("ef", 16))["ok"] != false {
		t.Fatal("initial attempt reset")
	}
	after, e := os.ReadFile(b.registryPath)
	if e != nil || string(after) != string(raw) {
		t.Fatal("registry changed")
	}
}

func TestControlledNativeReturnFailedSendCannotRetry(t *testing.T) {
	b := NewBridge("", 0, nil, "", "", "")
	b.nativePreviewEnabled = true
	b.nativePreviewReturnEnabled = true
	b.nativePreviewUsed = true
	b.nativePreviewSession = strings.Repeat("ab", 16)
	previewRegistry(t, b)
	for i := 0; i < 2; i++ {
		r := b.returnNativePreview(strings.Repeat("cd", 16))
		if r["ok"] != false || !b.nativePreviewReturnUsed {
			t.Fatal(r)
		}
		if i == 1 && !strings.Contains(toStr(r["error"]), "already used") {
			t.Fatal(r)
		}
	}
}

func TestControlledNativeReturnHTTPOriginMethodAndBodyBoundary(t *testing.T) {
	b := NewBridge("", 0, nil, "", "", "")
	h := NewHandler(b, "", []string{"http://127.0.0.1:18770"})
	for _, v := range []struct {
		method, origin, body string
		status               int
	}{{"GET", "http://127.0.0.1:18770", "", 405}, {"POST", "http://other", `{"session":"ab"}`, 403}, {"POST", "http://127.0.0.1:18770", `{"url":"http://other"}`, 400}, {"POST", "http://127.0.0.1:18770", `{"session":"` + strings.Repeat("ab", 16) + `"}`, 200}} {
		r := httptest.NewRequest(v.method, "http://127.0.0.1:18770/api/native-preview-return", strings.NewReader(v.body))
		r.RemoteAddr = "127.0.0.1:2000"
		r.Header.Set("Origin", v.origin)
		r.Header.Set("Content-Type", "application/json")
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		if w.Code != v.status {
			t.Fatal(w.Code, v)
		}
		if w.Code == 200 {
			var result map[string]any
			if json.Unmarshal(w.Body.Bytes(), &result) != nil || result["ok"] != false {
				t.Fatal(w.Body.String())
			}
		}
	}
}
