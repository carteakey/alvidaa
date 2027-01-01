'use strict';
/* Tests for the tvOS Top Shelf native Home (lane 3 variant tvos-topshelf).
 *
 * The component is evaluated in a sandbox with a stub self, a stub SDK and a
 * stub platform adapter, the way native-tvos.test.cjs does it, and driven
 * with the vendor KEYMAP codes (HOME 36, LAUNCHER 547, SOURCE 505,
 * KEYPAD_INPUT 610, ALLAPP 615, MENU_SRC 409, INFO 410, ENTER 13, BACK 8,
 * arrows 37-40).
 */
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const crypto = require('node:crypto');

const FILE = path.join(__dirname, 'native-tvos-topshelf.js');
const SOURCE = fs.readFileSync(FILE, 'utf8');
const ICONS = require('./topshelf-glass.cjs').icons();
const KEYS = { HOME: 36, LAUNCHER: 547, SOURCE: 505, KEYPAD_INPUT: 610, ALLAPP: 615,
  MENU_SRC: 409, INFO: 410, ENTER: 13, BACK: 8, LEFT: 37, RIGHT: 39, UP: 38, DOWN: 40,
  VOLUME_UP: 411, VOLUME_DOWN: 412, CHANNEL_UP: 415, POWER: 400, MUTE: 413, VK_7: 55,
  RED: 420, PLAY: 415, EPG: 405 };

const APPS = [
  { appId: '10', appName: 'YouTube', img: 'var/local/storeAppIcon/yt.png' },
  { appId: '11', appName: 'Netflix', img: 'https://img.vidaahub.com/netflix.png', promotionalPic: 'https://img.vidaahub.com/vidaa/promo-netflix.jpg' },
  { appId: '12', appName: 'Zattoo' },
  { appId: '13', appName: 'Prime Video', img: 'http://evil.example.com/p.png', promotionalPic: 'http://evil.example.com/promo.jpg' },
  { appId: '14', appName: 'Disney+' },
  { appId: '15', appName: 'Apple TV' },
  { appId: '16', appName: 'Arte' },
  { appId: '17', appName: 'TV Channels\u25b6' },
  { appId: 'vidaa-home', appName: 'Old browser home' },
  { appId: '206', appName: 'Stock Home' },
  { appId: '18', appName: '   ' }
];
const SOURCES = [
  { sourceId: 'TV', name: 'TV' },
  { sourceId: 'HDMI1', name: 'HDMI1', rename: 'Apple TV 4K', hasSignal: 1 },
  { sourceId: 'HDMI2', name: 'HDMI2' },
  { sourceId: 'AVS', name: 'AV' },
  { sourceId: 'Media', name: 'Media' },
  { sourceId: 'MusicSharing', name: 'Music Sharing' }
];

function setup(options = {}) {
  const calls = [], timers = new Map();
  let next = 0;
  const listeners = { window: [], document: [], body: [] };
  const up = { window: [], document: [], body: [] };
  function target(name) {
    return {
      addEventListener(type, fn, capture) {
        if (type === 'key-down') listeners[name].push({ fn, capture });
        if (type === 'key-up') up[name].push({ fn, capture });
      },
      removeEventListener(type, fn) {
        if (type === 'key-down') listeners[name] = listeners[name].filter(l => l.fn !== fn);
        if (type === 'key-up') up[name] = up[name].filter(l => l.fn !== fn);
      }
    };
  }
  const root = Object.assign(target('window'), { innerWidth: options.width || 1920 });
  root.document = Object.assign(target('document'), { body: target('body') });
  const store = new Map(Object.entries(options.storage || {}));
  const sdk = {
    key: { KEYMAP: KEYS },
    storage: { get: k => store.get(k), set: (k, v) => { store.set(k, v); calls.push(['storage', k, v]); } },
    apc: { CMDMETHOD: { KEY_INPUT_START: 'input' } },
    router: { isCurrentPathEqualTo: () => options.path ? options.path === '/Launcher' : true }
  };
  if (options.network !== undefined) {
    sdk.me = { network: () => ({
      getNetworkAvailableState: () => {
        if (options.network === 'throw-null') throw null; // eslint-disable-line no-throw-literal
        return { value: options.network };
      },
      getIpAddress: () => '192.0.2.50'
    }) };
  }
  // The TV's model: a few values, and the actions it was asked for.
  const model = Object.assign({ 'kilby.sl2.i32.timerfunctions.hotelmode.sleep.timer': 0, 'kilby.sl2.i32.sound.main.mute': 0 }, options.model);
  root.modeljs = options.modeljs || { getIntValue: k => model[k], setIntValue: (k, n) => { model[k] = n; calls.push(['set', k.split('.').pop(), n]); },
    invoke: (k, args) => { calls.push(['invoke', k, Array.from(args).join()]); }, getStringValue: () => '' };
  sdk.me = Object.assign({ req: () => ({ open: (page, q) => { calls.push(['page', page, q.id]); } }) }, sdk.me);
  let notify;
  root.AlvidaaNativePlatform = (_sdk, cb) => {
    notify = cb;
    return {
      start() { calls.push(['start']); cb({ apps: options.apps || APPS, sources: options.sources || SOURCES }); },
      stop() { calls.push(['stop']); },
      refresh() { calls.push(['refresh']); },
      launchApp(id) { calls.push(['launch', String(id)]); },
      changeSource(id) { calls.push(['source', id]); },
      openSettings() { calls.push(['settings']); },
      removeApp(app) { calls.push(['remove', String(app.appId)]); }
    };
  };
  root.AlvidaaNativeDeviceArt = { pngRules: [['apple\\s*tv', 'apple-tv']], pngFallback: 'hdmi',
    pngs: { 'apple-tv': 'data:image/png;base64,QUFB', hdmi: 'data:image/png;base64,QkJC' },
    doors: { apps: 'data:image/png;base64,Q0ND', settings: 'data:image/png;base64,RERE' } };
  if (options.art !== false) {
    root.AlvidaaTopshelfArt = { schema: 1, apps: {
      '10': { tile: 'data:image/jpeg;base64,VElMRTEw', bg: 'data:image/jpeg;base64,QkcxMA==' },
      '11': { tile: 'data:image/jpeg;base64,VElMRTEx', bg: 'data:image/jpeg;base64,QkcxMQ==', art: 'data:image/jpeg;base64,QVJUMTE=' },
      '12': { tile: 'data:image/jpeg;base64,VElMRTEy', apple: 'data:image/jpeg;base64,QVBQTEUx' },
      '14': { tile: 'javascript:alert(1)' }
    } };
  }
  root.AlvidaaTopshelfGlass = { scrim: 'data:image/png;base64,U0NS', glare: 'data:image/png;base64,R0xB', shade: 'data:image/png;base64,U0hB', lift: 'data:image/png;base64,TElG', dock: 'data:image/png;base64,RE9D' };
  Object.assign(root.AlvidaaTopshelfGlass, ICONS);
  // A stand-in for TMDB: options.tmdb(path, query) answers [status, body].
  const requests = [], images = [], copies = [];
  root.XMLHttpRequest = function () {
    this.open = (method, url) => { this.url = url; (url.startsWith('https://image.tmdb.org/') ? copies : requests).push(url); };
    this.send = () => {
      if (this.responseType === 'arraybuffer') { // the small copy a title's corner is read from
        const data = options.copy && options.copy(this.url);
        if (!data) { this.onerror(); return; }
        this.status = 200; this.response = new Uint8Array(Buffer.from(data, 'base64')).buffer; this.onload();
        return;
      }
      const u = new URL(this.url), answer = options.tmdb && options.tmdb(u.pathname.replace('/3', ''), Object.fromEntries(u.searchParams));
      if (!answer) { this.onerror(); return; }
      this.status = answer[0]; this.responseText = JSON.stringify(answer[1]); this.onload();
    };
  };
  root.Image = function () { Object.defineProperty(this, 'src', { set: url => { images.push(url); context.setTimeout(() => (options.pictures === false || (options.refuse && options.refuse.test(url)) ? this.onerror() : this.onload()), 50); } }); };
  root.AlvidaaNativeWallpaper = 'data:image/jpeg;base64,V1BX';
  root.AlvidaaNativeWallpapers = { default: 'fjord', order: ['fjord', 'waves'],
    labels: { fjord: 'Nordic Fjord', waves: 'Obsidian Waves' }, items: { fjord: '', waves: 'data:image/jpeg;base64,V0FW' } };
  const clock = { at: options.clock || Date.UTC(2026, 11, 31, 14, 5) };
  const RealDate = Date;
  const context = {
    self: root,
    setTimeout(fn, ms) { const id = ++next; timers.set(id, { fn, ms, at: clock.at + ms }); return id; },
    clearTimeout(id) { timers.delete(id); },
    setInterval(fn, ms) { const id = ++next; timers.set(id, { fn, ms, every: true }); return id; },
    clearInterval(id) { timers.delete(id); },
    Date: class extends RealDate {
      constructor(...args) { if (args.length) super(...args); else super(clock.at); }
      static now() { return clock.at; }
    }
  };
  if (options.zone) { // an engine with one fixed offset, in minutes east, and its name
    const shift = d => new RealDate(d.getTime() + options.zone.east * 60000);
    Object.assign(context.Date.prototype, {
      getTimezoneOffset() { return -options.zone.east; },
      getHours() { return shift(this).getUTCHours(); },
      getMinutes() { return shift(this).getUTCMinutes(); },
      toString() { return 'x GMT (' + options.zone.name + ')'; }
    });
  }
  vm.runInNewContext(SOURCE, context, { filename: FILE });
  const component = root.AlvidaaNativeHome(sdk);
  const v = component.data();
  v.$route = { query: options.query || {} };
  for (const [k, fn] of Object.entries(component.methods)) v[k] = fn.bind(v);
  const event = (code, repeat) => ({ keyCode: code, repeat, stopped: false,
    stopPropagation() { this.stopped = true; }, stopImmediatePropagation() { this.stopped = true; },
    preventDefault() { this.prevented = true; } });
  const all = set => [...set.window, ...set.document, ...set.body].map(l => l.fn);
  const press = (code, repeat) => { const e = event(code, repeat); for (const fn of all(listeners)) { if (e.stopped) break; fn(e); } return e; };
  const release = code => { const e = event(code); for (const fn of all(up)) { if (e.stopped) break; fn(e); } return e; };
  const tap = code => { const e = press(code); release(code); return e; };
  // Let time pass: the one-shot timers that fall due run, in order.
  const wait = (ms) => {
    const end = clock.at + ms;
    for (;;) {
      const [id, due] = [...timers].filter(([, x]) => !x.every && x.at <= end).sort((a, b) => a[1].at - b[1].at)[0] || [];
      if (!due) break;
      clock.at = Math.max(clock.at, due.at);
      timers.delete(id);
      due.fn();
    }
    clock.at = end;
  };
  const ticks = n => { for (let i = 0; i < n; i++) { wait(1000); v.tick(); } };
  const fireHold = () => { for (const [id, t] of [...timers]) if (t.ms === 1300) { timers.delete(id); t.fn(); return true; } return false; };
  return { root, sdk, component, v, calls, timers, listeners, store, clock, press, release, tap, wait, ticks, fireHold, requests, images, copies,
    notify: (data) => notify(data) };
}

function draw(f) { return f.component.render.call(f.v, (tag, data, children) => ({ tag, data, children })); }
function flatten(tree) {
  const out = [];
  (function walk(n) { if (!n || typeof n !== 'object') return; out.push(n); for (const c of n.children || []) walk(c); }(tree));
  return out;
}
const byAttr = (tree, attr, value) => flatten(tree).find(n => n.data && n.data.attrs &&
  (value === undefined ? n.data.attrs[attr] !== undefined : n.data.attrs[attr] === value));
const byLabel = (tree, label) => flatten(tree).filter(n => n.data && n.data.attrs && n.data.attrs['aria-label'] === label);
const texts = tree => flatten(tree).filter(n => Array.isArray(n.children) && n.children.length >= 1 &&
  typeof n.children[0] === 'string').map(n => n.children[0]);
const num = v => parseFloat(v);
// Layers stay mounted; one with opacity 0 is not on show.
const panelOpen = tree => byAttr(tree, 'data-control-centre').data.style.opacity === '1';
const shown = (tree, attr, value) => { const n = byAttr(tree, attr, value); return !!n && n.data.style.opacity !== '0'; };
const setting = (v, id) => { v.listIndex = v.settingsItems().findIndex(i => i.id === id); v.syncFocus(true); };

const tileOf = (tree, label) => byLabel(tree, label).find(n => num(n.data.style.width) < 400 && num(n.data.style.height) < 260);

test('starts once, keeps only real apps and inputs, and unbinds on stop', () => {
  const f = setup(), v = f.v;
  f.component.mounted.call(v);
  f.component.activated.call(v);
  assert.equal(f.calls.filter(c => c[0] === 'start').length, 1);
  assert.deepEqual(v.apps.map(a => a.appId), ['10', '11', '12', '13', '14', '15', '16', '17']);
  assert.deepEqual(v.sources.map(s => s.sourceId), ['TV', 'HDMI1', 'HDMI2', 'AVS'],
    'the media and music shortcuts are not inputs');
  assert.equal(f.root.AlvidaaNativeActive, v);
  assert.equal(f.listeners.window.length, 1);
  assert.equal(f.listeners.window[0].capture, true, 'the window listener runs in the capture phase');
  f.component.deactivated.call(v);
  assert.equal(f.listeners.window.length + f.listeners.document.length + f.listeners.body.length, 0);
  assert.equal(f.root.AlvidaaNativeActive, null);
  assert.equal(f.calls.filter(c => c[0] === 'stop').length, 1);
});

test('the Home is a six-wide grid of 5:3 tiles ending in Settings, with no input row', () => {
  const f = setup(), v = f.v;
  v.start();
  const order = v.items().map(i => i.label);
  assert.equal(order.slice(0, 5).join(','), 'Netflix,YouTube,Prime Video,Disney+,Apple TV', 'the pinned apps lead');
  assert.equal(order[5], 'TV Channels', 'the arrow glyph is cleaned');
  assert.equal(order[order.length - 1], 'Settings', 'Settings is the last tile');
  assert.ok(!order.includes('All Apps'), 'the grid is all the apps: no All Apps door');
  assert.equal(v.rows(), 2);
  const tree = draw(f);
  const yt = tileOf(tree, 'YouTube');
  const ratio = num(yt.data.style.width) / num(yt.data.style.height);
  assert.ok(Math.abs(ratio - 5 / 3) < 0.01, 'tiles are 5:3, got ' + ratio);
  assert.ok(byAttr(tree, 'data-shelf'));
  assert.ok(!byAttr(tree, 'data-input-chips'), 'no input chip row');
  assert.ok(!panelOpen(tree), 'the Control Centre is closed at rest');
  v.stop();
});

test('navigation is vertical: DOWN moves the page up, nothing pans sideways', () => {
  const f = setup(), v = f.v;
  v.start();
  const page = () => byAttr(draw(f), 'data-page').data.style;
  assert.equal(v.scroll, 0);
  for (let i = 0; i < 5; i++) f.tap(KEYS.RIGHT);
  assert.equal(v.index, 5);
  assert.equal(page().transform, 'translateY(0px)', 'RIGHT never scrolls');
  f.tap(KEYS.RIGHT);
  assert.equal(v.index, 5, 'the row ends; the focus does not wrap or pan');
  f.tap(KEYS.DOWN);
  assert.equal(v.index, 8, 'DOWN on a short last row takes its last tile');
  assert.equal(page().transform, 'translateY(-719px)', 'the focused row goes to its rest line');
  assert.match(page().transition, /^transform \d+ms cubic-bezier/, 'the engine moves it, not this script');
  assert.equal(v.shelfT, 0, 'the shelf goes');
  f.tap(KEYS.UP);
  assert.equal(v.index, 2);
  assert.equal(page().transform, 'translateY(0px)');
  assert.equal(v.shelfT, 1, 'the shelf comes back on the top row');
  v.stop();
});

test('the focus only scales a tile and fades its light: nothing is laid out again', () => {
  const f = setup(), v = f.v;
  v.start();
  let tree = draw(f);
  const big = tileOf(tree, 'Netflix'), rest = tileOf(tree, 'YouTube');
  assert.equal(big.data.style.transform, 'scale(1.2)');
  assert.equal(rest.data.style.transform, 'scale(1)');
  assert.equal(big.data.style.width, rest.data.style.width, 'the same size in the layout');
  assert.ok(Number(big.data.style.zIndex) > Number(rest.data.style.zIndex), 'the focused tile is on top');
  const light = (t, kind) => flatten(t).find(n => n.data && n.data.attrs && n.data.attrs['data-glass'] === kind).data.style.opacity;
  assert.deepEqual([light(big, 'lift'), light(big, 'glare'), light(rest, 'lift'), light(rest, 'glare')], ['1', '1', '0', '0']);
  f.press(KEYS.RIGHT);
  tree = draw(f);
  assert.equal(tileOf(tree, 'YouTube').data.style.transform, 'scale(1.2)');
  assert.match(tileOf(tree, 'YouTube').data.style.transition, /^transform/);
  assert.equal(tileOf(tree, 'Netflix').data.style.transform, 'scale(1)');
  assert.ok(Number(tileOf(tree, 'Netflix').data.style.zIndex) > Number(tileOf(tree, 'Disney+').data.style.zIndex), 'the tile it left shrinks above its neighbours');
  v.stop();
});

test('every layer is keyed and stays mounted through a move, so its transition survives', () => {
  const f = setup(), v = f.v;
  v.start();
  // The identity of every keyed element, by its path of keys, in order.
  const paths = () => { const out = []; (function walk(n, at) {
    if (!n || typeof n !== 'object') return;
    const kids = (n.children || []).filter(c => c && typeof c === 'object');
    if (kids.length > 1 && n.tag === 'div' && !kids.every(k => k.tag === 'span')) {
      for (const k of kids) assert.notEqual(k.data.key, undefined, 'an unkeyed child under ' + at);
      assert.equal(new Set(kids.map(k => k.data.key)).size, kids.length, 'a repeated key under ' + at);
    }
    for (const k of kids) { out.push(at + '/' + k.data.key); walk(k, at + '/' + k.data.key); }
  }(draw(f), '')); return out.join('\n'); };
  const before = paths();
  for (const k of ['RIGHT', 'RIGHT', 'DOWN', 'UP', 'LEFT', 'INFO', 'DOWN', 'BACK', 'DOWN', 'BACK', 'LEFT']) { f.clock.at += 1000; f.tap(KEYS[k]); assert.equal(paths(), before, 'after ' + k); }
  v.stop();
});

test('what moves is cheap to draw: no gradient, blurred shadow or rounded clip on a tile or the shelf', () => {
  const f = setup(), v = f.v;
  v.start();
  const tree = draw(f);
  for (const n of flatten(tileOf(tree, 'Netflix')).concat(byAttr(tree, 'data-scrim'), flatten(byAttr(tree, 'data-dock')))) {
    if (!n.data) continue;
    assert.doesNotMatch(n.data.style.backgroundImage || '', /gradient/);
    assert.equal(n.data.style.boxShadow, undefined);
    assert.notEqual(n.data.style.overflow, 'hidden');
  }
  const moved = new Set();
  for (const n of flatten(tree)) for (const m of String((n.data && n.data.style.transition) || '').matchAll(/(?:^|, )([a-z-]+) \d/g)) moved.add(m[1]);
  f.tap(KEYS.RIGHT);
  for (const n of flatten(draw(f))) for (const m of String((n.data && n.data.style.transition) || '').matchAll(/(?:^|, )([a-z-]+) \d/g)) moved.add(m[1]);
  assert.deepEqual([...moved].sort(), ['background-color', 'color', 'opacity', 'transform']);
  v.stop();
});

test('tiles use the baked wide art; without it the icon is never drawn above native size', () => {
  const f = setup(), v = f.v;
  v.start();
  const tree = draw(f);
  const yt = byAttr(tileOf(tree, 'YouTube'), 'data-face');
  assert.equal(yt.data.style.backgroundImage, 'url("data:image/jpeg;base64,VElMRTEw")');
  assert.equal(yt.data.style.backgroundSize, '100% 100%', 'the wide art fills the tile exactly');
  const disney = tileOf(tree, 'Disney+');
  assert.doesNotMatch(JSON.stringify(disney), /javascript:/, 'a non-raster pack entry is refused');
  const zattoo = tileOf(tree, 'Zattoo');
  assert.ok(zattoo, 'an app with no art and no icon still gets a tile');
  const g = setup({ art: false });
  g.v.start();
  const ytIcon = flatten(tileOf(draw(g), 'YouTube')).find(n => n.data && n.data.style && n.data.style.backgroundSize === 'contain');
  assert.ok(ytIcon, 'the fallback draws the vendor icon');
  assert.ok(num(ytIcon.data.style.width) <= 134, 'at no more than its native size: ' + ytIcon.data.style.width);
  g.v.stop();
  v.stop();
});

test('the top shelf is the baked picture, 1:1 across the screen, and the dock is its frosted copy', () => {
  const f = setup(), v = f.v;
  v.start();
  let tree = draw(f);
  const art = byAttr(tree, 'data-shelf-art', 'app:11').data.style;
  assert.equal(art.backgroundImage, 'url("data:image/jpeg;base64,QVJUMTE=")');
  assert.deepEqual([art.left, art.top, art.width, art.height], ['0px', '0px', '1920px', '832px'], 'the size it was baked at');
  assert.ok(!byAttr(tree, 'data-shelf-banner'), 'nothing is fetched when the art is baked');
  const dock = byAttr(tree, 'data-dock').data.style;
  assert.ok(num(art.height) > num(dock.top), 'no gap between the picture and the dock');
  const frost = byAttr(tree, 'data-frost', 'app:11').data.style;
  assert.ok(frost.backgroundImage.includes('QkcxMQ=='), 'the blur shows through the glass');
  assert.equal(frost.backgroundSize, '1920px 1080px');
  assert.equal(frost.backgroundPosition, '-42px -783px', 'lined up with the screen');
  const sheen = flatten(byAttr(tree, 'data-dock')).find(n => n.data && n.data.attrs && n.data.attrs['data-glass'] === 'dock').data.style;
  assert.ok(sheen.backgroundImage.includes('RE9D'), 'the baked light lies on the glass');
  assert.deepEqual([sheen.width, sheen.height], [dock.width, dock.height], 'drawn 1:1');
  for (const n of flatten(tree)) {
    const style = (n.data && n.data.style) || {};
    assert.ok(!/, /.test(style.backgroundSize || ''), 'the engine ignores the size of a second background');
    assert.equal(style.boxSizing, undefined, 'and box-sizing');
  }
  const yt = tileOf(tree, 'YouTube').data.style;
  assert.ok(num(yt.top) > num(dock.top) && num(yt.top) + num(yt.height) < num(dock.top) + num(dock.height), 'the top row sits in the dock');
  f.press(KEYS.RIGHT);
  assert.deepEqual(Array.from(v.pile, p => p.key), ['app:11', 'app:10']);
  tree = draw(f);
  const old = byAttr(tree, 'data-shelf-art', 'app:11').data.style, blur = byAttr(tree, 'data-shelf-backdrop', 'app:10').data.style;
  assert.equal(old.opacity, '1', 'the old picture stays under the new one until that is solid');
  assert.match(blur.transition, /^opacity \d{3}ms ease-in-out$/);
  assert.match(blur.backgroundColor, /^#/, 'a stand-in backdrop is solid too');
  assert.ok(Number(blur.zIndex) > Number(byAttr(tree, 'data-shelf-backdrop', 'app:11').data.style.zIndex));
  assert.equal(byAttr(tree, 'data-shelf-logo', 'app:10').data.style.width, '360px', 'YouTube has no baked art here: its own wide tile stands in');
  v.stop();
});

test('fast moves along the top row never drop or jump a picture that is still in view', () => {
  const f = setup(), v = f.v;
  v.start(); f.wait(1000); draw(f);
  const pile = () => Array.from(v.pile, p => p.key + (p.on ? '' : ' off'));
  const layer = key => { const s = byAttr(draw(f), 'data-shelf-backdrop', key).data.style; return [s.opacity, Number(s.zIndex)]; };
  f.tap(KEYS.RIGHT); f.wait(300); f.tap(KEYS.RIGHT);
  const third = v.slideKey;
  assert.deepEqual(pile(), ['app:11', 'app:10', third]);
  f.wait(200);
  assert.deepEqual(pile(), ['app:11', 'app:10', third], 'the first stays until the second, which covers it, is solid');
  f.wait(200);
  assert.deepEqual(pile(), ['app:10', third], 'the third is still fading in over the second');
  // Turn back half way: the newer one fades out, in its own place.
  f.tap(KEYS.LEFT);
  assert.deepEqual(pile(), ['app:10', third + ' off']);
  assert.equal(layer('app:10')[0], '1');
  assert.equal(layer(third)[0], '0');
  assert.ok(layer(third)[1] > layer('app:10')[1], 'still on top while it fades out');
  assert.match(byAttr(draw(f), 'data-shelf-backdrop', third).data.style.transition, /^opacity \d{3}ms/);
  f.wait(1000);
  assert.deepEqual(pile(), ['app:10']);
  assert.equal(byAttr(draw(f), 'data-shelf-backdrop', third).data.style.transition, 'none');
  // Back from the lower rows on another app: no ghost of the old picture.
  f.tap(KEYS.DOWN); f.wait(1000); f.tap(KEYS.LEFT); f.tap(KEYS.UP);
  assert.notEqual(v.slideKey, 'app:10');
  assert.equal(layer('app:10')[0], '0');
  assert.equal(layer(v.slideKey)[0], '1');
  f.wait(1000);
  assert.deepEqual(pile(), [v.slideKey]);
  v.stop();
});

test('every shelf picture has a keeper whose style never changes, so the engine does not drop it', () => {
  const f = withKey(), v = f.v;
  v.start(); f.wait(1500);
  const big = /^data-shelf-(backdrop|art|live|logo|banner-image)$|^data-(frost|title-logo)$/;
  const keepers = tree => flatten(tree).filter(n => n.data && n.data.attrs && n.data.attrs['data-keeper']);
  const styles = new Map();
  const check = () => {
    const tree = draw(f), held = new Set(keepers(tree).map(n => n.data.style.backgroundImage));
    for (const n of flatten(tree)) if (n.data && n.data.attrs && Object.keys(n.data.attrs).some(a => big.test(a)) && /^url/.test(n.data.style.backgroundImage || ''))
      assert.ok(held.has(n.data.style.backgroundImage), 'no keeper for ' + n.data.key);
    for (const n of keepers(tree)) {
      const now = JSON.stringify(n.data.style), key = n.data.key;
      assert.equal(styles.get(key) || now, now, key + ' changed');
      styles.set(key, now);
    }
  };
  check();
  for (const k of [KEYS.RIGHT, KEYS.RIGHT, KEYS.LEFT, KEYS.DOWN, KEYS.UP, KEYS.LEFT]) { f.tap(k); check(); f.wait(200); check(); f.wait(700); check(); }
  f.ticks(13); check();
  assert.ok(styles.size > 4);
  v.stop();
});

test('an app the art pack does not know falls back to its vendor banner, cropped and feathered', () => {
  const f = setup({ art: false }), v = f.v;
  v.start();
  let tree = draw(f);
  const shelf = byAttr(tree, 'data-shelf-banner', 'app:11');
  const image = byAttr(shelf, 'data-shelf-banner-image').data.style;
  assert.equal(image.backgroundImage, 'url("https://img.vidaahub.com/vidaa/promo-netflix.jpg")');
  assert.equal(image.width, '1920px', 'edge to edge');
  const [artW, artH] = image.backgroundSize.split(' ').map(num);
  assert.ok(Math.abs(artW / artH - 1848 / 296) < 0.01, 'cropped, never stretched');
  assert.equal(num(image.backgroundPosition), -Math.round((artW - 1920) / 2), 'its middle');
  const fades = shelf.children.slice(1).map(n => Number(n.data.style.opacity));
  assert.equal(fades.length, 7);
  assert.ok(fades.every((o, i) => i === 0 || o < fades[i - 1]), 'the lower edge fades out: ' + fades);
  f.tap(KEYS.RIGHT); f.tap(KEYS.RIGHT);
  tree = draw(f);
  assert.equal(v.heroKey, 'app:13');
  assert.ok(!byAttr(tree, 'data-shelf-banner', 'app:13'), 'a plain http banner is refused');
  v.stop();
});

test('the Apple-style icons of the TV\'s own apps can be switched off, and stay off', () => {
  const f = setup(), v = f.v;
  v.start();
  const face = id => byAttr(tileOf(draw(f), v.items().find(i => i.key === 'app:' + id).label), 'data-face').data.style.backgroundImage;
  const streaming = face(11);
  assert.match(face(12), /QVBQTEUx/, 'on by default');
  f.tap(KEYS.MENU_SRC); setting(v, 'apple');
  assert.equal(v.settingValue({ id: 'apple' }), 'On');
  f.tap(KEYS.ENTER);
  assert.equal(v.settingValue({ id: 'apple' }), 'Off');
  assert.ok(f.calls.some(c => c[1] === 'topshelf_apple_icons' && c[2] === 'false'));
  f.tap(KEYS.BACK);
  assert.match(face(12), /VElMRTEy/, 'the TV\'s own icon');
  assert.equal(face(11), streaming, 'no other tile changes');
  v.stop();
  const g = setup({ storage: { topshelf_apple_icons: 'false' } });
  assert.equal(g.v.appleIcons, false, 'after a restart too');
});

test('the art tool gives four VIDAA apps an Apple counterpart', () => {
  const { APPLE, computersTile, TILE_W, TILE_H } = require('./topshelf-art.cjs');
  for (const name of ['TV Browser', 'Media', 'APP STORE', 'Art Gallery']) assert.equal(APPLE.filter(a => a.name.test(name)).length, 1, name);
  for (const name of ['Netflix', 'E-Manual', 'Media Player X']) assert.ok(!APPLE.some(a => a.name.test(name)), name);
  const t = computersTile(), at = (x, y) => Array.from(t.px.slice((y * TILE_W + x) * 4, (y * TILE_W + x) * 4 + 3));
  assert.equal(t.px.length, TILE_W * TILE_H * 4);
  assert.ok(at(5, 5)[2] < 60 && at(495, 295)[2] < 60, 'orange field');
  assert.ok(at(145, 150)[2] > 220 && at(250, 218)[2] > 220 && at(245, 144)[2] > 200, 'white frame, foot and play sign');
  assert.ok(at(190, 180)[2] < 140, 'glass screen');
});

test('the banners can be switched off in Settings', () => {
  const f = setup(), v = f.v;
  v.start();
  f.tap(KEYS.MENU_SRC);
  setting(v, 'banners');
  f.tap(KEYS.ENTER);
  assert.equal(v.banners, false);
  assert.ok(f.calls.some(c => c[1] === 'topshelf_banners' && c[2] === 'false'));
  f.tap(KEYS.BACK);
  const tree = draw(f);
  assert.ok(!byAttr(tree, 'data-shelf-banner'), 'no CDN image is requested');
  assert.ok(byAttr(tree, 'data-shelf-logo', 'app:11'), 'the baked art stands in');
  v.stop();
});

test('UP from the top row reaches the Control Centre button; the shelf itself is not selectable', () => {
  const f = setup(), v = f.v;
  v.start();
  f.tap(KEYS.RIGHT);
  const e = f.tap(KEYS.UP);
  assert.equal(e.stopped, true);
  assert.equal(v.focusKey, 'bar');
  assert.equal(v.index, 1, 'the row keeps its place');
  assert.equal(v.heroKey, 'app:10', 'and its picture');
  let tree = draw(f);
  assert.match(byAttr(tree, 'data-cc-button').data.style.backgroundColor, /^rgba\(255,255,255/);
  assert.equal(tileOf(tree, 'YouTube').data.style.transform, 'scale(1)');
  f.tap(KEYS.UP); f.tap(KEYS.LEFT);
  assert.equal(v.focusKey, 'bar', 'there is nothing beyond it');
  f.tap(KEYS.DOWN);
  assert.equal(v.focusKey, 'tile:1');
  f.tap(KEYS.UP);
  assert.equal(f.tap(KEYS.BACK).stopped, true);
  assert.equal(v.focusKey, 'tile:1', 'BACK leaves the button first');
  f.tap(KEYS.UP); f.tap(KEYS.ENTER);
  assert.ok(panelOpen(draw(f)));
  f.tap(KEYS.BACK);
  assert.equal(v.focusKey, 'bar', 'closing returns to the button');
  assert.equal(f.calls.filter(c => c[0] === 'launch').length, 0);
  v.stop();
});

test('lower rows sit on a plain surface, with the dock in view above them', () => {
  const f = setup(), v = f.v;
  v.start();
  f.tap(KEYS.RIGHT);
  f.tap(KEYS.DOWN);
  assert.equal(v.index, 7);
  assert.equal(v.heroKey, 'app:10', 'the shelf only follows the top row');
  const tree = draw(f);
  for (const n of flatten(tree)) if (n.data && n.data.attrs && (n.data.attrs['data-shelf-backdrop'] || n.data.attrs['data-frost'])) {
    assert.equal(n.data.style.opacity, '0', 'no blurred picture behind the lower rows, nor in the dock');
  }
  assert.doesNotMatch(JSON.stringify([byAttr(tree, 'data-pane').children[0]]), /url\(/, 'nor behind the panels opened from there');
  assert.ok(!shown(tree, 'data-shelf-logo', 'app:10') && !shown(tree, 'data-shelf-art', 'app:11'), 'the crisp picture belongs to the top row');
  assert.ok(!shown(tree, 'data-scrim'));
  assert.ok(num(byAttr(tree, 'data-dock').data.style.top) - v.scroll > 0, 'the dock is above the row');
  v.stop();
});

test('BACK climbs to the top row first; on the top row it belongs to the vendor', () => {
  const f = setup(), v = f.v;
  v.start();
  f.tap(KEYS.RIGHT); f.tap(KEYS.DOWN);
  assert.equal(f.tap(KEYS.BACK).stopped, true);
  assert.equal(v.index, 1);
  assert.equal(f.tap(KEYS.BACK).stopped, false, 'BACK on the top row reaches the vendor');
  v.stop();
});

test('the input button opens the list of inputs at the live one; OK switches and closes it', () => {
  const f = setup(), v = f.v;
  v.start();
  f.tap(KEYS.SOURCE);
  assert.equal(v.ccPage, 'inputs');
  assert.equal(v.ccIndex, 1, 'the live port has the focus');
  let tree = draw(f);
  assert.ok(panelOpen(tree));
  for (const id of ['TV', 'HDMI1', 'HDMI2', 'AVS']) assert.ok(byAttr(tree, 'data-cc-input', id), id);
  assert.ok(texts(tree).includes('Live'));
  f.tap(KEYS.DOWN); f.tap(KEYS.DOWN); f.tap(KEYS.DOWN);
  assert.equal(v.ccIndex, 3, 'the list ends');
  f.tap(KEYS.LEFT);
  assert.equal(v.ccPage, 'inputs', 'there is no page behind a list opened by its own button');
  f.tap(KEYS.UP); f.tap(KEYS.ENTER);
  assert.deepEqual(f.calls.filter(c => c[0] === 'source'), [['source', 'HDMI2']]);
  assert.equal(v.cc, false);
  f.clock.at += 1000; f.tap(KEYS.SOURCE); f.clock.at += 1000; f.tap(KEYS.SOURCE);
  assert.equal(v.cc, false, 'the input button toggles it');
  f.clock.at += 1000; f.tap(KEYS.SOURCE); f.tap(KEYS.BACK);
  assert.equal(v.cc, false, 'BACK closes it at once');
  v.stop();
});

test('the Control Centre is a panel of tiles; the arrows follow the layout', () => {
  const f = setup(), v = f.v, at = () => v.ccItems()[v.ccIndex].id;
  v.start();
  f.tap(KEYS.INFO);
  assert.equal(at(), 'network', 'never opens on Power Off');
  const walk = keys => keys.map(k => { f.tap(KEYS[k]); return at(); }).join(' ');
  assert.equal(walk(['LEFT', 'RIGHT', 'DOWN', 'DOWN', 'LEFT', 'UP', 'DOWN', 'DOWN', 'RIGHT', 'RIGHT', 'RIGHT', 'RIGHT', 'UP', 'UP', 'UP', 'UP']),
    'power network screen timer input power input mute access home-settings tv-settings tv-settings timer screen network network');
  const tree = draw(f), box = id => byAttr(tree, 'data-cc', id).data.style;
  assert.equal(box('power').width, box('power').height, 'Power Off is the big square');
  assert.equal(num(box('power').top) + num(box('power').height), num(box('screen').top) + num(box('screen').height));
  assert.ok(!byAttr(tree, 'data-cc-dim'), 'the screen behind is not blurred or dimmed');
  for (const n of flatten(byAttr(tree, 'data-control-centre'))) if (n.data && n.data.attrs && n.data.attrs['data-icon']) assert.ok(n.data.style.backgroundImage.includes('data:image/png'), n.data.attrs['data-icon']);
  f.tap(KEYS.INFO);
  f.clock.at += 1000; f.tap(KEYS.INFO);
  v.stop();
});

test('each tile makes the call the TV itself makes', () => {
  const f = setup({ network: 1 }), v = f.v;
  v.start();
  const press = id => { f.clock.at += 1000; if (!v.cc) f.tap(KEYS.INFO); v.ccIndex = v.ccItems().findIndex(i => i.id === id); v.syncFocus(true); f.calls.length = 0; f.tap(KEYS.ENTER); return f.calls.filter(c => c[0] !== 'storage').map(c => c.join(' ')); };
  assert.deepEqual(press('network'), ['page settings MenuTree_NET_0101']);
  assert.equal(v.cc, false);
  assert.deepEqual(press('access'), ['page settings MenuTree_ACC_0700_01']);
  assert.deepEqual(press('tv-settings'), ['settings']);
  assert.deepEqual(press('mute'), ['set mute 1']);
  assert.ok(v.cc, 'the panel stays for a switch');
  assert.deepEqual(press('mute'), ['set mute 0']);
  assert.deepEqual(press('timer'), []);
  assert.equal(v.ccPage, 'sleep');
  f.tap(KEYS.DOWN); f.tap(KEYS.DOWN); f.tap(KEYS.ENTER);
  assert.deepEqual(f.calls.filter(c => c[0] === 'set'), [['set', 'timer', 30]]);
  assert.equal(v.ccPage, 'main');
  assert.equal(v.ccItems()[v.ccIndex].id, 'timer', 'back on the tile it came from');
  assert.equal(v.ccItems()[v.ccIndex].note, '30 min');
  press('input'); f.tap(KEYS.BACK);
  assert.ok(v.cc && v.ccPage === 'main', 'BACK in a list returns to the tiles');
  assert.deepEqual(press('screen'), ['set only 1']);
  assert.equal(f.tap(KEYS.RIGHT).stopped, true);
  assert.deepEqual(f.calls.pop(), ['set', 'only', 0], 'any key turns the screen on again');
  assert.equal(v.index, 0, 'and does nothing else');
  assert.deepEqual(press('power'), ['invoke kilby.action.system.switch.off.tv 2']);
  press('home-settings');
  assert.equal(v.pane, 'settings');
  v.stop();
});

test('a sleep time set in the TV Settings has its own row; a TV without the model says so', () => {
  const f = setup({ model: { 'kilby.sl2.i32.timerfunctions.hotelmode.sleep.timer': 45 } }), v = f.v;
  v.start(); f.tap(KEYS.INFO); v.turnPage('sleep', true);
  assert.equal(Array.from(v.ccItems(), i => i.minutes).join(), '0,15,30,45,60,90,120');
  assert.equal(v.ccItems()[v.ccIndex].minutes, 45);
  v.stop();
  const g = setup({ modeljs: {} });
  g.v.start(); g.tap(KEYS.INFO); g.v.ccIndex = 0; g.tap(KEYS.ENTER);
  assert.match(g.v.toast, /this TV does not offer it/);
  g.v.stop();
});

test('the route asking for the inputs opens the Control Centre', () => {
  const f = setup({ query: { focusArea: 'input' } });
  f.v.start();
  assert.equal(f.v.cc, true);
  f.v.stop();
});

test('LIVE marks physical ports only, and input names lose the vendor arrow glyph', () => {
  const sources = [
    { sourceId: 'TV', name: 'TV Channels\u25b6', hasSignal: true },
    { sourceId: 'AirPlay', name: 'AirPlay', hasSignal: true },
    { sourceId: 'AnyviewCast', name: 'Screen Sharing', hasSignal: '1' },
    { sourceId: 'HDMI1', name: 'HDMI1' }
  ];
  const f = setup({ sources }), v = f.v;
  v.start();
  assert.equal(v.sourceName(v.sources[0]), 'TV Channels');
  f.tap(KEYS.SOURCE);
  const all = texts(draw(f));
  assert.equal(all.filter(t => t === 'Live').length, 1, 'only the tuner is live');
  assert.equal(v.ccIndex, 0);
  v.stop();
});

test('an Irish winter is not an hour fast on an engine that only knows summer time', () => {
  const at = (iso, zone) => {
    const f = setup({ clock: Date.parse(iso), zone }); f.v.start();
    const tree = draw(f);
    return byAttr(tree, 'data-time').children[0] + ' ' + byAttr(tree, 'data-ampm').children[0];
  };
  const dublin = { east: 60, name: 'IST' };
  assert.equal(at('2027-01-01T01:49:00Z', dublin), '1:49 AM');
  assert.equal(at('2027-07-01T01:49:00Z', dublin), '2:49 AM');
  assert.equal(at('2027-03-28T00:59:00Z', dublin), '12:59 AM', 'the last minute of winter');
  assert.equal(at('2027-03-28T01:00:00Z', dublin), '2:00 AM');
  assert.equal(at('2027-10-31T00:59:00Z', dublin), '1:59 AM', 'the last minute of summer');
  assert.equal(at('2027-10-31T01:00:00Z', dublin), '1:00 AM');
  assert.equal(at('2027-01-01T01:49:00Z', { east: 0, name: 'GMT' }), '1:49 AM', 'a correct engine');
  assert.equal(at('2027-01-01T01:49:00Z', { east: 60, name: 'CET' }), '2:49 AM', 'another zone');
  assert.equal(at('2027-01-01T01:49:00Z', { east: 330, name: 'IST' }), '7:19 AM', 'India');
});

test('the clock is a glass pill with the time, 12-hour by default, 24-hour from Settings', () => {
  const f = setup({ clock: new Date(2026, 11, 31, 14, 5).getTime() }), v = f.v;
  v.start();
  let tree = draw(f);
  assert.match(byAttr(tree, 'data-clock').data.style.borderRadius, /px$/, 'a pill');
  assert.equal(byAttr(tree, 'data-time').children[0], '2:05');
  assert.equal(byAttr(tree, 'data-ampm').children[0], 'PM');
  f.tap(KEYS.MENU_SRC);
  setting(v, 'clock');
  f.tap(KEYS.ENTER);
  assert.equal(v.clock24, true);
  assert.ok(!shown(draw(f), 'data-clock'), 'not over Settings');
  f.tap(KEYS.BACK);
  tree = draw(f);
  assert.equal(byAttr(tree, 'data-time').children[0], '14:05');
  assert.ok(!byAttr(tree, 'data-ampm'));
  v.stop();
});

test('a tap on an app launches it on key-up; the Settings tile opens Settings', () => {
  const f = setup(), v = f.v;
  v.start();
  f.press(KEYS.ENTER);
  assert.equal(f.calls.filter(c => c[0] === 'launch').length, 0, 'nothing launches on key-down');
  f.release(KEYS.ENTER);
  assert.deepEqual(f.calls.filter(c => c[0] === 'launch'), [['launch', '11']]);
  v.index = v.items().length - 1; v.syncFocus(true);
  f.tap(KEYS.ENTER);
  assert.equal(v.pane, 'settings');
  f.tap(KEYS.ENTER);
  assert.deepEqual(f.calls.filter(c => c[0] === 'settings'), [['settings']], 'TV Settings opens the vendor page');
  v.stop();
});

test('ALLAPP jumps into the grid below the top row', () => {
  const f = setup(), v = f.v;
  v.start();
  f.tap(KEYS.ALLAPP);
  assert.equal(v.index, 6);
  v.stop();
});

test('HOME, LAUNCHER, KEYPAD_INPUT and the transport keys are never swallowed', () => {
  const f = setup(), v = f.v;
  v.start();
  for (const k of ['HOME', 'LAUNCHER', 'KEYPAD_INPUT', 'VOLUME_UP', 'VOLUME_DOWN', 'CHANNEL_UP', 'POWER', 'MUTE', 'RED', 'EPG']) {
    assert.equal(f.press(KEYS[k]).stopped, false, k + ' reaches the TV');
  }
  f.tap(KEYS.SOURCE);
  assert.equal(f.press(KEYS.VOLUME_UP).stopped, false, 'the Control Centre does not lock the volume');
  v.stop();
});

test('keys are ignored off the /Launcher route', () => {
  const f = setup({ path: '/Other' }), v = f.v;
  v.start();
  assert.equal(f.press(KEYS.RIGHT).stopped, false);
  assert.equal(v.index, 0);
  v.stop();
});

test('a hold opens the app menu; a held OK never picks an item; uninstall asks first', () => {
  const f = setup(), v = f.v;
  v.start();
  f.press(KEYS.ENTER);
  assert.ok(f.fireHold(), 'the 1.3 s hold timer is armed');
  assert.ok(v.menu, 'the menu opens');
  f.press(KEYS.ENTER);
  f.press(KEYS.ENTER);
  assert.equal(v.menu.confirm, false, 'a held OK picks nothing');
  f.release(KEYS.ENTER);
  assert.equal(f.calls.filter(c => c[0] === 'launch').length, 0, 'the release after a hold launches nothing');
  v.menu.index = v.menuItems().indexOf('Uninstall');
  f.tap(KEYS.ENTER);
  assert.equal(v.menu.confirm, true);
  assert.equal(v.menu.index, 1, 'the confirm opens on Keep');
  f.tap(KEYS.ENTER);
  assert.equal(f.calls.filter(c => c[0] === 'remove').length, 0, 'Keep keeps the app');
  f.press(KEYS.ENTER); f.fireHold(); f.release(KEYS.ENTER);
  v.menu.index = v.menuItems().indexOf('Uninstall');
  f.tap(KEYS.ENTER); f.tap(KEYS.UP); f.tap(KEYS.ENTER);
  assert.deepEqual(f.calls.filter(c => c[0] === 'remove'), [['remove', '11']]);
  v.stop();
});

test('the menu moves an app and the order is saved', () => {
  const f = setup(), v = f.v;
  v.start();
  f.press(KEYS.ENTER); f.fireHold(); f.release(KEYS.ENTER);
  assert.equal(v.menuItems()[0], 'Move right');
  f.tap(KEYS.ENTER);
  assert.equal(v.items().slice(0, 2).map(i => i.label).join(','), 'YouTube,Netflix');
  assert.equal(v.index, 1, 'the focus follows the app');
  f.tap(KEYS.BACK);
  const g = setup({ storage: { topshelf_app_order: f.store.get('topshelf_app_order') } });
  g.v.start();
  assert.equal(g.v.items()[0].label, 'YouTube', 'the saved order survives a restart');
  g.v.stop();
  v.stop();
});

test('the Home writes the app list for the art tool, once per change', () => {
  const f = setup(), v = f.v;
  v.start();
  const writes = () => f.calls.filter(c => c[1] === 'topshelf_apps');
  assert.equal(writes().length, 1);
  const list = JSON.parse(JSON.parse(writes()[0][2]));
  const netflix = list.find(a => a.id === '11');
  assert.equal(netflix.promo, 'https://img.vidaahub.com/vidaa/promo-netflix.jpg');
  assert.equal(netflix.http, '');
  f.notify({ apps: APPS, sources: SOURCES });
  assert.equal(writes().length, 1, 'an unchanged list is not written again');
  const { appsFromStorage } = require('./topshelf-art.cjs');
  // The engine's file: key, 0x12, varint length, the SDK-encoded value.
  const value = Buffer.from(JSON.stringify(writes()[0][2]), 'utf8');
  const varint = [];
  for (let n = value.length; ; n >>= 7) { if (n < 0x80) { varint.push(n); break; } varint.push((n & 0x7f) | 0x80); }
  const file = Buffer.concat([Buffer.from('\x12*\nLauncher.topshelf_apps'), Buffer.from([0x12].concat(varint)), value, Buffer.from('\x12\x00')]);
  assert.equal(appsFromStorage(file).length, 8, 'the art tool reads what the Home wrote');
  v.stop();
});

test('a shorter app list keeps the page and the focus in place', () => {
  const f = setup(), v = f.v;
  v.start();
  f.tap(KEYS.DOWN);
  assert.ok(v.scroll > 0);
  f.notify({ apps: APPS.slice(0, 2), sources: SOURCES });
  assert.equal(v.items().length, 3);
  assert.equal(v.index, 2);
  assert.equal(v.scroll, 0, 'the page snaps back with the list');
  assert.equal(v.heroKey, 'door:settings');
  v.stop();
});

test('the Home renders with no apps and no inputs', () => {
  const f = setup({ apps: [], sources: [] }), v = f.v;
  v.start();
  let tree = draw(f);
  assert.ok(texts(tree).includes('The TV has not reported its apps yet'));
  f.tap(KEYS.SOURCE);
  tree = draw(f);
  assert.ok(texts(tree).includes('The TV reports no inputs'));
  f.tap(KEYS.BACK);
  f.tap(KEYS.ENTER);
  assert.equal(v.pane, 'settings', 'the Settings tile still works');
  v.stop();
});

test('the network reads the vendor module, and a null throw never freezes the Home', () => {
  const f = setup({ network: 1, modeljs: { getStringValue: k => (/ssid/.test(k) ? 'Living Room' : '192.0.2.10') } });
  f.v.start();
  assert.equal(f.v.net.state, 'online');
  assert.equal(f.v.netLine(), 'Living Room \u00b7 192.0.2.10');
  f.tap(KEYS.INFO);
  assert.ok(texts(draw(f)).includes('Living Room'), 'the Control Centre shows the network');
  f.v.stop();
  const g = setup({ network: 'throw-null' });
  assert.doesNotThrow(() => g.v.start());
  assert.equal(g.v.net.problem, 'the TV answered with nothing');
  g.v.say('hello');
  g.clock.at += 5000;
  assert.doesNotThrow(() => g.v.tick());
  assert.equal(g.v.toast, '', 'the toast still expires');
  g.v.stop();
});

test('no wallpapers: the appearance is Auto, Dark or Light, and Auto follows the time of day', () => {
  const at = (hh, appearance) => {
    const f = setup({ clock: new Date(2026, 11, 31, hh, 0).getTime(),
      storage: appearance ? { topshelf_appearance: JSON.stringify(appearance) } : {} });
    f.v.start();
    const surface = byAttr(draw(f), 'data-surface').data.attrs['data-surface'];
    f.v.stop();
    return { f, surface };
  };
  assert.equal(at(12).surface, 'light', 'Auto is light by day');
  assert.equal(at(21).surface, 'dark', 'and dark by night');
  assert.equal(at(12, 'dark').surface, 'dark');
  assert.equal(at(21, 'light').surface, 'light');
  assert.equal(at(12, 'sepia').surface, 'light', 'an unknown value falls back to Auto');
  const f = setup({ clock: new Date(2026, 11, 31, 21, 0).getTime() }), v = f.v;
  v.start();
  assert.ok(!byAttr(draw(f), 'data-wallpaper'), 'no wallpaper layer');
  assert.ok(!SOURCE.includes('AlvidaaNativeWallpaper'), 'the Home reads no wallpaper pack');
  f.tap(KEYS.MENU_SRC);
  setting(v, 'appearance');
  assert.ok(byLabel(draw(f), 'Appearance').length);
  f.tap(KEYS.ENTER);
  assert.equal(v.appearance, 'dark');
  f.tap(KEYS.ENTER);
  assert.equal(v.appearance, 'light');
  assert.equal(byAttr(draw(f), 'data-surface').data.attrs['data-surface'], 'light');
  assert.deepEqual(f.calls.filter(c => c[1] === 'topshelf_appearance').pop(), ['storage', 'topshelf_appearance', '"light"']);
  f.tap(KEYS.ENTER);
  assert.equal(v.appearance, 'auto');
  v.stop();
});

test('only allowlisted icons and banners are painted', () => {
  const f = setup({ art: false }), v = f.v;
  v.start();
  const icon = id => v.appIcon(v.apps.find(a => a.appId === id));
  assert.equal(icon('10'), 'file:///hisenseUI/var/local/storeAppIcon/yt.png');
  assert.equal(icon('11'), 'https://img.vidaahub.com/netflix.png');
  assert.equal(icon('13'), '');
  assert.equal(v.appBanner(v.apps.find(a => a.appId === '13')), '');
  assert.equal(v.appBanner({ promotionalPic: 'https://img.vidaahub.com/a.jpg") ; x:url("http://evil' }), '', 'no CSS injection through the banner');
  for (let i = 0; i < 3; i++) { f.tap(KEYS.RIGHT); assert.ok(!/evil\.example/.test(JSON.stringify(draw(f)))); }
  v.stop();
});

test('a jump has no motion, a key press has', () => {
  const f = setup(), v = f.v;
  v.start();
  assert.equal(byAttr(draw(f), 'data-page').data.style.transition, 'none');
  f.press(KEYS.DOWN);
  assert.notEqual(byAttr(draw(f), 'data-page').data.style.transition, 'none');
  f.notify({ apps: APPS, sources: SOURCES });
  assert.equal(byAttr(draw(f), 'data-page').data.style.transition, 'none');
  v.stop();
});

test('the source stays ES5 and inside the lane 3 rules', () => {
  const code = SOURCE.replace(/\/\*[\s\S]*?\*\//g, '').replace(/^\s*\/\/.*$/gm, '');
  for (const [name, re] of [
    ['arrow functions', /=>/], ['let/const', /\b(let|const)\s/], ['template strings', /`/],
    ['classes', /\bclass\s+[A-Z]/], ['spread', /\.\.\.[a-zA-Z]/], ['canvas', /canvas/i], ['iframe', /iframe/i],
    ['svg', /svg/i], ['fetch', /\bfetch\s*\(/], ['global CSS', /<style|insertRule/], ['a frame loop', /requestAnimationFrame/],
    ['Object.assign', /Object\.assign/], ['transform-origin', /transformOrigin/]
  ]) assert.ok(!re.test(code), 'no ' + name);
  assert.equal(code.match(/new root\.XMLHttpRequest/g).length, 1, 'one place makes requests');
  assert.deepEqual([...new Set(code.match(/https:\/\/[a-z0-9.]+/g))].sort(), ['https://api.themoviedb.org', 'https://image.tmdb.org'], 'to TMDB only');
  assert.equal(code.match(/createElement\(/g).length, 1, 'one style element, for the font');
  assert.match(code, /"@font-face\{/);
  assert.doesNotThrow(() => new vm.Script(SOURCE));
});

test('the builder pins the stock bundle, inlines the art pack, and wires the entry', () => {
  const { build, PARTS, MARKER } = require('./build-native-tvos-topshelf.cjs');
  assert.deepEqual(PARTS, ['native-platform.js', 'native-tvos-topshelf.js', 'native-entry.js']);
  const stock = '(function(root){root._V_M_={launcher:function(){return {route:[{path:"/Launcher",component:{name:"Stock"}},{path:"/Other"}]};}};' +
    'root._V_SDK_={vre:{SDK:function(){return {key:{KEYMAP:{}},message:{on:function(){},off:function(){}},' +
    'me:{req:function(){return {getData:function(){return {result:[]};}};}}};}}};}(self));';
  const tmp = fs.mkdtempSync('/tmp/topshelf-test-');
  const file = path.join(tmp, 'app.js');
  fs.writeFileSync(file, stock);
  const sha = crypto.createHash('sha256').update(stock).digest('hex');
  const packFile = path.join(tmp, 'art.json');
  fs.writeFileSync(packFile, JSON.stringify({ schema: 1, apps: { '1': { tile: 'data:image/jpeg;base64,QUJD', bg: 'data:image/jpeg;base64,REVG', art: 'data:image/jpeg;base64,QVJU' } } }));
  assert.throws(() => build(file, null, 'a'.repeat(64), { topshelfArt: 'none' }), /pinned revision/);
  assert.throws(() => build(file, '/Users/nobody/out.js', sha, { topshelfArt: 'none' }), /private/);
  const bare = build(file, null, sha, { topshelfArt: 'none' });
  assert.ok(!bare.includes('self.AlvidaaTopshelfArt='), 'no pack, no art');
  const candidate = build(file, null, sha, { topshelfArt: packFile });
  assert.ok(candidate.startsWith('/* ' + MARKER));
  assert.ok(candidate.includes('self.AlvidaaTopshelfArt='));
  assert.ok(candidate.includes('self.AlvidaaTopshelfFont=') && candidate.includes('self.AlvidaaTopshelfGlass='));
  assert.ok(!candidate.includes('self.AlvidaaNativeWallpaper'), 'no wallpaper pack in the build');
  fs.writeFileSync(packFile, JSON.stringify({ apps: { '1': { tile: 'https://evil.example/x.png' } } }));
  assert.throws(() => build(file, null, sha, { topshelfArt: packFile }), /inline raster/);
  fs.writeFileSync(packFile, JSON.stringify({ apps: { '1': { focus: 0.5 } } }));
  assert.throws(() => build(file, null, sha, { topshelfArt: packFile }), /run topshelf-art.cjs again/, 'an old pack is refused');
  const self = {};
  vm.runInNewContext(candidate, { self, setTimeout() {}, clearTimeout() {} });
  assert.equal(self.AlvidaaTopshelfArt.apps['1'].tile, 'data:image/jpeg;base64,QUJD');
  const shell = self._V_M_.launcher();
  const route = shell.route.find(r => r.path === '/Launcher');
  assert.equal(route.component.name, 'Launcher', 'the Home route carries the Top Shelf component');
  assert.equal(self._V_M_.launcher(), shell, 'the shell is wrapped once');
  fs.rmSync(tmp, { recursive: true, force: true });
});

test('the art tool extends an icon into a seamless wide tile without upscaling it', () => {
  const { tileFrom, readBmp, writeBmp, TILE_W, TILE_H } = require('./topshelf-art.cjs');
  // A 100x100 icon: a red field with a white bar in the middle.
  const icon = { w: 100, h: 100, px: new Float64Array(100 * 100 * 4) };
  for (let y = 0; y < 100; y++) for (let x = 0; x < 100; x++) {
    const i = (y * 100 + x) * 4, bar = x > 20 && x < 80 && y > 40 && y < 60;
    icon.px[i] = 220; icon.px[i + 1] = bar ? 255 : 20; icon.px[i + 2] = bar ? 255 : 40; icon.px[i + 3] = 255;
  }
  const t = tileFrom(icon);
  assert.equal(t.w, TILE_W); assert.equal(t.h, TILE_H);
  const at = (x, y) => Array.from(t.px.slice((y * TILE_W + x) * 4, (y * TILE_W + x) * 4 + 3)).map(Math.round);
  assert.deepEqual(at(0, 0), [220, 20, 40], 'the corner is the icon field');
  assert.deepEqual(at(TILE_W - 1, TILE_H / 2), [220, 20, 40], 'the far edge is the icon field');
  assert.deepEqual(at(TILE_W / 2, TILE_H / 2), [220, 255, 255], 'the logo sits in the middle');
  // The bar is 59 px wide in the icon and stays 59 px wide: no upscaling.
  let bar = 0;
  for (let x = 0; x < TILE_W; x++) if (at(x, TILE_H / 2)[1] > 200) bar++;
  assert.ok(bar >= 58 && bar <= 60, 'the logo is drawn at its native size: ' + bar);
  const round = readBmp(writeBmp(t));
  assert.equal(round.w, TILE_W);
  assert.deepEqual(Array.from(round.px.slice(0, 3)), [220, 20, 40], 'BMP round trip');
});

test('the variant is listed, verified only where the owner accepted it', () => {
  const variants = JSON.parse(fs.readFileSync(path.join(__dirname, 'variants.json'), 'utf8')).variants;
  const entry = variants.find(x => x.id === 'tvos-topshelf');
  assert.ok(entry);
  assert.equal(entry.build, 'build-native-tvos-topshelf.cjs');
  assert.deepEqual(entry.verified, [{ model: '65A85QEVS', firmware: 'V0000.09.60A.Q0602' }],
    'accepted by the owner on the 43Q7QE (65A85QEVS profile), and nowhere else yet');
  const { verified, model } = require('./native-install.cjs');
  assert.equal(verified(entry, model('65a85qevs')), true, 'that build installs without --force');
  assert.ok(variants.find(x => x.id === 'tvos'), 'the tvos fallback stays');
  assert.ok(variants.find(x => x.id === 'free-my-tv-75u8qtuk'), 'the Free My TV fallback stays');
});

test('the clock belongs to the shelf: it is gone over the lower rows', () => {
  const f = setup(), v = f.v;
  v.start();
  assert.equal(byAttr(draw(f), 'data-clock').data.style.opacity, '1');
  f.tap(KEYS.DOWN);
  assert.ok(!shown(draw(f), 'data-clock'));
  v.stop();
});

test('the banner layer is recreated when the network comes up, so a failed early fetch is retried', () => {
  let online = 0;
  const f = setup({ network: 0, art: false }), v = f.v;
  f.sdk.me.network = () => ({ getNetworkAvailableState: () => ({ value: online }), getIpAddress: () => '' });
  v.start();
  const keyOf = () => flatten(draw(f)).find(n => n.data && n.data.attrs && n.data.attrs['data-shelf-banner-image']).data.key;
  const first = keyOf();
  online = 1;
  for (let i = 0; i < 5; i++) v.tick();
  assert.notEqual(keyOf(), first, 'going online makes a new banner element');
  const second = keyOf();
  for (let i = 0; i < 10; i++) v.tick();
  assert.notEqual(keyOf(), second, 'early on it is retried every 15 s');
  const epoch = v.bannerEpoch;
  for (let i = 0; i < 200; i++) v.tick();
  assert.ok(v.bannerEpoch - epoch <= 7, 'the retries stop after the first two minutes');
  v.stop();
});

test('the art tool blurs the picture for the dock and melts its lower edge into the blur', () => {
  const { blurFrom, meltInto, ART_W, ART_H, BG_ART_H, BG_W, BG_H } = require('./topshelf-art.cjs');
  const half = (w, h) => {
    const img = { w, h, px: new Float64Array(w * h * 4).fill(255) };
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) img.px.set(x < w / 2 ? [20, 60, 200] : [230, 120, 30], (y * w + x) * 4);
    return img;
  };
  const bg = blurFrom(half(BG_W, BG_ART_H));
  assert.deepEqual([bg.w, bg.h], [BG_W, BG_H]);
  const at = (img, x, y) => Array.from(img.px.slice((y * img.w + x) * 4, (y * img.w + x) * 4 + 3));
  for (const y of [10, BG_H - 1]) {
    assert.ok(at(bg, 40, y)[2] > at(bg, 40, y)[0] && at(bg, BG_W - 40, y)[0] > at(bg, BG_W - 40, y)[2], 'its colours fill the screen, row ' + y);
  }
  const art = meltInto(half(ART_W, ART_H), bg);
  assert.deepEqual(at(art, 100, 700), [20, 60, 200], 'untouched above the dock');
  const mid = Math.floor(ART_W / 2), near = (a, b) => a.every((v, c) => Math.abs(v - b[c]) < 1);
  assert.ok(near(at(art, mid, ART_H - 1), at(bg, Math.floor(mid / 3), Math.floor((ART_H - 1) / 3))), 'the last row is the blur itself');
});

test('a tile is the icon of the App Store page, whole, without its rim and round corners', () => {
  const { storeTile, storeIconUrl, ICON_FULL: n, SOURCES, CURATED, TILE_W, TILE_H } = require('./topshelf-art.cjs');
  const page = icon => '<script type="application/json" id="serialized-server-data">' + JSON.stringify({ data: [{ data: { lockup: { icon } } }] }) + '</script>';
  const url = storeIconUrl(page({ template: 'https://is1-ssl.mzstatic.com/image/thumb/a/b.mill/{w}x{h}{c}.{f}', crop: 'Icon.ApSiOS01' }));
  assert.equal(url, 'https://is1-ssl.mzstatic.com/image/thumb/a/b.mill/1024x1024Icon.ApSiOS01.png');
  assert.ok(SOURCES.some(re => re.test(url)));
  for (const bad of ['', '<html>', page(null), page({})]) assert.equal(storeIconUrl(bad), '', 'a page that changed falls back to the other sources');
  for (const c of CURATED) if (c.store) assert.ok(SOURCES.some(re => re.test('https://apps.apple.com/ie/app/id' + c.store)));
  // Blue, a white rim, clear corners, a red logo nearly as wide as the icon.
  const icon = { w: n, h: n, px: new Float64Array(n * n * 4) }, R = Math.round(n * 0.22);
  for (let y = 0; y < n; y++) for (let x = 0; x < n; x++) {
    const dx = Math.max(R - x, x - (n - 1 - R), 0), dy = Math.max(R - y, y - (n - 1 - R), 0), r = Math.hypot(dx, dy);
    if (r > R) continue;
    const logo = Math.abs(y - n / 2) < n * 0.2 && x > n * 0.12 && x < n * 0.88;
    icon.px.set(r > R - 4 ? [255, 255, 255, 255] : logo ? [220, 0, 0, 255] : [0, 90, 250, 255], (y * n + x) * 4);
  }
  const tile = storeTile(icon), at = (x, y) => Array.from(tile.px.slice((y * TILE_W + x) * 4, (y * TILE_W + x) * 4 + 3), Math.round);
  for (const [x, y] of [[0, 0], [TILE_W - 1, TILE_H - 1], [0, 150], [95, 150], [404, 150], [90, 4], [250, 2]]) assert.deepEqual(at(x, y), [0, 90, 250], 'plain background at ' + x + ',' + y);
  const left = TILE_W / 2 - n / 2;
  for (const f of [0.14, 0.5, 0.86]) assert.deepEqual(at(Math.round(left + n * f), 150), [220, 0, 0], 'the logo is whole');
});

test('the art tool draws sheets and cuts out a logo for an app with no picture, and pins its sources', () => {
  const { sheets, cutLogo, curatedFor, CURATED, SOURCES } = require('./topshelf-art.cjs');
  const one = sheets('3', [200, 20, 20], 96, 42);
  assert.deepEqual(one.px, sheets('3', [200, 20, 20], 96, 42).px, 'the same app gets the same picture');
  assert.notDeepEqual(one.px, sheets('4', [200, 20, 20], 96, 42).px);
  // White field, red square, white dot inside it: only the field goes.
  const icon = { w: 60, h: 60, px: new Float64Array(60 * 60 * 4).fill(255) };
  for (let y = 15; y < 45; y++) for (let x = 15; x < 45; x++) if (x < 27 || x > 33 || y < 27 || y > 33) icon.px.set([220, 0, 0], (y * 60 + x) * 4);
  const cut = cutLogo(icon), alpha = (x, y) => cut.px[(y * 60 + x) * 4 + 3];
  assert.deepEqual([alpha(5, 5), alpha(20, 20), alpha(30, 30)], [0, 255, 255]);
  assert.equal(curatedFor('Netflix').store, 363590051);
  assert.equal(curatedFor('RTE'), CURATED.find(c => c.name.test('RT\u00c9 Player')));
  assert.deepEqual(curatedFor('Nowhere Player'), {});
  for (const c of CURATED) if (c.shot) assert.ok(c.crop[0] + c.crop[2] <= 1920 && c.crop[1] + c.crop[2] * 832 / 1920 <= 1080, c.name + ' crops inside the picture');
  assert.ok(!SOURCES.some(re => re.test('https://example.com/x.png')), 'nowhere else');
});

test('the art tool crops a wide banner to its detail, and to the middle when there is none', () => {
  const { bannerFocus, cropColumns } = require('./topshelf-art.cjs');
  const wide = at => {
    const img = { w: 300, h: 20, px: new Float64Array(300 * 20 * 4).fill(80) };
    for (let y = 0; y < 20; y++) for (let x = at; x < at + 40; x++) img.px.fill((x + y) % 2 ? 255 : 0, (y * 300 + x) * 4, (y * 300 + x) * 4 + 3);
    return img;
  };
  const blank = { w: 300, h: 20, px: new Float64Array(300 * 20 * 4).fill(80) };
  assert.equal(bannerFocus(blank, 100), 0.5);
  for (const at of [5, 130, 255]) {
    const left = Math.round(bannerFocus(wide(at), 100) * 200);
    assert.ok(left <= at + 1 && left + 100 >= at + 39, 'the logo at ' + at + ' is in view from ' + left);
  }
  const crop = cropColumns(wide(5), 200, 100);
  assert.equal(crop.w, 100);
  assert.ok(crop.px.every(v => v === 80));
});

test('every tile is a tvOS icon: 5:3, the same corner rounding', () => {
  const f = setup(), v = f.v;
  v.start();
  const tiles = byAttr(draw(f), 'data-page').children.filter(n => n.data.attrs.role === 'button');
  assert.equal(tiles.length, 9);
  for (const t of tiles) {
    const face = byAttr(t, 'data-face').data.style, label = t.data.attrs['aria-label'];
    assert.ok(Math.abs(num(face.width) / num(face.height) - 5 / 3) < 0.01, label + ' is 5:3');
    assert.equal(num(face.borderRadius), 20, label + ' rounds at 8% of its width');
  }
  v.stop();
});

// ---- live artwork ---------------------------------------------------------
const KEY = '0123456789abcdef0123456789abcdef';
const title = (n, extra) => Object.assign({ id: n, backdrop_path: '/pic' + n + '.jpg', name: 'Show ' + n, vote_average: 8.06, first_air_date: '2026-03-01' }, extra);
function tmdb(route, q) {
  if (q.api_key !== KEY) return [401, { status_code: 7 }];
  if (route === '/configuration') return [200, {}];
  if (route.startsWith('/watch/providers/')) return [200, { results: [{ provider_id: 8, provider_name: 'Netflix' }, { provider_id: 1796, provider_name: 'Netflix Standard with Ads' }, { provider_id: 337, provider_name: 'Disney Plus' }] }];
  const images = /^\/(tv|movie)\/(\d+)\/images$/.exec(route);
  if (images) return [200, { logos: images[2] !== '1' ? [{ file_path: '/vector.svg', aspect_ratio: 2, iso_639_1: 'en' }] : [
    { file_path: '/plain.png', aspect_ratio: 3, iso_639_1: null }, { file_path: '/logo1.png', aspect_ratio: 4, iso_639_1: 'en' }] }];
  if (q.with_watch_providers === '8') return [200, { results: route.endsWith('tv') ?
    [title(1), title(9, { backdrop_path: 'https://evil.example/x.jpg' }), title(2)] :
    [title(3, { name: undefined, title: 'Film 3', release_date: '1999-01-01', vote_average: 0 }), title(8, { adult: true })] }];
  return [200, { results: [] }];
}
const withKey = more => setup(Object.assign({ tmdb, storage: { topshelf_tmdb_key: JSON.stringify(KEY) } }, more));

test('no TMDB key, no request: live artwork is off until the owner enters one', () => {
  const f = setup({ tmdb }), v = f.v;
  v.start(); f.ticks(130);
  f.tap(KEYS.MENU_SRC);
  assert.equal(f.requests.length + f.images.length, 0);
  assert.equal(v.settingValue({ id: 'live' }), 'Off');
  assert.ok(!v.settingsItems().some(i => i.id === 'region'), 'the region row comes with the key');
  const g = setup({ tmdb, storage: { topshelf_tmdb_key: '"not a key"' } });
  g.v.start(); g.ticks(61);
  assert.equal(g.requests.length, 0, 'a damaged key is no key');
  v.stop(); g.v.stop();
});

test('the key is typed on the pad or the number keys, tried with TMDB, then saved', () => {
  const f = setup({ tmdb }), v = f.v;
  v.start();
  f.tap(KEYS.MENU_SRC); setting(v, 'live'); f.tap(KEYS.ENTER);
  assert.equal(v.pane, 'tmdb');
  assert.ok(shown(draw(f), 'data-key-pad') && !shown(draw(f), 'data-settings-list'));
  f.tap(KEYS.RIGHT); f.tap(KEYS.DOWN); f.tap(KEYS.ENTER);
  assert.equal(v.padText, '9', 'two rows of eight');
  f.tap(KEYS.DOWN); f.tap(KEYS.ENTER);
  assert.equal(v.padText, '', 'Delete');
  f.tap(KEYS.RIGHT); f.tap(KEYS.RIGHT); f.tap(KEYS.ENTER);
  assert.match(v.padNote, /32 to go/, 'a short key is not sent');
  assert.equal(f.requests.length, 0);
  f.tap(KEYS.VK_7);
  assert.equal(v.padText, '7', 'the number keys type too');
  f.tap(KEYS.LEFT); f.tap(KEYS.ENTER);
  for (let i = 0; i < 33; i++) v.typeKey('e');
  assert.equal(v.padText.length, 32, 'no more than a key');
  assert.equal(v.padItems()[v.padIndex].id, 'save', 'a full key puts the focus on Save');
  f.tap(KEYS.ENTER);
  assert.match(v.padNote, /does not accept/);
  assert.equal(f.store.get('topshelf_tmdb_key'), undefined, 'a refused key is not saved');
  v.padText = KEY;
  f.tap(KEYS.ENTER);
  assert.equal(f.store.get('topshelf_tmdb_key'), JSON.stringify(KEY));
  assert.equal(v.pane, 'settings');
  assert.equal(v.settingValue({ id: 'live' }), 'On');
  assert.ok(!JSON.stringify(draw(f)).includes(KEY) && !/0123 4567/.test(JSON.stringify(draw(f))), 'a saved key is never shown');
  f.tap(KEYS.ENTER);
  v.padIndex = v.padItems().findIndex(i => i.id === 'remove');
  f.tap(KEYS.ENTER);
  assert.equal(f.store.get('topshelf_tmdb_key'), '""');
  assert.equal(v.settingValue({ id: 'live' }), 'Off');
  const sent = f.requests.length;
  f.ticks(130);
  assert.equal(f.requests.length, sent, 'removed: nothing more is asked');
  f.tap(KEYS.ENTER); f.tap(KEYS.BACK);
  assert.equal(v.pane, 'settings', 'BACK leaves the pad first');
  v.stop();
});

test('the pad says so when TMDB cannot be reached, and keeps what was typed', () => {
  const f = setup(), v = f.v;
  v.start(); v.openPad(); v.padText = KEY; v.saveKey();
  assert.match(v.padNote, /did not answer/);
  assert.equal(v.padText, KEY);
  assert.equal(v.tmdbKey, '');
  v.stop();
});

test('with a key the shelf shows what is popular in the app, and turns to the next title', () => {
  const f = withKey(), v = f.v;
  v.start();
  const discover = f.requests.filter(u => u.includes('/discover/'));
  assert.equal(discover.length, 4, 'films and series, for the two apps TMDB knows here');
  assert.ok(discover.every(u => /watch_region=US/.test(u)));
  assert.deepEqual(Array.from(v._live['11'].list, e => e.title + '|' + (e.logo && e.logo.path)),
    ['Show 1|/logo1.png', 'Film 3|null', 'Show 2|null'], 'the English logo first, and no vector files');
  assert.equal(f.requests.filter(u => u.includes('/images?')).length, 3, 'one question per title');
  assert.ok(f.images.every(u => /^https:\/\/image\.tmdb\.org\/t\/p\/(w1920_and_h1080_multi_faces\/pic\d\.jpg|w500\/logo1\.png)$/.test(u)), 'a picture from anywhere else is refused');
  f.wait(60);
  let tree = draw(f);
  assert.ok(byAttr(tree, 'data-shelf-live', 'app:11#/pic1.jpg'), 'mounted, out of sight, while it gets ready');
  assert.ok(!shown(tree, 'data-shelf-live', 'app:11#/pic1.jpg') && shown(tree, 'data-shelf-art', 'app:11'));
  f.wait(500);
  tree = draw(f);
  assert.ok(shown(tree, 'data-shelf-live', 'app:11#/pic1.jpg') && shown(tree, 'data-shelf-art', 'app:11'), 'then it fades in over the baked picture');
  f.wait(700);
  tree = draw(f);
  assert.ok(shown(tree, 'data-shelf-live', 'app:11#/pic1.jpg') && !shown(tree, 'data-shelf-art', 'app:11'), 'which goes once it is covered');
  const visible = () => texts({ children: flatten(byAttr(draw(f), 'data-shelf-words')).filter(n => n.data && n.data.style.opacity === '1') });
  const mark = byAttr(tree, 'data-title-logo', 'Show 1').data.style;
  assert.equal(mark.backgroundImage, 'url("https://image.tmdb.org/t/p/w500/logo1.png")');
  assert.deepEqual([mark.opacity, mark.width, mark.height], ['1', '500px', '125px'], 'never stretched or enlarged');
  assert.ok(num(mark.top) + num(mark.height) < 783, 'above the dock');
  assert.deepEqual(visible(), [], 'the logo says it all: no other words');
  assert.ok(shown(tree, 'data-words-shade'));
  assert.match(byAttr(tree, 'data-shelf-backdrop', 'app:11#/pic1.jpg').data.style.backgroundImage, /filter\(blur\)\/pic1\.jpg"\)$/);
  assert.ok(!shown(tree, 'data-shelf-backdrop', 'app:11#/pic1.jpg'), 'no blur is drawn behind a picture that covers the screen');
  assert.ok(shown(tree, 'data-frost', 'app:11#/pic1.jpg'), 'only in the glass of the dock');
  f.ticks(13);
  assert.equal(v.slideKey, 'app:11#/pic3.jpg', 'the next title');
  assert.deepEqual(visible(), ['Film 3'], 'a title without a logo is written out');
  f.tap(KEYS.DOWN); f.ticks(40);
  assert.equal(v.slideKey, 'app:11#/pic3.jpg', 'it rests below the top row');
  f.tap(KEYS.UP); f.tap(KEYS.RIGHT);
  assert.equal(v.slideKey, 'app:10', 'an app TMDB does not list keeps its own picture');
  tree = draw(f);
  assert.ok(shown(tree, 'data-shelf-backdrop', 'app:10'), 'which ends at the dock, so its blur is drawn');
  const under = byAttr(tree, 'data-shelf-live', 'app:11#/pic3.jpg').data.style, over = byAttr(tree, 'data-shelf-backdrop', 'app:10').data.style;
  assert.ok(under.opacity === '1' && Number(over.zIndex) > Number(under.zIndex), 'over the live picture, which stays until it is covered');
  f.wait(700);
  assert.ok(!shown(draw(f), 'data-shelf-live', 'app:11#/pic3.jpg'), 'and is then taken away');
  f.tap(KEYS.MENU_SRC); setting(v, 'banners'); f.tap(KEYS.ENTER); f.tap(KEYS.BACK); f.tap(KEYS.LEFT);
  assert.equal(v.slideKey, 'app:11', 'pictures off: no live pictures either');
  v.stop();
});

test('the live lists are read once a day and per region, and survive a restart', () => {
  const f = withKey(), v = f.v;
  v.start(); f.wait(500);
  const first = f.requests.length;
  f.ticks(300);
  assert.equal(f.requests.length, first, 'not again the same day');
  const g = withKey({ clock: f.clock.at + 1000, storage: { topshelf_tmdb_key: JSON.stringify(KEY), topshelf_live: f.store.get('topshelf_live') } });
  g.v.start(); g.wait(500);
  assert.equal(g.requests.length, 0, 'the saved lists serve after a restart');
  assert.equal(g.v.slideKey, 'app:11#/pic1.jpg');
  g.v.listIndex = 0; g.v.openSettings(); setting(g.v, 'region'); g.tap(KEYS.ENTER);
  assert.equal(g.v.regionOf(), 'CA');
  g.wait(1500);
  assert.ok(g.requests.length && g.requests.every(u => /watch_region=CA|\/images\?/.test(u)));
  f.clock.at += 25 * 3600 * 1000; f.ticks(60);
  assert.ok(f.requests.length > first, 'and again the next day');
  v.stop(); g.v.stop();
});

test('without the network or the pictures the baked shelf stays', () => {
  const f = withKey({ tmdb: undefined }), g = withKey({ pictures: false });
  for (const x of [f, g]) { x.v.start(); x.wait(500); x.ticks(30); assert.equal(x.v.slideKey, 'app:11'); assert.ok(shown(draw(x), 'data-shelf-art', 'app:11')); }
  assert.equal(f.v.settingValue({ id: 'live' }), 'No answer');
  const asked = f.requests.length;
  f.ticks(600);
  assert.equal(f.requests.length, asked, 'it does not hammer TMDB');
  f.ticks(1900);
  assert.ok(f.requests.length > asked, 'but tries again later');
  f.v.stop(); g.v.stop();
  const e = withKey({ tmdb: () => [200, { results: [] }], storage: { topshelf_tmdb_key: JSON.stringify(KEY), topshelf_live: JSON.stringify({ sig: '2:US:11,13,14,15', at: Date.UTC(2026, 11, 31), apps: {} }) } });
  e.v.start();
  const empty = e.requests.length;
  assert.ok(empty > 0, 'an empty saved list is not used');
  e.ticks(1900);
  assert.ok(e.requests.length > empty, 'an empty answer is not kept for the day');
  e.v.stop();
});

// Made with cjpeg: a 304x168 checkerboard with one calm corner. Plain, with
// restart markers, without chroma subsampling, and progressive.
const COPIES = {
  tl: '/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDABQODxIPDRQSEBIXFRQYHjIhHhwcHj0sLiQySUBMS0dARkVQWnNiUFVtVkVGZIhlbXd7gYKBTmCNl4x9lnN+gXz/2wBDARUXFx4aHjshITt8U0ZTfHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHz/wAARCACoATADASIAAhEBAxEB/8QAGgABAQADAQEAAAAAAAAAAAAAAAUCAwQBBv/EACQQAQAAAwcFAQAAAAAAAAAAAAACEhUEMTRhY6LhAxETgbFB/8QAGgEBAQEBAQEBAAAAAAAAAAAABQQAAwECBv/EACMRAQABAwMDBQAAAAAAAAAAAAABAgNRERITFDGxBDIzQXH/2gAMAwEAAhEDEQA/APmAHZ8ADMAMwAzADMAMw9hvePYb2ns9WwBR9HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCawHZ8ADMAMwAzADMAMw32LFQe/jQ32LFQe/j5r9sulr5Kf2GADm8WAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUMAq/PgDMAMwAzADMAMw9hvePYb2ns9WwBR9HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCax3U7V28lO1dvL3mt5demu48OEZS5kubpuhw0Yjup2rt5Kdq7eXPmt5d+mu48OEZS5kubpuhw0Yjup2rt5Kdq7eXPmt5d+mu48OEZS5kubpuhw0Yt9ixUHv4307V28tnQsXh6sMfk79vyVxrvUTTMRKq36e7FcTMfbhAep1gBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXglgBAdRwF4JYAQHUcBeCWAEB1HAXgn//Z',
  br: '/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDABQODxIPDRQSEBIXFRQYHjIhHhwcHj0sLiQySUBMS0dARkVQWnNiUFVtVkVGZIhlbXd7gYKBTmCNl4x9lnN+gXz/2wBDARUXFx4aHjshITt8U0ZTfHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHz/wAARCACoATADASIAAhEBAxEB/8QAGAABAQEBAQAAAAAAAAAAAAAAAAUCAQb/xAAgEAEAAQEJAQAAAAAAAAAAAAAAAQMCERMxM1FTcpKx/8QAGQEBAQEBAQEAAAAAAAAAAAAABQQAAwIG/8QAHBEBAAEFAQEAAAAAAAAAAAAAAAECERIUUTEy/90ABAAm/9oADAMBAAIRAxEAPwDzgDMsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDr/9DzgDMsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDr/9HzgDMsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwTMREzM3RAxX0KnWfiGIvNjkzaLpN8bl8bsBLADdZx6XLY9QY9LlseoRhw1o6t3auN3xuXxuwO+CK6zj0uWx6gx6XLY9QjDhrR1bu1cbvjcvjdgd8EV1nHpctj1Bj0uWx6hGHDWjq3dq43fG5fG7A74IrrgAw+jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqO5OUuuTlK+ATADs8ADMAMwAzADMAMwAzP/9LzgDMsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwxX0KnWfjbFfQqdZ+IafYN1/MowBQCAMwAzADMAMwAzADMuACn0COAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo7k5S65OUr4BMAOzwAMwAzADMAMwAzADM//T84AzLACA6jgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsMV9Cp1n42xX0KnWfiGn2DdfzKMAUAgDMAMwAzADMAMwAzLgAp9AjgLwSwAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqO5OUuuTlK+ATADs8ADMAMwAzADMAMwAzP/1POAMywAgOo4C8EsAIDqOAvBLACA6jgLwSwAgOo4C8EsAIDqOAvBLDFfQqdZ+Ahp9g3X8yjAFAIAzADMAMwAzADMAMz/2Q==',
  bl: '/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDABQODxIPDRQSEBIXFRQYHjIhHhwcHj0sLiQySUBMS0dARkVQWnNiUFVtVkVGZIhlbXd7gYKBTmCNl4x9lnN+gXz/2wBDARUXFx4aHjshITt8U0ZTfHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHz/wAARCACoATADAREAAhEBAxEB/8QAGQABAQEBAQEAAAAAAAAAAAAAAAUDAQIG/8QAIRABAAADCQEAAAAAAAAAAAAAAAECEQMEEzE0UVOBkrH/xAAaAQEBAQEBAQEAAAAAAAAAAAAABQQBAwIG/8QAIhEBAAECBAcAAAAAAAAAAAAAAAECAwQREjMTMUFRUpHw/9oADAMBAAIRAxEAPwD5wAFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgAAFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQAAEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgAAFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQAAEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEasN1DKUIrDcykVsey5ZPUGHRV2WeLb8o9mPZcsnqBoq7HFt+Ue0msN27KUYrDcykVsey5ZPUGHRV2WeLb8o9mPZcsnqBoq7HFt+Ue0msN27KUYrDcykVsey5ZPUGHRV2WeLb8o9mPZcsnqBoq7HFt+Ue0msN27KUYrAykWU9dAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAZvZ8AAAAAAAAAAAAOy5uVcnYW0tfAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAZvZ8AAAAAAAAAAAAN7lqpO/jyvbctGG3Y+6PDjyAWGBdAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAWGBdAQ1V+fAAAAAAAAAAAAb3LVSd/Hle25aMNux90eHHkAsMC6Ajt6EAsMC6Ajt6EAsMC6Ajt6EAsMC6Ajt6EAsMC6Ajt6EAsMC6Ahqr8+AAAAAAAAAAAA7Lm5VydhbS18BHb0IBYYF0BHb0IBYYF0BHb0IBYYF0BHb0IBYYF0BHb0IBYYF0BHb0IBm9nwAAAAAAAAAAAA7Lm5VydhbS18BHb0IBYYF0BHb0IBYYF0BHb0IBYYF0BHb0IBYYF0BHb0IBYYF0BHb0IBm9nwAAAAAAAAAAAA3uWqk7+PK9ty0Ybdj7o8OPIBYYF0BHb0IBYYF0BHb0IBYYF0BHb0IBYYF0BHb0IBYYF0BHb0IBYYF0BDVX58AAAAAAAAAAABvctVJ38eV7blow27H3R4ceQCwwLoCO3oQCwwLoCO3oQCwwLoCO3oQCwwLoCO3oQCwwLoCO3oQCwwLoCGqvz4AAAAAAAAAAADsublXJ2FtLXwEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgGb2fAAAAAAAAAAAADsublXJ2FtLXwEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgGb2fAAAAAAAAAAAADe5aqTv48r23LRht2Pujw48gFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQEdvQgFhgXQENVfnwAAAAAAAAAAAG9y1Unfx5XtuWjDbsfdHhx5ALDAugI7ehALDAugI7ehALDAugI7ehALDAugI7ehALDAugI7ehALDAugIaq/PgAAAAAAAAAAAOy5uVcnYW0tfAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAWGBdAR29CAf/2Q==',
  soft: '/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDABQODxIPDRQSEBIXFRQYHjIhHhwcHj0sLiQySUBMS0dARkVQWnNiUFVtVkVGZIhlbXd7gYKBTmCNl4x9lnN+gXz/2wBDARUXFx4aHjshITt8U0ZTfHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHz/wgARCACoATADASIAAhEBAxEB/8QAGQABAQEBAQEAAAAAAAAAAAAAAAQBAwIF/8QAGQEBAQEBAQEAAAAAAAAAAAAABAACAQMF/9oADAMBAAIQAxAAAAH5Y3kKCgoKCm5t20EfGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQHyN5CgoKCgp059Oa8jNYDujCA2A7owgNgO6MIDYDujCA2A7owgNgO6EL+eFBQUFBTc27aCPjCA2A7owgNgO6MIDYDujCA2A7owgNgO6MID5d1rg1rGO7O+DWsY7s74NaxnT36x68B3zsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEBsB3RhAbAd0YQGwHdGEB//EAB4QAAEDBAMAAAAAAAAAAAAAABMAAhABETJgQFCQ/9oACAEBAAEFAtZZl0rMtxZlyBocjQ5GhyNUZavgN//EAB0RAAECBwAAAAAAAAAAAAAAAAIQEwEDETJAUHD/2gAIAQMBAT8ByRuhoGyRskbJBllXiX//xAAcEQABBAMBAAAAAAAAAAAAAAAAAQIREjFAUHD/2gAIAQIBAT8B2VxwLtJLtJLtJFekeJf/xAAYEAEBAQEBAAAAAAAAAAAAAAAxABCAkP/aAAgBAQAGPwLgpnWdZ1nwH//EAB0QAAIDAAIDAAAAAAAAAAAAAAARAVDwMDFAkLH/2gAIAQEAAT8h5Ypopumm6aaKaKbp8nCMIQjCMIQjCMIQjCFU/HoH/9oADAMBAAIAAwAAABD333332j/z/wA/8/8AP/P/AD333332nz/z/wA/8/8AP/P/AH33332j/wA/8/8AP/P/AD/z/wC/+/8ArvP/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/AD/z/wA/8/8AP/P/xAAdEQACAgEFAAAAAAAAAAAAAAAAARFhsUBBUHCh/9oACAEDAQE/ENT7FwFeCCvBBXggRVtb9Jf/xAAcEQACAgIDAAAAAAAAAAAAAAAAARExQGEgMHD/2gAIAQIBAT8Q5OsO7DdduwgbCBsIDrJPxL//xAAfEAABBAICAwAAAAAAAAAAAAAAUHHw8TGxETBAQZD/2gAIAQEAAT8Q7ckbJG3dI27pGyRskbd15M7E7DhxOxOw4cTsTsOHE7GdXHr4Dv/Z'
};

test('the title goes to the calmest of three corners, read from a small copy of the picture', () => {
  const show = (copy, more) => {
    const f = withKey(Object.assign({ copy: () => copy }, more)), v = f.v;
    v.start(); f.wait(500);
    assert.equal(v.slideKey, 'app:11#/pic1.jpg', 'the picture shows, whatever the copy says');
    const tree = draw(f), mark = byAttr(tree, 'data-title-logo', 'Show 1').data;
    const shades = flatten(tree).filter(n => n.data && n.data.attrs && n.data.attrs['data-words-shade'] && n.data.style.opacity === '1');
    assert.deepEqual(shades.map(n => n.data.attrs['data-words-shade']), [mark.attrs['data-place']], 'one shade, behind the title');
    assert.ok(f.copies.every(u => /^https:\/\/image\.tmdb\.org\/t\/p\/w300\/pic\d\.jpg$/.test(u)));
    assert.equal(new Set(f.copies).size, f.copies.length, 'each copy is read once');
    v.stop();
    return [mark.attrs['data-place'], num(mark.style.left), num(mark.style.top)];
  };
  assert.deepEqual(show(COPIES.bl), ['bl', 96, 617]);
  assert.deepEqual(show(COPIES.tl), ['tl', 96, 72]);
  assert.deepEqual(show(COPIES.soft), ['tl', 96, 72], 'a progressive picture');
  assert.deepEqual(show(COPIES.br), ['br', 1324, 617], 'its right edge as far in as the left one');
  for (const bad of [undefined, '', 'AAAA', COPIES.tl.slice(0, 200), Buffer.from(Buffer.from(COPIES.tl, 'base64').map((b, i) => i > 400 ? b ^ 85 : b)).toString('base64')]) assert.equal(show(bad).length, 3, 'a bad copy does no harm');
  assert.equal(show(undefined)[0], 'bl', 'the usual corner when nothing is known');
  // A title without a logo is written out, against the edge of its corner.
  const f = withKey({ copy: () => COPIES.br, refuse: /logo1/ }); f.v.start(); f.wait(500);
  const words = flatten(draw(f)).find(n => n.data && n.data.key === 'title:app:11#/pic1.jpg').data.style;
  assert.deepEqual([words.textAlign, num(words.left) + num(words.width)], ['right', 1824]);
  f.v.stop();
});

test('a logo that does not load does not hold the picture back', () => {
  const f = withKey({ refuse: /logo1/ }), v = f.v;
  v.start(); f.wait(500);
  assert.equal(v.slideKey, 'app:11#/pic1.jpg');
  assert.ok(texts(draw(f)).includes('Show 1'));
  v.stop();
});

test('the region follows the apps on the TV', () => {
  const at = name => { const f = setup({ apps: [{ appId: '1', appName: name }] }); f.v.start(); const r = f.v.regionOf(); f.v.stop(); return r; };
  assert.deepEqual(['RT\u00c9 Player', 'BBC iPlayer', 'Netflix'].map(at), ['IE', 'GB', 'US']);
});

test('TMDB is credited, and the font is one @font-face rule', () => {
  const f = setup(), v = f.v, added = [];
  f.root.AlvidaaTopshelfFont = { 500: 'data:font/woff2;base64,QUJD', 700: 'url(http://evil.example/x)' };
  f.root.document.getElementById = () => null;
  f.root.document.createElement = () => ({});
  f.root.document.head = { appendChild: n => added.push(n.textContent) };
  v.start();
  assert.deepEqual(added, ["@font-face{font-family:'Alvidaa Inter';font-weight:500;src:url(data:font/woff2;base64,QUJD) format('woff2')}"]);
  v.openPad();
  assert.ok(texts(draw(f)).some(t => /not endorsed or certified by TMDB/.test(t)));
  assert.ok(v.aboutFacts().some(t => /not endorsed or certified by TMDB/.test(t)));
  v.stop();
});

test('the baked light and shadow are small, valid pictures', () => {
  const { bundle } = require('./topshelf-glass.cjs');
  const glass = bundle();
  assert.deepEqual(Object.keys(glass), ['scrim', 'dock', 'shade', 'glare', 'lift']);
  for (const [name, uri] of Object.entries(glass)) {
    assert.match(uri, /^data:image\/png;base64,[A-Za-z0-9+/=]+$/);
    assert.ok(uri.length < 40000, name + ' is small: ' + uri.length);
  }
  assert.deepEqual(bundle(), glass, 'the same every time');
  const size = Buffer.from(glass.dock.split(',')[1], 'base64');
  assert.deepEqual([size.readUInt32BE(16), size.readUInt32BE(20)], [1836, 225], 'the dock light is the size of the dock');
});

test('the art tool sizes each tile on its logo, not on the padded square, and caps the upscale', () => {
  const { logoBox, logoScale, LOGO_MAX_UP, TILE_W, TILE_H } = require('./topshelf-art.cjs');
  // A 134 px icon: white field, a red 60x16 wordmark in the middle (padded, like the store icons).
  const icon = { w: 134, h: 134, px: new Float64Array(134 * 134 * 4) };
  for (let y = 0; y < 134; y++) for (let x = 0; x < 134; x++) {
    const i = (y * 134 + x) * 4, mark = x >= 37 && x < 97 && y >= 59 && y < 75;
    icon.px[i] = mark ? 200 : 255; icon.px[i + 1] = mark ? 10 : 255; icon.px[i + 2] = mark ? 20 : 255; icon.px[i + 3] = 255;
  }
  const logo = logoBox(icon);
  assert.ok(Math.abs(logo.x0 - 37) <= 2 && Math.abs(logo.x1 - 96) <= 2, 'the wordmark is found: ' + JSON.stringify(logo));
  const s = logoScale(icon, logo);
  assert.equal(s, LOGO_MAX_UP, 'a small mark is enlarged, but only up to the cap');
  // A big logo is not enlarged past the tile's logo area.
  const big = { x0: 0, y0: 0, x1: 299, y1: 99 };
  assert.ok(Math.abs(logoScale(icon, big) * 300 - TILE_W * 0.70) < 1, 'logos fill up to 70% of the tile width');
  assert.ok(logoScale(icon, { x0: 0, y0: 0, x1: 99, y1: 199 }) * 200 <= TILE_H * 0.60 + 0.5, 'and up to 60% of its height');
});
