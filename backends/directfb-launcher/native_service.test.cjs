'use strict';
const { test } = require('node:test');
const assert = require('node:assert/strict');
const { NativeService, decode } = require('./native_service.cjs');
const hex = value => Buffer.from(typeof value === 'string' ? value : JSON.stringify(value)).toString('hex');
const current = { sessionId: '100', sourceName: 'browser' };
const status = { appId: '42', appStatus: 'started' };
const idle = { sessionId: '90_NotUpdateLastSource', sourceName: 'dmp' };
const stopped = { appId: '42', appStatus: 'stopped' };
function fixture(qualify = () => true) {
  const lines = []; const service = new NativeService(line => lines.push(line), { qualify, now: () => 100 });
  const event = (action, detail = '') => service.handle({ stage: 'session', action, generation: 1, detail });
  const snapshot = (revision = 0, policy = true, c = service.submitted ? current : idle, s = service.submitted ? status : stopped) => service.handle({ stage: 'native-model-snapshot', generation: 1, revision, policy, profileProvided: true, idleAppsStopped: true, currentHex: hex(c), statusHex: hex(s) });
  return { lines, service, event, snapshot };
}
function launched() {
  const f = fixture(); f.event('prepare', '42'); f.snapshot(3); f.event('state'); f.snapshot(3);
  f.event('launch', '42'); f.service.handle({ stage: 'native-model-submitted', generation: 1, request: 7 }); return f;
}
test('explicit exit needs opt-in, current ownership, policy and joined private profile; submission is not return', () => {
  const f = launched();
  f.service.messages = { exitProfile: () => ({ generation: 1, input: 'HDMI3' }) };
  f.service.handle({ stage: 'native-model-event', kind: 0, revision: 4, valueHex: hex(current) });
  f.service.handle({ stage: 'native-model-event', kind: 1, revision: 5, valueHex: hex(status) });
  f.event('state'); f.snapshot(5); f.event('wait-return', '42');
  assert.equal(f.service.requestExit(), false);
  f.service.allowExit = true; f.service.now = () => 101;
  assert.equal(f.service.requestExit(), true); assert.equal(f.service.requestExit(), false);
  assert.equal(f.lines.at(-1), 'model-exit-snapshot 1\n');
  f.snapshot(5, true); assert.equal(f.lines.at(-1), 'model-exit-snapshot 1\n');
  f.service.appEvent({ callback: 'exit-profile' }); assert.equal(f.lines.at(-1), 'model-exit 1 101\n');
  f.service.handle({ stage: 'native-exit-submitted', generation: 1, request: 8 });
  assert.equal(f.service.exitRequest, 8); assert.equal(f.service.requestExit(), false);
  assert.equal(f.lines.some(line => line.startsWith('return ')), false);
  f.service.messages.stoppedRoute = () => true;
  f.service.appEvent({ callback: 'event' });
  f.service.handle({ stage: 'native-model-event', kind: 1, revision: 6, valueHex: hex(stopped) });
  const returned = { sessionId: '101', sourceName: 'None' };
  f.service.handle({ stage: 'native-model-event', kind: 0, revision: 7, valueHex: hex(returned) });
  assert.equal(f.lines.at(-1), 'model-exit 1 101\n');
  f.service.handle({ stage: 'native-model-event', kind: 2, revision: 8, request: 8, code: 0, valueHex: '' });
  assert.equal(f.lines.at(-1), 'model-return-snapshot 1\n');
  f.snapshot(8, false, returned, stopped);
  assert.equal(f.lines.at(-1), 'model-return 1 8\n');
});
test('exit cannot be requested before native activation', () => {
  const f = launched(); f.service.allowExit = true; assert.equal(f.service.requestExit(), false);
});
test('app replies wait for native ownership and a fresh matching snapshot, and never replay', () => {
  const f = launched(); let reads = 0;
  f.service.messages = { adsRequest: r => r, adsReply: () => '{}', readAdsCache: () => { ++reads; return []; } };
  f.service.appEvent({ sessionId: 'request-1' });
  assert.equal(reads, 0);
  f.service.handle({ stage: 'native-model-event', kind: 0, revision: 4, valueHex: hex(current) });
  f.service.handle({ stage: 'native-model-event', kind: 1, revision: 5, valueHex: hex(status) });
  f.event('state'); f.snapshot(5); f.event('wait-return', '42');
  assert.equal(f.lines.at(-1), 'model-app-snapshot 1\n');
  f.snapshot(5, false);
  assert.equal(f.lines.at(-1), 'model-app-reply 1 1 7b7d\n'); assert.equal(reads, 1);
  f.service.handle({ stage: 'native-app-replied', generation: 1, sequence: 1, result: 0 });
  const count = f.lines.length; f.service.appEvent({ sessionId: 'request-1' }); assert.equal(f.lines.length, count);
  f.service.appEvent({ sessionId: 'request-2' }); f.snapshot(5, false, { ...current, sessionId: 'foreign' });
  assert.equal(f.lines.at(-1), 'cancel\n'); assert.equal(reads, 1);
});
test('app reply fails closed when native ownership acknowledgement is missing', () => {
  const f = launched(); f.event('wait-return', '42'); assert.equal(f.lines.at(-1), 'cancel\n');
});
test('default profile denies even when basic native policy permits', () => {
  const lines = []; const service = new NativeService(line => lines.push(line));
  service.handle({ stage: 'session', action: 'prepare', generation: 1, detail: '42' });
  service.handle({ stage: 'native-model-snapshot', generation: 1, revision: 0, policy: true, profileProvided: true, currentHex: hex(idle), statusHex: hex(stopped) });
  assert.equal(lines.at(-1), 'admit 1 0\n');
});
test('missing vendor configuration denies despite caller qualification', () => {
  const f = fixture(); f.event('prepare', '42');
  f.service.handle({ stage: 'native-model-snapshot', generation: 1, revision: 0, policy: true,
    profileProvided: false, currentHex: hex(idle), statusHex: hex(stopped) });
  assert.equal(f.lines.at(-1), 'admit 1 0\n');
});
test('policy denial cannot be overridden by profile qualification', () => {
  const f = fixture(); f.event('prepare', '42'); f.snapshot(0, false); assert.equal(f.lines.at(-1), 'admit 1 0\n');
});
test('own registration requires independent ownership qualification and a stable baseline', () => {
  const registered = { appId: 'launcher', appStatus: 'registered' };
  const f = fixture(); f.event('prepare', '42'); f.snapshot(0, true, idle, registered);
  assert.equal(f.lines.at(-1), 'admit 1 1\n');
  // Stock bar: whatever the current source, idle apps must be stopped.
  for (const sourceName of ['None', 'HDMI1']) {
    const h = fixture(); h.event('prepare', '42'); h.snapshot(0, true, { ...idle, sourceName }, registered);
    assert.equal(h.lines.at(-1), 'admit 1 1\n');
  }
  const busy = fixture(); busy.event('prepare', '42');
  busy.service.handle({ stage: 'native-model-snapshot', generation: 1, revision: 0, policy: true, profileProvided: true,
    idleAppsStopped: false, currentHex: hex(idle), statusHex: hex(registered) });
  assert.equal(busy.lines.at(-1), 'admit 1 0\n');
  f.event('state'); f.snapshot(0, false, idle, registered);
  assert.equal(f.lines.at(-1), 'state 1 none 0 1\n');
  const g = fixture(() => false); g.event('prepare', '42'); g.snapshot(0, true, idle, registered);
  assert.equal(g.lines.at(-1), 'admit 1 0\n');
});
test('a running app is not an idle baseline; any stopped app is', () => {
  // Stock bar (F008): after an input was shown the TV reports another app, stopped.
  for (const [c, s, admit] of [[current, status, 0], [idle, { appId: 'foreign', appStatus: 'started' }, 0],
    [idle, { appId: 'StreamingService', appStatus: 'stopped' }, 1]]) {
    const f = fixture(); f.event('prepare', '42'); f.snapshot(0, true, c, s);
    assert.equal(f.lines.at(-1), `admit 1 ${admit}\n`);
  }
});
test('source or revision changes during local release cancel before launch', () => {
  for (const [revision, c, s] of [[1, idle, stopped], [0, { ...idle, sessionId: '91' }, stopped], [0, current, status]]) {
    const f = fixture(); f.event('prepare', '42'); f.snapshot(); f.event('state'); f.snapshot(revision, true, c, s);
    assert.equal(f.lines.at(-1), 'cancel\n');
    assert.ok(!f.lines.some(line => line.startsWith('model-launch')));
  }
});
test('submission is not activation, and pre-baseline callbacks are insufficient', () => {
  const f = launched(); assert.equal(f.lines.at(-1), 'launch 1 1\n');
  for (const [kind, value] of [[0, current], [1, status]]) f.service.handle({ stage: 'native-model-event', kind, revision: kind + 1, valueHex: hex(value) });
  f.event('state'); f.snapshot(3); assert.equal(f.lines.at(-1), 'state 1 none 3 1\n');
});
test('activation requires both newer callbacks and the matching request timestamp', () => {
  const f = launched();
  f.service.handle({ stage: 'native-model-event', kind: 0, revision: 4, valueHex: hex(current) });
  f.service.handle({ stage: 'native-model-event', kind: 1, revision: 5, valueHex: hex(status) });
  f.event('state'); f.snapshot(5, true, { ...current, sessionId: '99' }); assert.equal(f.lines.at(-1), 'state 1 none 5 1\n');
  f.event('state'); f.snapshot(5); assert.equal(f.lines.at(-1), 'state 1 42 5 1\n');
});
test('paused, stopped and Home-like sources do not manufacture return intents', () => {
  const f = launched();
  for (const [i, appStatus] of ['paused', 'stopped'].entries()) f.service.handle({ stage: 'native-model-event', kind: 1, revision: i + 4, valueHex: hex({ appId: '42', appStatus }) });
  f.service.handle({ stage: 'native-model-event', kind: 0, revision: 6, valueHex: hex({ sessionId: '101', sourceName: 'launcher' }) });
  assert.ok(!f.lines.some(line => line.startsWith('return ')));
});
test('correlated action errors cancel; unrelated request errors are not ownership evidence', () => {
  const f = launched();
  f.service.handle({ stage: 'native-model-event', kind: 3, revision: 4, request: 8, code: -1 }); assert.equal(f.service.failed, false);
  f.service.handle({ stage: 'native-model-event', kind: 3, revision: 5, request: 7, code: -1 }); assert.equal(f.lines.at(-1), 'cancel\n');
});
test('duplicate submission and replayed notifications cancel without retry', () => {
  const f = launched(); f.event('launch', '42'); assert.equal(f.lines.at(-1), 'cancel\n');
  assert.equal(f.lines.filter(line => line.startsWith('model-launch')).length, 1);
  const g = launched(); const row = { stage: 'native-model-event', kind: 0, revision: 4, valueHex: hex(current) };
  g.service.handle(row); g.service.handle(row); assert.equal(g.lines.at(-1), 'cancel\n');
});
test('denied admission cannot be followed by a launch request', () => {
  const f = fixture(() => false); f.event('prepare', '42'); f.snapshot(); f.event('launch', '42');
  assert.equal(f.lines.at(-1), 'cancel\n'); assert.ok(!f.lines.some(line => line.startsWith('model-launch')));
});
test('a refused admission is retried only from the next launcher generation', () => {
  const f = fixture(() => false); f.event('prepare', '42'); f.snapshot(); assert.equal(f.lines.at(-1), 'admit 1 0\n');
  f.service.qualify = () => true;
  f.service.handle({ stage: 'session', action: 'prepare', generation: 1, detail: '42' }); assert.equal(f.lines.at(-1), 'cancel\n');
  const g = fixture(() => false); g.event('prepare', '42'); g.snapshot(); g.service.qualify = () => true;
  g.service.handle({ stage: 'session', action: 'phase', generation: 2, detail: 'launcher' });
  g.service.handle({ stage: 'session', action: 'prepare', generation: 2, detail: '42' });
  assert.equal(g.lines.at(-1), 'model-snapshot 2\n');
  g.service.handle({ stage: 'native-model-snapshot', generation: 2, revision: 0, policy: true, profileProvided: true, idleAppsStopped: true,
    currentHex: hex(idle), statusHex: hex(stopped) });
  assert.equal(g.lines.at(-1), 'admit 2 1\n');
});
test('a broken command pipe fails closed without throwing or retrying', () => {
  const service = new NativeService(() => { throw new Error('closed'); });
  assert.equal(service.handle({ stage: 'session', action: 'prepare', generation: 1, detail: '42' }), false);
  assert.equal(service.failed, true);
});
test('strict model decoding rejects duplicate fields, escapes, invalid UTF8 and schemas', () => {
  for (const value of ['{"appId":"foreign","appId":"42","appStatus":"started"}', '{"appId":"\\u0034\\u0032","appStatus":"started"}', '{}', 'null', '{']) {
    assert.throws(() => decode(hex(value), ['appId', 'appStatus']));
  }
  assert.throws(() => decode('ff', ['appId', 'appStatus']));
  assert.deepEqual(decode(hex(' { "appId" : "42", "appStatus" : "started" }\n'), ['appId', 'appStatus']), status);
  // Before anything is sent an unknown schema is a refusal; afterwards it cancels.
  const f = fixture(); f.event('prepare', '42'); f.snapshot(0, true, null); assert.equal(f.lines.at(-1), 'admit 1 0\n');
  const g = fixture(); g.event('prepare', '42'); g.snapshot(); g.event('state'); g.snapshot(0, true, null); assert.equal(g.lines.at(-1), 'cancel\n');
});
test('model records tolerate unknown flat scalar keys, the shared rule with model_record.hpp', () => {
  const keys = ['sessionId', 'sourceName'];
  // MTK9655 (rtype-cpu): the current-source record carries sourceStatus.
  assert.deepEqual(decode(hex('{"sessionId":"1796349870282_NotUpdateLastSource","sourceName":"dmp","sourceStatus":"switched"}'), keys),
    { sessionId: '1796349870282_NotUpdateLastSource', sourceName: 'dmp' });
  assert.deepEqual(decode(hex('{"n":-1.5e3,"b":true,"z":null,"sessionId":"7","sourceName":"None","t":"any text: ok"}'), keys),
    { sessionId: '7', sourceName: 'None' });
  const record = (x) => `{"sessionId":"1","sourceName":"dmp",${x}}`;
  assert.equal(decode(hex(record(`"x":"${'é'.repeat(128)}"`)), keys).sourceName, 'dmp');
  for (const value of [record('\f"x":0'), record(`"x":"${'é'.repeat(129)}"`), '{"SessionId":"1","sourceName":"dmp"}', '{"sourceName":"dmp","sourceStatus":"switched"}',
    '{"sessionId":"1","sourceName":"dmp","x":{"a":"b"}}', '{"sessionId":"1","sourceName":"dmp","x":[1]}',
    '{"sessionId":"1","sourceName":"dmp","x":"a","x":"b"}', '{"sessionId":"1","sourceName":"dmp","a b":1}',
    '{"sessionId":"1","sourceName":"dmp",}', '{"sessionId":1,"sourceName":"dmp"}', '{"sessionId":"1","sourceName":"dmp"} x']) {
    assert.throws(() => decode(hex(value), keys), value);
  }
});
test('refusal receipts are diagnostic and never fail a profile session', () => {
  const service = new NativeService(() => {}, { now: () => 100 });
  service.profile = {}; service.route = 'profile-route'; service.generation = 1; // Stand-in for a trusted profile.
  assert.equal(service.receive({ stage: 'native-model-refused', op: 'launch', reason: 'idle-apps', generation: 1 }), true);
  assert.equal(service.receive({ stage: 'native-model-command-refused', command: 'model-launch', reason: 'service-false' }), true);
  assert.equal(service.failed, false);
  service.receive({ stage: 'native-model-submitted', generation: 1, request: 1 });
  assert.equal(service.failed, true); // Other native rows still need route and generation.
});
test('Home/Exit pressed after app already self-exited falls back to model-self-return and ignores trailing exit-profile', () => {
  const messages = require('./native_app_message.cjs');
  for (const profileFirst of [false, true]) {
    const lines = [];
    const ytApp = { appId: '3', native: true, sourceName: 'youtube', statusIds: ['Youtube'], url: 'https://www.youtube.com/tv' };
    const browserApps = { resolve: id => id === '3' ? ytApp : null, launchFields: () => ['-'] };
    const service = new NativeService(line => lines.push(line), {
      qualify: () => true, now: () => 100, allowExit: true, messages, browserApps
    });
    const ev = (action, detail = '', generation = 1) => service.handle({ stage: 'session', action, generation, detail });
    const snap = (revision, c, s) => service.handle({ stage: 'native-model-snapshot', generation: 1, revision, policy: true, profileProvided: true, idleAppsStopped: true, currentHex: hex(c), statusHex: hex(s) });
    ev('prepare', '3'); snap(2, idle, stopped); ev('state'); snap(2, idle, stopped); ev('launch', '3');
    service.handle({ stage: 'native-model-submitted', generation: 1, request: 7 });
    const ytCur = { sessionId: '100', sourceName: 'youtube' }, ytRun = { appId: 'Youtube', appStatus: 'started' };
    service.handle({ stage: 'native-model-event', kind: 0, revision: 3, valueHex: hex(ytCur) });
    service.handle({ stage: 'native-model-event', kind: 1, revision: 4, valueHex: hex(ytRun) });
    ev('state'); snap(4, ytCur, ytRun); ev('wait-return', '3');
    const ytPaused = { appId: 'Youtube', appStatus: 'paused' }, dmpEnd = { sessionId: '_NotUpdateLastSource', sourceName: 'dmp' };
    service.handle({ stage: 'native-model-event', kind: 1, revision: 5, valueHex: hex(ytPaused) });
    service.handle({ stage: 'native-model-event', kind: 0, revision: 8, valueHex: hex(dmpEnd) });
    assert.equal(service.requestExit(), true);
    assert.equal(lines.at(-1), 'model-exit-snapshot 1\n');
    const exitProfileMsg = { callback: 'exit-profile', a: hex(JSON.stringify({ type: 'lastsource', sourceType: 'launcher', id: '206', name: 'launcher' })), b: hex('HDMI3'), c: hex('1') };
    if (profileFirst) assert.equal(service.appEvent(exitProfileMsg), true);
    assert.equal(snap(8, dmpEnd, ytPaused), true);
    assert.equal(lines.at(-1), 'model-self-return-snapshot 1\n');
    if (!profileFirst) assert.equal(service.appEvent(exitProfileMsg), true);
    assert.equal(snap(8, dmpEnd, ytPaused), true);
    assert.equal(lines.at(-1), 'model-self-return 1 8\n');
    assert.equal(service.failed, false);
  }
});
// State-based return: catalog launches with a fake clock and timers.
const APPS = {
  1: { appId: '1', native: true, sourceName: 'netflix' },
  2: { appId: '2', native: true, sourceName: 'amazon', url: 'https://www.primevideo.com/' },
  3: { appId: '3', native: true, sourceName: 'youtube' },
  1671: { appId: '1671', native: false, sourceName: 'browser', url: 'https://example.invalid/9now' },
};
const ytRoute = { callback: 'event', a: hex('nativeAPP'), b: hex('launcher'),
  c: hex({ type: 'AppStatus', source: 'youtube', status: 'paused', parentId: '206', multiview: '', exitway: 'exitByUser' }) };
const rest = { sessionId: '_NotUpdateLastSource', sourceName: 'dmp' };
function tvSession({ allowExit = true } = {}) {
  const lines = [], receipts = [], timers = new Set();
  let clock = 1000, revision = 0, generation = 0;
  const timer = (fn, ms) => { const t = { fn, at: clock + ms }; timers.add(t); return () => timers.delete(t); };
  const browserApps = { resolve: id => APPS[id] ?? null,
    launchFields: app => ({ storeType: 98, url: app.url || '', config: '{}', isGameApp: false }) };
  const service = new NativeService(line => lines.push(line), { qualify: () => true, now: () => clock, allowExit,
    messages: require('./native_app_message.cjs'), browserApps, receipt: row => receipts.push(row), timer });
  const t = {
    lines, receipts, service, get generation() { return generation; }, get revision() { return revision; },
    last: () => lines.at(-1),
    selfReturns: () => lines.filter(l => l.startsWith('model-self-return-snapshot ')).length,
    ev: (action, detail = '', g = generation) => assert.equal(service.handle({ stage: 'session', action, generation: g, detail }), true),
    snap: (c, s, idleAppsStopped = true) => service.handle({ stage: 'native-model-snapshot', generation, revision, policy: true,
      profileProvided: true, idleAppsStopped, currentHex: hex(c), statusHex: hex(s) }),
    model: (kind, value) => assert.equal(service.handle({ stage: 'native-model-event', kind, revision: ++revision, valueHex: hex(value) }), true),
    ack: request => assert.equal(service.handle({ stage: 'native-model-event', kind: 2, revision: ++revision, request, code: 0, valueHex: '' }), true),
    advance: ms => { clock += ms; for (const x of [...timers]) if (x.at <= clock && timers.delete(x)) x.fn(); },
    // Admission from the resting state, launch, activation and the native phase.
    launch(id, statusId, before = { c: idle, s: { appId: 'launcher', appStatus: 'registered' } }) {
      if (generation) t.ev('phase', 'launcher', generation + 1);
      ++generation; clock += 5000;
      t.ev('prepare', id); t.snap(before.c, before.s); assert.equal(t.last(), `admit ${generation} 1\n`);
      t.ev('state'); t.snap(before.c, before.s); t.ev('launch', id);
      assert.equal(service.handle({ stage: 'native-model-submitted', generation, request: 10 + generation }), true);
      const own = { sessionId: String(clock), sourceName: APPS[id].native ? APPS[id].sourceName : 'browser' };
      const run = { appId: statusId, appStatus: 'started' };
      t.model(0, { ...own, sourceName: 'None' }); t.model(0, own); t.model(1, run);
      t.ev('state'); t.snap(own, run); assert.equal(t.last(), `state ${generation} ${id} ${revision} 1\n`);
      t.ev('wait-return', id);
      return { own, run };
    },
    // Settle, snapshot, commit, and the C++ phase row that follows session.returned().
    settleAndReturn(c, s) {
      const count = t.selfReturns();
      t.advance(999); assert.equal(t.selfReturns(), count);
      t.advance(1); assert.equal(t.last(), `model-self-return-snapshot ${generation}\n`);
      t.snap(c, s); assert.equal(t.last(), `model-self-return ${generation} ${revision}\n`);
      t.ev('phase', 'launcher', generation + 1);
      return receipts.filter(r => r.stage === 'native-return').at(-1);
    },
  };
  return t;
}
test('native self-exit returns on model state alone after the None/dmp flicker settles; exitByUser is not needed', () => {
  const t = tvSession(); t.launch('3', 'Youtube');
  const paused = { appId: 'Youtube', appStatus: 'paused' };
  t.model(1, paused); t.advance(5000); assert.equal(t.selfReturns(), 0); // Still on our source.
  t.model(0, { sessionId: 'local_app_24', sourceName: 'dmp' }); t.advance(400);
  t.model(0, { sessionId: '_NotUpdateLastSource', sourceName: 'None' }); t.advance(400);
  t.model(0, rest); assert.equal(t.selfReturns(), 0);
  const receipt = t.settleAndReturn(rest, paused);
  assert.deepEqual(receipt, { stage: 'native-return', rule: 'state', appId: '3', generation: 1, sourceName: 'dmp',
    statusAppId: 'Youtube', appStatus: 'paused', settleMs: 6800, retries: 0 });
  assert.equal(t.service.failed, false);
  // Next launch: a non-monotonic timestamp still fails closed.
  t.ev('phase', 'launcher', 2); t.ev('prepare', '3', 2);
  assert.equal(t.service.handle({ stage: 'native-model-snapshot', generation: 2, revision: t.revision, policy: true, profileProvided: true,
    idleAppsStopped: true, currentHex: hex(rest), statusHex: hex(paused) }), true);
  assert.equal(t.last(), 'admit 2 1\n');
  t.service.now = () => 1000;
  t.ev('state', '', 2); t.service.handle({ stage: 'native-model-snapshot', generation: 2, revision: t.revision, policy: true,
    profileProvided: true, idleAppsStopped: true, currentHex: hex(rest), statusHex: hex(paused) });
  assert.equal(t.service.handle({ stage: 'session', action: 'launch', generation: 2, detail: '3' }), false);
  assert.equal(t.last(), 'cancel\n');
});
test('the exitByUser message neither triggers nor shortens the state-based return; None that stays also returns', () => {
  const t = tvSession(); t.launch('3', 'Youtube');
  const paused = { appId: 'Youtube', appStatus: 'paused' };
  assert.equal(t.service.appEvent(ytRoute), true); assert.equal(t.selfReturns(), 0);
  t.model(1, paused); t.model(0, { sessionId: '_NotUpdateLastSource', sourceName: 'None' });
  assert.equal(t.service.appEvent(ytRoute), true); assert.equal(t.selfReturns(), 0);
  assert.equal(t.settleAndReturn({ sessionId: '_NotUpdateLastSource', sourceName: 'None' }, paused).sourceName, 'None');
});
test('browser app self-exit returns once the source rests and the app reports stopped; paused is not left', () => {
  const t = tvSession(); t.launch('1671', '1671');
  t.model(1, { appId: '1671', appStatus: 'paused' }); t.model(0, rest); t.advance(5000);
  assert.equal(t.selfReturns(), 0);
  assert.deepEqual(t.receipts.filter(r => r.stage === 'native-return-wait').map(r => [r.reason, r.sourceName, r.statusAppId, r.appStatus]),
    [['app-not-left', 'dmp', '1671', 'paused']]);
  const stoppedApp = { appId: '1671', appStatus: 'stopped' };
  t.model(1, stoppedApp);
  const receipt = t.settleAndReturn(rest, stoppedApp);
  assert.equal(receipt.rule, 'state'); assert.equal(receipt.statusAppId, '1671');
});
test('another app or a physical input taking the screen keeps the launcher waiting, logged once per state', () => {
  for (const [c, s] of [[{ sessionId: '_NotUpdateLastSource', sourceName: 'HDMI1' }, { appId: 'Youtube', appStatus: 'paused' }],
    [{ sessionId: '999', sourceName: 'netflix' }, { appId: 'Netflix', appStatus: 'started' }],
    [{ sessionId: '999', sourceName: 'browser' }, { appId: 'Youtube', appStatus: 'stopped' }]]) {
    const t = tvSession(); t.launch('3', 'Youtube');
    t.model(1, { appId: 'Youtube', appStatus: 'paused' }); t.model(0, c); t.model(1, s); t.advance(60000);
    assert.equal(t.selfReturns(), 0); assert.equal(t.service.failed, false);
    const waits = t.receipts.filter(r => r.stage === 'native-return-wait');
    assert.deepEqual(waits.at(-1), { stage: 'native-return-wait', reason: 'screen-taken', appId: '3', generation: 1,
      sourceName: c.sourceName, statusAppId: s.appId, appStatus: s.appStatus });
    assert.equal(new Set(waits.map(JSON.stringify)).size, waits.length);
  }
  // A race to an input between the settled check and the snapshot retries; it never commits.
  const t = tvSession(); t.launch('3', 'Youtube');
  const paused = { appId: 'Youtube', appStatus: 'paused' };
  t.model(1, paused); t.model(0, rest); t.advance(1000);
  assert.equal(t.last(), 'model-self-return-snapshot 1\n');
  t.snap({ sessionId: '_NotUpdateLastSource', sourceName: 'HDMI1' }, paused);
  assert.equal(t.last(), 'model-self-return-snapshot 1\n'); assert.equal(t.service.pending, null);
  t.model(0, { sessionId: '_NotUpdateLastSource', sourceName: 'HDMI1' }); t.advance(60000);
  assert.equal(t.selfReturns(), 1); assert.equal(t.service.failed, false);
});
test('state left over from the previous launch or from before activation never returns the next launch', () => {
  const t = tvSession(); t.launch('3', 'Youtube');
  const ytPaused = { appId: 'Youtube', appStatus: 'paused' };
  t.model(1, ytPaused); t.model(0, rest); t.settleAndReturn(rest, ytPaused);
  t.launch('1', 'Netflix', { c: rest, s: ytPaused });
  t.advance(60000); assert.equal(t.selfReturns(), 1); // No post-activation change yet.
  // The previous app's status, re-published on a resting source after activation.
  t.model(0, rest); t.model(1, ytPaused); t.advance(60000);
  assert.equal(t.selfReturns(), 1); assert.equal(t.service.failed, false);
  assert.equal(t.receipts.filter(r => r.stage === 'native-return-wait').at(-1).statusAppId, 'Youtube');
  // Our launch's own source/session is never the resting state, even as None.
  t.model(1, { appId: 'Netflix', appStatus: 'paused' });
  t.model(0, { sessionId: String(t.service.timestamp), sourceName: 'None' }); t.advance(60000);
  assert.equal(t.selfReturns(), 1);
});
test('two native apps in one session: the learned status name is per launch (Netflix then Prime Video)', () => {
  const t = tvSession(); t.launch('1', 'Netflix');
  const nfPaused = { appId: 'Netflix', appStatus: 'paused' };
  t.model(1, nfPaused); t.model(0, rest); t.settleAndReturn(rest, nfPaused);
  assert.equal(t.service.nativeStatusId, 'Netflix');
  t.launch('2', 'amazon_ignition', { c: rest, s: nfPaused }); // Asserts activation.
  assert.equal(t.service.nativeStatusId, 'amazon_ignition');
  t.model(1, nfPaused); t.model(0, rest); t.advance(5000); assert.equal(t.selfReturns(), 1);
  const primeStopped = { appId: 'amazon_ignition', appStatus: 'stopped' };
  t.model(1, primeStopped);
  const receipt = t.settleAndReturn(rest, primeStopped);
  assert.deepEqual([receipt.rule, receipt.appId, receipt.generation, receipt.statusAppId, receipt.appStatus], ['state', '2', 2, 'amazon_ignition', 'stopped']);
});
test('Home pressed normally keeps the launcher-initiated return and its receipt', () => {
  const t = tvSession(); const { own, run } = t.launch('3', 'Youtube'); t.advance(100);
  assert.equal(t.service.requestExit(), true); assert.equal(t.last(), 'model-exit-snapshot 1\n');
  t.snap(own, run);
  t.service.appEvent({ callback: 'exit-profile', a: hex(JSON.stringify({ type: 'lastsource', sourceType: 'launcher', id: '206', name: 'launcher' })), b: hex('HDMI3'), c: hex('1') });
  const exitTs = String(t.service.exitTimestamp); assert.equal(t.last(), `model-exit 1 ${exitTs}\n`);
  assert.equal(t.service.handle({ stage: 'native-exit-submitted', generation: 1, request: 30 }), true);
  const paused = { appId: 'Youtube', appStatus: 'paused' }, returned = { sessionId: exitTs, sourceName: 'None' };
  t.model(1, paused); t.model(0, returned); t.advance(250);
  t.ack(30); assert.equal(t.last(), 'model-return-snapshot 1\n');
  t.snap(returned, paused); assert.equal(t.last(), `model-return 1 ${t.revision}\n`);
  t.ev('phase', 'launcher', 2);
  assert.equal(t.selfReturns(), 0);
  assert.deepEqual(t.receipts.filter(r => r.stage === 'native-return'), [{ stage: 'native-return', rule: 'launcher', appId: '3', generation: 1,
    sourceName: 'None', statusAppId: 'Youtube', appStatus: 'paused', settleMs: 250, retries: 0 }]);
});
test('Home pressed while the state rule is settling takes the launcher path after the app left', () => {
  const t = tvSession(); t.launch('3', 'Youtube');
  const paused = { appId: 'Youtube', appStatus: 'paused' };
  t.model(1, paused); t.model(0, rest); t.advance(500);
  assert.equal(t.service.requestExit(), true); t.advance(5000);
  assert.equal(t.last(), 'model-exit-snapshot 1\n');
  t.snap(rest, paused); assert.equal(t.last(), 'model-self-return-snapshot 1\n');
  t.snap(rest, paused); assert.equal(t.last(), `model-self-return 1 ${t.revision}\n`);
  t.ev('phase', 'launcher', 2);
  assert.equal(t.receipts.filter(r => r.stage === 'native-return').at(-1).rule, 'launcher-after-left');
});
test('state-based return needs allowExit; busy idle apps or races retry after a new settle, capped at 4', () => {
  const paused = { appId: 'Youtube', appStatus: 'paused' };
  const noExit = tvSession({ allowExit: false }); noExit.launch('3', 'Youtube');
  noExit.model(1, paused); noExit.model(0, rest); noExit.advance(60000);
  assert.equal(noExit.selfReturns(), 0);
  const busy = tvSession(); busy.launch('3', 'Youtube');
  busy.model(1, paused); busy.model(0, rest);
  for (let i = 0; i < 4; ++i) {
    busy.advance(999); assert.equal(busy.selfReturns(), i);
    busy.advance(1); assert.equal(busy.last(), 'model-self-return-snapshot 1\n');
    assert.equal(busy.snap(rest, paused, false), true);
  }
  busy.advance(1000); assert.equal(busy.snap(rest, paused, false), false);
  assert.equal(busy.last(), 'cancel\n');
  const raced = tvSession(); raced.launch('3', 'Youtube');
  raced.model(1, paused); raced.model(0, rest); raced.advance(1000); raced.snap(rest, paused);
  assert.equal(raced.last(), `model-self-return 1 ${raced.revision}\n`);
  assert.equal(raced.service.handle({ stage: 'native-self-return-retry', generation: 1 }), true);
  assert.equal(raced.selfReturns(), 1);
  for (let i = 0; i < 3; ++i) {
    raced.advance(1000); assert.equal(raced.last(), 'model-self-return-snapshot 1\n');
    assert.equal(raced.service.handle({ stage: 'native-self-return-retry', generation: 1 }), true);
  }
  raced.advance(1000); assert.equal(raced.service.handle({ stage: 'native-self-return-retry', generation: 1 }), false);
  assert.equal(raced.last(), 'cancel\n');
});
