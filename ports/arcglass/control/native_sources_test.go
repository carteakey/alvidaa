package main

import (
	"bytes"
	"encoding/binary"
	"net/http"
	"net/http/httptest"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

func sourceFixture() []map[string]any {
	return []map[string]any{
		{"id": "HDMI3", "name": "Téléviseur — 東京", "signalKnown": true, "signal": false, "activeKnown": true, "active": true},
		{"id": "TV", "name": "TV Channels", "signalKnown": false, "signal": false, "activeKnown": false, "active": false},
	}
}
func TestNativeSourcesCodecAndCConsumer(t *testing.T) {
	data, err := encodeNativeSources(0xfedcba9876543210, sourceFixture())
	if err != nil {
		t.Fatal(err)
	}
	if len(data) != 480 || string(data[:4]) != "AGS1" || binary.BigEndian.Uint64(data[8:]) != 0xfedcba9876543210 || data[24+225] != 27 || data[24+228+224] != 5 {
		t.Fatal("bad encoding")
	}
	dir := t.TempDir()
	src := filepath.Join(dir, "consume.c")
	binaryPath := filepath.Join(dir, "consume")
	code := `#include "source-catalog.h"
#include <stdio.h>
#include <string.h>
int main(void){unsigned char data[AG_HOME_SOURCE_WIRE_MAX+1];size_t n=fread(data,1,sizeof(data),stdin);ag_home_source_catalog c;if(!ag_home_source_catalog_decode(data,n,&c))return 1;return c.revision!=UINT64_C(0xfedcba9876543210)||c.count!=2||strcmp(c.items[0].id,"HDMI3")||strcmp(c.items[0].name,"Téléviseur — 東京")||c.items[0].signal||!c.items[0].active||c.items[1].kind!=AG_HOME_SOURCE_CHANNELS;}`
	if err = os.WriteFile(src, []byte(code), 0600); err != nil {
		t.Fatal(err)
	}
	compile := exec.Command("cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I../native/home", "-I../native/platform", src, "../native/home/source-catalog.c", "../native/home/source-picker.c", "../native/home/actions.c", "../native/platform/control-message.c", "../native/platform/native-key-symbols.c", "-o", binaryPath)
	if out, err := compile.CombinedOutput(); err != nil {
		t.Fatal(err, string(out))
	}
	run := exec.Command(binaryPath)
	run.Stdin = bytes.NewReader(data)
	if out, err := run.CombinedOutput(); err != nil {
		t.Fatal(err, string(out))
	}
}
func TestNativeSourcesRejectMalformedMetadata(t *testing.T) {
	for _, mode := range []string{"duplicate", "label", "utf8", "flag", "id", "long"} {
		sources := sourceFixture()
		switch mode {
		case "duplicate":
			sources[1]["id"] = "HDMI3"
		case "label":
			sources[0]["name"] = "x\ny"
		case "utf8":
			sources[0]["name"] = string([]byte{255})
		case "flag":
			sources[0]["signalKnown"] = false
			sources[0]["signal"] = true
		case "id":
			sources[0]["id"] = "Xbox 🎮"
		case "long":
			sources[0]["name"] = strings.Repeat("x", 128)
		}
		if _, err := encodeNativeSources(1, sources); err == nil {
			t.Fatal("accepted", mode)
		}
	}
	if _, err := encodeNativeSources(0, nil); err == nil {
		t.Fatal("zero revision")
	}
}
func TestNativeSourcesHTTPReadOnlyAndBounded(t *testing.T) {
	b, _, reader := transportBridge(t)
	h := NewHandler(b, t.TempDir(), []string{"http://localhost"})
	for _, tc := range []struct {
		method, path string
		status       int
	}{{"POST", "/api/native-sources?revision=1", 405}, {"GET", "/api/native-sources?revision=0", 400}, {"GET", "/api/native-sources?revision=1&revision=2", 400}, {"GET", "/api/native-sources?revision=1&extra=x", 400}} {
		r := httptest.NewRequest(tc.method, "http://localhost"+tc.path, nil)
		r.RemoteAddr = "127.0.0.1:3000"
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		if w.Code != tc.status {
			t.Fatal(w.Code, w.Body.String())
		}
	}
	requested := make(chan string, 1)
	go func() {
		_, p, e := readPacket(reader)
		if e != nil {
			requested <- "error"
			return
		}
		topic, _, e := parsePublish(0x30, p)
		if e != nil {
			requested <- "error"
			return
		}
		b.onMessage("/x/sourcelist", []byte(`[{"sourceid":"HDMI3","sourcename":"HDMI3","displayname":"HDMI 3","displayname2":"Xbox","has_signal":"0","is_signal":"1"}]`))
		requested <- topic
	}()
	r := httptest.NewRequest(http.MethodGet, "http://localhost/api/native-sources?revision=18446744073709551615", nil)
	r.RemoteAddr = "127.0.0.1:3000"
	w := httptest.NewRecorder()
	h.ServeHTTP(w, r)
	if w.Code != 200 || w.Header().Get("Content-Type") != "application/octet-stream" || w.Header().Get("Cache-Control") != "no-store" || binary.BigEndian.Uint64(w.Body.Bytes()[8:]) != ^uint64(0) {
		t.Fatal(w.Code, w.Body.String())
	}
	item := w.Body.Bytes()[24 : 24+228]
	if string(bytes.TrimRight(item[:96], "\x00")) != "HDMI3" || string(bytes.TrimRight(item[96:224], "\x00")) != "Xbox" {
		t.Fatal("native catalog lost the HDMI identity or its device label")
	}
	topic := <-requested
	if !strings.HasSuffix(topic, "/actions/sourcelist") {
		t.Fatal("unexpected operation", topic)
	}
}

func TestNativeSourcesDeviceNamesAndPortOverrides(t *testing.T) {
	config := filepath.Join(t.TempDir(), "config.json")
	if err := os.WriteFile(config, []byte(`{"inputs":{"hdmi2":{"name":"Games"}}}`), 0600); err != nil {
		t.Fatal(err)
	}
	b := NewBridge("", 0, nil, "", "", config)
	for _, tc := range []struct {
		id, port, want string
		device         any
	}{
		{"HDMI1", "HDMI 1", "Console du salon", " Console du salon "},
		{"HDMI2", "HDMI 2", "Games", "Console"},
		{"HDMI3", "HDMI 3", "HDMI 3", "  "},
		{"HDMI3", "HDMI 3", "HDMI 3", "bad\x00name"},
		{"HDMI3", "HDMI 3", "HDMI 3", strings.Repeat("x", 128)},
		{"HDMI3", "HDMI 3", "HDMI 3", nil},
		{"AV", "AV", "AV", "Unexpected device"},
	} {
		raw := map[string]any{"sourceid": tc.id, "sourcename": tc.id, "displayname": tc.port, "displayname2": tc.device}
		row := b.presentSources([]map[string]any{raw})[0]
		if row["id"] != tc.id || row["name"] != tc.want || raw["displayname"] != tc.port || raw["sourceid"] != tc.id {
			t.Errorf("%s device %v: got row %v and source %v", tc.id, tc.device, row, raw)
		}
	}
}
func TestNativeSourcesRefusesBusyAndNeverRestampsCachedList(t *testing.T) {
	b, _, reader := transportBridge(t)
	b.sources = []map[string]any{{"sourceid": "HDMI1", "sourcename": "Old cached name"}}
	h := NewHandler(b, t.TempDir(), nil)
	request := func() *httptest.ResponseRecorder {
		r := httptest.NewRequest("GET", "http://localhost/api/native-sources?revision=2", nil)
		r.RemoteAddr = "127.0.0.1:3000"
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		return w
	}
	b.askMu.Lock()
	w := request()
	b.askMu.Unlock()
	if w.Code != 503 {
		t.Fatal("occupied slot accepted", w.Code)
	}
	read := make(chan struct{})
	go func() { _, _, _ = readPacket(reader); close(read) }()
	w = request()
	<-read
	if w.Code != 503 {
		t.Fatal("cached source list was stamped as new", w.Code)
	}
}
