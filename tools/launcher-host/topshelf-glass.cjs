'use strict';
/* The Top Shelf's light and shadow, as small transparent PNGs.
 *
 * The TV's engine draws a many-stop gradient or a blurred shadow on a slow
 * path, on every frame of a movement; a stretched picture costs almost
 * nothing (measured on the 43Q7QE). So the builder computes them once.
 */
const zlib = require('node:zlib');

const CRC = new Int32Array(256).map((_, n) => {
  for (let k = 0; k < 8; k++) n = n & 1 ? 0xedb88320 ^ (n >>> 1) : n >>> 1;
  return n;
});
function crc(buf) {
  let c = -1;
  for (const b of buf) c = CRC[(c ^ b) & 255] ^ (c >>> 8);
  return (c ^ -1) >>> 0;
}
function chunk(type, data) {
  const body = Buffer.concat([Buffer.from(type, 'latin1'), data]);
  const out = Buffer.alloc(body.length + 8);
  out.writeUInt32BE(data.length, 0);
  body.copy(out, 4);
  out.writeUInt32BE(crc(body), body.length + 4);
  return out;
}
/* A w x h picture of one colour (a grey 0..255, or [r, g, b]); alphaAt(x, y) is
 * 0..1, or [alpha, grey] where the grey changes from pixel to pixel. */
function png(w, h, colour, alphaAt) {
  const ink = [].concat(colour), n = ink.length + 1;
  const raw = Buffer.alloc((w * n + 1) * h);
  for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
    const i = y * (w * n + 1) + 1 + x * n;
    // A little ordered noise, so a soft ramp does not show steps.
    const noise = ((x * 7 + y * 13) % 16) / 16 - 0.47;
    const [alpha, grey] = [].concat(alphaAt(x + 0.5, y + 0.5));
    const a = Math.max(0, Math.min(1, alpha)) * 255;
    ink.forEach((v, c) => { raw[i + c] = grey === undefined ? v : Math.round(grey); });
    raw[i + ink.length] = a < 0.3 ? 0 : a > 254.7 ? 255 : Math.max(0, Math.min(255, Math.round(a + noise)));
  }
  const head = Buffer.alloc(13);
  head.writeUInt32BE(w, 0); head.writeUInt32BE(h, 4);
  head.set([8, ink.length === 1 ? 4 : 6, 0, 0, 0], 8);
  return 'data:image/png;base64,' + Buffer.concat([
    Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', head),
    chunk('IDAT', zlib.deflateSync(raw, { level: 9 })), chunk('IEND', Buffer.alloc(0))
  ]).toString('base64');
}
/* Piecewise-linear: [[position, value], ...]. */
function ramp(stops, t) {
  for (let i = 1; i < stops.length; i++) {
    if (t <= stops[i][0]) {
      const [a, x] = stops[i - 1], [b, y] = stops[i];
      return x + (y - x) * Math.max(0, (t - a) / (b - a));
    }
  }
  return stops[stops.length - 1][1];
}
/* Signed distance to a rounded rectangle centred on (0, 0). */
function rounded(x, y, hw, hh, r) {
  const dx = Math.abs(x) - hw + r, dy = Math.abs(y) - hh + r;
  return Math.hypot(Math.max(dx, 0), Math.max(dy, 0)) + Math.min(Math.max(dx, dy), 0) - r;
}

// The tile is 250x150 with a 20 px corner (native-tvos-topshelf.js).
const TILE = { w: 250, h: 150, r: 20 };
const DOCK = { w: 1836, h: 225, r: 46 };   // as in native-tvos-topshelf.js
// The shadow's picture reaches LIFT px past the tile on every side.
const LIFT = 50;

// ---- the Control Centre's icons -------------------------------------------
// Our own drawings, as distances on a 24 x 24 grid: below 0 is inside.
const seg = (ax, ay, bx, by, r) => (x, y) => {
  const dx = bx - ax, dy = by - ay, t = Math.max(0, Math.min(1, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy || 1)));
  return Math.hypot(x - ax - dx * t, y - ay - dy * t) - r;
};
const disc = (cx, cy, r) => (x, y) => Math.hypot(x - cx, y - cy) - r;
const ring = (cx, cy, r, w) => (x, y) => Math.abs(Math.hypot(x - cx, y - cy) - r) - w;
const rrect = (cx, cy, hw, hh, r) => (x, y) => rounded(x - cx, y - cy, hw, hh, r);
const edge = (shape, w) => (x, y) => Math.abs(shape(x, y)) - w;
const any = (...shapes) => (x, y) => Math.min(...shapes.map(f => f(x, y)));
const cut = (shape, ...holes) => (x, y) => Math.max(shape(x, y), ...holes.map(f => -f(x, y)));
// An arc of a ring around the direction `mid` (degrees, 0 = up), with round ends.
const arc = (cx, cy, r, w, mid, half) => (x, y) => {
  let a = Math.atan2(x - cx, cy - y) * 180 / Math.PI - mid;
  a = ((a + 540) % 360) - 180;
  if (Math.abs(a) <= half) return Math.abs(Math.hypot(x - cx, y - cy) - r) - w;
  const e = (mid + Math.sign(a) * half) * Math.PI / 180;
  return Math.hypot(x - cx - r * Math.sin(e), y - cy + r * Math.cos(e)) - w;
};
const horn = (x, y) => Math.max(3 - x, x - 11.2, Math.abs(y - 12) - (x < 6.6 ? 2.9 : 2.9 + (x - 6.6) * 1.05)) - 0.3;
const ICONS = {
  power: any(arc(12, 12.6, 8.6, 0.72, 180, 142), seg(12, 2.8, 12, 11.6, 0.72)),
  wifi: any(disc(12, 18.2, 1.9), arc(12, 18.6, 6.4, 1.15, 0, 42), arc(12, 18.6, 10.6, 1.15, 0, 43), arc(12, 18.6, 14.8, 1.15, 0, 43)),
  wired: any(seg(6.2, 7, 2.2, 12, 0.95), seg(2.2, 12, 6.2, 17, 0.95), seg(17.8, 7, 21.8, 12, 0.95), seg(21.8, 12, 17.8, 17, 0.95),
    disc(8.2, 12, 1.15), disc(12, 12, 1.15), disc(15.8, 12, 1.15)),
  moon: cut(disc(12, 12, 10), cut(disc(11.6, 12.4, 5.9), disc(14.6, 9.6, 5.2))),
  timer: any(ring(12, 12, 9.2, 0.9), seg(12, 12, 8.2, 8.2, 1), disc(12, 12, 1.5), seg(12, 3.4, 12, 5.6, 0.7)),
  input: any(edge(rrect(12, 10.4, 9.6, 6.6, 1.8), 0.85), seg(8, 20.2, 16, 20.2, 0.85), seg(12, 7.4, 12, 12.6, 0.8), seg(9.7, 10.6, 12, 12.9, 0.8), seg(14.3, 10.6, 12, 12.9, 0.8)),
  sound: any(horn, arc(11, 12, 5.4, 0.85, 90, 42), arc(11, 12, 9.4, 0.85, 90, 44)),
  muted: any(horn, seg(15.2, 9, 21, 15, 0.9), seg(21, 9, 15.2, 15, 0.9)),
  person: any(ring(12, 12, 9.6, 0.8), disc(12, 6.9, 1.5), seg(7.6, 9.9, 16.4, 9.9, 0.75), seg(12, 10.2, 12, 13.4, 1.15), seg(11.7, 13.4, 9.7, 17.6, 0.75), seg(12.3, 13.4, 14.3, 17.6, 0.75)),
  house: any(seg(3, 11.6, 12, 3.8, 0.9), seg(12, 3.8, 21, 11.6, 0.9), seg(5.6, 10.6, 5.6, 19.6, 0.9), seg(18.4, 10.6, 18.4, 19.6, 0.9), seg(5.6, 19.6, 18.4, 19.6, 0.9), rrect(12, 16.4, 1.9, 3.2, 0.5)),
  gear: (x, y) => {
    const d = Math.hypot(x - 12, y - 12), a = Math.atan2(y - 12, x - 12), t = Math.max(-1, Math.min(1, Math.cos(a * 8) * 2.4));
    return Math.max(d - 9 - t * 1.05, 4 - d) * 0.9;
  },
  switches: any(edge(rrect(12, 7, 8.6, 3.9, 3.9), 0.75), disc(16.4, 7, 2.4), edge(rrect(12, 17, 8.6, 3.9, 3.9), 0.75), disc(7.6, 17, 2.4)),
  check: any(seg(5, 12.6, 10, 17.6, 1.1), seg(10, 17.6, 19, 7, 1.1)),
  back: any(seg(15, 5, 8.4, 12, 1.1), seg(8.4, 12, 15, 19, 1.1))
};
const INKS = { light: 245, dark: 22, blue: [10, 132, 255] };
/* { 'wifi-light': png, ... }: every icon in light and dark ink, the network in blue too. */
function icons() {
  const out = {};
  for (const [name, shape] of Object.entries(ICONS)) {
    const size = name === 'power' ? 216 : 96, k = size / 24;
    for (const [ink, colour] of Object.entries(INKS)) {
      if (ink === 'blue' && !['wifi', 'wired', 'timer', 'check'].includes(name)) continue;
      out[name + '-' + ink] = png(size, size, colour, (x, y) => 0.5 - shape(x / k, y / k) * k);
    }
  }
  return out;
}

function bundle() {
  const s = 2;
  return {
    // Over the foot of the shelf picture (the lower 562 px of the screen). Light
    // enough for the picture to carry on around and behind the dock.
    scrim: png(8, 281, 0, (x, y) => ramp([[0, 0], [0.47, 0.16], [0.87, 0.30], [1, 0.52]], y / 281)),
    // The glass of the dock, drawn 1:1 over the blurred picture. A thin grey
    // body calms a bright picture and lifts a dark one; on it lie a sheen that
    // falls from the top, a glow just inside the edge, and a rim that is
    // brightest above, fainter below and faintest at the sides.
    dock: png(DOCK.w, DOCK.h, 255, (x, y) => {
      const edge = rounded(x - DOCK.w / 2, y - DOCK.h / 2, DOCK.w / 2, DOCK.h / 2, DOCK.r);
      const inside = Math.max(0, Math.min(1, 0.5 - edge)), depth = Math.max(0, -edge), t = y / DOCK.h;
      const facing = ramp([[0, 1], [0.22, 0.30], [0.72, 0.22], [1, 0.62]], t);
      const sheen = ramp([[0, 0.17], [0.34, 0.06], [0.75, 0.03], [1, 0.08]], t);
      const glow = 0.22 * facing * Math.pow(Math.max(0, 1 - depth / 13), 2);
      const rim = 0.58 * facing * Math.max(0, Math.min(1, 2.2 - depth));
      const light = Math.min(0.85, sheen + glow + rim), body = 0.34 * (1 - light), all = light + body;
      return [inside * all, (255 * light + 84 * body) / all];
    }),
    // Under a live title's logo: dark in the lower left corner of its
    // 1200x702 box, gone before the box ends.
    shade: png(150, 88, 0, (x, y) => {
      const t = Math.hypot((x - 30) / 120, (y - 62) / 62);
      const k = Math.max(0, 1 - t);
      return 0.72 * k * k * (3 - 2 * k);
    }),
    // The focused tile's light: a glare from the top left and a thin rim.
    glare: png(TILE.w * s, TILE.h * s, 255, (x, y) => {
      const edge = rounded(x - TILE.w * s / 2, y - TILE.h * s / 2, TILE.w * s / 2, TILE.h * s / 2, TILE.r * s);
      const inside = Math.max(0, Math.min(1, 0.5 - edge));
      const t = Math.hypot((x / s - 65) / 250, (y / s - 12) / 165);
      return inside * (ramp([[0, 0.28], [0.3, 0.12], [0.75, 0]], t) + (edge > -2.5 ? 0.16 : 0));
    }),
    // And its shadow, 16 px lower, at half size: it is all blur.
    lift: png((TILE.w + LIFT * 2) / 2, (TILE.h + LIFT * 2) / 2, 0, (x, y) => {
      const edge = rounded(x * 2 - TILE.w / 2 - LIFT, y * 2 - TILE.h / 2 - LIFT - 12, TILE.w / 2 - 6, TILE.h / 2 - 6, TILE.r);
      const t = Math.max(0, Math.min(1, (edge + 14) / 48));
      return 0.55 * (1 - t) * (1 - t) * (1 + 2 * t);
    })
  };
}

module.exports = { bundle, icons, png, LIFT };
