#!/usr/bin/env node
'use strict';
/* Build the private Top Shelf art pack for the tvos-topshelf Home.
 *
 * The TV's own art is small: app icons are 128-154 px squares and the banners
 * (`promotionalPic`) are 1848x296, so a full-width shelf enlarges them 2.7x.
 * The vendor CDN has nothing bigger. This tool therefore looks for a sharp
 * source first and falls back to the TV's art. Per app it makes:
 *
 *   tile  500x300 JPEG (drawn at 250x150, 300x180 with the focus): the icon
 *         Apple's App Store shows today with its background carried on to both
 *         sides, else an icon sized on its logo over a field made by
 *         extending the icon's own edge pixels outwards.
 *   apple 500x300 JPEG, for four of the TV's own apps: the icon of Apple's
 *         counterpart (APPLE below). The Home's "Apple-style icons" setting
 *         chooses between it and `tile`.
 *   art   1920x832 JPEG: the shelf picture, 1:1 on screen. From the app's own
 *         tvOS App Store picture, else the vendor banner (enlarged with a
 *         proper filter and sharpened), else sheets of light in the app's
 *         colour with its logo.
 *   bg    640x360 JPEG: the same picture blurred, for the glass dock and for
 *         the page behind the lower rows.
 *
 * Inputs: the app list the Home writes into its own storage (key
 * `topshelf_apps`), read over the root SSH lane, or a JSON file. Everything is
 * fetched by this computer, never by the TV, and only from the hosts in
 * SOURCES: the vendor CDN and Apple's App Store pages and image host. The output is private third-party art (default
 * firmware/topshelf-art.json, gitignored) that the builder inlines: never
 * commit or publish it.
 *
 * Host requirements: macOS `sips` (image decode/encode) and `curl`.
 *
 *   node topshelf-art.cjs --host <tv> --port 2222 --key <key> [--out file]
 *   node topshelf-art.cjs --from-json apps.json [--out file]
 */
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const cp = require('node:child_process');
const assert = require('node:assert/strict');

const TILE_W = 500, TILE_H = 300;
const ART_W = 1920, ART_H = 832;   // from the top of the screen to just inside the dock
const DOCK_Y = 783;                // the dock's top edge in the Home
const BG_W = 640, BG_H = 360;
const BG_ART_H = Math.round(ART_H * BG_H / 1080);
const BANNER_FULL_W = Math.round(ART_H * 1848 / 296);
const ICON_MAX = 250;
const STORAGE_GLOB = '/var/local/hisenseUI/cobalt_home/.starboard.*.storage';
const ICON_CACHE = '/APPS/hisenseUI_applications/UI/launcher/cache/';
const STORE = 'https://is1-ssl.mzstatic.com/image/thumb/';
const SOURCES = [
  /^https:\/\/([a-z0-9-]+\.)*vidaahub\.com\//i,
  /^https:\/\/is1-ssl\.mzstatic\.com\/image\/thumb\//,
  /^https:\/\/apps\.apple\.com\/ie\/app\/id\d+$/
];
// Sharp sources, by app name. `store`: the app's number in Apple's App Store;
// its tile is the icon the store shows today. The rest stand in when the store
// does not answer, and make the shelf picture. `icon`: a 1024 px App
// Store icon. `shot`: a 1920x1080 tvOS App Store picture, with the part of it
// to show as [x, y, width] (the height follows). The pictures are pinned, so a
// crop never lands on a different one; a picture that is gone falls back to
// the vendor banner. `hue`: the colour of the sheets of light.
const CURATED = [
  { name: /^netflix$/i, store: 363590051, crop: [232, 212, 1285],
    shot: 'PurpleSource221/v4/79/80/b0/7980b0a6-b650-0bbc-030e-2b0915ef223b/0_APP_APPLE_TV_0.jpeg' },
  { name: /^youtube$/i, store: 544007664, hue: [214, 18, 30],
    icon: 'Purple221/v4/cf/ba/d3/cfbad38b-4063-8c53-7905-955799cb51fa/logo_youtube_2024_q4_color-0-0-1x_U007emarketing-0-0-0-7-0-0-0-85-220.png' },
  { name: /^(amazon )?prime video$/i, store: 545519333, crop: [110, 0, 1780],
    shot: 'PurpleSource211/v4/db/e1/3f/dbe13fee-be43-d978-4e39-215ca90d575a/3-_tvOS_-_Detail_page@2x.png' },
  { name: /^disney\+$/i, store: 1446075923, crop: [300, 335, 1395],
    shot: 'PurpleSource211/v4/7d/cb/36/7dcb36a5-3ef0-0147-073e-e7e0fb432637/01._EN-GB-MENA_CD_-_CTV_-_Home.jpg' },
  { name: /^apple tv\+?$/i, store: 1174078549 },
  { name: /^now$/i, store: 1190333186, crop: [352, 305, 1245],
    icon: 'Purple221/v4/3f/b1/b1/3fb1b18a-50d1-0e8d-f57b-58d69f3c08ba/AppIcon-0-0-1x_U007epad-0-1-0-85-220.png',
    shot: 'PurpleSource211/v4/b6/2f/0f/b62f0ffd-ba8a-733d-7467-d26ea1d14b4f/Apple_1920x1080_2.jpg' },
  { name: /^rt[eé]( player)?$/i, store: 484129073, crop: [330, 168, 1360],
    icon: 'Purple211/v4/ce/65/1e/ce651e89-735e-9d31-fc81-af9fc2abe995/AppIcon-0-0-1x_U007emarketing-0-8-0-85-220.png',
    shot: 'PurpleSource221/v4/a1/45/5f/a1455ffc-4229-aad2-c091-ed13a01bab1d/b59c32de-4756-486b-b995-0569ee79e004_apple_tv_-_screen_1.png' },
  { name: /^paramount\+$/i, store: 1340650234, crop: [270, 245, 1370],
    shot: 'PurpleSource211/v4/2f/69/54/2f69548a-7326-4d7e-9d9f-d218bf82f053/pplus_UK_screenshot_ott_2_1920x1080_202609.jpg_3840x2160.jpg' },
  { name: /^(hbo )?max$/i, store: 1666653815, crop: [262, 205, 1470],
    shot: 'PurpleSource211/v4/61/d9/9a/61d99a47-d627-acac-4435-86156ca4b407/0_APP_APPLE_TV_0.jpg' },
  { name: /^spotify\b/i, store: 324684580, crop: [0, 130, 1920],
    shot: 'PurpleSource211/v4/02/28/de/0228dea9-afe8-b508-34a6-9e8992db8378/screenshot_spotify_tv_05.png' }
];
// The TV's own apps, and Apple's app of the same kind. `store`: its App Store
// number. `mac`: an app of this Mac (Apple's App Store is not in the App Store).
// `draw`: tvOS's Computers, which Apple only shows 102 px wide in its guide.
const APPLE = [
  { name: /^((tv|web) )?browser$/i, store: 1146562112 },       // Safari
  { name: /^art gallery$/i, store: 1584215428 },               // Photos
  { name: /^app store$/i, mac: '/System/Applications/App Store.app/Contents/Resources/AppIcon.icns' },
  { name: /^media$/i, draw: () => computersTile() }
];
const SETTINGS_ICON = '/System/Applications/System Settings.app/Contents/Resources/Settings.icns';
function curatedFor(name) { return CURATED.find(c => c.name.test(String(name || '').trim())) || {}; }

// ---- BMP in/out (sips speaks BMP; Node needs no image library) -----------
function readBmp(buf) {
  assert.equal(buf.toString('ascii', 0, 2), 'BM', 'not a BMP');
  const offset = buf.readUInt32LE(10);
  const w = buf.readInt32LE(18);
  let h = buf.readInt32LE(22);
  const bpp = buf.readUInt16LE(28);
  assert.ok(bpp === 24 || bpp === 32, 'unsupported BMP depth ' + bpp);
  const topDown = h < 0;
  h = Math.abs(h);
  const stride = Math.ceil(w * bpp / 32) * 4;
  const px = new Float64Array(w * h * 4);
  for (let y = 0; y < h; y++) {
    const row = offset + (topDown ? y : h - 1 - y) * stride;
    for (let x = 0; x < w; x++) {
      const o = row + x * (bpp / 8), i = (y * w + x) * 4;
      px[i] = buf[o + 2]; px[i + 1] = buf[o + 1]; px[i + 2] = buf[o];
      px[i + 3] = bpp === 32 ? buf[o + 3] : 255;
    }
  }
  return { w, h, px };
}
function writeBmp(img) {
  const { w, h, px } = img;
  const stride = Math.ceil(w * 3 / 4) * 4;
  const buf = Buffer.alloc(54 + stride * h);
  buf.write('BM', 0, 'ascii');
  buf.writeUInt32LE(buf.length, 2);
  buf.writeUInt32LE(54, 10);
  buf.writeUInt32LE(40, 14);
  buf.writeInt32LE(w, 18);
  buf.writeInt32LE(h, 22);
  buf.writeUInt16LE(1, 26);
  buf.writeUInt16LE(24, 28);
  buf.writeUInt32LE(stride * h, 34);
  const c = v => (v < 0 ? 0 : v > 255 ? 255 : Math.round(v));
  for (let y = 0; y < h; y++) {
    const row = 54 + (h - 1 - y) * stride;
    for (let x = 0; x < w; x++) {
      const i = (y * w + x) * 4, o = row + x * 3;
      buf[o] = c(px[i + 2]); buf[o + 1] = c(px[i + 1]); buf[o + 2] = c(px[i]);
    }
  }
  return buf;
}
function blank(w, h) { return { w, h, px: new Float64Array(w * h * 4) }; }

function sips(args) { cp.execFileSync('sips', args, { stdio: 'ignore' }); }
function decode(file, dir) {
  const out = path.join(dir, path.basename(file) + '.bmp');
  sips(['-s', 'format', 'bmp', file, '--out', out]);
  return readBmp(fs.readFileSync(out));
}
function resample(file, dir, w, h) {
  const out = path.join(dir, path.basename(file) + '.' + w + 'x' + h + '.bmp');
  sips(['-s', 'format', 'bmp', '-z', String(h), String(w), file, '--out', out]);
  return readBmp(fs.readFileSync(out));
}
function jpeg(img, dir, name, quality, outW, outH) {
  const bmp = path.join(dir, name + '.bmp');
  const jpg = path.join(dir, name + '.jpg');
  fs.writeFileSync(bmp, writeBmp(img));
  const args = ['-s', 'format', 'jpeg', '-s', 'formatOptions', String(quality)];
  if (outW) args.push('-z', String(outH), String(outW));
  sips(args.concat([bmp, '--out', jpg]));
  return 'data:image/jpeg;base64,' + fs.readFileSync(jpg).toString('base64');
}

// ---- the art -------------------------------------------------------------
// The opaque box of an icon: rounded or padded icons have transparent edges,
// and the field must be drawn from the first opaque pixels, not from them.
function opaqueBox(img) {
  const { w, h, px } = img;
  let x0 = w, y0 = h, x1 = -1, y1 = -1;
  for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
    if (px[(y * w + x) * 4 + 3] > 200) {
      if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
    }
  }
  if (x1 < 0) return { x0: 0, y0: 0, x1: w - 1, y1: h - 1 };
  // Step in past the anti-aliased rim of a rounded corner.
  const inset = Math.round(Math.min(x1 - x0, y1 - y0) * 0.04);
  return { x0: x0 + inset, y0: y0 + inset, x1: x1 - inset, y1: y1 - inset };
}
// Sample the icon at a point, clamped into its opaque box, with alpha < 1
// pixels walked inward until an opaque one is found.
function edgeSample(img, box, x, y) {
  const cx = Math.max(box.x0, Math.min(box.x1, x));
  const cy = Math.max(box.y0, Math.min(box.y1, y));
  const mx = (box.x0 + box.x1) / 2, my = (box.y0 + box.y1) / 2;
  let sx = cx, sy = cy;
  for (let k = 0; k < 24; k++) {
    const i = (Math.round(sy) * img.w + Math.round(sx)) * 4;
    if (img.px[i + 3] > 240) return [img.px[i], img.px[i + 1], img.px[i + 2]];
    sx += (mx - sx) * 0.08; sy += (my - sy) * 0.08;
  }
  const i = (Math.round(my) * img.w + Math.round(mx)) * 4;
  return [img.px[i], img.px[i + 1], img.px[i + 2]];
}
// The spread of one edge of the icon. A busy edge (a logo that runs off the
// icon, like stripes) would be smeared across the whole field, so a busy
// side is filled with its mean colour instead of being extended row by row.
function edgeStats(icon, box, side) {
  const vals = [];
  const vertical = side === 'left' || side === 'right';
  const n = vertical ? box.y1 - box.y0 + 1 : box.x1 - box.x0 + 1;
  for (let k = 0; k < n; k++) {
    const x = side === 'left' ? box.x0 : side === 'right' ? box.x1 : box.x0 + k;
    const y = side === 'top' ? box.y0 : side === 'bottom' ? box.y1 : box.y0 + k;
    vals.push(edgeSample(icon, box, x, y));
  }
  // The dominant colour of the edge (the field behind the logo), not the
  // mean: the mean of red and white stripes is a pink nobody drew.
  const buckets = new Map();
  for (const v of vals) {
    const key = (v[0] >> 5) + ',' + (v[1] >> 5) + ',' + (v[2] >> 5);
    const b = buckets.get(key) || { n: 0, s: [0, 0, 0] };
    b.n++; b.s[0] += v[0]; b.s[1] += v[1]; b.s[2] += v[2];
    buckets.set(key, b);
  }
  let top = null;
  for (const b of buckets.values()) if (!top || b.n > top.n) top = b;
  const mean = top.s.map(x => x / top.n);
  // Busy = a large share of the edge far from its mean (a gradient is
  // smooth and stays; stripes jump and do not).
  let jumps = 0;
  for (let k = 1; k < vals.length; k++) {
    const d = Math.abs(vals[k][0] - vals[k - 1][0]) + Math.abs(vals[k][1] - vals[k - 1][1]) + Math.abs(vals[k][2] - vals[k - 1][2]);
    if (d > 90) jumps++;
  }
  return { mean, busy: jumps >= 2 };
}
// The logo inside an icon: the pixels that stand apart from the icon's own
// background (its edge colours). Square store icons pad the logo heavily, so
// drawn whole they read small on a wide tile; the tile is sized on the logo.
// A 2%-98% spread keeps a stray pixel from widening the box.
function logoBox(icon) {
  const box = opaqueBox(icon);
  const bgs = ['left', 'right', 'top', 'bottom'].map(side => edgeStats(icon, box, side).mean);
  const xs = [], ys = [];
  for (let y = box.y0; y <= box.y1; y++) for (let x = box.x0; x <= box.x1; x++) {
    const i = (y * icon.w + x) * 4;
    if (icon.px[i + 3] < 128) continue;
    let near = Infinity;
    for (const b of bgs) {
      const d = Math.abs(icon.px[i] - b[0]) + Math.abs(icon.px[i + 1] - b[1]) + Math.abs(icon.px[i + 2] - b[2]);
      if (d < near) near = d;
    }
    if (near > 130) { xs.push(x); ys.push(y); }
  }
  if (xs.length < 12) return { x0: box.x0, y0: box.y0, x1: box.x1, y1: box.y1 };
  xs.sort((a, b) => a - b); ys.sort((a, b) => a - b);
  const q = (arr, f) => arr[Math.min(arr.length - 1, Math.max(0, Math.round(f * (arr.length - 1))))];
  return { x0: q(xs, 0.02), y0: q(ys, 0.02), x1: q(xs, 0.98), y1: q(ys, 0.98) };
}
// How much to scale an icon so its logo fills the tile the way a tvOS icon
// fills its plate: up to 70% of the width and 60% of the height. Upscaling
// is capped: a tile is drawn at half its size (0.6 with the focus), so 3x here
// is at most 1.8x on screen.
const LOGO_W = 0.70, LOGO_H = 0.60, LOGO_MAX_UP = 3;
function logoScale(icon, logo) {
  const w = logo.x1 - logo.x0 + 1, h = logo.y1 - logo.y0 + 1;
  return Math.min((TILE_W * LOGO_W) / w, (TILE_H * LOGO_H) / h, LOGO_MAX_UP);
}
function tileFrom(icon, opts) {
  const out = blank(TILE_W, TILE_H);
  const box = opaqueBox(icon);
  const sides = {};
  for (const side of ['left', 'right', 'top', 'bottom']) sides[side] = edgeStats(icon, box, side);
  let scale, ox, oy;
  if (opts && opts.scale) {
    // Sized on the logo: its centre on the tile's centre.
    scale = opts.scale;
    ox = TILE_W / 2 - (opts.centre.x + 0.5) * scale;
    oy = TILE_H / 2 - (opts.centre.y + 0.5) * scale;
  } else {
    const size = Math.min(icon.w, icon.h);
    scale = Math.min(1, ICON_MAX / size, (TILE_H * 0.9) / size);
    ox = (TILE_W - icon.w * scale) / 2; oy = (TILE_H - icon.h * scale) / 2;
  }
  for (let y = 0; y < TILE_H; y++) for (let x = 0; x < TILE_W; x++) {
    const ix = (x + 0.5 - ox) / scale - 0.5, iy = (y + 0.5 - oy) / scale - 0.5;
    let field = edgeSample(icon, box, ix, iy);
    const side = ix < box.x0 ? 'left' : ix > box.x1 ? 'right' : iy < box.y0 ? 'top' : iy > box.y1 ? 'bottom' : '';
    if (side && sides[side].busy) field = sides[side].mean;
    let r = field[0], g = field[1], b = field[2];
    if (ix >= 0 && iy >= 0 && ix <= icon.w - 1 && iy <= icon.h - 1) {
      // Bilinear inside the icon (an upscale was done beforehand by sips).
      const x0 = Math.floor(ix), y0 = Math.floor(iy);
      const x1 = Math.min(icon.w - 1, x0 + 1), y1 = Math.min(icon.h - 1, y0 + 1);
      const fx = ix - x0, fy = iy - y0;
      const p = (xx, yy, c) => icon.px[(yy * icon.w + xx) * 4 + c];
      const lerp = c => (p(x0, y0, c) * (1 - fx) + p(x1, y0, c) * fx) * (1 - fy) +
        (p(x0, y1, c) * (1 - fx) + p(x1, y1, c) * fx) * fy;
      const a = lerp(3) / 255;
      r = lerp(0) * a + r * (1 - a); g = lerp(1) * a + g * (1 - a); b = lerp(2) * a + b * (1 - a);
    }
    const o = (y * TILE_W + x) * 4;
    out.px[o] = r; out.px[o + 1] = g; out.px[o + 2] = b; out.px[o + 3] = 255;
  }
  return out;
}
// The store's own icon, whole and in its own proportions, as a wide tile: its
// full height on the tile, its background carried on to both sides. Its rim of
// light and round corners are left out (the tile has its own): each row fades
// at ICON_EDGE into the colour the icon has there. `icon`: ICON_FULL square.
const ICON_FULL = Math.round(TILE_H * 1.08), ICON_EDGE = 0.055;
function storeTile(icon) {
  const out = blank(TILE_W, TILE_H), n = icon.w, cut = (n - TILE_H) / 2, left = (TILE_W - n) / 2;
  const edge = Math.round(n * ICON_EDGE), fade = Math.round(n * 0.03);
  const at = (x, y, c) => icon.px[(y * n + x) * 4 + c];
  // Per row and side: where the icon begins inside its rim, and its colour there.
  const rows = [0, 1].map(side => {
    const from = [], col = [];
    for (let y = 0; y < n; y++) {
      let x = 0;
      while (x < n / 2 && at(side ? n - 1 - x : x, y, 3) < 250) x++;
      x = Math.min(x + edge, n >> 1);
      from.push(x);
      const sum = [0, 0, 0];
      for (let k = 0; k < fade; k++) for (let c = 0; c < 3; c++) sum[c] += at(side ? n - 1 - x - k : x + k, y, c) / fade;
      col.push(sum);
    }
    // Smoothed down the side, so no row draws a streak.
    const R = Math.round(n * 0.05);
    return { from, col: col.map((_, y) => [0, 1, 2].map(c => {
      let t = 0;
      for (let k = -R; k <= R; k++) t += col[Math.max(cut, Math.min(n - 1 - cut, y + k))][c];
      return t / (2 * R + 1);
    })) };
  });
  for (let y = 0; y < TILE_H; y++) for (let x = 0; x < TILE_W; x++) {
    const ix = Math.round(x - left), iy = Math.round(y + cut), side = ix < n / 2 ? 0 : 1;
    const row = rows[side], d = (side ? n - 1 - ix : ix) - row.from[iy], o = (y * TILE_W + x) * 4;
    const a = Math.max(0, Math.min(1, d / fade));
    for (let c = 0; c < 3; c++) out.px[o + c] = (a ? at(ix, iy, c) * a : 0) + row.col[iy][c] * (1 - a);
    out.px[o + 3] = 255;
  }
  return out;
}
function boxBlur(img, radius, passes) {
  let { w, h, px } = img;
  for (let p = 0; p < passes; p++) {
    for (const horizontal of [true, false]) {
      const out = new Float64Array(px.length);
      const len = horizontal ? w : h, lines = horizontal ? h : w;
      for (let l = 0; l < lines; l++) for (let c = 0; c < 3; c++) {
        let sum = 0;
        const at = k => {
          const kk = Math.max(0, Math.min(len - 1, k));
          return px[((horizontal ? l * w + kk : kk * w + l) * 4) + c];
        };
        for (let k = -radius; k <= radius; k++) sum += at(k);
        for (let k = 0; k < len; k++) {
          out[((horizontal ? l * w + k : k * w + l) * 4) + c] = sum / (radius * 2 + 1);
          sum += at(k + radius + 1) - at(k - radius);
        }
      }
      for (let i = 3; i < px.length; i += 4) out[i] = 255;
      px = out;
    }
  }
  return { w, h, px };
}
// Crisper edges after an enlargement: what a small blur takes away, added back.
function sharpen(img, radius, amount) {
  const soft = boxBlur(img, radius, 2), out = blank(img.w, img.h);
  for (let i = 0; i < img.px.length; i++) {
    out.px[i] = i % 4 === 3 ? 255 : Math.max(0, Math.min(255, img.px[i] + (img.px[i] - soft.px[i]) * amount));
  }
  return out;
}
// The blurred picture for the whole screen: the shelf art, mirrored below its
// lower edge, blurred and a little more saturated. `small` is the art at
// BG_W x BG_ART_H. The Home darkens or lightens it as needed.
function blurFrom(small) {
  const out = blank(BG_W, BG_H);
  for (let y = 0; y < BG_H; y++) for (let x = 0; x < BG_W; x++) {
    const sy = y < small.h ? y : Math.max(0, 2 * small.h - 1 - y);
    for (let c = 0; c < 4; c++) out.px[(y * BG_W + x) * 4 + c] = small.px[(sy * small.w + x) * 4 + c];
  }
  const img = boxBlur(out, 12, 3);
  for (let i = 0; i < img.px.length; i += 4) {
    const l = (img.px[i] + img.px[i + 1] + img.px[i + 2]) / 3;
    for (let c = 0; c < 3; c++) img.px[i + c] = l + (img.px[i + c] - l) * 1.25;
  }
  return img;
}
// The art runs a little past the dock's top edge and melts into the blur
// there, so no edge shows left and right of the dock.
function meltInto(art, bg) {
  const from = DOCK_Y - 8;
  for (let y = from; y < art.h; y++) {
    const t = (y - from) / (art.h - 1 - from), by = Math.min(BG_H - 1, Math.floor(y * BG_H / 1080));
    for (let x = 0; x < art.w; x++) {
      const o = (y * art.w + x) * 4, i = (by * BG_W + Math.min(BG_W - 1, Math.floor(x * BG_W / art.w))) * 4;
      for (let c = 0; c < 3; c++) art.px[o + c] = art.px[o + c] * (1 - t) + bg.px[i + c] * t;
    }
  }
  return art;
}
// Sheets of light in one colour, for an app with no picture at all: a few
// soft-edged waves over a dark field, the same for the same app every time.
function sheets(seed, rgb, w, h) {
  let s = 2166136261;
  for (const ch of String(seed)) s = Math.imul(s ^ ch.charCodeAt(0), 16777619) >>> 0;
  const rnd = () => { s = (Math.imul(s, 1664525) + 1013904223) >>> 0; return s / 4294967296; };
  const waves = [];
  for (let k = 0; k < 5; k++) waves.push({ at: 0.1 + k * 0.2 + rnd() * 0.1, tilt: (rnd() - 0.5) * 0.9, amp: 0.05 + rnd() * 0.12,
    freq: 2 + rnd() * 3, phase: rnd() * 6.3, glow: 0.2 + rnd() * 0.3, warm: (rnd() - 0.5) * 60 });
  const out = blank(w, h);
  for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
    const u = x / w, v = y / h, o = (y * w + x) * 4;
    const px = [rgb[0] * 0.16, rgb[1] * 0.16, rgb[2] * 0.16];
    for (const q of waves) {
      const d = v - (q.at + (u - 0.5) * q.tilt + Math.sin(u * q.freq + q.phase) * q.amp);
      const light = (1 / (1 + Math.exp(-d * 90))) * Math.exp(-Math.max(0, d) * 5) * q.glow;
      px[0] += (rgb[0] + 30) * light; px[1] += (rgb[1] + q.warm * 0.5 + 20) * light; px[2] += (rgb[2] + q.warm + 20) * light;
    }
    for (let c = 0; c < 3; c++) out.px[o + c] = Math.max(0, Math.min(255, px[c]));
    out.px[o + 3] = 255;
  }
  return out;
}
// A logo cut out of its plain background: the background is what can be
// reached from the border, so a white shape inside a logo stays.
function cutLogo(icon) {
  const { w, h, px } = icon, edge = edgeStats(icon, opaqueBox(icon), 'left').mean;
  const far = i => px[i * 4 + 3] < 128 ? 0 : Math.max(Math.abs(px[i * 4] - edge[0]), Math.abs(px[i * 4 + 1] - edge[1]), Math.abs(px[i * 4 + 2] - edge[2]));
  const out = { w, h, px: Float64Array.from(px) }, seen = new Uint8Array(w * h), queue = [];
  const add = i => { if (!seen[i]) { seen[i] = 1; queue.push(i); } };
  for (let x = 0; x < w; x++) { add(x); add((h - 1) * w + x); }
  for (let y = 0; y < h; y++) { add(y * w); add(y * w + w - 1); }
  while (queue.length) {
    const i = queue.pop(), d = far(i);
    out.px[i * 4 + 3] = Math.max(0, Math.min(255, (d - 14) * 2.2));
    if (d > 110) continue;
    const x = i % w;
    if (x) add(i - 1); if (x < w - 1) add(i + 1); if (i >= w) add(i - w); if (i < w * (h - 1)) add(i + w);
  }
  return out;
}
// The colour an app is known by: the mean of its tile's saturated pixels.
function accentOf(tile) {
  const sum = [0, 0, 0]; let n = 0;
  for (let i = 0; i < tile.px.length; i += 4) {
    const p = [tile.px[i], tile.px[i + 1], tile.px[i + 2]], top = Math.max(...p);
    if (top > 60 && (top - Math.min(...p)) / top > 0.45) { n++; for (let c = 0; c < 3; c++) sum[c] += p[c]; }
  }
  return n > tile.w * tile.h * 0.01 ? sum.map(v => v / n) : [96, 104, 124];
}
function paste(under, logo, x0, y0) {
  for (let y = 0; y < logo.h; y++) for (let x = 0; x < logo.w; x++) {
    const i = (y * logo.w + x) * 4, o = ((y0 + y) * under.w + x0 + x) * 4, a = logo.px[i + 3] / 255;
    for (let c = 0; c < 3; c++) under.px[o + c] = under.px[o + c] * (1 - a) + logo.px[i + c] * a;
  }
}

// Where to crop a wide banner: the window with the most detail (the logo, the
// faces) wins, centred on it where the banner allows; a plain banner shows its
// middle. 0 = the left end, 1 = the right end, as the Home positions it.
function bannerFocus(full, winW) {
  const { w, h, px } = full, span = w - winW;
  if (span <= 0) return 0.5;
  const lum = (x, y) => { const i = (y * w + x) * 4; return (px[i] + px[i + 1] + px[i + 2]) / 3; };
  const sums = new Float64Array(w + 1);
  for (let x = 0; x < w; x++) {
    let e = 0;
    for (let y = 0; y < h; y++) {
      if (x) e += Math.abs(lum(x, y) - lum(x - 1, y));
      if (y) e += Math.abs(lum(x, y) - lum(x, y - 1));
    }
    sums[x + 1] = sums[x] + e;
  }
  const detail = x => sums[x + winW] - sums[x];
  let best = 0;
  for (let x = 1; x <= span; x++) if (detail(x) > detail(best)) best = x;
  // Every neighbouring window that shows nearly as much is as good: take the
  // middle of them, so the subject keeps a margin on both sides.
  const enough = detail(best) * 0.99;
  let from = best, to = best;
  while (from > 0 && detail(from - 1) >= enough) from--;
  while (to < span && detail(to + 1) >= enough) to++;
  best = (from + to) / 2;
  return Math.round(best / span * 1000) / 1000;
}
function cropColumns(img, x0, w) {
  const out = blank(w, img.h);
  for (let y = 0; y < img.h; y++) for (let x = 0; x < w; x++) {
    const i = (y * img.w + x0 + x) * 4, o = (y * w + x) * 4;
    for (let c = 0; c < 4; c++) out.px[o + c] = img.px[i + c];
  }
  return out;
}
// ---- sources -------------------------------------------------------------
function sshArgs(o) {
  return ['-p', String(o.port || 22), '-i', o.key, '-o', 'IdentitiesOnly=yes', '-o', 'BatchMode=yes',
    '-o', 'StrictHostKeyChecking=no', '-o', 'UserKnownHostsFile=/dev/null', '-o', 'LogLevel=ERROR',
    '-o', 'ConnectTimeout=8', 'root@' + o.host];
}
function ssh(o, command) {
  return cp.execFileSync('ssh', sshArgs(o).concat([command]), { maxBuffer: 64 << 20 });
}
// The storage file is the engine's own key/value store, protobuf-shaped:
// the key ("Launcher.topshelf_apps"), a 0x12 tag, a varint length, then the
// value. The value is JSON-encoded by the SDK and again by the Home, so it is
// parsed until a list comes out.
function appsFromStorage(input) {
  const buf = Buffer.isBuffer(input) ? input : Buffer.from(String(input), 'utf8');
  const key = Buffer.from('topshelf_apps');
  const at = buf.lastIndexOf(key);
  assert.ok(at >= 0, 'the Home has not written topshelf_apps yet (open the Home once)');
  let pos = at + key.length;
  let raw;
  if (buf[pos] === 0x12) {
    pos++;
    let len = 0, shift = 0, b;
    do { b = buf[pos++]; len |= (b & 0x7f) << shift; shift += 7; } while (b & 0x80);
    raw = buf.slice(pos, pos + len).toString('utf8');
  } else {
    const text = buf.slice(pos).toString('utf8');
    raw = text.slice(text.indexOf('"')).match(/^"(?:[^"\\]|\\.)*"/)[0];
  }
  let value = raw;
  for (let i = 0; i < 4 && typeof value === 'string'; i++) value = JSON.parse(value);
  assert.ok(Array.isArray(value), 'topshelf_apps is not a list');
  return value;
}
function normaliseApp(a) {
  return {
    id: String(a.id != null ? a.id : a.appId),
    name: String(a.name || a.appName || ''),
    img: a.img || '', http: a.http || a.httpIcon || '', preset: a.preset || a.presetImg || '',
    promo: a.promo || a.promotionalPic || ''
  };
}
function curl(url, file) {
  if (!SOURCES.some(re => re.test(url))) return false;
  try {
    cp.execFileSync('curl', ['-sfL', '-m', '25', '-A', 'Mozilla/5.0', '-o', file, url], { stdio: 'ignore' });
    return fs.existsSync(file) && fs.statSync(file).size > 0;
  } catch (_) { return false; }
}
// The address of the icon on the app's page in the App Store, '' without one.
function storeIconUrl(html) {
  try {
    const data = JSON.parse(/id="serialized-server-data"[^>]*>([\s\S]*?)<\/script>/.exec(html)[1]);
    const icon = data.data[0].data.lockup.icon;
    return icon.template.replace('{w}x{h}{c}.{f}', '1024x1024' + icon.crop + '.png');
  } catch (_) { return ''; }
}
function fetchIcon(app, o, dir) {
  const file = path.join(dir, 'icon-' + app.id.replace(/[^a-z0-9_-]/gi, '_'));
  const cached = /storeAppIcon\/([A-F0-9-]+)$/i.exec(app.img);
  if (cached && o.host) {
    try {
      const data = ssh(o, 'cat ' + ICON_CACHE + cached[1]);
      if (data.length) { fs.writeFileSync(file, data); return file; }
    } catch (_) { /* try the next source */ }
  }
  if (app.preset && o.host && /^\/\/APPS\/pkgs\/[A-Za-z0-9._/-]+$/.test(app.preset)) {
    try {
      const data = ssh(o, 'cat ' + app.preset.slice(1));
      if (data.length) { fs.writeFileSync(file, data); return file; }
    } catch (_) {}
  }
  return curl(app.http, file) ? file : null;
}

function crop(file, dir, x, y, w, h) {
  const out = path.join(dir, path.basename(file) + '.crop.bmp');
  sips(['-s', 'format', 'bmp', '-c', String(h), String(w), '--cropOffset', String(y), String(x), file, '--out', out]);
  return out;
}
// The icon the App Store shows today, as a tile; null without an answer.
function todaysTile(number, key, dir) {
  const page = path.join(dir, 'page-' + key), today = path.join(dir, 'today-' + key);
  return curl('https://apps.apple.com/ie/app/id' + number, page) && curl(storeIconUrl(fs.readFileSync(page, 'utf8')), today)
    ? storeTile(resample(today, dir, ICON_FULL, ICON_FULL)) : null;
}
function appleTile(app, dir) {
  const like = APPLE.find(a => a.name.test(app.name.trim()));
  if (!like) return null;
  if (like.draw) return like.draw();
  if (like.store) return todaysTile(like.store, 'apple-' + like.store, dir);
  return macTile(like.mac, dir);
}
function macTile(icns, dir) {
  if (!fs.existsSync(icns)) return null;
  // A Mac icon stands on a 1024 px sheet, 100 px in from every side.
  const sheet = path.join(dir, 'mac.png');
  sips(['-s', 'format', 'png', '-z', '1024', '1024', icns, '--out', sheet]);
  return storeTile(resample(crop(sheet, dir, 100, 100, 824, 824), dir, ICON_FULL, ICON_FULL));
}
// A laptop with a play sign on orange, after tvOS's Computers.
function computersTile() {
  const out = blank(TILE_W, TILE_H), clamp = v => Math.max(0, Math.min(1, v));
  const rect = (x, y, x0, y0, x1, y1, r) => {
    const dx = Math.abs(x - (x0 + x1) / 2) - (x1 - x0) / 2 + r, dy = Math.abs(y - (y0 + y1) / 2) - (y1 - y0) / 2 + r;
    return Math.hypot(Math.max(dx, 0), Math.max(dy, 0)) + Math.min(Math.max(dx, dy), 0) - r;
  };
  const sign = [[231, 119], [231, 169], [274, 144]];
  const play = (x, y) => {
    let d = Infinity, inside = true;
    sign.forEach(([ax, ay], i) => {
      const [bx, by] = sign[(i + 1) % 3], ex = bx - ax, ey = by - ay;
      const t = clamp(((x - ax) * ex + (y - ay) * ey) / (ex * ex + ey * ey));
      d = Math.min(d, Math.hypot(x - ax - ex * t, y - ay - ey * t));
      if (ex * (y - ay) - ey * (x - ax) > 0) inside = false;
    });
    return (inside ? -d : d) - 8;
  };
  for (let y = 0; y < TILE_H; y++) for (let x = 0; x < TILE_W; x++) {
    const px = x + 0.5, py = y + 0.5, t = py / TILE_H, o = (y * TILE_W + x) * 4;
    const screen = rect(px, py, 137, 66, 364, 236, 20), frame = Math.max(screen, -rect(px, py, 153, 82, 348, 252, 7), py - 212);
    const glass = clamp(0.5 - Math.max(screen, py - 212)) * (0.34 - 0.16 * clamp((py - 66) / 146));
    const white = Math.max(glass, 0.93 * clamp(0.5 - Math.min(frame, rect(px, py, 101, 207, 400, 229, 11))), 0.88 * clamp(0.5 - play(px, py)));
    [[250, 255], [161, 101], [28, 50]].forEach(([top, foot], c) => {
      const field = top + (foot - top) * t;
      out.px[o + c] = field + (255 - field) * white;
    });
    out.px[o + 3] = 255;
  }
  return out;
}
// The app's tile: today's icon, else one made from its best icon.
function makeTile(app, source, o, dir) {
  const safe = app.id.replace(/[^a-z0-9_-]/gi, '_');
  const today = source.store && todaysTile(source.store, safe, dir);
  if (today) return today;
  const big = path.join(dir, 'store-' + safe);
  const file = source.icon && curl(STORE + source.icon + '/1024x1024bb.jpg', big) ? big : fetchIcon(app, o, dir);
  if (!file) return null;
  const icon = decode(file, dir), logo = logoBox(icon), s = logoScale(icon, logo);
  // Scaled with sips (a proper filter, both ways), then placed 1:1.
  const w = Math.round(icon.w * s), h = Math.round(icon.h * s);
  const sized = resample(file, dir, w, h);
  const tile = tileFrom(sized, { scale: 1, centre: { x: (logo.x0 + logo.x1) / 2 * w / icon.w, y: (logo.y0 + logo.y1) / 2 * h / icon.h } });
  return s > 1.3 ? sharpen(tile, 1, 0.8) : tile;
}
// The shelf picture, from the sharpest source there is.
function makeArt(app, source, tile, dir) {
  const safe = app.id.replace(/[^a-z0-9_-]/gi, '_');
  const shot = path.join(dir, 'shot-' + safe), promo = path.join(dir, 'promo-' + safe), icon = path.join(dir, 'store-' + safe);
  if (source.shot && curl(STORE + source.shot + '/1920x1080bb.jpg', shot)) {
    const [x, y, w] = source.crop;
    const art = resample(crop(shot, dir, x, y, w, Math.round(w * ART_H / ART_W)), dir, ART_W, ART_H);
    return { from: 'app store', img: w < ART_W * 0.9 ? sharpen(art, 1, 0.5) : art };
  }
  if (app.promo && curl(app.promo, promo)) {
    const whole = resample(promo, dir, BANNER_FULL_W, ART_H);
    const small = resample(promo, dir, Math.round(BANNER_FULL_W / 8), ART_H / 8);
    const x = Math.round((BANNER_FULL_W - ART_W) * bannerFocus(small, ART_W / 8));
    return { from: 'banner', img: sharpen(cropColumns(whole, x, ART_W), 2, 0.9) };
  }
  if (!tile) return null;
  const soft = path.join(dir, 'sheets-' + safe + '.bmp');
  fs.writeFileSync(soft, writeBmp(sheets(app.id, source.hue || accentOf(tile), 960, 416)));
  const art = resample(soft, dir, ART_W, ART_H);
  // The logo, cut out of its store icon (about 400 px wide), else of its tile.
  const store = source.icon && curl(STORE + source.icon + '/512x512bb.jpg', icon) ? icon : null;
  const src = store ? decode(store, dir) : tile, box = logoBox(src), cut = cutLogo(src);
  const pad = Math.round(src.w * 0.04), bx = Math.max(0, box.x0 - pad), by = Math.max(0, box.y0 - pad);
  const logo = blank(Math.min(src.w, box.x1 + pad) - bx, Math.min(src.h, box.y1 + pad) - by);
  for (let y = 0; y < logo.h; y++) for (let x = 0; x < logo.w * 4; x++) logo.px[y * logo.w * 4 + x] = cut.px[((by + y) * src.w + bx) * 4 + x];
  paste(art, logo, Math.round((ART_W - logo.w) / 2), Math.round((DOCK_Y - logo.h) / 2));
  return { from: 'sheets', img: art };
}

function build(apps, o) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'topshelf-art-'));
  const pack = { schema: 2, made: new Date().toISOString(), tile: [TILE_W, TILE_H], apps: {} };
  try {
    for (const raw of apps) {
      const app = normaliseApp(raw), source = curatedFor(app.name), entry = {};
      let from = '';
      try {
        const tile = makeTile(app, source, o, dir);
        if (tile) entry.tile = jpeg(tile, dir, 'tile', 88);
        const apple = appleTile(app, dir);
        if (apple) entry.apple = jpeg(apple, dir, 'apple', 88);
        const art = makeArt(app, source, tile, dir);
        if (art) {
          const plain = path.join(dir, 'plain.bmp');
          fs.writeFileSync(plain, writeBmp(art.img));
          const bg = blurFrom(resample(plain, dir, BG_W, BG_ART_H));
          entry.bg = jpeg(bg, dir, 'bg', 80);
          entry.art = jpeg(meltInto(art.img, bg), dir, 'art', 70);
          from = art.from;
        }
      } catch (error) {
        console.warn('art for ' + app.name + ' skipped: ' + error.message);
      }
      if (entry.tile || entry.art) pack.apps[app.id] = entry;
      console.log((entry.tile ? 'tile ' : '     ') + (entry.apple ? 'apple ' : '      ') + from.padEnd(10) + ' ' + app.id + ' ' + app.name);
    }
    // The Settings door has no app record.
    const gear = macTile(SETTINGS_ICON, dir);
    if (gear) pack.apps['door:settings'] = { tile: jpeg(gear, dir, 'tile', 88) };
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
  return pack;
}

if (require.main === module) {
  const args = process.argv.slice(2);
  const o = {};
  for (let i = 0; i < args.length; i++) {
    const k = args[i].replace(/^--/, '');
    o[k.replace(/-([a-z])/g, (_, c) => c.toUpperCase())] = args[++i];
  }
  const out = path.resolve(o.out || path.join(__dirname, '../../firmware/topshelf-art.json'));
  const privateRoot = path.resolve(__dirname, '../../firmware') + path.sep;
  assert.ok(out.startsWith(privateRoot) || out.startsWith('/tmp/'), 'the art pack is vendor-derived: keep it under firmware/ or /tmp/');
  let apps;
  if (o.fromJson) {
    const data = JSON.parse(fs.readFileSync(o.fromJson, 'utf8'));
    apps = Array.isArray(data) ? data : data.apps;
  } else {
    assert.ok(o.host && o.key, 'usage: topshelf-art.cjs --host <tv> --port 2222 --key <key> [--out file] | --from-json apps.json');
    apps = appsFromStorage(ssh(o, 'cat ' + STORAGE_GLOB));
  }
  const pack = build(apps, o);
  fs.mkdirSync(path.dirname(out), { recursive: true });
  fs.writeFileSync(out, JSON.stringify(pack), { mode: 0o600 });
  console.log('art pack: ' + Object.keys(pack.apps).length + ' apps, ' +
    Math.round(fs.statSync(out).size / 1024) + ' KB -> ' + out);
}

module.exports = { APPLE, computersTile, storeTile, storeIconUrl, ICON_FULL, readBmp, writeBmp, tileFrom, logoBox, logoScale, LOGO_MAX_UP, blurFrom, meltInto, bannerFocus, cropColumns, sharpen, sheets, cutLogo, accentOf, curatedFor, CURATED, SOURCES, ART_W, ART_H, BG_ART_H, BG_W, BG_H, boxBlur, opaqueBox, appsFromStorage, normaliseApp, TILE_W, TILE_H };
