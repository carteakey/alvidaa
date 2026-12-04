/* Default-off embedded SDK input transport for the retained native renderer.
 * No rendering, app commands or focus grants. The independent owner grants
 * AGI1 epochs; this controller can only acknowledge them or revoke locally.
 */
(function (root) {
  "use strict";
  var KEY_NAMES = { LEFT: 37, UP: 38, RIGHT: 39, DOWN: 40, ENTER: 13, BACK: 8 };
  var LIFETIME_MS = 60000, BEAT_MS = 500, REQUEST_MS = 800, MAX_QUEUE = 16, MAX_REQUESTS = 180, MAX_KEYS = 300;
  var DIAGNOSTIC_REQUEST_MS = 2000;
  var STARTUP_REQUEST_MS = 3000, STARTUP_WINDOW_MS = 10000;
  var DIAGNOSTIC_REASONS = ["idle", "disabled", "configuration-refused", "stopped", "clock-reversal", "expired", "local-revoked",
    "response-refused", "bootstrap-refused", "epoch-refused", "http-refused", "response-json", "network-error", "request-timeout",
    "request-aborted", "request-failed", "queue-budget", "request-budget", "grant-stale", "system-key", "duplicate-down", "key-budget",
    "owner-changed", "clock-invalid", "lifecycle-unavailable", "document-hidden", "deactivated", "route-hidden", "route-unavailable",
    "pagehide", "destroyed", "suspended", "app-departure", "home-departure", "stock-home-departure", "stock-key", "stock-focus",
    "resume-focus-refused", "stock-route", "stock-sidebar", "stock-dialog", "stock-number", "stock-edit", "stock-homeKeyHandler",
    "stock-inputKeyHandler", "stock-changeHomeFocusArea", "stock-delegate-error", "style-contract-unavailable", "stock-style-changed",
    "unexpected-return-epoch", "explicit-stop", "other", "eligibility-inactive", "eligibility-stock-latched", "eligibility-shape",
    "eligibility-route", "eligibility-native-input", "eligibility-main-area", "eligibility-sidebar", "eligibility-dialog",
    "eligibility-number", "eligibility-edit", "eligibility-no-focus-vue", "eligibility-focus-outside-main",
    "eligibility-no-focus-element", "eligibility-detached-focus", "eligibility-read-error"];
  function focusScope(sdk, owner, boundary, doc) {
    function belongs(vm, ancestor) {
      for (var depth = 0; vm && depth < 64; depth++, vm = vm.$parent) {
        if (vm._inactive || vm._isDestroyed) return false;
        if (vm === ancestor) return true;
      }
      return false;
    }
    try {
      var focused = sdk.focus.getFocusVue();
      if (focused) {
        if (!belongs(focused, boundary)) return "eligibility-focus-outside-main";
        var selected = sdk.focus.getFocusEl();
        if (!selected) return "eligibility-no-focus-element";
        return doc.body.contains(selected) ? "main" : "eligibility-detached-focus";
      }
      // The captured SDK's _focus2El deliberately leaves focusVue null.
      // Its public Vue $focus facade reads that VM's own manager, while the
      // global SDK getters select the highest active focus stack. Require
      // both selections to agree AND the original owner manager to be active;
      // DOM containment alone would accept a higher popup using the same tile.
      if (focused !== null) return "eligibility-no-focus-vue";
      if (!owner || !boundary || !belongs(boundary, owner)) return "eligibility-focus-outside-main";
      var element = sdk.focus.getFocusEl(), root = owner.$el, region = boundary.$el;
      if (!element) return "eligibility-no-focus-element";
      if (!doc.body.contains(element)) return "eligibility-detached-focus";
      if (element.nodeType !== 1 || !root || !region || typeof root.contains !== "function" || typeof region.contains !== "function") return "eligibility-shape";
      var local = owner.$focus;
      if (owner.$isFocusActive !== true) return "eligibility-inactive";
      if (!local || typeof local.getFocusEl !== "function") return "eligibility-shape";
      if (local.getFocusEl() !== element) return "eligibility-focus-outside-main";
      if (!doc.body.contains(root) || !root.contains(element) || !region.contains(element)) return "eligibility-focus-outside-main";
      return "main";
    } catch (_) { return "eligibility-read-error"; }
  }
  function create(sdk, options) {
    options = options || {};
    var keys = sdk && sdk.key && sdk.key.KEYMAP || {};
    var beforeDown = sdk && sdk.key && sdk.key.beforeKeydownDispatch;
    var beforeUp = sdk && sdk.key && sdk.key.beforeKeyupDispatch;
    var doc = root.document;
    var url = typeof options.url === "string" ? options.url : "";
    var configured = options.enabled === true && /^http:\/\/127\.0\.0\.1:18772\/[a-f0-9]{32}\/$/.test(url) &&
      Object.keys(KEY_NAMES).every(function (name) { return keys[name] === KEY_NAMES[name]; }) &&
      beforeDown && beforeUp && typeof beforeDown.addEventListener === "function" && typeof beforeDown.removeEventListener === "function" &&
      typeof beforeUp.addEventListener === "function" && typeof beforeUp.removeEventListener === "function" &&
      sdk.router && typeof sdk.router.isCurrentPathEqualTo === "function" &&
      sdk.focus && typeof sdk.focus.getFocusVue === "function" && typeof sdk.focus.getFocusEl === "function" &&
      doc && doc.body && typeof doc.body.contains === "function" &&
      typeof doc.addEventListener === "function" && typeof doc.removeEventListener === "function" &&
      typeof root.addEventListener === "function" && typeof root.removeEventListener === "function" &&
      typeof root.XMLHttpRequest === "function" && typeof root.setTimeout === "function" && typeof root.clearTimeout === "function";
    var state = { enabled: !!configured, started: false, stopped: false, reason: configured ? "idle" : options.enabled === true ? "configuration-refused" : "disabled",
      epoch: 0, active: false, eligible: false, requests: 0, keys: 0, seq: 0 };
    var owner = null, desired = false, initialAt = null, lastClock = null, lastResponse = null;
    var documentId = null, readyQueued = false, bootstrapSent = false, generation = 0, revokedEpoch = 0, initialInputActive = false;
    var queue = [], flight = null, beatTimer = null, leaseTimer = null, attached = false, pressed = Object.create(null), listeners = false;
    var dispatchDepth = 0, detachTimer = null, detachTicket = 0;
    var transportFailure = null, diagnosticTimer = null, diagnosticCount = 0, diagnosticXhrs = [], lastReadyState = -1;
    function readReadyState(xhr) {
      var value;
      try { value = xhr.readyState; } catch (_) { return -1; }
      return typeof value === "number" && value % 1 === 0 && value >= 0 && value <= 4 ? value : -1;
    }
    function diagnostic() {
      if (options.diagnostics !== true || !state.enabled || !state.started || diagnosticCount >= 4) return false;
      var failure = transportFailure, stage = flight ? flight.kind === "bootstrap" ? "bootstrap" : "event" : "lifecycle";
      if (flight && flight.xhr) lastReadyState = readReadyState(flight.xhr);
      var payload = { phase: failure ? failure.phase : stage,
        reason: DIAGNOSTIC_REASONS.indexOf(state.reason) >= 0 ? state.reason : "other",
        status: failure && typeof failure.status === "number" ? failure.status : -1,
        responseType: failure ? failure.responseType : "none", responseSize: failure ? failure.responseSize : "none",
        readyState: lastReadyState, epoch: state.epoch, active: state.active, eligible: state.eligible,
        requests: state.requests, queued: queue.length, seq: state.seq };
      if (!failure && !state.eligible && (state.reason === "idle" || state.reason === "local-revoked") && typeof options.diagnosticReason === "function") {
        try {
          var gate = options.diagnosticReason();
          if (typeof gate === "string" && gate.indexOf("eligibility-") === 0 && DIAGNOSTIC_REASONS.indexOf(gate) >= 0) payload.reason = gate;
        } catch (_) { /* A diagnostic observer cannot affect input or cleanup. */ }
      }
      diagnosticCount++;
      try {
        // Separate, finite diagnostic delivery: no response callback, retries,
        // input sequence, grant, heartbeat or lease changes. Never send raw data.
        var xhr = new root.XMLHttpRequest();
        xhr.open("POST", url + "diagnostic", true); xhr.withCredentials = false;
        // The physical trace received only this request's preflight. Give
        // best-effort error reporting its own finite delivery budget; normal
        // steady-state input requests still fail closed at800ms. No callbacks,
        // retries, owner grant, heartbeat or lease renewal come from this XHR.
        xhr.setRequestHeader("Content-Type", "application/json"); xhr.timeout = DIAGNOSTIC_REQUEST_MS;
        // Keep at most four native XHR wrappers alive for this finite VM,
        // including after stop; do not depend on unverified Cobalt GC behavior.
        diagnosticXhrs.push(xhr);
        xhr.send(JSON.stringify(payload)); return true;
      } catch (_) { return false; }
    }
    function now() {
      return typeof options.now === "function" ? options.now() : root.performance && typeof root.performance.now === "function" ? root.performance.now() : Date.now();
    }
    function note(reason) {
      state.reason = reason;
      if (typeof options.onState === "function") {
        try { options.onState(snapshot()); } catch (_) { /* diagnostics cannot own input */ }
      }
    }
    function snapshot() {
      return { enabled: state.enabled, started: state.started, stopped: state.stopped, reason: state.reason,
        epoch: state.epoch, active: state.active, eligible: state.eligible, requests: state.requests, keys: state.keys,
        seq: state.seq, queued: queue.length, inFlight: !!flight,
        transportFailure: transportFailure ? { phase: transportFailure.phase, status: transportFailure.status,
          responseType: transportFailure.responseType, responseSize: transportFailure.responseSize } : null };
    }
    function recordTransportFailure(requestState, status, text, statusRead, textRead) {
      if (transportFailure) return;
      var safeStatus = statusRead && typeof status === "number" && isFinite(status) && status % 1 === 0 &&
        (status === 0 || status >= 100 && status <= 599) ? status : "invalid";
      var textType = !textRead ? "unreadable" : typeof text === "string" ? "string" : "other";
      transportFailure = { phase: requestState.kind === "bootstrap" ? "bootstrap" : "event", status: safeStatus,
        responseType: textType, responseSize: textType !== "string" ? "unavailable" :
          text.length === 0 ? "empty" : text.length <= 1024 ? "within-limit" : "over-limit" };
    }
    function captureTransportFailure(requestState) {
      var status, text, statusRead = false, textRead = false;
      try { status = requestState.xhr.status; statusRead = true; } catch (_) {}
      try { text = requestState.xhr.responseText; textRead = true; } catch (_) {}
      lastReadyState = readReadyState(requestState.xhr);
      recordTransportFailure(requestState, status, text, statusRead, textRead);
    }
    function attach() {
      if (state.stopped) return;
      if (detachTimer != null) { root.clearTimeout(detachTimer); detachTimer = null; detachTicket++; }
      if (attached) return;
      // Append, after the SDK's existing key-lock and module interceptors.
      beforeDown.addEventListener(keyDown);
      beforeUp.addEventListener(keyUp);
      attached = true;
    }
    function detachNow() {
      if (detachTimer != null) root.clearTimeout(detachTimer);
      detachTimer = null; detachTicket++;
      if (!attached) return;
      beforeDown.removeEventListener(keyDown); beforeUp.removeEventListener(keyUp); attached = false;
    }
    function detach() {
      if (!attached) return;
      if (!dispatchDepth) { detachNow(); return; }
      // The SDK iterates its live listener array. Removing this callback while
      // it runs would shift and skip a later native listener for the same key.
      // Authority is revoked synchronously; only list removal waits one task.
      if (detachTimer == null) {
        var ticket = ++detachTicket;
        detachTimer = root.setTimeout(function () {
          if (ticket !== detachTicket) return;
          detachTimer = null; detachNow();
        }, 0);
      }
    }
    function stop(reason) {
      if (state.stopped) return;
      state.stopped = true; state.active = false; state.eligible = false; desired = false;
      generation++; queue = []; pressed = Object.create(null); detach();
      if (beatTimer != null) root.clearTimeout(beatTimer); beatTimer = null;
      if (leaseTimer != null) root.clearTimeout(leaseTimer); leaseTimer = null;
      if (diagnosticTimer != null) root.clearTimeout(diagnosticTimer); diagnosticTimer = null;
      if (flight) {
        var old = flight; flight = null;
        root.clearTimeout(old.timer);
        try { old.xhr.abort(); } catch (_) {}
      }
      if (listeners) {
        doc.removeEventListener("visibilitychange", visibilityChanged);
        root.removeEventListener("pagehide", pageHidden);
        listeners = false;
      }
      note(reason || "stopped");
      diagnostic();
    }
    function time() {
      if (!state.started || state.stopped) return false;
      var at = now();
      if (typeof at !== "number" || !isFinite(at) || at < lastClock) { stop("clock-reversal"); return false; }
      lastClock = at;
      if (at - initialAt >= LIFETIME_MS) { stop("expired"); return false; }
      return true;
    }
    function wanted() {
      if (!desired || !owner || owner._inactive || owner._isDestroyed || doc.visibilityState === "hidden") return false;
      try {
        if (!sdk.router.isCurrentPathEqualTo("/Launcher")) return false;
        return typeof options.isActive !== "function" || options.isActive(owner) === true;
      } catch (_) { return false; }
    }
    function ownsFocus() {
      // The SDK chooses the highest active focus stack. A dialog's focus VM
      // outside this route owner must receive its keys before ArcGlass.
      return focusScope(sdk, owner, owner, doc) === "main";
    }
    function enqueue(kind, key, phase, epoch) {
      if (state.stopped || !documentId) return false;
      if (kind === "beat" && (queue.some(function (item) { return item.kind === "beat"; }) || flight && flight.kind === "beat")) return true;
      if (queue.length >= MAX_QUEUE) { stop("queue-budget"); return false; }
      queue.push({ kind: kind, key: key || 0, phase: phase || 0, epoch: epoch, generation: generation });
      flush(); return true;
    }
    function revoke(reason, kind, key) {
      state.active = false;
      revokedEpoch = Math.max(revokedEpoch, state.epoch);
      generation++;
      pressed = Object.create(null);
      queue = queue.filter(function (item) { return item.kind === "ready"; });
      if (readyQueued && documentId) enqueue(kind || "yield", key || 0, key ? 1 : 0);
      note(reason);
    }
    function hints() {
      var eligible = wanted() && ownsFocus();
      if (state.eligible && !eligible) { state.eligible = false; detach(); revoke("local-revoked", "hidden"); }
      else if (!state.eligible && eligible) {
        state.eligible = true; attach();
        if (readyQueued && documentId) enqueue("visible");
      }
      return eligible;
    }
    function response(body, request) {
      var boot = request.kind === "bootstrap";
      var names = boot ? ["ok", "document", "active", "epoch"] : ["ok", "active", "epoch"];
      if (!body || typeof body !== "object" || Array.isArray(body) || Object.keys(body).length !== names.length ||
          !names.every(function (name) { return Object.prototype.hasOwnProperty.call(body, name); }) || body.ok !== true ||
          typeof body.active !== "boolean" || typeof body.epoch !== "number" || body.epoch % 1 || body.epoch < state.epoch || body.epoch > 2) {
        captureTransportFailure(request); stop("response-refused"); return;
      }
      if (boot) {
        if (body.active !== false || body.epoch > 1 || typeof body.document !== "string" || !/^[a-f0-9]{32}$/.test(body.document)) { captureTransportFailure(request); stop("bootstrap-refused"); return; }
        documentId = body.document; state.epoch = body.epoch;
        // Private B-profile setup receives the authenticated bootstrap binding
        // once. It cannot replace the document or grant an input epoch.
        if (typeof options.onDocument === "function") {
          var accepted = false;
          try { accepted = options.onDocument(documentId) === true; } catch (_) {}
          if (!accepted) { stop("configuration-refused"); return; }
        }
        readyQueued = true; enqueue("ready");
        var alreadyEligible = state.eligible;
        if (hints() && alreadyEligible) enqueue("visible");
        return;
      }
      var changed = body.epoch !== state.epoch;
      if (changed) {
        if (body.epoch !== state.epoch + 1) { captureTransportFailure(request); stop("epoch-refused"); return; }
        state.epoch = body.epoch; state.active = false; pressed = Object.create(null);
        // Keys belong to the old grant. A pending beat has no independent
        // meaning once this response discovers the next epoch; do not put
        // another round trip ahead of its fresh visibility acknowledgment.
        // Preserve lifecycle messages and any request already in flight.
        queue = queue.filter(function (item) { return item.kind !== "key" && item.kind !== "beat"; });
      }
      lastResponse = lastClock;
      // Only a fresh response for the known owner epoch can acknowledge its
      // grant. Visibility, Vue activation and local focus never grant one.
      state.active = !changed && request.epoch === state.epoch && request.generation === generation &&
        body.active === true && state.epoch > revokedEpoch && state.eligible && wanted() && ownsFocus();
      if (state.active) initialInputActive = true;
      // The server deliberately ignores old-epoch visibility hints. Reassert
      // visibility in the newly granted epoch; this acknowledges its grant,
      // rather than creating one from local route state.
      if (changed && state.eligible) enqueue("visible");
    }
    function request(kind, payload, epoch, callback) {
      if (!time() || flight) return;
      // The physical cold bootstrap expired while XHR was still OPENED. Its
      // preflight and response need a startup budget, not a longer key lease.
      // Share one original ten-second window across the first handshake;
      // never renew it on a request, local resume or a later owner epoch.
      var budget = REQUEST_MS;
      if (!initialInputActive && state.epoch <= 1 && ["bootstrap", "ready", "visible", "beat"].indexOf(kind) >= 0) {
        budget = Math.floor(Math.min(STARTUP_REQUEST_MS, initialAt + STARTUP_WINDOW_MS - lastClock));
        if (budget <= 0) { stop("request-timeout"); return; }
      }
      if (++state.requests > MAX_REQUESTS) { stop("request-budget"); return; }
      var xhr, requestState = { kind: kind, epoch: epoch, generation: generation, xhr: null, timer: null, deadline: lastClock + budget };
      try {
        xhr = new root.XMLHttpRequest(); requestState.xhr = xhr; flight = requestState;
        function finish() {
          if (flight !== requestState || state.stopped) return;
          var ready;
          try { ready = xhr.readyState; } catch (_) { captureTransportFailure(requestState); stop("http-refused"); return; }
          lastReadyState = readReadyState(xhr);
          if (ready !== 4) return;
          root.clearTimeout(requestState.timer); flight = null;
          if (!time()) return;
          if (lastClock >= requestState.deadline) { captureTransportFailure(requestState); stop("request-timeout"); return; }
          var status, text, statusRead = false, textRead = false;
          try { status = xhr.status; statusRead = true; } catch (_) {}
          try { text = xhr.responseText; textRead = true; } catch (_) {}
          if (!statusRead || status !== 200 || !textRead || typeof text !== "string" || text.length > 1024) {
            recordTransportFailure(requestState, status, text, statusRead, textRead); stop("http-refused"); return;
          }
          var body;
          try { body = JSON.parse(text); } catch (_) { recordTransportFailure(requestState, status, text, statusRead, textRead); stop("response-json"); return; }
          callback(body, requestState);
          flush();
        }
        // Match the stock host's Axios order: open first, then callback slots.
        // Some embedded hosts expose loadend as their completion callback.
        // Both paths share the same flight/generation checks and cannot settle
        // a request twice or grant an old owner epoch from a late event.
        xhr.open("POST", url + (kind === "bootstrap" ? "bootstrap" : "event"), true);
        xhr.timeout = budget;
        xhr.onreadystatechange = finish;
        if ("onloadend" in xhr) xhr.onloadend = finish;
        xhr.onerror = function () { if (flight === requestState) { captureTransportFailure(requestState); stop("network-error"); } };
        xhr.ontimeout = function () { if (flight === requestState) { captureTransportFailure(requestState); stop("request-timeout"); } };
        xhr.onabort = function () { if (flight === requestState) { captureTransportFailure(requestState); stop("request-aborted"); } };
        xhr.withCredentials = false;
        xhr.setRequestHeader("Content-Type", "application/json");
        requestState.timer = root.setTimeout(function () { if (flight === requestState) { captureTransportFailure(requestState); stop("request-timeout"); } }, budget);
        xhr.send(JSON.stringify(payload));
      } catch (_) { captureTransportFailure(requestState); stop("request-failed"); }
    }
    function flush() {
      if (!time() || flight || !documentId || !queue.length) return;
      var item = queue.shift();
      if (item.kind === "key" && (item.epoch !== state.epoch || item.generation !== generation || !state.active || !state.eligible)) { flush(); return; }
      var epoch = item.kind === "key" ? item.epoch : state.epoch;
      state.seq++;
      request(item.kind, { seq: state.seq, kind: item.kind, key: item.key, phase: item.phase, document: documentId, epoch: epoch }, epoch, response);
    }
    function heartbeat() {
      beatTimer = null;
      if (!time()) return;
      if (hints() && readyQueued) enqueue("beat");
      schedule();
    }
    function schedule() {
      if (beatTimer == null && !state.stopped && desired && doc.visibilityState !== "hidden") beatTimer = root.setTimeout(heartbeat, BEAT_MS);
    }
    function refresh() {
      if (!time()) return false;
      if (hints() && readyQueued) enqueue("beat");
      schedule(); return true;
    }
    function active() {
      if (!time() || !hints() || !state.active || lastResponse == null) return false;
      if (lastClock - lastResponse > 1200) { revoke("grant-stale", "yield"); return false; }
      return true;
    }
    function yieldKey(code) {
      return [keys.HOME, keys.LAUNCHER, keys.SOURCE, keys.KEYPAD_INPUT, keys.MENU_SRC, keys.SETTINGS, keys.EXIT].some(function (value) { return value != null && code === value; });
    }
    function handleKeyDown(event) {
      var code = event.keyCode;
      if (yieldKey(code)) { if (state.started && !state.stopped) revoke("system-key", "yield", code); return; }
      if (!Object.keys(KEY_NAMES).some(function (name) { return keys[name] === code; }) || !active()) return;
      if (event.repeat && !pressed[code]) return false; // Old held-key repeat cannot become a fresh press.
      if (!event.repeat && pressed[code]) { revoke("duplicate-down", "yield"); return false; }
      var phase = event.repeat ? 3 : 1;
      if (!event.repeat) pressed[code] = true;
      if (++state.keys > MAX_KEYS) { stop("key-budget"); return false; }
      enqueue("key", code, phase, state.epoch);
      return false;
    }
    function handleKeyUp(event) {
      var code = event.keyCode;
      if (!Object.keys(KEY_NAMES).some(function (name) { return keys[name] === code; }) || !active()) return;
      if (!pressed[code]) return false;
      delete pressed[code];
      if (++state.keys > MAX_KEYS) { stop("key-budget"); return false; }
      enqueue("key", code, 2, state.epoch); return false;
    }
    function keyDown(event) {
      dispatchDepth++;
      try { return handleKeyDown(event); } finally { dispatchDepth--; }
    }
    function keyUp(event) {
      dispatchDepth++;
      try { return handleKeyUp(event); } finally { dispatchDepth--; }
    }
    function suspend(reason) {
      if (!state.started || state.stopped) return;
      desired = false; state.eligible = false; detach();
      if (beatTimer != null) root.clearTimeout(beatTimer); beatTimer = null;
      revoke(reason || "suspended", "hidden");
    }
    function activate(vm) {
      if (!state.enabled || state.stopped) return false;
      if (owner && owner !== vm) { stop("owner-changed"); return false; }
      owner = vm; desired = true;
      if (!state.started) {
        state.started = true; initialAt = lastClock = now();
        if (typeof initialAt !== "number" || !isFinite(initialAt)) { stop("clock-invalid"); return false; }
        if (typeof doc.addEventListener !== "function" || typeof root.addEventListener !== "function") { stop("lifecycle-unavailable"); return false; }
        doc.addEventListener("visibilitychange", visibilityChanged); root.addEventListener("pagehide", pageHidden); listeners = true;
        leaseTimer = root.setTimeout(function () { stop("expired"); }, LIFETIME_MS);
        if (options.diagnostics === true) diagnosticTimer = root.setTimeout(function () { diagnosticTimer = null; diagnostic(); }, 2000);
      }
      if (!time()) return false;
      hints(); schedule();
      if (!bootstrapSent) { bootstrapSent = true; request("bootstrap", {}, 0, response); }
      else refresh();
      return true;
    }
    function visibilityChanged() {
      if (doc.visibilityState === "hidden") suspend("document-hidden");
      else if (owner && !owner._inactive && !owner._isDestroyed) activate(owner);
    }
    function pageHidden() { stop("pagehide"); }
    return { start: activate, activate: activate, suspend: suspend, refresh: refresh, stop: stop, snapshot: snapshot };
  }
  function mixin(sdk, options) {
    function controller(vm) {
      if (!vm._arcglassEmbeddedInput) vm._arcglassEmbeddedInput = create(sdk, options);
      return vm._arcglassEmbeddedInput;
    }
    return {
      mounted: function () { controller(this).start(this); },
      activated: function () { controller(this).activate(this); },
      deactivated: function () { if (this._arcglassEmbeddedInput) this._arcglassEmbeddedInput.suspend("deactivated"); },
      beforeDestroy: function () { if (this._arcglassEmbeddedInput) this._arcglassEmbeddedInput.stop("destroyed"); },
      watch: { "$route": function () {
        if (!this._arcglassEmbeddedInput || !this._arcglassEmbeddedInput.snapshot().enabled) return;
        try {
          if (sdk.router.isCurrentPathEqualTo("/Launcher") && !this._inactive) this._arcglassEmbeddedInput.activate(this);
          else this._arcglassEmbeddedInput.suspend("route-hidden");
        } catch (_) { this._arcglassEmbeddedInput.suspend("route-unavailable"); }
      } }
    };
  }
  function augment(original, sdk, options) {
    if (!original || typeof original !== "object" && typeof original !== "function") throw new Error("Original Launcher definition required");
    var extension = { mixins: [mixin(sdk, options)] };
    if (typeof original === "function" && typeof original.extend === "function") return original.extend(extension);
    if (typeof original === "function") throw new Error("Resolve the original async Launcher factory before augmentation");
    extension.extends = original;
    extension.name = original.name || "Launcher";
    return extension;
  }
  function augmentFactory(original, sdk, options) {
    if (typeof original !== "function") throw new Error("Original asynchronous Launcher factory required");
    return function () {
      var pending = original.apply(this, arguments);
      if (!pending || typeof pending.then !== "function") throw new Error("Original Launcher factory must return its verified Promise contract");
      return pending.then(function (definition) {
        if (definition && definition.__esModule === true && Object.prototype.hasOwnProperty.call(definition, "default")) definition = definition.default;
        return augment(definition, sdk, options);
      });
    };
  }
  var api = { create: create, focusScope: focusScope, mixin: mixin, augment: augment, augmentFactory: augmentFactory };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.ArcGlassEmbeddedInput = api;
}(typeof self !== "undefined" ? self : this));
