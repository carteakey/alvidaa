package main

import (
	"crypto/sha256"
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

func TestPanelReturnOnlyFromObservedYouTube(t *testing.T) {
	var route panelRoute
	route.observe("youtube")
	if route.permit("return") || !route.permit("open") || route.permit("open") || route.permit("return") {
		t.Fatal("unexpected initial route")
	}
	route.observe("arcglass")
	route.observe("stock")
	route.observe("youtube")
	if route.permit("return") {
		t.Fatal("captured a YouTube visit from stock")
	}
	for visit := 0; visit < 3; visit++ {
		route.observe("arcglass")
		route.observe("youtube")
		if !route.permit("return") {
			t.Fatal("lost a new ArcGlass excursion", visit)
		}
		route.observe("youtube")
		if route.permit("return") {
			t.Fatal("duplicate foreground notification rearmed HOME")
		}
	}
}
func TestPanelPairingPinsOriginalLockAndRefusesChangedMaterial(t *testing.T) {
	if runtime.GOOS != "linux" {
		t.Skip("descriptor-relative Linux path")
	}
	dir := credentialFixture(t)
	hash := sha256.New()
	for _, name := range []string{"tokens.json", "vidaa_cert.pem", "vidaa_key.pem"} {
		data, err := os.ReadFile(filepath.Join(dir, name))
		if err != nil {
			t.Fatal(err)
		}
		digest := sha256.Sum256(data)
		hash.Write(digest[:])
	}
	sum := fmt.Sprintf("%x", hash.Sum(nil))
	if store, _, _, err := panelPairing(dir, strings.Repeat("0", 64)); err == nil {
		store.Close()
		t.Fatal("accepted other pairing")
	}
	store, _, _, err := panelPairing(dir, sum)
	if err != nil {
		t.Fatal(err)
	}
	defer store.Close()
	if other, _, _, err := openPrivateCredentialStore(dir, nil); err == nil {
		other.Close()
		t.Fatal("paired session acquired twice")
	}
	moved := dir + "-moved"
	if err = os.Rename(dir, moved); err != nil {
		t.Fatal(err)
	}
	defer os.Rename(moved, dir)
	if _, err = store.Snapshot(); err != nil {
		t.Fatal("pinned directory was lost", err)
	}
}
