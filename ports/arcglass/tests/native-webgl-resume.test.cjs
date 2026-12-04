'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const source = fs.readFileSync(path.join(__dirname, '../tools/native-webgl-host.js'), 'utf8');
const wallStart = Date.UTC(2026, 0, 1, 12, 34, 10);

async function fixture(search = '', embedded = false) {
  let time = 0, nextId = 0, index = 2, keyCount = 0, alive = true;
  const frames = new Map(), timers = new Map(), draws = [], listeners = new Map();
  const document = {
    hidden: false, visibilityState: 'visible',
    querySelector: name => name === 'canvas' ? canvas : {},
    addEventListener(name, callback) { listeners.set(name, callback); },
  };
  const gl = {getExtension() { return {loseContext() {}}; }};
  const canvas = {addEventListener() {}, getContext: () => gl, focus() {}};
  let notifyPresentation;
  const surface = {hidden:false, contains:element=>element===canvas};
  if (embedded) canvas.closest = () => surface;
  class MutationObserver {
    constructor(callback) { notifyPresentation=callback; }
    observe() {}
    disconnect() { notifyPresentation=null; }
  }
  const memory = new WebAssembly.Memory({initial: 1});
  const wasm = {memory, alloc: () => 1, release() {}, catalog_load: () => 1, prepare: () => 1,
    metric(n) { return [1, draws.length, keyCount, 1, index, 0, 0, 0, 0, Number(alive)][n]; },
    key(key) { keyCount++; index = Math.min(5, Math.max(0, index + (key === 0 ? -1 : key === 1 ? 1 : 0))); return 1; },
    draw(w, h, hour, minute, at) { draws.push({w, h, hour, minute, at}); return 1; },
    shutdown() { alive = false; return 1; },
  };
  class WallDate extends Date {
    constructor(...args) { super(...(args.length ? args : [wallStart + time])); }
    static now() { return wallStart + time; }
  }
  const window = {ArcGlassTextureStream: {load: async () => ({bytes: 1})}};
  const sandbox = {document, window, MutationObserver, location: {pathname: '/', search}, URL, URLSearchParams, TextEncoder, TextDecoder,
    AbortController, WeakRef, performance: {now: () => time}, Date: WallDate,
    fetch: async () => ({ok: true, arrayBuffer: async () => new ArrayBuffer(1)}),
    WebAssembly: {Module: {imports: () => []}, compile: async () => ({}), instantiate: async () => ({exports: wasm})},
    requestAnimationFrame(fn) { const id = nextId++; frames.set(id, fn); return id; },
    cancelAnimationFrame(id) { frames.delete(id); },
    setTimeout(fn, ms) { const id = nextId++; timers.set(id, {fn, due: time + ms}); return id; },
    clearTimeout(id) { timers.delete(id); }, clearInterval() {},
  };
  await vm.runInNewContext(source, sandbox);
  const demo = window.ArcGlassDemo;
  assert.equal(demo.snapshot().ready, true);
  function at(ms) { assert.ok(ms >= time); time = ms; }
  function frame(ms) {
    at(ms);
    // Model one display refresh. Callbacks scheduled by it await another refresh.
    for (const [id, fn] of [...frames]) if (frames.delete(id)) fn(ms);
  }
  function clock(ms) {
    at(ms);
    for (const [id, t] of [...timers]) if (t.due <= ms && timers.delete(id)) t.fn();
  }
  function visibility(hidden) {
    document.hidden = hidden;
    document.visibilityState = hidden ? 'hidden' : 'visible';
    listeners.get('visibilitychange')();
  }
  function key(key, options = {}) {
    const event = {key, isTrusted: true, repeat: false, prevented: false,
      preventDefault() { this.prevented = true; }, ...options};
    listeners.get('keydown')(event);
    return event;
  }
  function settle() { for (let t = 16; t <= 640; t += 16) frame(t); }
  return {demo, draws, frames, timers, at, frame, clock, visibility, key, settle, document, surface,
    notifyPresentation: () => { if (notifyPresentation) notifyPresentation(); }};
}

test('a retained Home container and its document must both be visible before resuming', async () => {
  const f = await fixture('', true);
  f.frame(16);
  const previous = f.demo.snapshot();
  f.surface.hidden = true;
  assert.equal(f.key('ArrowRight').prevented, false, 'hidden even before the mutation callback runs');
  f.notifyPresentation();
  f.visibility(true);
  f.visibility(false);
  f.frame(500);
  assert.equal(f.draws.length, previous.frames);
  assert.equal(f.demo.presentationEpoch, 1);
  f.surface.hidden = false;
  f.notifyPresentation();
  f.frame(516);
  assert.equal(f.demo.snapshot().warmResume.sequence, 1);
  assert.equal(f.demo.snapshot().index, previous.index);
  f.document.activeElement = {};
  assert.equal(f.key('ArrowLeft').prevented, false, 'outside control keeps focus');
  f.document.activeElement = null;
  assert.equal(f.key('ArrowLeft').prevented, true);
  assert.equal(f.demo.snapshot().index, previous.index - 1);
  await f.demo.stop('test');
  f.surface.hidden = true;
  f.notifyPresentation();
  assert.equal(f.demo.presentationEpoch, 2);
});

test('settled Home sleeps until the next clock minute and redraws once', async () => {
  const f = await fixture();
  f.settle();
  const count = f.draws.length;
  assert.equal(f.frames.size, 0);
  assert.equal(f.timers.size, 1);
  assert.equal([...f.timers.values()][0].due, 50000);
  f.clock(49999);
  assert.equal(f.draws.length, count);
  f.clock(50000);
  assert.equal(f.frames.size, 1);
  f.frame(50016);
  assert.equal(f.draws.length, count + 1);
  assert.equal(f.draws.at(-1).minute, new Date(wallStart + 50016).getMinutes());
  assert.equal(f.frames.size, 0);
  assert.equal([...f.timers.values()][0].due, 110000);
});

test('return draws the retained scene on the next refresh, even with a stale callback', async () => {
  const f = await fixture();
  f.frame(16);
  const canceled = [...f.frames.values()][0];
  f.visibility(true);
  assert.equal(f.frames.size, 0);
  f.at(5000);
  f.visibility(false);
  f.visibility(false);
  canceled(5000);
  assert.equal(f.frames.size, 1);
  assert.equal(f.draws.length, 1);
  f.frame(5016);
  assert.equal(f.draws.length, 2);
  assert.equal(f.frames.size, 0);
  const state = f.demo.snapshot();
  assert.equal(state.prepares, 1);
  assert.equal(state.index, 2);
  assert.equal(state.warmUploads, 0);
  assert.equal(state.warmResume.firstDrawAtMs - state.warmResume.visibleAtMs, 16);
  assert.equal(state.warmResume.firstNavigationAtMs, null);
});

test('input wakes idle Home and animation completes before it sleeps again', async () => {
  const f = await fixture('?clock=09:14');
  f.settle();
  assert.equal(f.frames.size, 0);
  assert.equal(f.timers.size, 0, 'a fixed clock has no minute updates');
  f.at(4000);
  f.key('ArrowLeft');
  f.at(4001);
  f.key('ArrowRight');
  assert.equal(f.frames.size, 1);
  const count = f.draws.length;
  for (let t = 4016; t <= 4640; t += 16) f.frame(t);
  assert.ok(f.draws.length > count + 1);
  assert.equal(f.frames.size, 0);
  assert.deepEqual([f.draws.at(-1).hour, f.draws.at(-1).minute], [9, 14]);
});

test('only a trusted, nonrepeated focus move contributes navigation timing for its return', async () => {
  const f = await fixture();
  f.settle();
  f.visibility(true);
  f.at(5000);
  assert.equal(f.key('ArrowRight').prevented, false);
  f.visibility(false);
  f.demo.key(0);
  f.key('ArrowLeft', {isTrusted: false});
  f.key('ArrowRight', {repeat: true});
  f.key('ArrowDown');
  assert.equal(f.demo.snapshot().warmResume.firstNavigationAtMs, null);
  f.at(5004);
  f.key('ArrowRight');
  let state = f.demo.snapshot();
  assert.equal(state.warmResume.firstNavigationAtMs - state.warmResume.visibleAtMs, 4);
  assert.equal(state.warmResume.firstDrawAtMs, null, 'input can precede the first draw');
  f.frame(5016);
  f.at(5032);
  f.key('ArrowLeft');
  assert.equal(f.demo.snapshot().warmResume.firstNavigationAtMs, 5004);
  f.visibility(true);
  f.at(7500);
  f.visibility(false);
  state = f.demo.snapshot();
  assert.equal(state.warmResume.sequence, 2);
  assert.equal(state.warmResume.firstNavigationAtMs, null);
});

test('hidden and retired renderers ignore idle timers, keys and queued draws', async () => {
  const f = await fixture();
  f.settle();
  const oldTimer = [...f.timers.values()][0].fn;
  const count = f.draws.length;
  f.visibility(true);
  f.clock(50000);
  oldTimer();
  assert.equal(f.timers.size, 0);
  assert.equal(f.frames.size, 0);
  assert.equal(f.demo.key(0), false);
  f.visibility(false);
  const oldFrame = [...f.frames.values()][0];
  await f.demo.stop('fixture-exit');
  oldFrame();
  assert.equal(f.key('ArrowLeft').prevented, false);
  assert.equal(f.demo.key(0), false);
  f.visibility(true);
  f.visibility(false);
  f.frame(50016);
  assert.equal(f.draws.length, count);
  assert.equal(f.frames.size, 0);
  assert.equal(f.demo.snapshot().nativeMemoryReferenceReleased, true);
});

test('the first trusted move is timed to its completed draw, regardless of when the test sends LEFT', async () => {
  for (const beforeFirstDraw of [false, true]) {
    const f = await fixture();
    f.settle();
    f.visibility(true);
    f.at(5000);
    f.visibility(false);
    if (!beforeFirstDraw) f.frame(5016);
    const keyTime = beforeFirstDraw ? 5003 : 8103;
    f.at(keyTime);
    f.key('ArrowLeft');
    assert.equal(f.demo.snapshot().warmResume.firstNavigationDrawAtMs, null);
    f.frame(keyTime + 12);
    const trace = f.demo.snapshot().warmResume;
    assert.equal(trace.firstNavigationDrawAtMs - trace.firstNavigationAtMs, 12);
    assert.equal(trace.firstDrawAtMs, beforeFirstDraw ? keyTime + 12 : 5016);
    f.at(keyTime + 15);
    f.key('ArrowRight');
    f.frame(keyTime + 26);
    assert.equal(f.demo.snapshot().warmResume.firstNavigationDrawAtMs, keyTime + 12);
  }
});

test('a second input or app departure before drawing leaves the first move unmeasured', async () => {
  for (const interrupt of ['direction', 'hide', 'retire']) {
    const f = await fixture();
    f.settle();
    f.visibility(true);
    f.at(5000);
    f.visibility(false);
    f.key('ArrowLeft');
    if (interrupt === 'direction') f.key('ArrowRight');
    if (interrupt === 'hide') f.visibility(true);
    if (interrupt === 'retire') await f.demo.stop('test');
    f.frame(5016);
    assert.equal(f.demo.snapshot().warmResume.firstNavigationDrawAtMs, null);
    if (interrupt === 'hide') {
      f.visibility(false);
      f.frame(5032);
      assert.equal(f.demo.snapshot().warmResume.sequence, 2);
      assert.equal(f.demo.snapshot().warmResume.firstNavigationDrawAtMs, null);
    }
  }
});
