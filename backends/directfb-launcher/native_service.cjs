'use strict';

// P1015 broker for NativeModelService receipts. No MQTT or stock UI calls.
// The caller must qualify the remaining firmware policy interceptors. Default
// admission is denied; observing Home/focus/paused never manufactures a return.
// Legacy embedded Plex supervision has no relative-module loader. Resolve the
// new profile module only when an explicitly supplied profile needs it.
const appProfiles = () => require('./native_app_profile.cjs');
// Model record rule shared with model_record.hpp: required keys hold simple
// identifier strings; unknown keys are tolerated only with a simple name and a
// scalar value and are dropped; duplicates, escapes and nesting are refused.
const RECORD_MEMBER = /^[ \t\r\n]*"([A-Za-z0-9_.-]{1,64})"[ \t\r\n]*:[ \t\r\n]*("[^"\x00-\x1f]{0,256}"|true|false|null|-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)[ \t\r\n]*(,|$)/;
function decode(hex, keys) {
  if (typeof hex !== 'string' || hex.length > 2048 || hex.length % 2 || !/^[0-9a-f]+$/.test(hex)) throw new Error('invalid model encoding');
  const bytes = Buffer.from(hex, 'hex');
  const text = bytes.toString('utf8');
  if (!Buffer.from(text, 'utf8').equals(bytes)) throw new Error('invalid model encoding');
  if (text.includes('\\')) throw new Error('ambiguous model object');
  const outer = /^[ \t\r\n]*\{([\s\S]*)\}[ \t\r\n]*$/.exec(text);
  if (!outer) throw new Error('invalid model JSON');
  const strings = new Map(), seen = new Set();
  let rest = outer[1];
  if (!/^[ \t\r\n]*$/.test(rest)) {
    for (;;) {
      const m = RECORD_MEMBER.exec(rest);
      if (!m || seen.has(m[1]) || seen.size >= 16) throw new Error('unknown model schema');
      seen.add(m[1]);
      if (m[2][0] === '"') {
        const str = m[2].slice(1, -1);
        if (Buffer.byteLength(str) > 256) throw new Error('oversized model string');
        strings.set(m[1], str);
      }
      rest = rest.slice(m[0].length);
      if (m[3] === '') break;
      if (/^[ \t\r\n]*$/.test(rest)) throw new Error('invalid model JSON');
    }
  }
  const value = {};
  for (const key of keys) {
    const field = strings.get(key);
    if (typeof field !== 'string' || field.length > 128 || !/^[\w.-]*$/.test(field)) throw new Error('invalid model field');
    value[key] = field;
  }
  return value;
}
const uint = n => Number.isSafeInteger(n) && n >= 0 && n <= 0xffffffff;
// In-process capabilities only. Never serialize a return continuation onto IPC.
const continuations = new WeakMap();
// State-based return: quiet time the model must hold the resting state. On the
// TV the self-exit flicker (dmp, None, dmp) lasted ~0.1 s (fmtv-20261202T031536Z).
const SETTLE_MS = 1000;
const defaultTimer = (fn, ms) => { const t = setTimeout(fn, ms); return () => clearTimeout(t); };
class NativeService {
  // browserApps (native_app_profile createBrowserApps): admits catalog browser app
  // routes besides Plex 42 and native family routes. unanswered: log sink for
  // privateSummary() rows. receipt: log sink for native-app-observed and
  // native-return(-wait) rows. timer(fn, ms) returns a cancel function.
  constructor(send, { qualify = () => false, now = Date.now, messages = null, allowExit = false, profile = null, transport = null, browserApps = null, unanswered = null, receipt = null, timer = defaultTimer } = {}) {
    if (profile !== null && !appProfiles().isAppProfile(profile)) throw Error('untrusted app profile');
    if (transport !== null && (typeof transport !== 'object' || !Object.isFrozen(transport))) throw Error('invalid transport identity');
    if (browserApps !== null && (profile !== null || ['resolve', 'launchFields'].some(k => typeof browserApps[k] !== 'function'))) throw Error('invalid catalog app resolver');
    this.browserApps = browserApps; this.unanswered = typeof unanswered === 'function' ? unanswered : null; this.catalogApp = null;
    this.receipt = typeof receipt === 'function' ? receipt : null; this.timer = timer;
    this.transport = transport; this.transfer = null; this.transferred = false;
    this.expectedGeneration = 0; this.returnRevision = null; this.ownedSequence = 0;
    this.continuationIssuer = null;
    this.profile = profile; this.route = profile ? profile.route : '42';
    this.appId = profile ? profile.appId : '42';
    this.sourceName = profile ? profile.sourceName : 'browser';
    this.send = send; this.qualify = qualify; this.now = now; this.messages = profile ? profile.messages : messages;
    this.allowExit = allowExit; this.exitRequested = false; this.exitRequest = null;
    this.native = false; this.activated = false; this.appQueue = []; this.appSeen = new Set(); this.appSequence = 0;
    this.generation = 0; this.revision = 0; this.baseline = 0;
    this.pending = null; this.timestamp = 0; this.request = null; this.admitted = false;
    this.current = null; this.status = null; this.submitted = false; this.failed = false;
    this.launchAck = false;
    this.exitProfile = this.exitSnapshot = this.exitTimestamp = null;
    this.exitAck = this.exitRouted = this.returnSent = this.baselined = false;
    this.appRequest = this.prepared = this.continuation = null;
    this.returnCurrent = this.returnStatus = null; this.drawingGeneration = 0;
    this.previousAppSeen = new Set();
    this.exitHeld = this.exitKeyPending = false;
    this.sourceGeneration = 0;
    this.activeRevision = 0;
    this.selfReturning = false;
    this.selfReturnRetries = 0;
    // Per launch: reset with the whole object on the next prepare.
    this.nativeStatusId = null;
    this.settleTimer = this.settleKey = this.returnReceipt = null;
    this.leftAt = 0; this.waitLogged = new Set();
  }
  qualified() { return this.qualify(this.route) === true && (!this.profile || this.profile.verify(this.profile) === true); }
  model(command, ...args) {
    // New adapters must explicitly resolve the immutable route. The existing
    // Plex-only command parser cannot accept these profile-prefixed commands.
    const prefix = this.profile ? 'model-profile-' : 'model-';
    const values = this.profile ? [this.generation, this.route, ...args] : [this.generation, ...args];
    this.send(`${prefix}${command} ${values.join(' ')}\n`);
  }
  exportContinuation(receipt) {
    try { return this.makeContinuation(receipt); } catch { return this.fail(); }
  }
  makeContinuation(receipt) {
    if (!this.transport || this.transfer || this.transferred || this.failed || this.continuationIssuer?.failed || this.native || this.pending ||
        !this.returnSent || this.drawingGeneration !== this.generation + 1 ||
        this.revision !== this.returnRevision || receipt?.route !== this.route ||
        receipt.generation !== this.drawingGeneration || receipt.revision !== this.returnRevision ||
        receipt.phase !== 'Drawing' || receipt.focus !== 'OWNED' ||
        !uint(receipt.sequence) || receipt.sequence <= this.ownedSequence || !this.qualified()) return this.fail();
    const token = Object.freeze({});
    this.transfer = token; this.ownedSequence = receipt.sequence;
    continuations.set(token, { issuer: this, transport: this.transport,
      generation: this.drawingGeneration, revision: this.returnRevision, sequence: this.ownedSequence,
      current: { ...this.returnCurrent }, status: { ...this.returnStatus }, seen: new Set(this.appSeen) });
    return token;
  }
  importContinuation(token) {
    const saved = token && continuations.get(token);
    if (token && typeof token === 'object') continuations.delete(token); // Single use, including rejected transfers.
    if (!saved || saved.issuer.failed || saved.issuer.transfer !== token || saved.issuer.transferred ||
        saved.transport !== this.transport || !this.transport || this.generation || this.pending || this.failed ||
        this.expectedGeneration || this.transfer || this.transferred) return this.fail();
    saved.issuer.transferred = true;
    this.continuationIssuer = saved.issuer;
    this.continuation = { current: saved.current, status: saved.status };
    this.expectedGeneration = saved.generation; this.revision = saved.revision;
    this.ownedSequence = saved.sequence; this.previousAppSeen = saved.seen;
    return true;
  }
  fail() {
    this.cancelSettle();
    if (this.transfer) continuations.delete(this.transfer);
    if (!this.failed) {
      this.failed = true;
      try { this.send('cancel\n'); } catch { /* Disconnected pipe: never retry a launch. */ }
    }
    return false;
  }
  handle(row) {
    if (this.failed) return false;
    if (this.transfer || this.transferred || this.continuationIssuer?.failed) return this.fail();
    try { return this.receive(row); } catch (error) { void error; return this.fail(); }
  }
  appEvent(route) {
    if (this.failed || !this.messages) return false;
    if (this.transfer || this.transferred || this.continuationIssuer?.failed) return this.fail();
    try {
      if (this.profile && (route?.route !== this.route || route?.generation !== this.generation)) return this.fail();
      if (route?.callback === 'key') {
        if (!this.allowExit || !this.native || this.exitRequested) return true;
        const exit = this.messages.exitKey?.(route), home = this.messages.homeKey?.(route);
        const type = exit || home, key = exit ? 'exit' : home ? 'home' : null;
        if (type === 1) this.exitHeld = key;
        if (type === 2 && key && this.exitHeld === key) {
          this.exitHeld = false; this.exitKeyPending = true; this.pumpApp();
        }
        return true;
      }
      if (route?.callback === 'exit-profile') {
        if (this.selfReturning && this.exitRequested) return true;
        if (!this.native || !this.exitRequested || this.pending !== 'exit') return this.fail();
        const profile = this.messages.exitProfile(route);
        if (!profile || profile.generation !== this.generation || this.exitProfile) return this.fail();
        this.exitProfile = profile; this.submitExit(); return true;
      }
      if (this.exitRequested) {
        if ((this.pending === 'exit-submission' || this.exitRequest !== null) && this.messages.stoppedRoute?.(route, this.appId)) {
          this.exitRouted = true; this.maybeReturn();
        }
        return true;
      }
      const request = this.profile ? this.messages.request(route) : this.messages.adsRequest(route, this.appId);
      if (!request) {
        // Log-safe record of what the app asked for and got no reply to.
        if (this.unanswered && this.submitted && this.messages.privateSummary) {
          const summary = this.messages.privateSummary(route);
          if (summary) this.unanswered({ appId: this.appId, generation: this.generation, ...summary });
        }
        return true;
      }
      if (this.profile && (request.AppId !== this.appId || typeof request.sessionId !== 'string' ||
          !/^[a-zA-Z0-9-]{1,80}$/.test(request.sessionId))) return this.fail();
      if (!this.submitted) return this.fail();
      if (this.appSeen.has(request.sessionId) || this.previousAppSeen.has(request.sessionId)) return true;
      if (this.appSeen.size >= 16 || this.appQueue.length >= 4) return this.fail();
      this.appSeen.add(request.sessionId); this.appQueue.push(request); this.pumpApp();
      return true;
    } catch { return this.fail(); }
  }
  pumpApp() {
    if (!this.native || this.pending || this.failed || this.exitRequested) return;
    // Complete the release before resuming graphics; duplicated presses cannot
    // close the newly returned launcher. Defer behind an in-flight reply.
    if (this.exitKeyPending) { this.exitKeyPending = false; this.requestExit(); return; }
    this.watchState();
    if (!this.appQueue.length) return;
    this.appRequest = this.appQueue.shift(); this.pending = 'app-message';
    this.model('app-snapshot');
  }
  requestExit() {
    if (!this.allowExit || !this.native || this.pending || this.exitRequested || this.failed || !this.messages) return false;
    try {
      if (!this.qualified()) return this.fail();
      this.exitRequested = true; this.pending = 'exit'; this.cancelSettle();
      this.model('exit-snapshot'); return true;
    } catch { return this.fail(); }
  }
  submitExit() {
    if (!this.exitProfile || !this.exitSnapshot) return;
    if (!this.native || this.pending !== 'exit' || this.revision > this.exitSnapshot.revision || !this.qualified()) return this.fail();
    this.exitTimestamp = this.now();
    if (!Number.isSafeInteger(this.exitTimestamp) || this.exitTimestamp <= this.timestamp) return this.fail();
    this.pending = 'exit-submission';
    this.model('exit', this.exitTimestamp);
  }
  // Native families (finding 142): Netflix/YouTube may report paused (kept in
  // the background) instead of stopped once left; both mean the app was left.
  left(status) {
    return status.appStatus === 'stopped' || (!!this.catalogApp?.native && status.appStatus === 'paused');
  }
  // The status channel names a native app by a TV-side name, not its catalog id:
  // YouTube (id 3) reports appId "Youtube" (TV trial fmtv-20261118T120156Z). Learn that
  // name once, while the current source is our family and carries our launch timestamp.
  isApp(appId) {
    return appId === this.appId || (!!this.catalogApp?.native && !!this.nativeStatusId && appId === this.nativeStatusId);
  }
  // Observed model names for a native route, so a TV run shows them (no session IDs).
  observed(phase, current, status) {
    if (!this.catalogApp?.native || !this.receipt) return;
    try {
      this.receipt({ stage: 'native-app-observed', appId: this.appId, generation: this.generation, phase,
        expectedSourceName: this.sourceName, sourceName: current?.sourceName ?? null,
        statusAppId: status?.appId ?? null, appStatus: status?.appStatus ?? null });
    } catch { /* Diagnostic only. */ }
  }
  modelLeft(current, status) {
    return !!current && !!status && current.sourceName !== this.sourceName &&
      this.isApp(status.appId) && this.left(status);
  }
  exitObserved() {
    // The APM stop callback (stoppedRoute) is the browser channel; native apps
    // report on their own channel, so their return rests on the model state alone.
    return this.exitAck && (this.exitRouted || !!this.catalogApp?.native) && this.current && this.status &&
      this.current.revision > this.exitSnapshot.revision && this.status.revision > this.exitSnapshot.revision &&
      this.current.value.sessionId === String(this.exitTimestamp) && this.current.value.sourceName === 'None' &&
      this.isApp(this.status.value.appId) && this.left(this.status.value);
  }
  // State-based return (no app message needed, native and browser apps alike):
  // after our launch was seen active, the model shows the resting source (dmp,
  // or None if it stays there) under a session that is not our launch, and our
  // app paused/stopped (left()). Another source (HDMI1, another app) keeps us waiting.
  ownSource(c) { return c.sourceName === this.sourceName && c.sessionId === String(this.timestamp); }
  resting(c) { return (c.sourceName === 'dmp' || c.sourceName === 'None') && c.sessionId !== String(this.timestamp); }
  stateRule() {
    return !this.profile && this.allowExit && this.native && this.activated && !this.exitRequested && !this.returnSent && !this.failed;
  }
  stateLeft(current = this.current?.value, status = this.status?.value) {
    return this.stateRule() && !!this.current && !!this.status &&
      this.current.revision > this.activeRevision && this.status.revision > this.activeRevision &&
      !!current && !!status && this.resting(current) && this.isApp(status.appId) && this.left(status);
  }
  cancelSettle() {
    const cancel = this.settleTimer; this.settleTimer = this.settleKey = null;
    if (cancel) cancel();
  }
  // Re-evaluated on every model event; any change restarts the settle period.
  watchState() {
    if (!this.stateRule()) return this.cancelSettle();
    const c = this.current, s = this.status;
    if (!c?.value || !s?.value || (c.revision <= this.activeRevision && s.revision <= this.activeRevision)) return;
    const key = `${c.revision}:${s.revision}`;
    if (key === this.settleKey) return;
    this.cancelSettle();
    const holding = this.ownSource(c.value);
    if (!this.leftAt && !(holding && this.isApp(s.value.appId) && s.value.appStatus === 'started')) this.leftAt = this.now();
    if (this.stateLeft()) {
      const generation = this.generation;
      this.settleKey = key; this.settleTimer = this.timer(() => this.settled(generation, key), SETTLE_MS);
    } else if (!holding) {
      this.waiting(this.resting(c.value) ? 'app-not-left' : 'screen-taken', c.value, s.value);
    }
  }
  settled(generation, key) {
    if (this.failed || this.generation !== generation || this.settleKey !== key) return;
    this.settleTimer = this.settleKey = null; // A deferred check re-arms from pumpApp.
    if (this.transfer || this.transferred || this.continuationIssuer?.failed) return this.fail();
    try {
      if (this.pending || !this.stateLeft()) return;
      this.selfReturning = true; this.pending = 'self-return'; this.model('self-return-snapshot');
    } catch { this.fail(); }
  }
  retrySelfReturn() {
    if (this.selfReturnRetries >= 4) return this.fail();
    ++this.selfReturnRetries; this.pending = null; this.selfReturning = false;
    if (this.exitRequested) {
      this.selfReturning = true; this.pending = 'self-return'; this.model('self-return-snapshot');
    } else {
      this.pumpApp(); // Settle again before the next snapshot.
    }
    return true;
  }
  // Receipts (no session IDs): why a launch keeps waiting, and which rule returned.
  waiting(reason, c, s) {
    const key = [reason, c.sourceName, s.appId, s.appStatus].join(' ');
    if (!this.receipt || this.waitLogged.has(key) || this.waitLogged.size >= 16) return;
    this.waitLogged.add(key);
    try {
      this.receipt({ stage: 'native-return-wait', reason, appId: this.appId, generation: this.generation,
        sourceName: c.sourceName, statusAppId: s.appId, appStatus: s.appStatus });
    } catch { /* Diagnostic only. */ }
  }
  returned() {
    const r = this.returnReceipt; this.returnReceipt = null;
    if (!r || !this.receipt) return;
    const since = r.rule === 'launcher' ? this.exitTimestamp : this.leftAt;
    try {
      this.receipt({ stage: 'native-return', rule: r.rule, appId: this.appId, generation: this.generation,
        sourceName: r.current.sourceName, statusAppId: r.status.appId, appStatus: r.status.appStatus,
        settleMs: since ? this.now() - since : null, retries: this.selfReturnRetries });
    } catch { /* Diagnostic only. */ }
  }
  maybeReturn() {
    if (!this.native || this.pending || this.returnSent || this.failed || !this.exitObserved()) return;
    this.pending = 'return'; this.model('return-snapshot');
  }
  receive(row) {
    if (!row || typeof row !== 'object') return this.fail();
    // Refusal receipts are diagnostic only (fixed reasons, no route/profile values).
    const diagnostic = row.stage === 'native-model-refused' || row.stage === 'native-model-command-refused';
    if (this.profile && !diagnostic && typeof row.stage === 'string' && row.stage.startsWith('native-') &&
        (row.route !== this.route || row.generation !== this.generation)) return this.fail();
    if (row.stage === 'session') {
      // Input switching is supervised in-process (native_source::Supervisor).
      // Its session rows and model events are never app evidence here.
      if (row.action === 'prepare' && typeof row.detail === 'string' && row.detail.startsWith('source:')) {
        if (!uint(row.generation) || !row.generation) return this.fail();
        this.sourceGeneration = row.generation; return true;
      }
      if (this.sourceGeneration && row.generation === this.sourceGeneration) {
        if (row.action === 'stop' || row.action === 'failure') this.failed = true;
        return true;
      }
      if (this.sourceGeneration && uint(row.generation) && row.generation > this.sourceGeneration) this.sourceGeneration = 0;
      if (row.action === 'prepare') {
        // Without a profile: Plex 42, or a catalog browser app the resolver admits.
        const catalogRoute = !this.profile && this.browserApps && row.detail !== '42' && typeof row.detail === 'string' && /^[1-9][0-9]{0,15}$/.test(row.detail);
        if (!uint(row.generation) || !row.generation || (row.detail !== this.route && !catalogRoute && !(!this.profile && row.detail === '42')) ||
            (this.expectedGeneration && row.generation !== this.expectedGeneration)) return this.fail();
        if (this.generation) {
          // Stock bar: the current launcher generation (input round trips consume
          // generations) once the previous selection was refused or its app returned.
          const refused = !this.admitted && !this.submitted && !this.pending && !this.native;
          if (!(refused || (this.returnSent && !this.native)) || this.drawingGeneration !== row.generation || row.generation <= this.generation) return this.fail();
          const continuation = this.returnSent ? { current: this.returnCurrent, status: this.returnStatus, timestamp: this.exitTimestamp || this.timestamp } : this.continuation;
          const revision = this.revision, appSeen = this.returnSent ? this.appSeen : this.previousAppSeen, ownedSequence = this.ownedSequence;
          this.cancelSettle();
          Object.assign(this, new NativeService(this.send, { qualify: this.qualify, now: this.now, messages: this.messages, allowExit: this.allowExit, profile: this.profile, transport: this.transport, browserApps: this.browserApps, unanswered: this.unanswered, receipt: this.receipt, timer: this.timer }));
          this.continuation = continuation; this.revision = revision; this.previousAppSeen = appSeen; this.ownedSequence = ownedSequence;
        }
        if (!this.profile) {
          this.route = this.appId = row.detail;
          this.catalogApp = catalogRoute ? this.browserApps.resolve(row.detail) : null;
          // A native family runs as its own source, not 'browser'.
          if (this.catalogApp?.native) this.sourceName = this.catalogApp.sourceName;
        }
        this.generation = row.generation; this.expectedGeneration = 0; this.pending = 'prepare';
        this.model('snapshot');
      } else if (row.action === 'state') {
        if (!this.admitted || row.generation !== this.generation || this.pending) return this.fail();
        this.pending = this.submitted ? 'activation' : 'baseline';
        this.model('snapshot');
      } else if (row.action === 'launch') {
        if (!this.admitted || !this.baselined || row.generation !== this.generation || this.timestamp || this.pending || row.detail !== this.route || this.revision > this.baseline || !this.qualified()) return this.fail();
        this.timestamp = this.now();
        const prevTs = this.continuation ? Math.max(Number(this.continuation.current.sessionId) || 0, this.continuation.timestamp || 0) : 0;
        if (!Number.isSafeInteger(this.timestamp) || this.timestamp <= 0 ||
            (this.continuation && this.timestamp <= prevTs)) return this.fail();
        this.pending = 'submission';
        if (!this.catalogApp) { this.model('launch', this.timestamp); return true; }
        // Read the config at launch time; any change since admission fails closed.
        const app = this.browserApps.launchFields(this.catalogApp), hex = v => Buffer.from(v, 'utf8').toString('hex');
        // Natives: no config; the record url (or '-') only, re-resolved above.
        if (this.catalogApp.native) { this.model('launch', this.timestamp, app.url ? hex(app.url) : '-'); return true; }
        this.model('launch', this.timestamp, app.storeType, hex(app.url), hex(app.config), app.isGameApp ? 1 : 0);
      } else if (row.action === 'wait-return') {
        if (!this.activated || row.generation !== this.generation || row.detail !== this.route) return this.fail();
        this.native = true; this.pumpApp();
      } else if (row.action === 'phase' && row.detail !== 'native') {
        if (this.pending === 'self-return-commit' && row.detail === 'launcher') {
          this.pending = null; this.returnSent = true;
        }
        if (row.detail === 'launcher' && this.returnSent) this.returned();
        this.native = false; this.cancelSettle();
        if (row.detail === 'launcher') this.drawingGeneration = row.generation;
      }
      else if (row.action === 'stop' || row.action === 'failure') this.failed = true;
      return true;
    }
    if (row.stage === 'native-model-event') {
      if (!uint(row.revision) || row.revision <= this.revision || !uint(row.kind) || row.kind > 3) return this.fail();
      this.revision = row.revision;
      if (this.sourceGeneration) return true;
      // Before any app submission these values are metadata only (admission
      // uses snapshots). A physical source may publish another schema: keep it
      // unknown rather than failing the launcher; once an app is in flight, fail.
      const metadata = (keys) => {
        try { return decode(row.valueHex, keys); } catch (error) { if (this.submitted || this.pending || this.native) throw error; return null; }
      };
      if (row.kind === 0) this.current = { revision: row.revision, value: metadata(['sessionId', 'sourceName']) };
      if (row.kind === 1) this.status = { revision: row.revision, value: metadata(['appId', 'appStatus']) };
      if (row.kind >= 2 && (!uint(row.request) || !Number.isInteger(row.code))) return this.fail();
      if (row.kind === 3 && ((this.request !== null && row.request === this.request) || (this.exitRequest !== null && row.request === this.exitRequest))) return this.fail();
      if (this.native && this.exitRequested && !this.selfReturning && row.kind === 0) {
        const value = this.current.value;
        if (!((value.sourceName === this.sourceName && value.sessionId === String(this.timestamp)) ||
              (value.sourceName === 'None' && value.sessionId === String(this.exitTimestamp)))) return this.fail();
      }
      if (this.profile && row.kind === 2 && this.request !== null && row.request === this.request) {
        if (row.code !== 0 || row.revision <= this.baseline) return this.fail();
        this.launchAck = true;
      }
      if (row.kind === 2 && this.exitRequest !== null && row.request === this.exitRequest) {
        if (row.code !== 0) return this.fail(); // Only the qualified empty result vector.
        this.exitAck = true;
      }
      this.maybeReturn(); this.watchState();
      return true;
    }
    if (row.stage === 'native-model-submitted') {
      if (row.generation !== this.generation || this.pending !== 'submission' || !uint(row.request)) return this.fail();
      this.request = row.request; this.pending = null; this.submitted = true;
      this.send(`launch ${this.generation} 1\n`); // submitted, NOT activated
      return true;
    }
    if (row.stage === 'native-exit-submitted') {
      if (!this.native || this.pending !== 'exit-submission' || row.generation !== this.generation || !uint(row.request) || row.request === this.request) return this.fail();
      this.exitRequest = row.request; this.pending = null; this.maybeReturn(); return true;
    }
    if (row.stage === 'native-self-return-retry') {
      if (!this.native || (this.pending !== 'self-return' && this.pending !== 'self-return-commit') || row.generation !== this.generation) return this.fail();
      return this.retrySelfReturn();
    }
    if (row.stage === 'native-app-replied') {
      if (!this.native || this.pending !== 'app-reply' || row.generation !== this.generation || row.sequence !== this.appSequence || row.result !== 0) return this.fail();
      this.pending = null; this.appRequest = null; this.pumpApp(); return true;
    }
    if (row.stage !== 'native-model-snapshot') return true;
    if (row.generation !== this.generation || !['prepare', 'baseline', 'activation', 'app-message', 'exit', 'return', 'self-return'].includes(this.pending) || !uint(row.revision) || row.revision < this.revision || typeof row.policy !== 'boolean' || typeof row.profileProvided !== 'boolean') return this.fail();
    if (this.profile && (!appProfiles().appPolicyAllows(this.profile, row) || !row.policy || !row.profileProvided || !this.qualified())) return this.fail();
    let current = null, status = null;
    try {
      current = decode(row.currentHex, ['sessionId', 'sourceName']);
      status = decode(row.statusHex, ['appId', 'appStatus']);
    } catch (error) { if (this.pending !== 'prepare') throw error; } // Nothing sent yet: refuse, do not fail.
    const pending = this.pending; this.pending = null;
    if (pending === 'prepare') {
      // The shared status channel also reports our own launcher registration.
      // Neither status alone grants ownership: the caller must independently
      // verify the configured role, sole owner, live renderer and static profile.
      // Any app reported stopped is idle: after an input was shown the TV reports
      // e.g. StreamingService/stopped (owner session fmtv-20261118T044102Z, F008).
      const idleStatus = !!status && (status.appStatus === 'stopped' ||
        (status.appId === 'launcher' && status.appStatus === 'registered') ||
        (status.appId === 'AirPlayDaemon' && status.appStatus === 'started') ||
        // A native family left in the background (finding 142) is idle too.
        (status.appStatus === 'paused' && !!this.browserApps && Object.entries(appProfiles().NATIVE_FAMILIES)
          .some(([id, family]) => status.appId === id || String(status.appId).toLowerCase() === family.sourceName)));
      // Stock bar: any idle launcher state, whatever the current source (dmp,
      // None or an external input) other than a running app's source name.
      // The exact tuple is retained through launch.
      this.admitted = row.policy && row.profileProvided && row.idleAppsStopped === true && !!current &&
        current.sourceName !== this.sourceName && idleStatus &&
        (this.profile || this.route === '42' || !!this.catalogApp) && this.qualified();
      if (this.admitted) this.prepared = { current, status, revision: row.revision };
      this.send(`admit ${this.generation} ${this.admitted ? 1 : 0}\n`);
    } else if (pending === 'baseline') {
      // Baseline snapshots intentionally do not sample policy/idle apps. The
      // native launch boundary rechecks both; do not invent baseline evidence.
      if (!row.profileProvided || row.revision !== this.prepared.revision ||
          current.sessionId !== this.prepared.current.sessionId || current.sourceName !== this.prepared.current.sourceName ||
          status.appId !== this.prepared.status.appId || status.appStatus !== this.prepared.status.appStatus) return this.fail();
      this.baseline = row.revision; this.baselined = true;
      this.send(`state ${this.generation} none ${row.revision} 1\n`);
    } else if (pending === 'return') {
      this.observed('return', current, status);
      if (!this.native || !this.exitObserved() || !row.profileProvided || !this.qualified() ||
          current.sessionId !== String(this.exitTimestamp) || current.sourceName !== 'None' ||
          !this.isApp(status.appId) || !this.left(status)) return this.fail();
      this.returnCurrent = current; this.returnStatus = status; this.returnSent = true; this.returnRevision = row.revision;
      this.returnReceipt = { rule: 'launcher', current, status };
      this.model('return', row.revision);
    } else if (pending === 'self-return') {
      this.observed('return', current, status);
      // Home pressed after the app left (exitRequested) keeps its strict checks;
      // the state rule treats a changed snapshot or busy idle apps as a race.
      const home = this.exitRequested;
      if (!this.native || !this.selfReturning || this.profile || !this.allowExit ||
          !row.profileProvided || !this.qualified() ||
          (home && (row.idleAppsStopped !== true || !this.current || !this.status || this.current.revision <= this.activeRevision ||
          this.status.revision <= this.activeRevision || !this.modelLeft(current, status)))) return this.fail();
      if (!home && (row.idleAppsStopped !== true || !this.stateLeft(current, status))) return this.retrySelfReturn();
      this.returnCurrent = current; this.returnStatus = status; this.returnRevision = row.revision;
      this.returnReceipt = { rule: home ? 'launcher-after-left' : 'state', current, status };
      this.pending = 'self-return-commit';
      this.model('self-return', row.revision);
    } else {
      this.observed(pending, current, status);
      if (this.catalogApp?.native && !this.nativeStatusId && current.sessionId === String(this.timestamp) &&
          current.sourceName === this.sourceName && status.appStatus === 'started' &&
          status.appId !== 'launcher' && status.appId !== this.appId) this.nativeStatusId = status.appId;
      const active = (!this.profile || this.launchAck) && this.current && this.status && this.current.revision > this.baseline && this.status.revision > this.baseline &&
        current.sessionId === String(this.timestamp) && current.sourceName === this.sourceName &&
        this.isApp(status.appId) && status.appStatus === 'started' &&
        this.current.value.sessionId === current.sessionId && this.current.value.sourceName === current.sourceName &&
        this.status.value.appId === status.appId && this.status.value.appStatus === status.appStatus;
      if (pending === 'exit') {
        if (!active && !this.profile && this.allowExit && this.native && row.profileProvided &&
            row.idleAppsStopped === true && this.qualified() &&
            this.current && this.status && this.current.revision > this.activeRevision &&
            this.status.revision > this.activeRevision && this.modelLeft(current, status)) {
          this.selfReturning = true; this.pending = 'self-return';
          this.model('self-return-snapshot');
          return true;
        }
        if (!active || !this.native || !row.policy || !row.profileProvided) return this.fail();
        this.pending = 'exit'; this.exitSnapshot = row; this.submitExit();
      } else if (pending === 'app-message') {
        if (!active || !this.native || !row.profileProvided || !this.qualified()) return this.fail();
        const reply = this.profile ? this.messages.reply(this.appRequest) : this.messages.adsReply(this.appRequest, this.messages.readAdsCache());
        if (typeof reply !== 'string' || Buffer.byteLength(reply) > 4096) return this.fail();
        this.pending = 'app-reply'; ++this.appSequence;
        this.model('app-reply', this.appSequence, Buffer.from(reply).toString('hex'));
      } else {
        this.activated = !!active;
        if (this.activated) this.activeRevision = row.revision;
        this.send(`state ${this.generation} ${active ? this.route : 'none'} ${row.revision} 1\n`);
      }
    }
    return true;
  }
}
module.exports = { NativeService, decode };
