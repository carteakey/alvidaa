/* Default-off, exact-Q0721 stock-controller lifecycle evidence observer.
 * Source boundary: _V_SDK_.biz.apmMessage is fed by guiService's native
 * appEventMessage callback; its on/off API is used by stock APC itself.
 * A native lastsource/launcher/206 intent is combined with the ORIGINAL
 * Launcher's highest SDK MAIN_CONTENT focus. Neither fact alone grants input.
 * No app dispatch, settings writes, native registration, key ACK or grants.
 * Runtime event delivery/order still requires a bounded physical TV test.
 */
(function (root) {
  "use strict";
  var LIFETIME_MS = 60000, MAX_NATIVE_EVENTS = 128, MAX_EXCURSIONS = 8;
  var APPS = ["2568", "sidee_nuvio_linux", "3", "351", "1", "2256"];
  var STR_EVENTS = ["o2n://sdk/str-suspending", "o2n://sdk/str-suspend", "o2n://sdk/str-resuming"];
  function label(value) { return typeof value === "string" && /^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/.test(value); }
  function create(biz, sdk, options) {
    options = options || {};
    var bus = biz && biz.apmMessage, focus = sdk && sdk.focus, router = sdk && sdk.router, message = sdk && sdk.message;
    var owner = options.owner, keys = sdk && sdk.key && sdk.key.KEYMAP;
    var configured = options.enabled === true && label(options.trialId) && typeof options.document === "string" &&
      /^[a-f0-9]{32}$/.test(options.document) && owner && typeof owner === "object" &&
      bus && bus.MESSAGE_NAME && bus.MESSAGE_NAME.APM === "apm" && bus.MESSAGE_NAME.BROWSER === "browser" &&
      bus.MESSAGE_NAME.NATIVEAPP === "nativeAPP" && typeof bus.on === "function" && typeof bus.off === "function" &&
      focus && typeof focus.getFocusVue === "function" && typeof focus.getFocusEl === "function" &&
      typeof focus.addAfterHook === "function" && typeof focus.removeAfterHook === "function" &&
      message && typeof message.on === "function" && typeof message.off === "function" &&
      router && typeof router.isCurrentPathEqualTo === "function" && keys &&
      typeof options.onProof === "function" && typeof root.setTimeout === "function" && typeof root.clearTimeout === "function" &&
      root.document && root.document.body && typeof root.document.body.contains === "function";
    var enabled = !!configured, started = false, stopped = false, reason = configured ? "idle" : options.enabled === true ? "configuration-refused" : "disabled";
    var initialAt = null, lastAt = null, leaseTimer = null, detachTimer = null, dispatchDepth = 0;
    var nativeSequence = 0, proofSequence = 0, excursionCount = 0, current = null, records = [], attached = [];
    var hookName = "ArcGlassNativeLifecycle-" + (label(options.trialId) ? options.trialId : "disabled");
    function clock() {
      return typeof options.now === "function" ? options.now() : root.performance && typeof root.performance.now === "function" ? root.performance.now() : Date.now();
    }
    function snapshot() {
      return { enabled: enabled, started: started, stopped: stopped, reason: reason, nativeEvents: nativeSequence,
        proofs: proofSequence, excursions: excursionCount, phase: current ? current.phase : "idle",
        appId: current ? current.appId : null, excursionId: current ? current.excursionId : null };
    }
    function note(value) {
      reason = value;
      if (typeof options.onState === "function") { try { options.onState(snapshot()); } catch (_) {} }
    }
    function detach() {
      detachTimer = null;
      attached.forEach(function (entry) { try { entry.bus.off(entry.name, entry.fn); } catch (_) {} });
      attached = [];
      try { focus.removeAfterHook(hookName); } catch (_) {}
    }
    function stop(value) {
      if (stopped) return;
      stopped = true; current = null; records = [];
      if (leaseTimer != null) root.clearTimeout(leaseTimer); leaseTimer = null;
      // Both native message and focus buses iterate live collections. Revoke
      // evidence immediately, then avoid splicing a currently executing entry.
      if (dispatchDepth) { if (detachTimer == null) detachTimer = root.setTimeout(detach, 0); }
      else { if (detachTimer != null) root.clearTimeout(detachTimer); detach(); }
      note(value || "stopped");
    }
    function time() {
      if (!started || stopped) return false;
      var at;
      try { at = clock(); } catch (_) { stop("clock-invalid"); return false; }
      if (typeof at !== "number" || !isFinite(at) || at < lastAt) { stop("clock-invalid"); return false; }
      lastAt = at;
      if (at - initialAt >= LIFETIME_MS) { stop("expired"); return false; }
      return true;
    }
    function sourceRoute(query) {
      var q = query || {}, methods = sdk.apc && sdk.apc.CMDMETHOD;
      if (q.focusArea != null && q.focusArea !== "" && q.focusArea !== "heroBanner") return true;
      if (methods && methods.KEY_INPUT_START != null &&
          (String(q.startLauncherFrom) === String(methods.KEY_INPUT_START) || String(q.from) === String(methods.KEY_INPUT_START))) return true;
      return [keys.SOURCE, keys.KEYPAD_INPUT, keys.ALLAPP].some(function (key) {
        return key != null && q.value != null && String(q.value) === String(key);
      });
    }
    function scope() {
      try {
        if (owner._inactive || owner._isDestroyed || root.document.visibilityState !== "visible") return "inactive";
        if (!owner.$refs || !owner.$refs.MAIN_CONTENT || !owner.$refs.SIDE_BAR ||
            typeof owner.homePageFocusArea !== "string" || typeof owner.isSideBarExpanded !== "boolean" ||
            typeof owner.showDialog !== "boolean" || typeof owner.isTypingNumber !== "boolean" ||
            typeof owner.appListEidtStatus !== "boolean" || !owner.$route || typeof owner.$route !== "object" ||
            !owner.$route.query || typeof owner.$route.query !== "object" || Array.isArray(owner.$route.query)) return "shape-refused";
        if (sourceRoute(owner.$route && owner.$route.query)) return "source";
        if (owner.isSideBarExpanded || owner.homePageFocusArea === "SIDE_BAR") return "sidebar";
        if (owner.showDialog || owner.isTypingNumber || owner.appListEidtStatus) return "dialog";
        if (!router.isCurrentPathEqualTo("/Launcher")) return "other-page";
        if (owner.homePageFocusArea !== "MAIN_CONTENT") return "unknown-focus";
        if (typeof options.focusScope === "function") {
          // Use the same captured SDK DOM/manager proof as input eligibility.
          // A higher manager selecting the same tile still refuses this scope.
          return options.focusScope(sdk, owner, owner.$refs.MAIN_CONTENT, root.document) === "main" ? "main" : "popup";
        }
        var currentFocus = focus.getFocusVue(), element = focus.getFocusEl();
        if (!currentFocus || !element || !root.document.body.contains(element)) return "missing-focus";
        for (var depth = 0; currentFocus && depth < 64; depth++, currentFocus = currentFocus.$parent) {
          if (currentFocus._inactive || currentFocus._isDestroyed) return "inactive-focus";
          if (currentFocus === owner.$refs.MAIN_CONTENT) return "main";
        }
        return "popup";
      } catch (_) { return "shape-refused"; }
    }
    function emit(kind, channel, status, eventSequence) {
      if (!time() || !current) return;
      var receipt = Object.freeze({ schema: 1, kind: kind, trialId: options.trialId, document: options.document,
        excursionId: current.excursionId, appId: current.appId, sequence: ++proofSequence,
        elapsedMs: Math.floor(lastAt - initialAt), nativeSequence: eventSequence, nativeChannel: channel,
        nativeType: kind === "app-observed" ? "AppStatus" : "lastsource", nativeStatus: status,
        departureSequence: current.departureSequence, homeIntentSequence: current.homeIntentSequence,
        sourceType: kind === "launcher-return" ? "launcher" : "", sourceId: kind === "launcher-return" ? "206" : "",
        focusArea: kind === "launcher-return" ? "MAIN_CONTENT" : "" });
      records.push(receipt);
      if (records.length > MAX_EXCURSIONS * 2) { stop("proof-budget"); return; }
      try { options.onProof(receipt); } catch (_) { stop("proof-callback-failed"); }
    }
    function refresh() {
      if (!time() || !current) return false;
      if (current.phase === "returned") {
        if (scope() !== "main") { current.phase = "denied"; current.homeIntentSequence = 0; note("home-evidence-revoked"); }
        return false;
      }
      if (current.phase !== "home-intent") return false;
      var value = scope();
      if (["source", "sidebar", "dialog", "popup", "shape-refused", "unknown-focus"].indexOf(value) >= 0) {
        current.phase = "denied"; current.homeIntentSequence = 0; note("scope-" + value); return false;
      }
      if (value !== "main") return false; // Native intent may precede route/focus restoration.
      current.phase = "returned"; note("launcher-candidate");
      emit("launcher-return", "apm", "launcher", current.homeIntentSequence);
      return true;
    }
    function nativeEvent(channel, event) {
      dispatchDepth++;
      try {
        if (!time() || !current || !event || typeof event !== "object" || Array.isArray(event)) return;
        var type, status, appId, sourceType, sourceId;
        try { type = event.type; status = event.status; appId = event.subAppId; sourceType = event.sourceType; sourceId = event.id; }
        catch (_) { current.phase = "denied"; note("native-shape-refused"); return; }
        if (typeof type !== "string") { current.phase = "denied"; note("native-shape-refused"); return; }
        if (type !== "AppStatus" && !(channel === "apm" && type === "lastsource")) return;
        if (++nativeSequence > MAX_NATIVE_EVENTS) { stop("native-event-budget"); return; }
        if (type === "lastsource") {
          if (sourceType !== "launcher" || sourceId !== "206") {
            current.phase = "denied"; current.homeIntentSequence = 0;
            note(["physical", "virtualSource", "ipChannel", "ottChannel", "vidaa-channels"].indexOf(sourceType) >= 0 ? "native-other-source" : "native-source-refused");
            return;
          }
          if (current.phase !== "departed" && current.phase !== "home-intent") { note("uncorrelated-home-intent"); return; }
          current.homeIntentSequence = nativeSequence; current.phase = "home-intent";
          note("native-home-intent"); refresh(); return;
        }
        if (typeof appId !== "string" || appId !== current.appId) {
          // An unrelated exit is not our return. A different or unidentified
          // native app starting invalidates this excursion rather than
          // borrowing the prior app ID from mutable APC readback.
          if (status === "readystart" || status === "started" || status === "resumed") {
            current.phase = "denied"; current.homeIntentSequence = 0; note("native-app-identity-refused");
          }
          return;
        }
        if (status === "readystart") { note("native-app-starting"); return; }
        if (status === "started" || status === "resumed") {
          if (current.phase !== "armed") return;
          current.phase = "departed"; current.departureSequence = nativeSequence;
          note("native-app-candidate"); emit("app-observed", channel, status, nativeSequence); return;
        }
        if (["paused", "stopped", "stop_timeout", "start_fail_timeout", "secureFailed", "start_ok_timeout", "duplicate_start"].indexOf(status) >= 0) {
          // Paused/stopped can retain an app or expose settings/physical input.
          // A timeout/duplicate is not positive native start evidence either.
          if (current.phase === "armed") { current.phase = "denied"; note("native-app-not-observed"); }
        } else { current.phase = "denied"; current.homeIntentSequence = 0; note("native-status-refused"); }
      } finally { dispatchDepth--; }
    }
    function start() {
      if (!enabled || stopped) return false;
      if (started) return true;
      try { initialAt = lastAt = clock(); } catch (_) { stop("clock-invalid"); return false; }
      if (typeof initialAt !== "number" || !isFinite(initialAt)) { stop("clock-invalid"); return false; }
      started = true;
      try {
        ["apm", "browser", "nativeAPP"].forEach(function (name) {
          var fn = function (event) { nativeEvent(name, event); };
          attached.push({ bus: bus, name: name, fn: fn }); bus.on(name, fn);
        });
        STR_EVENTS.forEach(function (name) {
          var fn = function () {
            dispatchDepth++;
            try { stop("standby"); } finally { dispatchDepth--; }
          };
          attached.push({ bus: message, name: name, fn: fn }); message.on(name, fn);
        });
        focus.addAfterHook({ name: hookName, priority: -1000, hook: function () { dispatchDepth++; try { refresh(); } finally { dispatchDepth--; } } });
        leaseTimer = root.setTimeout(function () { stop("expired"); }, LIFETIME_MS);
        note("observing"); return true;
      } catch (_) { stop("subscription-refused"); return false; }
    }
    function expectDeparture(binding) {
      if (!time() || !binding || typeof binding.excursionId !== "string" ||
          binding.excursionId !== options.trialId + ":" + String(excursionCount + 1) || APPS.indexOf(binding.appId) < 0 ||
          Object.keys(binding).length !== 2 || current && current.phase !== "returned" || scope() !== "main") return false;
      if (++excursionCount > MAX_EXCURSIONS) { stop("excursion-budget"); return false; }
      current = { excursionId: binding.excursionId, appId: binding.appId, phase: "armed", departureSequence: 0, homeIntentSequence: 0 };
      records = []; note("armed"); return true;
    }
    function verifyReceipt(receipt, kind, binding) {
      if (!time() || !current || records.indexOf(receipt) < 0 || receipt.kind !== kind) return false;
      if (current.phase === "denied") return false;
      if (kind === "launcher-return" && (current.phase !== "returned" || scope() !== "main")) {
        current.phase = "denied"; current.homeIntentSequence = 0; note("home-evidence-revoked"); return false;
      }
      if (!binding || binding.trialId !== options.trialId || binding.document !== options.document ||
          binding.excursionId !== current.excursionId || binding.appId !== current.appId) return false;
      return receipt.trialId === binding.trialId && receipt.document === binding.document &&
        receipt.excursionId === binding.excursionId && receipt.appId === binding.appId;
    }
    return { start: start, expectDeparture: expectDeparture, refresh: refresh, stop: stop, snapshot: snapshot, verifyReceipt: verifyReceipt };
  }
  if (typeof module !== "undefined" && module.exports) module.exports = create;
  else root.ArcGlassNativeLifecycle = { create: create };
}(typeof self !== "undefined" ? self : this));
