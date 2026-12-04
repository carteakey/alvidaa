// Offline exact-model evidence catalogue. This module has no native transport.
// Caller names document vendor source; they are not callable adapter methods.
"use strict";

function immutable(value) {
  if (value && typeof value === "object") {
    Object.values(value).forEach(immutable);
    Object.freeze(value);
  }
  return value;
}

const model = "50A6Q";
const firmware = "V0000.09.61B.Q0721";
const sources = immutable({
  sdk: {
    path: "opt/pkgs/tv.vidaa.app.ui/hisenseUI/static/js/sdk.js",
    sha256: "4f276c6ea5b6a5fd7aae11d9e8872c1c619be1e723a2e5ee02fc7f54ae3d916d"
  },
  volume: {
    path: "opt/pkgs/tv.vidaa.app.ui/system-ui/apps/volume-bar/js/app.js",
    sha256: "8cf6d025614fdc66bf2b9639cefd1f9af711037d9c8f4ccb042875e6a8a2a9ad"
  },
  settings: {
    path: "opt/pkgs/tv.vidaa.app.ui/system-ui/apps/setting/js/app.js",
    sha256: "3045a66c35a920b923cb4efe334789bb43130149f5443e007e394a205b5430e6"
  }
});
const gates = [
  "verified-read-only-external-transport",
  "getter-errors-distinguished-from-fallback-zero",
  "current-support-and-context-availability",
  "typed-notifications-and-disconnection-invalidation",
  "validated-current-range-and-restrictions",
  "setter-errors-and-authoritative-readback",
  "persistence-and-concurrent-change-safe-reversal"
];
const audioContext = [
  "active-audio-outputs", "bluetooth-and-multi-output", "cec-arc-earc",
  "spdif-and-headphones", "kids-maximum-volume", "assistant-and-accessibility-tts"
];
const pictureContext = [
  "active-input", "sdr-hdr-dolby", "picture-and-game-mode",
  "model-and-oem-capabilities", "platform-and-parental-restrictions"
];

function mapped(id, type, callerNames, node, range, context, extra = {}) {
  return immutable({
    id, type, model, firmware, sourceStatus: "source-mapped",
    evidence: {kind: "static-source-observation", sources: [sources.sdk,
      context === audioContext ? sources.volume : sources.settings]},
    sourceObserved: {callerNames, node, range, rangeScope: "source-only", ...extra},
    runtimeSupport: "unknown", availability: "unknown", runtimeRange: null,
    readable: false, writable: false, watchable: false,
    transport: {status: "unavailable", reason: "No runtime settings provider is bound to this offline catalogue"},
    requiredContext: context, remainingGates: gates
  });
}

const entries = immutable([
  mapped("mainVolume", "integer", {
    getter: "biz.volume.getMainVolumeState().value", setter: "biz.volume.setMainVolume(value)"
  }, "kilby.sl2.i32.sound.main.volume", {minimum: 0, maximum: 100}, audioContext, {
    semantics: "Main volume only; not an aggregate of Bluetooth/ARC/current output volume",
    policy: "Stock volume action also applies output selection, kids limits, unmute and OSD policy"
  }),
  mapped("mainMute", "integer-enum", {
    getter: "biz.volume.getMainMuteState().value", setter: "biz.volume.setMainMute(0_or_1)"
  }, "kilby.sl2.i32.sound.main.mute", {values: [0, 1]}, audioContext, {
    policy: "Stock mute can delay mutation for accessibility speech; void return is not completion"
  }),
  mapped("brightness", "integer", {
    getter: "biz.picture.getBrightness().value", setter: "biz.picture.setBrightness(value)"
  }, "kilby.sl2.i32.video.brightness", {minimum: 0, maximum: 100}, pictureContext, {
    widgetId: "MenuTree_PIC_0810", policy: "Compiled widget has a contextual disabled predicate"
  }),
  mapped("contrast", "integer", {
    getter: "biz.picture.getPQContrast().value", setter: "biz.picture.setPQContrast(value)"
  }, "kilby.sl2.i32.video.contrast", {minimum: 0, maximum: 100}, pictureContext, {
    widgetId: "MenuTree_PIC_0811", policy: "Compiled disabled predicate includes HERTZ_180 and another contextual condition"
  }),
  mapped("backlight", "integer", {
    getter: "biz.picture.getBacklight().value", setter: "biz.picture.setBacklight(value)"
  }, "kilby.sl2.i32.video.backlight", {
    minimum: 0, maximum: null, observedUiMaxima: [7, 10, 100], modelDependentScaling: true
  }, pictureContext, {
    widgetId: "MenuTree_PIC_0805", policy: "Actual range/scaling and HDR/Dolby availability remain unverified"
  }),
  {
    id: "currentOutputVolume", type: "unknown", model, firmware,
    sourceStatus: "unmapped", evidence: {kind: "no-verified-aggregate-contract"},
    sourceObserved: null, runtimeSupport: "unknown", availability: "unknown", runtimeRange: null,
    readable: false, writable: false, watchable: false,
    transport: {status: "unavailable", reason: "Main volume does not establish current-output volume semantics"},
    requiredContext: audioContext, remainingGates: gates
  }
]);
const catalogue = new Map(entries.map(entry => [entry.id, entry]));

function describe(id) {
  return typeof id === "string" ? catalogue.get(id) || null : null;
}
function list() { return entries; }
function read(id) {
  const capability = describe(id);
  const code = !capability ? "UNKNOWN_CONTROL" :
    capability.sourceStatus === "unmapped" ? "UNMAPPED_CONTROL" : "TRANSPORT_UNAVAILABLE";
  // A failed/unavailable read never manufactures a zero or cached value.
  return immutable({
    ok: false, id: typeof id === "string" ? id : null, status: "unavailable",
    error: {code, message: capability ? capability.transport.reason : "Unknown control"}
  });
}

module.exports = Object.freeze({model, firmware, describe, list, read});
