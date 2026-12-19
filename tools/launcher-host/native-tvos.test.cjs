'use strict';
/* Tests for the tvOS native Home (lane 3 variant).
 *
 * The component is loaded the way the TV loads it: the vendor bundle is not
 * here, so the component source is evaluated in a sandbox with a stub self, a
 * stub SDK and a stub platform adapter, and the tests drive it with the key
 * codes measured on the TV (findings: the 55M650ME / V0000.09.09C.P0930
 * key map - HOME 36, LAUNCHER 547, SOURCE 505, KEYPAD_INPUT 610,
 * ALLAPP 615, MENU_SRC 409, INFO 410, ENTER 13, BACK 8, arrows 37-40).
 */
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');

const SOURCE = fs.readFileSync(path.join(__dirname, 'native-tvos.js'), 'utf8');
const KEYS = { HOME: 36, LAUNCHER: 547, SOURCE: 505, KEYPAD_INPUT: 610, ALLAPP: 615,
  MENU_SRC: 409, INFO: 410, ENTER: 13, BACK: 8, LEFT: 37, RIGHT: 39, UP: 38, DOWN: 40,
  VOLUME_UP: 411, VOLUME_DOWN: 412, CHANNEL_UP: 415, POWER: 400, MUTE: 413,
  RED: 420, GREEN: 421, YELLOW: 422, BLUE: 423, EPG: 405, MEDIA: 557 };

function setup(options = {}) {
  const calls = [], timers = new Map();
  let next = 0;
  const bodyListeners = new Set();
  const windowListeners = new Set();
  const documentListeners = new Set();
  // The key-up listeners: the engine sends one when the button comes
  // back up, and that is what tells a tap from a hold.
  const bodyUpListeners = new Set();
  const windowUpListeners = new Set();
  const documentUpListeners = new Set();
  // The sets hold the key listeners only: the resize listener is not a key.
  const root = {
    innerWidth: 1920,
    addEventListener(name, fn) {
      if (name === 'key-down') windowListeners.add(fn);
      else if (name === 'key-up') windowUpListeners.add(fn);
    },
    removeEventListener(name, fn) {
      if (name === 'key-down') windowListeners.delete(fn);
      else if (name === 'key-up') windowUpListeners.delete(fn);
    },
    document: {
      addEventListener(name, fn) {
        if (name === 'key-down') documentListeners.add(fn);
        else if (name === 'key-up') documentUpListeners.add(fn);
      },
      removeEventListener(name, fn) {
        if (name === 'key-down') documentListeners.delete(fn);
        else if (name === 'key-up') documentUpListeners.delete(fn);
      },
      body: {
        addEventListener(name, fn) {
          if (name === 'key-down') bodyListeners.add(fn);
          else if (name === 'key-up') bodyUpListeners.add(fn);
        },
        removeEventListener(name, fn) {
          if (name === 'key-down') bodyListeners.delete(fn);
          else if (name === 'key-up') bodyUpListeners.delete(fn);
        }
      }
    }
  };
  const store = new Map(Object.entries(options.storage || {}));
  // The engine's frame callback, when the engine has one. The pans run on
  // it, so a step lands on a display refresh.
  const frames = [];
  if (options.frames) {
    root.requestAnimationFrame = fn => { frames.push(fn); return frames.length; };
    root.cancelAnimationFrame = () => { frames.length = 0; };
  }
  const sdk = {
    key: { KEYMAP: KEYS },
    storage: {
      get: key => store.get(key),
      set: (key, val) => { store.set(key, val); calls.push(['storage:set', key, val]); }
    },
    apc: { CMDMETHOD: { KEY_INPUT_START: 'input' } },
    router: { isCurrentPathEqualTo: () => true }
  };
  // The vendor's clock service, when the test wants to say what it answers.
  if (options.datetime) sdk.datetime = options.datetime;
  if (options.network !== undefined) {
    sdk.me = {
      network: () => ({
        getNetworkAvailableState: () => {
          // A native binding can throw a null - and reading .message off
          // that throws again, inside the catch (audit finding 2).
          if (options.throwNull) throw null;
          if (options.network instanceof Error) throw options.network;
          return { value: options.network };
        },
        getIpAddress: () => options.address || ''
      })
    };
  }
  root.modeljs = options.modeljs || {
    getStringValue: key => (key === 'kilby.sl2.str.network.ssid' ? (options.ssid || '') : ''),
    // The stock Home reads the availability from this model key. The stub
    // stays silent unless a test asks for an answer, so the module path and
    // the model path can be exercised one at a time.
    getIntValue: key => (key === 'kilby.sl2.i32.local.network.available'
      ? options.modeljsAvailable : undefined)
  };
  root._V_SDK_ = { vre: { SDK: () => sdk } };
  let notify;
  root.AlvidaaNativePlatform = (_sdk, callback) => {
    notify = callback;
    return {
      start() {
        calls.push(['start']);
        callback({
          apps: [
            { appId: '1', appName: 'Netflix', img: 'var/local/storeAppIcon/netflix.png' },
            { appId: '2', appName: 'YouTube', img: 'var/local/storeAppIcon/yt.png' },
            { appId: 'vidaa-home', appName: 'Old browser home' },
            { appId: '206', appName: 'Stock Home' },
            { appId: '3', appName: '   ' }
          ],
          sources: [
            // What this TV reports: the tuner (the Home drops it), the
            // AV/SV port, two of the HDMI ports, and the entries the
            // vendor's own apps add - music sharing, AirPlay, screen
            // sharing and the media one.
            { sourceId: 'TV', name: 'TV', hasSignal: false },
            { sourceId: 'AVS', name: 'AV' },
            { sourceId: 'HDMI2', name: 'HDMI2', rename: 'PlayStation 5', hasSignal: true },
            { sourceId: 'HDMI3', name: 'HDMI3', rename: 'Fire TV Stick' },
            { sourceId: 'MusicSharing', name: 'Music Sharing' },
            { sourceId: 'AirPlay', name: 'AirPlay' },
            { sourceId: 'AnyviewCast', name: 'Screen Sharing' },
            { sourceId: 'Media', name: 'Media' }
          ],
          errors: [], waiting: false
        });
      },
      stop() { calls.push(['stop']); },
      refresh() { calls.push(['refresh']); },
      launchApp(id) { calls.push(['launch', String(id)]); },
      changeSource(id) { calls.push(['source', id]); },
      openSettings() { calls.push(['settings']); }
    };
  };
  const context = {
    self: root,
    setTimeout(fn) { const id = ++next; timers.set(id, fn); return id; },
    clearTimeout(id) { timers.delete(id); },
    setInterval(fn) { const id = ++next; timers.set(id, fn); return id; },
    clearInterval(id) { timers.delete(id); }
  };
  // The engine's clock, pinned. The Home reads the wall time from the
  // engine's own Date, so a test that says what the clock says needs a
  // Date that says it.
  // The pin is a holder, so a test can move the clock forward: the cast
  // switch file is read through a three second cache, and only a later
  // clock makes the Home read it again.
  const clock = { at: options.clock };
  if (options.clock) {
    const RealDate = Date;
    context.Date = class extends RealDate {
      constructor(...args) {
        if (args.length === 0) super(clock.at);
        else super(...args);
      }
      static now() { return clock.at; }
    };
  }
  // The engine's file API, when the test wants to say what the cast
  // switch file says. The switch is a file on the TV: the root lane
  // writes it and the Home reads it.
  const castState = { flags: options.castFlags };
  if (options.castFlags !== undefined) {
    context.hisense = {
      file: {
        read: (name, root) => {
          calls.push(['file:read', name, root]);
          if (!/alvidaa_cast\.flags$/.test(name)) return null;
          return castState.flags;
        }
      }
    };
  }
  vm.runInNewContext(SOURCE, context);
  const component = root.AlvidaaNativeHome(sdk);
  const instance = component.data();
  instance.$route = { query: {} };
  for (const [key, fn] of Object.entries(component.methods)) instance[key] = fn.bind(instance);
  // A key event, the way the engine hands one to the page. `repeat` is the
  // engine's flag for a HELD key - and the 2024+ firmware sends it as a
  // NUMBER, so the value is passed through as it arrives.
  const keyEvent = (code, repeat) => ({
    keyCode: code,
    repeat,
    stopped: false,
    stopPropagation() { this.stopped = true; },
    stopImmediatePropagation() { this.stopped = true; },
    preventDefault() { this.defaultPrevented = true; }
  });
  // The event path: the window in the capture phase, then the document, then
  // the body - and a key that was stopped does not reach the next of them.
  const dispatch = (event) => {
    for (const fn of [...windowListeners, ...documentListeners, ...bodyListeners]) {
      if (event.stopped) break;
      fn(event);
    }
    return event;
  };
  const press = (code, repeat) => dispatch(keyEvent(code, repeat));
  // The key coming back up: the engine sends one when the button is
  // released, and that is what tells a tap from a hold.
  const release = (code) => {
    const event = keyEvent(code);
    for (const fn of [...windowUpListeners, ...documentUpListeners, ...bodyUpListeners]) {
      if (event.stopped) break;
      fn(event);
    }
    return event;
  };
  // A tap: the button goes down and comes straight back up.
  const tap = (code) => { press(code); release(code); };
  // The stock Home's hold: the key-down arms a timer, and when it
  // expires the app's own menu opens. This fires that timer.
  const fireHold = () => {
    const pending = Array.from(timers.values());
    const timer = pending.pop();
    if (timer) timer();
    return timer;
  };
  // How many timers are waiting: a repeat must not add one.
  const timerCount = () => timers.size;
  return { root, sdk, component, instance, calls, timers, bodyListeners,
    windowListeners, documentListeners, keyEvent, dispatch, press, release,
    tap, fireHold, timerCount, frames, store, clock, castState,
    notify: () => notify };
}

function flatten(tree) {
  const out = [];
  (function walk(node) {
    if (!node || typeof node !== 'object') return;
    out.push(node);
    for (const child of node.children || []) walk(child);
  }(tree));
  return out;
}

function draw(f) {
  return f.component.render.call(f.instance, (tag, data, children) => ({ tag, data, children }));
}

function byLabel(tree, label) {
  return flatten(tree).find(node => node.data && node.data.attrs &&
    node.data.attrs['aria-label'] === label);
}

function texts(tree) {
  return flatten(tree).filter(node => typeof node.children === 'object' && node.children &&
    node.children.length === 1 && typeof node.children[0] === 'string')
    .map(node => node.children[0]);
}

test('starts once, filters the vendor noise out of the app list, and cleans up', () => {
  const f = setup(), v = f.instance;
  f.component.mounted.call(v);
  f.component.activated.call(v);
  assert.equal(f.calls.filter(c => c[0] === 'start').length, 1);
  assert.deepEqual(v.apps.map(a => a.appId), ['1', '2']);
  assert.deepEqual(v.sources.map(s => s.sourceId), ['AVS', 'HDMI2', 'HDMI3'],
    'the tuner and the share entries are out of the input list');
  assert.equal(f.root.AlvidaaNativeActive, v);
  assert.equal(f.bodyListeners.size, 1);
  f.component.deactivated.call(v);
  assert.equal(f.calls.filter(c => c[0] === 'stop').length, 1);
  assert.equal(f.bodyListeners.size, 0);
  assert.equal(f.root.AlvidaaNativeActive, null);
  f.component.activated.call(v);
  assert.equal(f.calls.filter(c => c[0] === 'start').length, 2);
  v.stop();
});

test('the band is one line of wide plates at the bottom, and no hero', () => {
  const f = setup(), v = f.instance;
  v.start();
  const tree = draw(f);
  assert.ok(byLabel(tree, 'Netflix'), 'the app band is rendered');
  assert.ok(!byLabel(tree, 'All Apps'), 'the All Apps door is gone: the owner does not want it');
  assert.ok(byLabel(tree, 'Settings'), 'the Settings door is rendered');
  // The input line is the last line of the column, and at rest it is below
  // the fold - so it is not drawn. The line itself is covered by the input
  // line test, which pans the band onto it.
  assert.ok(!byLabel(tree, 'PlayStation 5'), 'the line below the fold is not drawn');
  const band = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-app-band']);
  assert.ok(band, 'the band is drawn');
  const bandTop = parseFloat(band.data.style.top);
  const bandHeight = parseFloat(band.data.style.height);
  // The window is the WHOLE screen: a line that leaves the slot keeps rising
  // over the background instead of being cropped by a hard edge (the owner,
  // 2026-12-09: "i want them to keep moving up ... and come over the hero
  // section, like a real tvOS").
  assert.equal(bandTop, 0, 'the band window covers the whole screen');
  assert.equal(bandHeight, 1080, 'the band window is the whole screen');
  // The band itself still sits at the bottom: the window grew, the band did
  // not move.
  assert.equal(parseFloat(band.children[0].data.style.top), 900,
    'the band sits at the bottom of the screen');
  // The owner removed the hero: the name and the OK line are gone.
  assert.equal(flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-hero']), undefined);
  assert.ok(!texts(tree).includes('Press OK to open'), 'the OK cue is gone');
  // The input line is the last line of the column, and at rest it is
  // below the fold: it is not drawn, because the engine rebuilds the tree on
  // every frame and a line nobody can see is a line nobody needs.
  assert.ok(!texts(tree).includes('INPUTS'), 'the line below the fold is not drawn');
  v.stop();
});

test('a line leaving the band is pulled up in front, not cropped and not hidden', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 16 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  // The band pans down a line: the line above rises out of the slot.
  v.handleKey(k.DOWN);
  v.bandPan = 173;
  const tree = draw(f);
  const band = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-app-band']);
  assert.ok(band, 'the band is drawn');
  // The window is the whole screen, so the rising line is not cut by an edge.
  assert.equal(parseFloat(band.data.style.height), 1080);
  // The line that left is still drawn, whole.
  assert.ok(byLabel(tree, 'App 0'), 'the line that left is still there');
  // And nothing is faded out to hide it (the owner: "don't hide the app
  // scroll ... keep the app in front").
  const plates = flatten(tree).filter(n => n.data && n.data.attrs && n.data.attrs['aria-label']);
  assert.ok(plates.length > 0, 'the band plates are drawn');
  assert.ok(plates.every(p => p.data.style.opacity === undefined), 'no plate is faded out');
  // The band is drawn after the top bar, so the rising line comes IN FRONT of
  // the clock and the network pill.
  const flat = flatten(tree);
  const bandAt = flat.indexOf(band);
  const clockAt = flat.findIndex(n => n.data && n.data.attrs && n.data.attrs['data-clock']);
  const netAt = flat.findIndex(n => n.data && n.data.attrs && n.data.attrs['data-date']);
  assert.ok(bandAt > clockAt && bandAt > netAt, 'the band is in front of the top bar');
  v.stop();
});

test('the clock is 12 hour with AM/PM, never 24 hour', () => {
  const f = setup(), v = f.instance;
  v.start();
  const clockText = () => {
    const tree = draw(f);
    const clock = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-clock']);
    return flatten(clock).filter(n => typeof n.children === 'object' && n.children &&
      n.children.length === 1 && typeof n.children[0] === 'string')
      .map(n => n.children[0]).join('');
  };
  v.now = new Date(2026, 11, 9, 15, 50, 0);
  assert.equal(clockText(), '3:50PM', 'the afternoon reads 12 hour with PM');
  v.now = new Date(2026, 11, 9, 9, 5, 0);
  assert.equal(clockText(), '9:05AM', 'the morning reads 12 hour with AM');
  v.now = new Date(2026, 11, 9, 0, 5, 0);
  assert.equal(clockText(), '12:05AM', 'midnight reads 12');
  v.now = new Date(2026, 11, 9, 12, 5, 0);
  assert.equal(clockText(), '12:05PM', 'noon reads 12');
  v.stop();
});

test('the clock is the system clock, not the vendor market clock', () => {
  // Measured on the TV (2026-12-10): the engine's own Date follows the
  // system's zone - 12:14, offset -330, which is IST - while the vendor
  // SDK's datetime service answers with the TV's MARKET zone (Myanmar,
  // +06:30) stamped as if it were UTC, so its UTC fields read 13:14.
  // Reading those as the wall time is what put the Home's clock an hour
  // out, so the market hour must never reach the screen.
  const pinned = new Date(2026, 11, 10, 12, 14, 0).getTime();
  const f = setup({
    clock: pinned,
    datetime: { getLocalDate: () => new Date(pinned + 3600 * 1000) }
  });
  const v = f.instance;
  v.start();
  const tree = draw(f);
  const clock = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-clock']);
  const text = flatten(clock).filter(n => typeof n.children === 'object' && n.children &&
    n.children.length === 1 && typeof n.children[0] === 'string')
    .map(n => n.children[0]).join('');
  assert.equal(text, '12:14PM', 'the clock shows the system hour, not the market hour');
  v.stop();
});

test('the date is on top of the clock, one right edge', () => {
  const f = setup(), v = f.instance;
  v.start();
  const tree = draw(f);
  const date = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-date']);
  const clock = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-clock']);
  assert.ok(date && clock, 'the date and the clock are drawn');
  assert.ok(parseFloat(date.data.style.top) < parseFloat(clock.data.style.top),
    'the date sits above the clock');
  assert.equal(date.data.style.textAlign, 'right');
  assert.equal(clock.data.style.textAlign, 'right');
  assert.equal(date.data.style.left, clock.data.style.left, 'one right edge');
  v.stop();
});

test('the row ends in the Settings door, and it opens its pane', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  assert.equal(v.pane, 'home');
  assert.equal(v.zone, 'apps');
  // The row is the apps, then the Settings door. The All Apps door is
  // gone: the owner does not want it in the band (2026-12-11).
  const items = v.rowItems();
  assert.equal(items.length, 3);
  assert.equal(items[0].kind, 'app');
  assert.equal(items[2].kind, 'settings');
  // UP from the row does not leave the Home: there is no menu bar any more.
  v.handleKey(k.UP);
  assert.equal(v.zone, 'apps');
  // The All Apps page is still there: the ALLAPP key opens it.
  v.handleKey(k.ALLAPP);
  assert.equal(v.pane, 'apps', 'the ALLAPP key opens the All Apps page');
  v.handleKey(k.BACK);
  assert.equal(v.pane, 'home');
  // The Settings door opens the settings pane. It is the last plate now.
  v.handleKey(k.RIGHT);
  v.handleKey(k.RIGHT);
  assert.equal(v.rowIndex, 2);
  v.handleKey(k.ENTER);
  assert.equal(v.pane, 'settings');
  v.handleKey(k.BACK);
  assert.equal(v.pane, 'home');
  v.stop();
});

test('the selector leaves the app row when the focus goes to the input line', () => {
  // The owner, 2026-12-11: moving down off the last line of apps left the
  // selector stuck on that app, and a second focus appeared on the input
  // line.  The band kept drawing its ring because the ring was drawn from
  // the app index alone, with no word on which zone held the focus.
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 16 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  const rings = (width) => flatten(draw(f)).filter(node => node.data && node.data.style &&
    String(node.data.style.border || '').indexOf(width + ' solid rgba(125,211,252') === 0);
  assert.equal(rings('2px').length, 1, 'the focused app carries the ring');
  // DOWN off the last line of apps: there is nothing below it, so the
  // focus goes to the input line under the band.
  v.rowIndex = v.rowItems().length - 1;
  v.handleKey(k.DOWN);
  assert.equal(v.zone, 'inputs', 'the input line took the focus');
  // The band pans down to the input line; the pan is a tween, so it is
  // snapped here - a line that is still off screen is not drawn at all.
  v.snapPan();
  assert.equal(rings('2px').length, 0, 'the app row keeps no ring: the selector was stuck there');
  assert.equal(rings('1px').length, 1, 'the focused input carries the ring instead');
  // UP brings the focus back to the band, and the ring with it.
  v.handleKey(k.UP);
  assert.equal(v.zone, 'apps');
  assert.equal(rings('2px').length, 1, 'the app row has the ring again');
  v.stop();
});

test('the remote walks the app row and the input line', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.handleKey(k.RIGHT);
  assert.equal(v.rowIndex, 1);
  v.handleKey(k.LEFT);
  v.handleKey(k.LEFT);
  assert.equal(v.rowIndex, 0, 'the app row clamps at the first tile');
  v.handleKey(k.DOWN);
  assert.equal(v.zone, 'inputs');
  assert.equal(v.inputIndex, 1, 'the live input takes the focus');
  v.handleKey(k.RIGHT);
  assert.equal(v.inputIndex, 2);
  v.handleKey(k.UP);
  assert.equal(v.zone, 'apps');
  v.stop();
});

test('OK opens an app, switches an input and opens the vendor settings', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.handleKey(k.ENTER);
  // A press on an app waits for the key to come back up: a hold opens the
  // app's own menu, a tap launches it.
  v.releasePress();
  // YouTube is pinned first in the owner's order, so the band opens it.
  assert.deepEqual(f.calls.at(-1), ['launch', '2']);
  v.handleKey(k.DOWN);
  v.handleKey(k.ENTER);
  assert.deepEqual(f.calls.at(-1), ['source', 'HDMI2']);
  v.handleKey(k.UP);
  v.rowIndex = 2;
  v.handleKey(k.ENTER);
  assert.equal(v.pane, 'settings');
  v.listIndex = 0;
  v.handleKey(k.ENTER);
  assert.deepEqual(f.calls.at(-1), ['settings']);
  v.stop();
});

test('the vendor keeps Back on the main Home, this Home takes it anywhere else', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  assert.equal(v.handleKey(k.BACK), false, 'Back on the main Home belongs to the vendor');
  v.handleKey(k.DOWN);
  assert.equal(v.handleKey(k.BACK), true);
  assert.equal(v.pane, 'home');
  assert.equal(v.zone, 'apps');
  v.stop();
});

test('the transport keys are never swallowed', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  for (const key of ['HOME', 'LAUNCHER', 'KEYPAD_INPUT', 'VOLUME_UP',
    'VOLUME_DOWN', 'CHANNEL_UP', 'POWER', 'MUTE', 'RED', 'GREEN', 'YELLOW',
    'BLUE', 'EPG', 'MEDIA']) {
    assert.equal(v.handleKey(k[key]), false, key + ' belongs to the vendor');
  }
  v.stop();
});

test('the Home owns ALLAPP and INFO', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  assert.equal(v.handleKey(k.ALLAPP), true);
  assert.equal(v.pane, 'apps');
  assert.equal(v.handleKey(k.BACK), true);
  assert.equal(v.pane, 'home');
  assert.equal(v.handleKey(k.INFO), true);
  assert.equal(v.info, true);
  assert.equal(v.handleKey(k.INFO), true);
  assert.equal(v.info, false);
  v.stop();
});

test('the MENU button opens the UI settings', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  assert.equal(v.handleKey(k.MENU_SRC), true);
  assert.equal(v.pane, 'settings', 'MENU opens the settings pane, not the input line');
  const tree = draw(f);
  for (const label of ['TV Settings', 'Network', 'Refresh apps & inputs', 'Wallpaper', 'About']) {
    assert.ok(byLabel(tree, label), label + ' is listed');
  }
  v.handleKey(k.BACK);
  assert.equal(v.pane, 'home');
  v.stop();
});

test('the SOURCE button pops the input manager', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  assert.equal(v.handleKey(k.SOURCE), true);
  assert.equal(v.pane, 'input-manager');
  const tree = draw(f);
  for (const name of ['AV', 'PlayStation 5', 'Fire TV Stick']) {
    assert.ok(byLabel(tree, name), name + ' is listed');
  }
  for (const name of ['TV', 'Music Sharing', 'AirPlay', 'Screen Sharing', 'Media']) {
    assert.ok(!byLabel(tree, name), name + ' is out of the list');
  }
  assert.equal(v.inputIndex, 1, 'the live input takes the focus');
  // The shelf is horizontal: LEFT and RIGHT walk it.
  v.handleKey(k.LEFT);
  assert.equal(v.inputIndex, 0);
  v.handleKey(k.RIGHT);
  assert.equal(v.inputIndex, 1);
  v.handleKey(k.ENTER);
  assert.deepEqual(f.calls.at(-1), ['source', 'HDMI2']);
  assert.equal(v.pane, 'home', 'the manager closes after the switch');
  v.stop();
});

test('the key is bound before the vendor can see it, and only once', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  assert.equal(f.windowListeners.size, 1, 'the window hook is bound');
  assert.equal(f.documentListeners.size, 1, 'the document hook is bound');
  assert.equal(f.bodyListeners.size, 1, 'the body hook is the fallback');
  const event = f.press(k.MENU_SRC);
  assert.equal(v.pane, 'settings', 'the key reached the Home');
  assert.ok(event.stopped, 'the key is swallowed, so the vendor never sees it');
  // The same event arriving again must not be handled twice.
  f.press(k.BACK);
  const again = f.keyEvent(k.INFO);
  f.dispatch(again);
  assert.equal(v.info, true, 'INFO opens the card once');
  for (const fn of f.bodyListeners) fn(again);
  assert.equal(v.info, true, 'the same event is never handled twice');
  v.stop();
  assert.equal(f.windowListeners.size, 0);
  assert.equal(f.documentListeners.size, 0);
  assert.equal(f.bodyListeners.size, 0);
});

test('the network indicator reads the vendor network module', () => {
  const f = setup({ network: 1, address: '192.168.0.11', ssid: 'HomeNet' }), v = f.instance;
  v.start();
  assert.equal(v.net.state, 'online');
  assert.equal(v.net.label, 'Wi-Fi');
  assert.equal(v.net.detail, '192.168.0.11');
  v.stop();

  const wired = setup({ network: 1, address: '192.168.0.11' }), w = wired.instance;
  w.start();
  assert.equal(w.net.state, 'online');
  assert.equal(w.net.label, 'Wired');
  w.stop();

  const offline = setup({ network: 0 }), o = offline.instance;
  o.start();
  assert.equal(o.net.state, 'offline');
  assert.equal(o.net.label, 'Offline');
  o.stop();

  const broken = setup({ network: new Error('module is gone') }), b = broken.instance;
  b.start();
  assert.equal(b.net.state, 'unknown', 'a broken module is unknown, never a guess');
  b.stop();

  const missing = setup(), m = missing.instance;
  m.start();
  assert.equal(m.net.state, 'unknown');
  m.stop();
});

test('the vendor model state answers when the SDK module does not', () => {
  const f = setup({ modeljsAvailable: 1, ssid: 'HomeNet' }), v = f.instance;
  v.start();
  assert.equal(v.net.state, 'online');
  assert.equal(v.net.source, 'modeljs');
  assert.equal(v.net.label, 'Wi-Fi');
  v.stop();

  const off = setup({ modeljsAvailable: 0 }), o = off.instance;
  o.start();
  assert.equal(o.net.state, 'offline');
  assert.equal(o.net.label, 'Offline');
  o.stop();
});

test('the indicator never throws, whatever the TV answers', () => {
  const f = setup({ network: { getNetworkAvailableState: () => { throw new Error('boom'); } } });
  const v = f.instance;
  v.start();
  assert.equal(v.net.state, 'unknown');
  v.stop();
});

test('icons are limited to the vendor store cache and the vendor host', () => {
  const f = setup(), v = f.instance;
  v.start();
  assert.equal(v.appIcon({ img: 'var/local/storeAppIcon/DDA4f3f63' }),
    'file:///hisenseUI/var/local/storeAppIcon/DDA4f3f63');
  assert.equal(v.appIcon({ img: 'https://img.vidaahub.com/x.png' }),
    'https://img.vidaahub.com/x.png');
  assert.equal(v.appIcon({ img: 'https://cdn.example.com/evil.png' }), '');
  assert.equal(v.appIcon({ img: 'javascript:alert(1)' }), '');
  assert.equal(v.appIcon({}), '');
  v.stop();
});

test('the app band is a grid of wide plates that moves down, never sideways', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 16 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  assert.equal(v.bandCols(), 5, 'five wide plates fit on one line at 1920');
  assert.equal(v.rowItems().length, 17, 'the band holds the apps and the Settings door');
  assert.equal(v.bandRows(), 4);
  // RIGHT walks the line and stops at its end: the band never slides sideways.
  v.handleKey(k.RIGHT);
  v.handleKey(k.RIGHT);
  assert.equal(v.rowIndex, 2);
  for (let i = 0; i < 10; i++) v.handleKey(k.RIGHT);
  assert.equal(v.rowIndex, 4, 'the line ends at the fifth plate');
  // DOWN moves to the next line, and the band pans down with it.
  v.handleKey(k.DOWN);
  assert.equal(v.rowIndex, 9);
  assert.equal(v.bandOffset(), 173, 'the band pans down by one line');
  v.handleKey(k.DOWN);
  assert.equal(v.rowIndex, 14);
  assert.equal(v.bandOffset(), 353, 'and again by one line');
  v.handleKey(k.UP);
  assert.equal(v.rowIndex, 9);
  // The pan is vertical: the band is never moved sideways.
  const tree = draw(f);
  const band = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-app-band']);
  assert.ok(band, 'the band is rendered');
  const inner = band.children[0];
  assert.match(inner.data.style.transform, /^translateY\(/, 'the band only pans down');
  assert.ok(!/translateX/.test(inner.data.style.transform), 'the band never slides sideways');
  v.stop();
});

test('the band goes down to the short last line before the input line', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  // The owner's own TV: the HDMI 1 tile, fourteen apps and the Settings
  // door - sixteen plates on lines of five, so the last line holds one and
  // the columns under the third one are empty.
  v.sources = [{ sourceId: 'HDMI1', name: 'HDMI 1', hasSignal: true }];
  v.apps = Array.from({ length: 14 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  assert.equal(v.bandCols(), 5, 'five wide plates fit on one line at 1920');
  assert.equal(v.rowItems().length, 16, 'the HDMI tile, the apps and the Settings door');
  assert.equal(v.bandRows(), 4, 'four lines, and the last one is short');
  // Line 3, column 3: there is no plate in that column on the line below.
  v.rowIndex = 12;
  v.handleKey(k.DOWN);
  assert.equal(v.zone, 'apps', 'the focus stays in the band');
  assert.equal(v.rowIndex, 15, 'it takes the nearest plate on the short line below');
  // The plate below, in the same column, when the line below has one.
  v.rowIndex = 10;
  v.handleKey(k.DOWN);
  assert.equal(v.rowIndex, 15, 'the plate below, in the same column');
  // From the last line there is nothing below it: the input line takes it.
  v.rowIndex = 15;
  v.handleKey(k.DOWN);
  assert.equal(v.zone, 'inputs', 'the input line took the focus');
  v.stop();
});

test('the band slides like a page instead of jumping', async () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 16 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  assert.equal(v.bandPan, -7, 'the first line sits in the window');
  v.handleKey(k.DOWN);
  assert.equal(v.rowIndex, 5, 'DOWN moves the focus to the next line');
  assert.equal(v.bandOffset(), 173, 'the target is the next line');
  assert.equal(v.bandPan, -7, 'the band does not jump to the new line');
  await new Promise(resolve => setTimeout(resolve, 380));
  const timer = Array.from(f.timers.values()).pop();
  timer();
  assert.equal(v.bandPan, 173, 'the pan lands on the new line');
  v.stop();
});

test('the band is sorted, without the live TV app, with the HDMI quick tile', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [
    { appId: '3', appName: 'YouTube' },
    { appId: '1', appName: 'Netflix' },
    { appId: '9', appName: 'TV Channels\u25b6' }
  ];
  v.sources = [
    { sourceId: 'TV', name: 'TV' },
    { sourceId: 'HDMI1', name: 'HDMI1' },
    { sourceId: 'HDMI2', name: 'HDMI2' }
  ];
  const items = v.rowItems();
  assert.equal(items[0].kind, 'input', 'the quick switch to the setup box is first');
  assert.equal(items[0].input.sourceId, 'HDMI1');
  assert.equal(items[1].label, 'YouTube', 'the pinned apps come first, in the owner order');
  assert.equal(items[2].label, 'Netflix');
  assert.equal(items.length, 4, 'the live TV app is not on the band');
  assert.ok(!items.some(i => /TV Channels/i.test(i.label)), 'TV Channels is gone');
  // OK on the quick tile switches the source.
  v.rowIndex = 0;
  v.handleKey(k.ENTER);
  assert.deepEqual(f.calls.at(-1), ['source', 'HDMI1']);
  v.stop();
});

test('the apps are in the order the owner asked for', () => {
  const f = setup(), v = f.instance;
  v.start();
  v.apps = [
    { appId: 'a', appName: 'Weather' },
    { appId: 'b', appName: 'TV Browser' },
    { appId: 'c', appName: 'media' },
    { appId: 'd', appName: 'Sony LIV' },
    { appId: 'e', appName: 'Prime Video' },
    { appId: 'f', appName: 'Netflix' },
    { appId: 'g', appName: 'JioHotstar' },
    { appId: 'h', appName: 'YouTube' },
    { appId: 'i', appName: 'Calculator' }
  ];
  const order = Array.from(v.orderedApps(), a => v.appName(a));
  assert.deepEqual(order, [
    'YouTube', 'JioHotstar', 'Netflix', 'Prime Video', 'Sony LIV', 'media',
    'TV Browser', 'Calculator', 'Weather'
  ], 'the pinned apps lead, the rest follow by name');
  // The drawer takes the same order, so the two surfaces agree.
  assert.deepEqual(Array.from(v.gridItems(), i => i.label), order);
  v.stop();
});

test('the input manager is a horizontal shelf of big tiles', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.handleKey(k.SOURCE);
  assert.equal(v.pane, 'input-manager');
  const tree = draw(f);
  const shelf = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-input-manager']);
  assert.ok(shelf, 'the shelf is drawn');
  assert.equal(shelf.data.style.overflow, 'hidden', 'the shelf clips');
  const inner = shelf.children[0];
  assert.match(inner.data.style.transform, /^translateX\(/, 'the shelf slides sideways');
  // Every source is a big tile, not a thin row.
  const tile = byLabel(tree, 'PlayStation 5');
  assert.ok(tile, 'the source is on the shelf');
  assert.ok(parseFloat(tile.data.style.width) >= 150, 'the tiles are big: ' + tile.data.style.width);
  // The name sits under the tile.
  assert.ok(texts(tree).includes('LIVE'));
  assert.ok(texts(tree).includes('STANDBY'));
  v.stop();
});

test('the shelf walks sideways with LEFT and RIGHT, and slides to follow', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.handleKey(k.SOURCE);
  assert.equal(v.inputIndex, 1, 'the live input takes the focus');
  v.handleKey(k.RIGHT);
  assert.equal(v.inputIndex, 2);
  v.handleKey(k.LEFT);
  assert.equal(v.inputIndex, 1);
  // UP and DOWN walk the shelf too, so the old habit still works.
  v.handleKey(k.UP);
  assert.equal(v.inputIndex, 0);
  v.handleKey(k.DOWN);
  assert.equal(v.inputIndex, 1);
  // The pan target keeps the focused tile on screen.
  assert.ok(v.inputPanTarget() >= 0);
  assert.ok(v.inputPanTarget() <= v.inputLayout().maxPan);
  v.stop();
});

test('the Settings pane lists its own items', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.pane = 'settings';
  v.zone = 'settings';
  v.listIndex = 0;
  const tree = draw(f);
  for (const label of ['TV Settings', 'Network', 'Refresh apps & inputs', 'Wallpaper', 'About']) {
    assert.ok(byLabel(tree, label), label + ' is listed');
  }
  v.handleKey(k.DOWN);
  assert.equal(v.listIndex, 1);
  v.handleKey(k.ENTER);
  // The facts are in the pane, so the item opens no card over it.
  assert.equal(v.info, false, 'the Network item opens no card');
  assert.ok(texts(draw(f)).includes('State: unknown (none)'), 'the facts are in the pane');
  v.stop();
});

test('the About says what this Home is, in the pane and under no card', () => {
  // The owner: the About opened two panels at once - the pane and a
  // floating card - and the card never closed by itself.
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.pane = 'settings';
  v.listIndex = 4;
  v.runSetting({ id: 'about' });
  const tree = draw(f);
  assert.ok(texts(tree).includes('Home: tvos native'), 'the About says what this Home is');
  assert.equal(v.info, false, 'and it opened no card');
  assert.ok(!flatten(tree).some(n => n.data && n.data.style && n.data.style.left === '1436px'),
    'no floating card over the pane');
  v.stop();
});

test('the floating card belongs to the Home and never outlives it', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  f.press(k.INFO);
  assert.equal(v.info, true, 'the card is up on the Home');
  f.press(k.MENU_SRC);
  assert.equal(v.pane, 'settings', 'the settings pane is open');
  assert.equal(v.info, false, 'and the card did not follow it');
  f.press(k.BACK);
  assert.equal(v.pane, 'home', 'back leaves the pane');
  assert.equal(v.info, false, 'and the card did not outlive the pane');
  assert.equal(v.about, false, 'the About block went with the pane');
  v.stop();
});

test('a failed action surfaces in the toast instead of throwing', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v._platform.launchApp = () => { throw new Error('app is locked'); };
  v.handleKey(k.ENTER);
  v.releasePress();
  assert.match(v.toast, /Action failed: app is locked/);
  assert.ok(v.toastUntil > Date.now());
  v.stop();
});

test('the All Apps drawer is a page of square plates, sorted like the band', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [
    { appId: '3', appName: 'YouTube' },
    { appId: '1', appName: 'Netflix' },
    { appId: '9', appName: 'TV Channels\u25b6' }
  ];
  v.pane = 'apps';
  v.appIndex = 0;
  // The drawer is sorted by name, the same order the band uses.
  // The component runs in its own realm, so its arrays are not the host's:
  // copy them out before comparing.
  // The pinned order wins over the alphabetical one: YouTube is pinned.
  assert.deepEqual(Array.from(v.gridItems(), i => i.label), ['YouTube', 'Netflix', 'TV Channels']);
  const tree = draw(f);
  assert.ok(byLabel(tree, 'Netflix'), 'the drawer draws the apps');
  assert.ok(texts(tree).includes('ALL APPS'), 'the drawer names itself');
  assert.ok(texts(tree).includes('3 apps'), 'the drawer counts its apps');
  // Every plate is a square, and the focused one grows.
  const tile = byLabel(tree, 'YouTube');
  const size = parseFloat(tile.data.style.width);
  assert.ok(size > 150, 'the plates are big squares: ' + size);
  const other = byLabel(tree, 'Netflix');
  assert.ok(parseFloat(other.data.style.width) < size, 'the focused plate grows');
  v.stop();
});

test('the drawer scrolls with the focus, like a page', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 30 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  v.pane = 'apps';
  v.appIndex = 0;
  // The focused row is always on screen, and the row above it stays as
  // context until the drawer has to scroll.
  assert.equal(v.gridFirstRow(), 0);
  v.appIndex = 6;
  assert.equal(v.gridFirstRow(), 0, 'the first page still shows the focused row');
  v.appIndex = 12;
  assert.equal(v.gridFirstRow(), 1, 'the drawer follows the focus down');
  v.appIndex = 29;
  // 30 apps in 6 columns is 5 rows; the window holds 3, so the last page
  // starts at row 2.
  assert.equal(v.gridFirstRow(), 2);
  v.handleKey(k.DOWN);
  assert.equal(v.appIndex, 29, 'the last row clamps');
  v.handleKey(k.UP);
  assert.equal(v.appIndex, 23);
  v.stop();
});

test('the drawer slides instead of jumping, and keeps the focused row on screen', async () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 30 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  v.pane = 'apps';
  v.appIndex = 0;
  assert.equal(v.gridPan, 0);
  v.handleKey(k.DOWN);
  v.handleKey(k.DOWN);
  assert.equal(v.appIndex, 12, 'two rows down');
  assert.equal(v.gridOffset(), v.gridRowPitch(), 'the target is the next row');
  assert.equal(v.gridPan, 0, 'the drawer does not jump to the new row');
  await new Promise(resolve => setTimeout(resolve, 380));
  const timer = Array.from(f.timers.values()).pop();
  timer();
  assert.equal(v.gridPan, v.gridRowPitch(), 'the drawer lands on the new row');
  v.stop();
});

test('the drawer renders as one clipped window that pans down', () => {
  const f = setup(), v = f.instance;
  v.start();
  v.apps = Array.from({ length: 30 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  v.pane = 'apps';
  v.appIndex = 12;
  const tree = draw(f);
  const grid = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-app-grid']);
  assert.ok(grid, 'the drawer is drawn');
  assert.equal(grid.data.style.overflow, 'hidden', 'the window clips');
  const inner = grid.children[0];
  assert.match(inner.data.style.transform, /^translateY\(/, 'the drawer only pans down');
  assert.ok(!/translateX/.test(inner.data.style.transform), 'the drawer never slides sideways');
  v.stop();
});

test('the drawer is its own surface, and the top bar still reads over it', () => {
  const f = setup(), v = f.instance;
  v.start();
  v.pane = 'apps';
  const tree = draw(f);
  const clock = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-clock']);
  assert.ok(clock, 'the clock is still drawn over the drawer');
  const surface = flatten(tree).find(n => n.data && n.data.attrs && n.data.attrs['data-app-drawer']);
  assert.ok(surface, 'the drawer paints its own surface');
  assert.equal(surface.data.style.backgroundColor, 'rgba(6,8,13,0.94)');
  v.stop();
});

test('the input line on the Home lists every input with its live state', () => {
  const f = setup(), v = f.instance;
  v.start();
  v.pane = 'home';
  v.zone = 'inputs';
  // The band pans to the input line, so the line is on screen.
  v.bandPan = v.bandOffset();
  const tree = draw(f);
  assert.ok(texts(tree).includes('INPUTS'), 'the input line has its label');
  // The device name wins over the port name, the way the TV reports it.
  for (const name of ['AV', 'PlayStation 5', 'Fire TV Stick']) {
    assert.ok(byLabel(tree, name), name + ' is listed');
  }
  assert.ok(texts(tree).includes('LIVE'));
  assert.ok(texts(tree).includes('STANDBY'));
  v.stop();
});

test('the input chips carry the build-time device render', () => {
  const deviceArt = require('./device-art.cjs');
  const f = setup(), v = f.instance;
  f.root.AlvidaaNativeDeviceArt = deviceArt.bundle();
  v.start();
  const hdmi = v.inputArt({ sourceId: 'HDMI2', name: 'HDMI2' });
  assert.match(hdmi, /^data:image\/png;base64,/, 'an unnamed port falls back to the HDMI render');
  const ps = v.inputArt({ sourceId: 'HDMI2', name: 'HDMI2', rename: 'PlayStation 5' });
  assert.match(ps, /^data:image\/png;base64,/);
  assert.notEqual(ps, hdmi, 'a named console gets its own render');
  assert.equal(v.inputArt({ sourceId: '', name: '' }), '');
  assert.equal(v.inputArt(null), '');
  v.stop();
});

test('the ports are shown with a space in the number', () => {
  const f = setup(), v = f.instance;
  v.start();
  assert.equal(v.sourceName({ sourceId: 'HDMI1', name: 'HDMI1' }), 'HDMI 1');
  assert.equal(v.sourceName({ sourceId: 'HDMI3', name: 'HDMI3' }), 'HDMI 3');
  // A name the owner set in the TV's own settings is left alone.
  assert.equal(v.sourceName({ sourceId: 'HDMI2', name: 'HDMI2', rename: 'PlayStation 5' }),
    'PlayStation 5');
  // The id never changes: the switch to a port matches on it.
  assert.equal(v.quickInput(), null, 'this list has no HDMI 1 to jump to');
  assert.equal(v.sourceName({ sourceId: 'HDMI1', name: 'HDMI1' }), 'HDMI 1');
  v.stop();
});

test('the casting entries and the share entries are out of the build', () => {
  const f = setup(), v = f.instance;
  v.start();
  for (const id of ['TV', 'MusicSharing', 'AirPlay', 'AnyviewCast', 'Media']) {
    assert.ok(!v.sources.some(s => s.sourceId === id), id + ' is out of the list');
  }
  v.stop();
});

test('the cast switch on the TV puts the casting entries back', () => {
  const f = setup({ castFlags: 'airplay=1\nscreencast=1\n' }), v = f.instance;
  v.start();
  assert.deepEqual(v.sources.map(s => s.sourceId),
    ['AVS', 'HDMI2', 'HDMI3', 'AirPlay', 'AnyviewCast'],
    'the casting entries come back when the switch says so');
  assert.ok(f.calls.some(c => c[0] === 'file:read' && c[1] === 'local/alvidaa_cast.flags' && c[2] === 8),
    'the switch is read from /var');
  v.stop();
});

test('the Home writes down what the TV reports and what the switch says', () => {
  const f = setup({ castFlags: 'airplay=0\n' }), v = f.instance;
  v.start();
  const write = f.calls.filter(c => c[0] === 'storage:set' && c[1] === 'alvidaa_diag').at(-1);
  assert.ok(write, 'the diagnostic is written');
  const state = JSON.parse(write[2]);
  assert.equal(state.cast.airplay, 0);
  assert.equal(state.cast.api, 1, 'the file API answered');
  assert.ok(state.ports.some(p => p.id === 'AnyviewCast'), 'the raw list is kept');
  v.stop();
});

test('the app tiles are rounded plates and the focused one is marked', () => {
  const f = setup(), v = f.instance;
  v.start();
  const tree = draw(f);
  // The focused tile is the one the band starts on - not the first
  // name in the list: the order is the owner's, not the alphabet's.
  const focusName = v.rowItems()[v.rowIndex].label;
  const tile = byLabel(tree, focusName);
  const style = tile.data.style;
  assert.match(style.borderRadius, /px$/, 'the tile is a rounded plate');
  assert.match(style.boxShadow, /rgba/, 'the focused tile carries a shadow');
  assert.match(style.border, /125,211,252/, 'and the focus ring');
  const otherName = v.rowItems().filter(function (item, n) { return n !== v.rowIndex; })[0].label;
  const other = byLabel(tree, otherName);
  // Only the focused tile keeps a shadow: the engine redraws the whole tree
  // on every frame of a pan, and a blurred shadow on every plate is the
  // most expensive thing in it (the owner, 2026-12-11).
  assert.equal(other.data.style.boxShadow, 'none', 'the other tiles carry no shadow');
  v.stop();
});


test('the pans run on the engine frame callback, so a step lands on a refresh', async () => {
  const f = setup({ frames: true }), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 16 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  v.handleKey(k.DOWN);
  assert.equal(v.bandPan, -7, 'the band does not jump to the new line');
  assert.ok(f.frames.length, 'the pan waits for the frame callback');
  await new Promise(resolve => setTimeout(resolve, 120));
  const before = v.bandPan;
  f.frames.pop()();
  assert.ok(v.bandPan > before, 'the band moves on the frame');
  assert.ok(v.bandPan < 173, 'and it is still on its way');
  v.stop();
});

test('without a frame callback the pans fall back to a 16 ms timer', async () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 16 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  v.handleKey(k.DOWN);
  assert.equal(v.bandPan, -7, 'the band does not jump to the new line');
  await new Promise(resolve => setTimeout(resolve, 380));
  const timer = Array.from(f.timers.values()).pop();
  timer();
  assert.equal(v.bandPan, 173, 'the pan lands on the new line');
  v.stop();
});

test('the movement is quick: the pans and the focus travel are short', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 16 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  // The engine rebuilds the whole tree on every frame of a pan, so a long
  // pan is a long queue of full redraws, and the focus feels slow while
  // it runs (the owner, 2026-12-11: "reduce the animations and effects").
  v.handleKey(k.DOWN);
  assert.equal(v._tweens[0].span, 150, 'the band pan is short');
  // The drawer: the grid pan and the travel of the focus plate.
  v.pane = 'apps';
  v.appIndex = 0;
  v.snapGrid();
  v.handleKey(k.DOWN);
  const spans = v._tweens.map(function (t) { return t.span; });
  assert.ok(spans.indexOf(150) !== -1, 'the drawer pan and the focus travel are short too');
  assert.ok(spans.every(function (s) { return s <= 150; }), 'and nothing on screen moves slowly');
  v.stop();
});

test('the scroll moves evenly: every step is the same size', () => {
  const f = setup({ frames: true }), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 16 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  const from = v.bandPan;
  v.handleKey(k.DOWN);
  const tween = v._tweens[0];
  const distance = 173 - from;
  // A quarter of the way through the pan the band must be a quarter of
  // the way: an eased curve would already be over half way, and the
  // scroll would read as a jump and a crawl.
  tween.started = Date.now() - tween.span * 0.25;
  f.frames.pop()();
  const moved = v.bandPan - from;
  assert.ok(Math.abs(moved - distance * 0.25) < 2,
    'the band moves evenly - it is a quarter of the way, not more');
  v.stop();
});

test('the drawer focus travels to the cell it landed on', async () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 16 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  v.pane = 'apps';
  v.appIndex = 0;
  v.snapGrid();
  const from = { x: v.gridSelX, y: v.gridSelY };
  const to = v.gridCell(6);
  v.handleKey(k.DOWN);
  assert.equal(v.appIndex, 6, 'the focus is one row down');
  assert.notEqual(from.y, to.y, 'the cell it lands on is further down');
  await new Promise(resolve => setTimeout(resolve, 120));
  const timer = Array.from(f.timers.values()).pop();
  timer();
  assert.ok(v.gridSelY > from.y, 'the focus moved down');
  assert.ok(v.gridSelY < to.y, 'and it travelled there instead of jumping');
  v.stop();
});

test('a hold on an app opens its own menu, the way the stock Home does', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [
    { appId: '1', appName: 'Netflix' },
    { appId: '2', appName: 'YouTube' },
    { appId: '3', appName: 'Media' }
  ];
  // A tap: the key goes down and comes straight back up.
  f.press(k.ENTER);
  assert.equal(v.menu, null, 'a tap does not open the menu');
  f.release(k.ENTER);
  assert.deepEqual(f.calls.at(-1), ['launch', '2'], 'a tap launches the app');
  // A hold: the key stays down for the stock Home's 1.3 seconds.
  v.rowIndex = 1;
  f.press(k.ENTER);
  assert.equal(v.menu, null, 'the key going down is not the hold yet');
  f.fireHold();
  assert.ok(v.menu, 'the hold opens the app menu');
  assert.equal(v.menu.name, 'Netflix');
  assert.deepEqual(Array.from(v.menuItems()),
    ['Move forward', 'Move backward', 'Uninstall', 'Reset the order', 'Cancel']);
  const tree = draw(f);
  assert.ok(byLabel(tree, 'Uninstall'), 'the menu is drawn');
  assert.ok(byLabel(tree, 'Netflix'), 'the menu names the app');
  // The key comes back up after the hold: the app must NOT launch now.
  const launched = f.calls.filter(c => c[0] === 'launch').length;
  f.release(k.ENTER);
  assert.equal(f.calls.filter(c => c[0] === 'launch').length, launched,
    'the release after the hold did not launch the app');
  v.stop();
});

test('the engine repeating the held key does not restart the hold', () => {
  // The 2024+ build hands the page `repeat` as 1 and repeats the key
  // while it is held. A repeat is the SAME hold: it must not start a
  // second timer, or the menu would open late - and it must not open
  // the menu on its own, because the repeats come far too fast.
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [{ appId: '1', appName: 'Netflix' }, { appId: '2', appName: 'YouTube' }];
  v.rowIndex = 1;
  f.press(k.ENTER);
  const before = f.timerCount();
  f.press(k.ENTER, 1);
  assert.equal(f.timerCount(), before, 'the repeat did not start a second timer');
  assert.equal(v.menu, null, 'and it did not open the menu by itself');
  f.fireHold();
  assert.ok(v.menu, 'the hold opens the menu');
  assert.equal(v.menu.name, 'Netflix');
  v.stop();
});

test('a hold opens the menu on a build that sends no repeat at all', () => {
  // The hold is a timer, exactly as the stock Home does it: it does not
  // need the engine to repeat the key.
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [{ appId: '1', appName: 'Netflix' }, { appId: '2', appName: 'YouTube' }];
  v.rowIndex = 1;
  f.press(k.ENTER);
  f.fireHold();
  assert.ok(v.menu, 'the hold opens the menu');
  f.release(k.ENTER);
  assert.ok(v.menu, 'and the release does not close it');
  assert.ok(!f.calls.some(c => c[0] === 'launch'), 'the app did not launch');
  v.stop();
});

test('a button that stays down does not pick a menu item', () => {
  // The hold that opened the menu keeps repeating: the menu must not
  // activate an item under the owner's finger.
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [{ appId: '1', appName: 'Netflix' }, { appId: '2', appName: 'YouTube' }];
  v.rowIndex = 1;
  f.press(k.ENTER);
  f.fireHold();
  assert.ok(v.menu);
  f.press(k.ENTER, 1);
  assert.equal(v.menu.index, 0, 'the menu did not move');
  assert.ok(!f.calls.some(c => c[0] === 'launch'), 'nothing was launched');
  v.stop();
});

test('the menu moves the app in the owner order, and keeps it there', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [
    { appId: '1', appName: 'Netflix' },
    { appId: '2', appName: 'YouTube' },
    { appId: '3', appName: 'Media' }
  ];
  v.rowIndex = 1;
  f.press(k.ENTER);
  f.fireHold();
  v.activateMenu();
  assert.deepEqual(Array.from(v.orderedApps(), a => v.appName(a)),
    ['Netflix', 'YouTube', 'Media'], 'the app moved forward');
  assert.deepEqual(JSON.parse(f.store.get('tvos_app_order')), ['1', '2', '3']);
  // It is first now, so the menu offers the other way: the order is
  // ours, so the owner can put it back.
  assert.deepEqual(Array.from(v.menuItems()), ['Move backward', 'Uninstall', 'Reset the order', 'Cancel']);
  assert.equal(v.menu.index, 0, 'the menu stays on the way back');
  v.activateMenu();
  assert.deepEqual(Array.from(v.orderedApps(), a => v.appName(a)),
    ['YouTube', 'Netflix', 'Media'], 'and it moved back');
  v.stop();
});

test('the menu can put the apps back the way they came', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [
    { appId: '1', appName: 'Netflix' },
    { appId: '2', appName: 'YouTube' },
    { appId: '3', appName: 'Media' }
  ];
  v.rowIndex = 1;
  f.press(k.ENTER);
  f.fireHold();
  v.activateMenu();
  assert.deepEqual(Array.from(v.orderedApps(), a => v.appName(a)),
    ['Netflix', 'YouTube', 'Media'], 'the app moved forward');
  v.menu.index = v.menuItems().indexOf('Reset the order');
  v.activateMenu();
  assert.deepEqual(Array.from(v.orderedApps(), a => v.appName(a)),
    ['YouTube', 'Netflix', 'Media'], 'the order is back the way it came');
  assert.deepEqual(JSON.parse(f.store.get('tvos_app_order')), []);
  assert.equal(v.menu, null, 'the menu closes');
  v.stop();
});

test('the menu asks before it removes an app, and the vendor does it', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [
    { appId: '1', appName: 'Netflix', url: 'https://netflix.example/app' },
    { appId: '2', appName: 'YouTube', url: 'https://youtube.example/app' }
  ];
  const removed = [];
  v._platform.removeApp = app => { removed.push(app.appId + '|' + app.url); };
  v.pane = 'apps';
  v.appIndex = 0;
  f.press(k.ENTER);
  f.fireHold();
  assert.ok(v.menu, 'the hold opens the menu in the drawer too');
  v.menu.index = v.menuItems().indexOf('Uninstall');
  v.activateMenu();
  assert.equal(v.menu.confirm, true, 'the menu asks first');
  assert.deepEqual(Array.from(v.menuItems()), ['Uninstall YouTube', 'Keep YouTube']);
  assert.deepEqual(removed, [], 'nothing is removed before the owner says so');
  v.activateMenu();
  assert.deepEqual(removed, ['2|https://youtube.example/app'],
    'the vendor removes the app, with its url');
  assert.equal(v.menu, null, 'the menu closes');
  v.stop();
});

test('the menu does not lock the remote: the volume still reaches the TV', () => {
  // The menu is a panel of this Home, not a lock on the remote. The keys
  // it does not use - the volume, the mute, the power - must still belong
  // to the TV while the menu is up.
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [{ appId: '1', appName: 'Netflix' }];
  v.rowIndex = 0;
  f.press(k.ENTER);
  f.fireHold();
  assert.ok(v.menu, 'the hold opens the menu');
  const volume = f.press(k.VOLUME_UP);
  assert.equal(volume.stopped, false, 'the volume key is not swallowed by the menu');
  // The keys the menu does use are still its own.
  const up = f.press(k.UP);
  assert.equal(up.stopped, true, 'the menu takes the up key');
  assert.equal(v.menu.index, 0, 'and the menu stayed on the first item');
  // The Home's own pane keys are swallowed, so the menu stays modal.
  const menuKey = f.press(k.MENU_SRC);
  assert.equal(menuKey.stopped, true, 'the menu keeps the Home keys to itself');
  assert.equal(v.pane, 'home', 'and the pane did not change under the menu');
  v.stop();
});

test('a failed uninstall says it failed, and does not read as a success', () => {
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [{ appId: '1', appName: 'Netflix' }];
  v._platform.removeApp = function () { throw new Error('the store refused'); };
  v.rowIndex = 0;
  f.press(k.ENTER);
  f.fireHold();
  v.menu.index = v.menuItems().indexOf('Uninstall');
  v.activateMenu();
  assert.equal(v.menu.confirm, true, 'the menu asks first');
  v.activateMenu();
  assert.match(v.toast, /Action failed/, 'the failure is said');
  assert.doesNotMatch(v.toast, /Removing/, 'and it does not read as a success');
  v.stop();
});

test('the toast goes away when its time is up', () => {
  // Nothing else would write to the screen, so the toast used to stay
  // there until the next key press.
  const f = setup(), v = f.instance;
  v.start();
  v.say('hello');
  assert.equal(v.toast, 'hello');
  v.toastUntil = Date.now() - 1;
  v.tick();
  assert.equal(v.toast, '', 'the toast is gone');
  v.stop();
});

test('the drawer builds only the rows the window shows', () => {
  const f = setup(), v = f.instance;
  v.start();
  // The names are padded, so the order the Home sorts them in is the
  // order they are written in.
  v.apps = Array.from({ length: 19 }, (_, i) => ({
    appId: String(i), appName: 'App ' + (i < 10 ? '0' + i : String(i))
  }));
  v.pane = 'apps';
  v.appIndex = 18;
  v.snapGrid();
  const names = texts(draw(f));
  assert.ok(names.includes('App 18'), 'the focused app is drawn');
  assert.ok(!names.includes('App 00'), 'the row above the window is not built');
  assert.ok(names.includes('App 12'), 'the row in the window is built');
  v.stop();
});

test('a live input in the band carries a red LIVE hint', () => {
  // HDMI 1 is active, but the icon is the same whether it is live or not -
  // so the tile says so, in red.
  const f = setup(), v = f.instance;
  v.start();
  v.sources = [
    { sourceId: 'HDMI1', name: 'HDMI1', hasSignal: true },
    { sourceId: 'TV', name: 'TV', hasSignal: false }
  ];
  v.bandPan = v.bandOffset();
  const tree = draw(f);
  const hint = flatten(tree).find(node => node.children && node.children.length === 1 &&
    node.children[0] === 'LIVE');
  assert.ok(hint, 'the live input is marked LIVE in the band');
  assert.equal(hint.data.style.color, '#f87171', 'and the hint is red');
  // A port with nothing plugged into it says nothing.
  v.sources[0].hasSignal = false;
  const idle = draw(f);
  assert.ok(!texts(idle).includes('LIVE'), 'an idle port carries no hint');
  v.stop();
});

test('the Home renders with no apps and no inputs', () => {
  const f = setup(), v = f.instance;
  v.start();
  v.apps = [];
  v.sources = [];
  const tree = draw(f);
  assert.ok(tree, 'the tree is built');
  assert.ok(texts(tree).includes('The TV reports no apps'));
  v.stop();
});

test('the cast switch on the TV flips the casting entries while the Home is up', () => {
  // The switch is a file on the TV: the root lane writes it while the Home
  // is up, and the Home follows it - no new bundle, no restart. This
  // branch had no test at all (audit finding 7).
  const f = setup({ castFlags: 'airplay=0\nscreencast=0\n', clock: Date.parse('2026-12-11T10:00:00Z') }), v = f.instance;
  v.start();
  assert.ok(!v.sources.some(s => s.sourceId === 'AirPlay'), 'the casting entry is out');
  // The root lane turns the AirPlay receiver on.
  f.castState.flags = 'airplay=1\nscreencast=0\n';
  // The flag file is read through a three second cache, and the Home looks
  // at it every fifth tick.
  f.clock.at += 5000;
  for (let i = 0; i < 5; i++) v.tick();
  assert.ok(v.sources.some(s => s.sourceId === 'AirPlay'), 'the casting entry is back');
  v.stop();
});

test('a held OK on a build that sends no repeat does not uninstall an app', () => {
  // The engine repeats the key that is still down. On a build that sends no
  // repeat flag at all, the repeat looks like a fresh press - and the first
  // menu item of an app that is not in the owner's order is "Uninstall"
  // (audit finding 1).
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = [{ appId: '1', appName: 'Netflix' }];
  v.rowIndex = 0;
  f.press(k.ENTER);
  f.fireHold();
  assert.ok(v.menu, 'the hold opens the menu');
  assert.equal(v.menuItems()[0], 'Uninstall', 'and the first item is the one that hurts');
  // The engine repeats the key that is still down - with no repeat flag.
  f.press(k.ENTER);
  assert.equal(v.menu.index, 0, 'the repeat did not pick the menu item');
  assert.ok(!v.menu.confirm, 'and it did not even ask to confirm it');
  // The button comes back up, and then a fresh press works again.
  f.release(k.ENTER);
  f.press(k.ENTER);
  assert.ok(v.menu.confirm, 'a fresh press after the release works');
  v.stop();
});

test('a null from the TV network module does not freeze the Home', () => {
  // A native binding can throw a null. Reading .message off that throws
  // again - inside the catch - and the exception escapes the tick, so the
  // clock, the network pill and the toast stop for good (audit finding 2).
  const f = setup({ throwNull: true, network: 1, clock: Date.parse('2026-12-11T10:00:00Z') }), v = f.instance;
  v.start();
  assert.equal(f.root.AlvidaaNativeActive, v, 'the Home is fully started');
  assert.doesNotThrow(() => v.tick());
  // The pill still answers: the throw was caught, and the Home says what
  // the TV said instead of losing the indicator altogether.
  assert.ok(v.net, 'the indicator is still there');
  assert.ok(v.net.problem, 'and it says what went wrong: ' + v.net.problem);
  // The clock still moves: a tick a minute later updates it.
  const first = v.now.getTime();
  f.clock.at += 60000;
  v.tick();
  assert.notEqual(v.now.getTime(), first, 'the clock still moves');
  v.stop();
});

test('the band follows the focus when the TV changes the app list', () => {
  // The app list can shrink under the owner (an uninstall, a TV-side
  // change). The focus is clamped, and the band has to move with it -
  // otherwise the focused plate is drawn off its own line (audit finding 3).
  const f = setup(), v = f.instance, k = KEYS;
  v.start();
  v.apps = Array.from({ length: 16 }, (_, i) => ({ appId: String(i), appName: 'App ' + i }));
  // The band is on the line below (the audit's own repro: bandPan 173).
  v.bandPan = 173;
  v.handleKey(k.DOWN);
  // The TV reports one app now.
  f.notify()({ apps: [{ appId: '1', appName: 'Netflix' }], sources: [], errors: [], waiting: false });
  assert.equal(v.bandPan, v.bandOffset(), 'the band sits on the focused line');
  v.stop();
});

test('every HDMI port the TV reports is kept, not only the first three', () => {
  // The input list used to be a fixed table of three HDMI ports, so a TV
  // with a fourth port lost it (audit finding 5). The rule is a pattern
  // now, not a table.
  const f = setup(), v = f.instance;
  v.start();
  f.notify()({
    apps: [],
    sources: [
      { sourceId: 'HDMI1', name: 'HDMI1' },
      { sourceId: 'HDMI2', name: 'HDMI2' },
      { sourceId: 'HDMI3', name: 'HDMI3' },
      { sourceId: 'HDMI4', name: 'HDMI4' },
      { sourceId: 'HDMI5', name: 'HDMI5' },
      { sourceId: 'AVS', name: 'AV' },
      { sourceId: 'TV', name: 'TV' },
      { sourceId: 'Media', name: 'Media' }
    ],
    errors: [], waiting: false
  });
  assert.deepEqual(v.sources.map(s => s.sourceId),
    ['HDMI1', 'HDMI2', 'HDMI3', 'HDMI4', 'HDMI5', 'AVS'],
    'every HDMI port and the AV port, and nothing else');
  v.stop();
});
