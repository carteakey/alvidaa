package main

import (
	"encoding/hex"
	"fmt"
	"strings"
)

// One explicit finite preview launch through the already-owned MQTT session.
// No generic URL, new paired client, registry write or native focus API.
// Disabled by default. A failed send consumes the attempt: it may have reached
// the platform, so the caller must not turn an uncertain result into a retry.
func (b *Bridge) openNativePreview(session string) map[string]any {
	return b.openNativePreviewAttempt(session, previewInitial)
}

// Explicit operator-controlled residency diagnostic only. It does not infer
// BACK/HOME, app exit, last source, foreground ownership or native focus.
func (b *Bridge) returnNativePreview(session string) map[string]any {
	return b.openNativePreviewAttempt(session, previewFreshReturn)
}

// Reuses the initial loopback input-host URL for an explicitly opted-in finite
// retention diagnostic. This authorizes one app-launch request only: neither
// successful publication nor URL reuse establishes document retention or focus.
func (b *Bridge) returnRetainedNativePreview(session string) map[string]any {
	return b.openNativePreviewAttempt(session, previewRetainedReturn)
}

type previewAttempt uint8

const (
	previewInitial previewAttempt = iota
	previewFreshReturn
	previewRetainedReturn
)

func validateNativePreviewOptions(initial, returning, retained bool, appCount int) error {
	if returning && (!initial || appCount == 0) {
		return fmt.Errorf("controlled preview return requires explicit initial preview and app restriction")
	}
	if retained && (!initial || !returning || appCount == 0) {
		return fmt.Errorf("retained input host requires explicit initial preview, controlled return and app restriction")
	}
	return nil
}

func (b *Bridge) openNativePreviewAttempt(session string, attempt previewAttempt) map[string]any {
	returning := attempt != previewInitial
	b.previewMu.Lock()
	defer b.previewMu.Unlock()
	if !b.nativePreviewEnabled {
		return commandError(fmt.Errorf("native preview launch disabled"))
	}
	if len(session) != 32 || strings.ToLower(session) != session {
		return commandError(fmt.Errorf("invalid preview session"))
	}
	if _, err := hex.DecodeString(session); err != nil {
		return commandError(fmt.Errorf("invalid preview session"))
	}
	if _, err := b.registeredHomeURL(); err != nil {
		return commandError(err)
	}
	if returning {
		if !b.nativePreviewReturnEnabled || !b.nativePreviewUsed || b.nativePreviewSession == "" {
			return commandError(fmt.Errorf("controlled preview return disabled or initial launch unavailable"))
		}
		if attempt == previewRetainedReturn {
			if !b.nativePreviewRetainedEnabled {
				return commandError(fmt.Errorf("retained input host return disabled"))
			}
			if session != b.nativePreviewSession {
				return commandError(fmt.Errorf("retained return requires the initial session"))
			}
		} else if session == b.nativePreviewSession {
			return commandError(fmt.Errorf("controlled return requires a fresh session"))
		}
		if b.nativePreviewReturnUsed {
			return commandError(fmt.Errorf("controlled return attempt already used"))
		}
		b.nativePreviewReturnUsed = true
	} else {
		if b.nativePreviewUsed {
			return commandError(fmt.Errorf("preview launch attempt already used"))
		}
		b.nativePreviewUsed = true
	}
	app := map[string]any{"appId": "arcglass-launcher", "name": "ArcGlass", "url": "http://127.0.0.1:18772/" + session + "/", "urlType": "1", "storeType": "custom"}
	b.hub.Broadcast(map[string]any{"t": "intent", "kind": "launch", "appId": "arcglass-launcher"})
	if err := b.call("ui_service", "launchapp", app); err != nil {
		return commandError(err)
	}
	if !returning {
		b.nativePreviewSession = session
	}
	return map[string]any{"ok": true, "status": "requested", "appId": "arcglass-launcher"}
}
