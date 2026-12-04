package main

import (
	"encoding/json"
	"net/http/httptest"
	"os"
	"strings"
	"sync"
	"testing"
)

func retainedPreviewFixture(t *testing.T) *Bridge {
	t.Helper()
	b := NewBridge("", 0, nil, "", "", "")
	previewRegistry(t, b)
	b.nativePreviewEnabled = true
	b.nativePreviewReturnEnabled = true
	b.nativePreviewRetainedEnabled = true
	b.nativePreviewUsed = true
	b.nativePreviewSession = strings.Repeat("ab", 16)
	return b
}

func TestRetainedPreviewRequiresExplicitCapabilitiesAndInitialSuccess(t *testing.T) {
	for _, change := range []func(*Bridge){
		func(b *Bridge) { b.nativePreviewEnabled = false },
		func(b *Bridge) { b.nativePreviewReturnEnabled = false },
		func(b *Bridge) { b.nativePreviewRetainedEnabled = false },
		func(b *Bridge) { b.nativePreviewUsed = false },
		func(b *Bridge) { b.nativePreviewSession = "" },
	} {
		b := retainedPreviewFixture(t)
		change(b)
		if result := b.returnRetainedNativePreview(strings.Repeat("ab", 16)); result["ok"] != false || b.nativePreviewReturnUsed {
			t.Fatal("unprepared retained return consumed attempt", result)
		}
	}
	b := retainedPreviewFixture(t)
	b.nativePreviewUsed = false
	b.nativePreviewSession = ""
	if b.openNativePreview(strings.Repeat("ab", 16))["ok"] != false {
		t.Fatal("transport-free fixture unexpectedly launched")
	}
	if b.returnRetainedNativePreview(strings.Repeat("ab", 16))["ok"] != false || b.nativePreviewReturnUsed {
		t.Fatal("failed initial launch enabled retained return")
	}
}

func TestRetainedPreviewRequiresExactInitialNonceWithoutConsumingAttempt(t *testing.T) {
	b := retainedPreviewFixture(t)
	for _, nonce := range []string{"", strings.Repeat("cd", 16), strings.Repeat("AB", 16), strings.Repeat("g", 32), "http://127.0.0.1:18772/"} {
		if result := b.returnRetainedNativePreview(nonce); result["ok"] != false || b.nativePreviewReturnUsed {
			t.Fatal("invalid retained nonce consumed attempt", nonce, result)
		}
	}
	if b.returnNativePreview(b.nativePreviewSession)["ok"] != false || b.nativePreviewReturnUsed {
		t.Fatal("retained opt-in relaxed the existing fresh nonce endpoint")
	}
}

func TestRetainedPreviewPublishesSameFixedURLThroughExistingTransport(t *testing.T) {
	b, _, reader := transportBridge(t)
	b.nativePreviewEnabled = true
	b.nativePreviewReturnEnabled = true
	b.nativePreviewRetainedEnabled = true
	raw := previewRegistry(t, b)
	messages := make(chan map[string]any, 2)
	go func() {
		for i := 0; i < 2; i++ {
			_, packet, err := readPacket(reader)
			if err != nil {
				messages <- nil
				return
			}
			topic, body, err := parsePublish(0x30, packet)
			var payload map[string]any
			if err != nil || topic != "/remoteapp/tv/ui_service/test/actions/launchapp" || json.Unmarshal(body, &payload) != nil {
				messages <- nil
				return
			}
			messages <- payload
		}
	}()
	nonce := strings.Repeat("ab", 16)
	if b.openNativePreview(nonce)["ok"] != true || b.returnRetainedNativePreview(nonce)["ok"] != true {
		t.Fatal("initial/retained launch failed")
	}
	for i := 0; i < 2; i++ {
		payload := <-messages
		if payload["appId"] != "arcglass-launcher" || payload["url"] != "http://127.0.0.1:18772/"+nonce+"/" {
			t.Fatal("retained return changed identity or URL", payload)
		}
	}
	for _, result := range []map[string]any{b.returnRetainedNativePreview(nonce), b.returnNativePreview(strings.Repeat("cd", 16))} {
		if result["ok"] != false || !strings.Contains(toStr(result["error"]), "already used") {
			t.Fatal("retained return allowed an additional attempt", result)
		}
	}
	if after, err := os.ReadFile(b.registryPath); err != nil || string(after) != string(raw) {
		t.Fatal("retained return changed registry", err)
	}
}

func TestFreshAndRetainedReturnsShareOneConcurrentAttempt(t *testing.T) {
	b, _, reader := transportBridge(t)
	previewRegistry(t, b)
	b.nativePreviewEnabled = true
	b.nativePreviewReturnEnabled = true
	b.nativePreviewRetainedEnabled = true
	b.nativePreviewUsed = true
	b.nativePreviewSession = strings.Repeat("ab", 16)
	published := make(chan map[string]any, 1)
	go func() {
		_, packet, err := readPacket(reader)
		if err != nil {
			published <- nil
			return
		}
		_, body, err := parsePublish(0x30, packet)
		var payload map[string]any
		if err != nil || json.Unmarshal(body, &payload) != nil {
			published <- nil
			return
		}
		published <- payload
	}()
	var group sync.WaitGroup
	results := make(chan map[string]any, 2)
	for _, call := range []func() map[string]any{
		func() map[string]any { return b.returnNativePreview(strings.Repeat("cd", 16)) },
		func() map[string]any { return b.returnRetainedNativePreview(strings.Repeat("ab", 16)) },
	} {
		group.Add(1)
		go func(call func() map[string]any) { defer group.Done(); results <- call() }(call)
	}
	group.Wait()
	close(results)
	successes := 0
	for result := range results {
		if result["ok"] == true {
			successes++
		}
	}
	if successes != 1 || !b.nativePreviewReturnUsed || (<-published)["appId"] != "arcglass-launcher" {
		t.Fatal("fresh/retained returns did not share one attempt", successes)
	}
}

func TestRetainedReturnFailedSendCannotFallbackOrRetry(t *testing.T) {
	for _, retainedFirst := range []bool{false, true} {
		b := retainedPreviewFixture(t)
		call := func() map[string]any { return b.returnNativePreview(strings.Repeat("cd", 16)) }
		if retainedFirst {
			call = func() map[string]any { return b.returnRetainedNativePreview(b.nativePreviewSession) }
		}
		if result := call(); result["ok"] != false || !b.nativePreviewReturnUsed {
			t.Fatal("failed send did not consume attempt", result)
		}
		for _, result := range []map[string]any{b.returnRetainedNativePreview(b.nativePreviewSession), b.returnNativePreview(strings.Repeat("cd", 16))} {
			if result["ok"] != false || !strings.Contains(toStr(result["error"]), "already used") {
				t.Fatal("uncertain send permitted fallback/retry", result)
			}
		}
	}
}

func TestRetainedPreviewHTTPBoundaryAndDefaultDisabled(t *testing.T) {
	b := retainedPreviewFixture(t)
	b.nativePreviewRetainedEnabled = false
	h := NewHandler(b, "", []string{"http://127.0.0.1:18770"})
	for _, sample := range []struct {
		method, query, origin, content, peer, body string
		status                                     int
	}{
		{"GET", "", "http://127.0.0.1:18770", "application/json", "127.0.0.1:2000", "", 405},
		{"POST", "", "", "application/json", "127.0.0.1:2000", `{}`, 403},
		{"POST", "", "http://other", "application/json", "127.0.0.1:2000", `{}`, 403},
		{"POST", "", "http://127.0.0.1:18770", "application/json", "192.0.2.1:2000", `{}`, 403},
		{"POST", "?session=bad", "http://127.0.0.1:18770", "application/json", "127.0.0.1:2000", `{}`, 400},
		{"POST", "", "http://127.0.0.1:18770", "text/plain", "127.0.0.1:2000", `{}`, 400},
		{"POST", "", "http://127.0.0.1:18770", "application/json", "127.0.0.1:2000", `{"url":"http://other"}`, 400},
		{"POST", "", "http://127.0.0.1:18770", "application/json", "127.0.0.1:2000", `{} {}`, 400},
		{"POST", "", "http://127.0.0.1:18770", "application/json", "127.0.0.1:2000", strings.Repeat("x", 129), 400},
		{"POST", "", "http://127.0.0.1:18770", "application/json", "127.0.0.1:2000", `{"session":"` + strings.Repeat("ab", 16) + `"}`, 200},
	} {
		r := httptest.NewRequest(sample.method, "http://127.0.0.1:18770/api/native-preview-retained-return"+sample.query, strings.NewReader(sample.body))
		r.RemoteAddr = sample.peer
		r.Header.Set("Origin", sample.origin)
		r.Header.Set("Content-Type", sample.content)
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		if w.Code != sample.status {
			t.Fatal("HTTP boundary", sample, w.Code, w.Body.String())
		}
		if w.Code == 200 {
			var result map[string]any
			if json.Unmarshal(w.Body.Bytes(), &result) != nil || result["ok"] != false {
				t.Fatal("retained return not default disabled", w.Body.String())
			}
		}
		if b.nativePreviewReturnUsed {
			t.Fatal("HTTP refusal consumed return")
		}
	}
}

func TestRetainedPreviewCLIRequiresInitialReturnAndRestrictedApps(t *testing.T) {
	for _, sample := range []struct {
		initial, returning, retained bool
		apps                         int
		valid                        bool
	}{
		{false, false, false, 0, true},
		{true, false, false, 0, true},
		{true, true, false, 1, true},
		{true, true, true, 1, true},
		{true, true, true, 6, true},
		{false, false, true, 1, false},
		{true, false, true, 1, false},
		{false, true, true, 1, false},
		{true, true, true, 0, false},
	} {
		if err := validateNativePreviewOptions(sample.initial, sample.returning, sample.retained, sample.apps); (err == nil) != sample.valid {
			t.Fatal("CLI capabilities", sample, err)
		}
	}
}

func TestRetainedPreviewEnabledHTTPUsesExactInitialSession(t *testing.T) {
	b, _, reader := transportBridge(t)
	previewRegistry(t, b)
	b.nativePreviewEnabled = true
	b.nativePreviewReturnEnabled = true
	b.nativePreviewRetainedEnabled = true
	b.nativePreviewUsed = true
	b.nativePreviewSession = strings.Repeat("ab", 16)
	published := make(chan map[string]any, 1)
	go func() {
		_, packet, err := readPacket(reader)
		if err != nil {
			published <- nil
			return
		}
		_, body, err := parsePublish(0x30, packet)
		var payload map[string]any
		if err != nil || json.Unmarshal(body, &payload) != nil {
			published <- nil
			return
		}
		published <- payload
	}()
	h := NewHandler(b, "", []string{"http://127.0.0.1:18770"})
	r := httptest.NewRequest("POST", "http://127.0.0.1:18770/api/native-preview-retained-return", strings.NewReader(`{"session":"`+b.nativePreviewSession+`"}`))
	r.RemoteAddr = "127.0.0.1:2000"
	r.Header.Set("Origin", "http://127.0.0.1:18770")
	r.Header.Set("Content-Type", "application/json")
	w := httptest.NewRecorder()
	h.ServeHTTP(w, r)
	var result map[string]any
	if w.Code != 200 || json.Unmarshal(w.Body.Bytes(), &result) != nil || result["ok"] != true || result["status"] != "requested" {
		t.Fatal("retained HTTP request refused", w.Code, w.Body.String())
	}
	if payload := <-published; payload["url"] != "http://127.0.0.1:18772/"+b.nativePreviewSession+"/" {
		t.Fatal("retained HTTP route used a fresh or foreign URL", payload)
	}
}
