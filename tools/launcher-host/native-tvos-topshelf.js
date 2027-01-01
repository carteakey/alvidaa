/* tvos-topshelf native Home: an original, tvOS-inspired Home for VIDAA.
 *
 * Lane 3, like native-tvos.js: this file replaces ONE component of the
 * pinned vendor launcher bundle (the /Launcher route). The vendor shell, the
 * vendor remote handling and the vendor TV Settings stay in charge. The TV is
 * read through the shared adapter native-platform.js and the route is swapped
 * by native-entry.js.
 *
 * The shape follows a set-top Home of the tvOS kind:
 *
 *   - APP GRID: every app as a wide 5:3 tile, six to a row, scrolling
 *     VERTICALLY. Moving down scrolls the page up; nothing pans sideways.
 *     The focused tile grows, lifts and catches the light; the tile it left
 *     shrinks back. Settings is the last tile.
 *   - TOP SHELF: while the focus is on the TOP row, the upper part of the
 *     screen belongs to the focused app: an app-specific backdrop fills the
 *     screen, and the app's own banner (the promotional picture the TV's app
 *     records carry) fills everything above the apps, edge to edge, and shows
 *     through the glass dock as a blur. The shelf is not selectable. The
 *     lower rows sit on a plain dark or light surface, with no picture.
 *   - STATUS PILL: the time and the Control Centre button, top right, with the
 *     shelf. UP from the top row reaches the button.
 *   - CONTROL CENTRE: a panel of tiles under the pill: power, network, screen,
 *     input, sleep timer, and small ones. Opened by its button, INFO, or the
 *     input (SOURCE) button, which goes straight to the list of inputs. Every
 *     tile uses the call the TV's own Settings makes (read in its bundle).
 *   - LIVE ARTWORK (optional, off until the owner enters a TMDB key in
 *     Settings): what is popular in the focused app right now, full screen.
 *
 * Art: the vendor's icons and banners are too small for this layout. The
 * build bakes a private art pack (topshelf-art.cjs) with a sharp wide tile, a
 * full-width shelf picture and its blur per app. An app the pack does not
 * know falls back to its vendor icon at no more than its native size and to
 * its vendor banner (https://*.vidaahub.com only). With a TMDB key, and only
 * then, lists come from api.themoviedb.org and pictures from image.tmdb.org.
 * Nothing else is fetched.
 *
 * Engine rules (the TV's Cobalt engine): ES5 only; no canvas, iframe or SVG;
 * inline styles only, apart from one @font-face rule for the baked Inter.
 *
 * Motion: one render per key press, then the engine's own CSS transitions.
 * They run on its render thread, so they stay smooth while this script works.
 * Two rules keep them alive, both measured on the 43Q7QE:
 *   - every layer has a key and stays mounted; it is hidden with opacity 0,
 *     never removed. An unkeyed layer that comes or goes shifts its
 *     neighbours: Vue then rebuilt the whole page mid-move, twice (100 ms
 *     frames), and decoded every picture again.
 *   - only transform, opacity and colours move. Position and size never do.
 *   - a picture on a layer whose style changes needs a keeper: see `keep`.
 *   - what moves is pictures and plain colours. A many-stop gradient, a blurred
 *     shadow or a rounded clip is slow on every frame: see topshelf-glass.cjs.
 *
 * Remote keys (the vendor KEYMAP names, never raw codes):
 *   - consumed: arrows, ENTER, BACK (except on the top row with nothing
 *     open), ALLAPP, MENU_SRC, SOURCE, INFO
 *   - never consumed: HOME, LAUNCHER, KEYPAD_INPUT and every transport key.
 */
(function (root) {
  "use strict";
  var COLS = 6, TILE_W = 250, TILE_H = 150, GAP_X = 50;
  var GRID_X = (1920 - (COLS * TILE_W + (COLS - 1) * GAP_X)) / 2;
  // The glass dock, with the top row in its middle.
  var DOCK = { x: 42, y: 783, w: 1836, h: 225, r: 46 };
  // The first row under the dock peeks in at the foot of the screen; a lower
  // row, when focused, sits at FOCUS_ROW_Y with the row above it in view.
  var ROW0_Y = 821, ROW1_Y = 1052, PITCH = 240, FOCUS_ROW_Y = 333;
  function rowY(row) { return row === 0 ? ROW0_Y : ROW1_Y + (row - 1) * PITCH; }
  var FOCUS_GROW = 0.2;
  // tvOS app icons: 5:3, corners rounded to 8% of the width, the same on
  // every tile at every size.
  var ICON_RADIUS = 0.08;
  // How far the focused tile's shadow picture reaches past the tile.
  var LIFT = 50;
  // The scrim under the picture covers the foot of the screen.
  var SCRIM_H = 562;
  // The foot of a live title or its logo, above the dock.
  var WORDS_Y = 742;
  // Without baked art, the app's banner (the stock preview, 1848x296) fills
  // the whole space above the apps: scaled to reach the top row's tiles and
  // cropped left and right. Its last FEATHER px melt into the baked backdrop
  // around the dock's top edge, so the blur lies behind the apps only.
  var BAN_H = ROW0_Y, BAN_W = Math.round(BAN_H * 1848 / 296), FEATHER = 70, SLICES = 7;
  // The baked shelf picture: 1920 wide, 1:1, ending just inside the dock.
  var ART_H = 832;
  // The appearance: Dark, Light, or Auto (light from 07:00 to 19:00).
  var LIGHT_FROM = 7, LIGHT_UNTIL = 19;
  // The Control Centre: a panel on a grid of four, under the status pill.
  var CC = { x: 1358, y: 130, w: 520, pad: 22, unit: 107, gap: 16, rowH: 74, rowGap: 10, head: 62, rows: 9 };
  // The status pill: the time, and the button in its right end.
  var PILL = { y: 50, h: 64, button: 48 };
  // Settings: a picture on the left, the rows on the right.
  var LIST = { x: 1000, y: 214, w: 780, h: 74, pitch: 88 };
  // The stock Home's own long press: a 1.3 s hold timer on ENTER.
  var HOLD_MS = 1300;
  // CSS transitions, see Motion above. A quick start and a long soft landing.
  var CURVE = "cubic-bezier(0.2, 0.8, 0.2, 1)";
  var MOTION = { scroll: 380, focus: 240, hero: 340, shelf: 520, panel: 260 };
  var PINNED_APPS = [
    /netflix/i, /youtube/i, /prime\s*video/i, /disney/i, /apple\s*tv/i,
    /^now\b/i, /\brt[eé](?![a-z])/i, /tv\s*channels|live\s*tv/i
  ];
  var SETTINGS_ITEMS = [
    { id: "tv-settings", label: "TV Settings", hint: "Picture, sound, network and everything else on the TV." },
    { id: "appearance", label: "Appearance", hint: "Light, dark, or light by day and dark by night." },
    { id: "banners", label: "Top Shelf pictures", hint: "The large picture above the apps." },
    { id: "apple", label: "Apple-style icons", hint: "Apple\u2019s look for the TV\u2019s own Browser, Media, App Store and Art Gallery." },
    { id: "live", label: "Live artwork", hint: "Show what is popular in each app. Needs a free key from TMDB." },
    { id: "region", label: "Artwork region", hint: "The country whose catalogue the live artwork follows." },
    { id: "clock", label: "Clock", hint: "12-hour or 24-hour time." },
    { id: "refresh", label: "Refresh apps and inputs", hint: "Read the app and input lists from the TV again." },
    { id: "about", label: "About this Home", hint: "" }
  ];
  // ---- live artwork (TMDB) -------------------------------------------------
  var TMDB_API = "https://api.themoviedb.org/3";
  var TMDB_IMG = "https://image.tmdb.org/t/p/";
  var TMDB_NOTE = "This product uses the TMDB API but is not endorsed or certified by TMDB.";
  var LIVE_TTL = 24 * 3600 * 1000, LIVE_RETRY = 30 * 60 * 1000, LIVE_TURN = 12, LIVE_COUNT = 6;
  var REGIONS = ["IE", "GB", "US", "CA", "AU", "NZ", "DE", "AT", "CH", "FR", "BE", "NL", "ES", "PT", "IT",
    "SE", "NO", "DK", "FI", "PL", "BR", "MX", "ZA", "IN"];
  // The app on the TV, and the name TMDB lists it under.
  var PROVIDERS = [
    [/netflix/i, /^netflix$/i],
    [/prime\s*video/i, /^amazon prime video$/i],
    [/disney/i, /^disney\s*(\+|plus)$/i],
    [/apple\s*tv/i, /^apple tv\s*(\+|plus)?$/i],
    [/^now\b/i, /^now( tv)?( cinema)?$/i],
    [/\brt[e\u00e9](?![a-z])/i, /^rt[e\u00e9]( player)?$/i],
    [/paramount/i, /^paramount\s*(\+|plus)$/i],
    [/\bhbo\b|^max\b/i, /^(hbo )?max$/i],
    [/iplayer/i, /^bbc iplayer$/i], [/^itvx?\b/i, /^itvx$/i], [/channel\s*4/i, /^channel 4$/i],
    [/hulu/i, /^hulu$/i], [/peacock/i, /^peacock( premium)?$/i], [/crunchyroll/i, /^crunchyroll$/i],
    [/discovery/i, /^discovery\s*(\+|plus)$/i], [/sky\s*go/i, /^sky go$/i], [/mubi/i, /^mubi$/i]
  ];
  // The key pad: a TMDB API key is 32 characters, 0-9 and a-f.
  var KEY_LENGTH = 32, PAD_CHARS = "0123456789abcdef", PAD_COLS = 8;
  function validKey(v) { return typeof v === "string" && /^[0-9a-f]{32}$/.test(v); }
  function validPath(v) { return typeof v === "string" && /^\/[A-Za-z0-9_-]+\.(jpg|png)$/.test(v); }
  function livePicture(path) { return TMDB_IMG + "w1920_and_h1080_multi_faces" + path; }
  function liveLogo(path) { return TMDB_IMG + "w500" + path; }
  // Logos of every shape at about the same visual weight: the same area, within
  // limits, and never wider than the 500 px they come in.
  function logoSize(ratio) {
    var w = Math.min(500, Math.sqrt(64000 * ratio), 180 * ratio);
    return { w: Math.round(w), h: Math.round(w / ratio) };
  }
  // The best-voted English logo, else one without words in any language.
  function pickLogo(body) {
    var logos = (body && Array.isArray(body.logos) ? body.logos : []).filter(function (l) {
      return l && /\.png$/.test(l.file_path) && validPath(l.file_path) && l.aspect_ratio > 0.3 && l.aspect_ratio < 15;
    });
    var best = logos.filter(function (l) { return l.iso_639_1 === "en"; })[0] || logos.filter(function (l) { return !l.iso_639_1; })[0];
    return best ? { path: best.file_path, ratio: Number(best.aspect_ratio) } : null;
  }
  function liveBlur(path) { return TMDB_IMG + "w640_and_h360_multi_faces_filter(blur)" + path; }
  // ---- where the title goes ------------------------------------------------
  // The corner of the picture with the least in it: bottom left, top left or
  // bottom right (the clock has the fourth). The engine cannot read a picture's
  // pixels, so a 300 px copy is read as bytes, and of each 8x8 block of that
  // JPEG only the mean colour and the amount of detail are worked out.
  var HERO_X = 96, WORDS_TOP = 72;
  var PLACES = ["bl", "tl", "br"];
  function liveSmall(path) { return TMDB_IMG + "w300" + path; }
  function readBlocks(data) {
    var at = 2, quant = [], huff = {}, parts = [], w = 0, h = 0, every = 0, scans = false, shift = 0, i, j, k;
    function word(p) { return data[p] << 8 | data[p + 1]; }
    if (word(0) !== 0xffd8) return null;
    for (;;) {
      if (data[at] !== 0xff || at + 4 > data.length) return null;
      var mark = data[at + 1], end = at + 2 + word(at + 2), p = at + 4;
      if (mark === 0xdb) {
        while (p < end) {
          var wide = data[p] >> 4, table = quant[data[p++] & 15] = [];
          for (i = 0; i < 64; i++) { table.push(wide ? word(p) : data[p]); p += wide ? 2 : 1; }
        }
      } else if (mark === 0xc4) {
        while (p < end) {
          // Codes by length: the first code, and where its symbols start.
          var tree = huff[data[p++]] = { first: [], start: [], count: [], symbols: [] }, code = 0, total = 0;
          for (i = 0; i < 16; i++) {
            tree.first.push(code); tree.start.push(total); tree.count.push(data[p + i]);
            total += data[p + i]; code = (code + data[p + i]) << 1;
          }
          p += 16;
          for (i = 0; i < total; i++) tree.symbols.push(data[p++]);
        }
      } else if (mark >= 0xc0 && mark <= 0xc2) {
        scans = mark === 0xc2;
        h = word(p + 1); w = word(p + 3);
        for (i = 0; i < data[p + 5]; i++) parts.push({ id: data[p + 6 + i * 3], h: data[p + 7 + i * 3] >> 4, v: data[p + 7 + i * 3] & 15, q: data[p + 8 + i * 3], last: 0 });
      } else if (mark === 0xdd) every = word(p);
      else if (mark === 0xda) {
        for (i = 0; i < data[p]; i++) for (j = 0; j < parts.length; j++) if (parts[j].id === data[p + 1 + i * 2]) {
          parts[j].dc = huff[data[p + 2 + i * 2] >> 4]; parts[j].ac = huff[16 | (data[p + 2 + i * 2] & 15)];
        }
        // A progressive file starts with a scan of the means alone.
        if (scans && (data[end - 3] !== 0 || data[end - 2] !== 0)) return null;
        if (scans) shift = data[end - 1] & 15;
        at = end;
        break;
      } else if (mark > 0xc2 && mark <= 0xcf) return null; // rarer kinds
      at = end;
    }
    if (parts.length !== 3 || !(w > 0 && h > 0 && w <= 640 && h <= 640)) return null;
    var hold = 0, left = 0;
    function bits(n) {
      while (left < n) {
        var b = at < data.length ? data[at] : 0xff;
        if (b === 0xff && data[at + 1] !== 0) b = 0; // a marker: nothing more to read
        else at += b === 0xff ? 2 : 1;
        hold = (hold << 8 | b) & 0xffffff; left += 8;
      }
      left -= n;
      return hold >> left & (1 << n) - 1;
    }
    function symbol(tree) {
      for (var n = 0, c = 0; n < 16; n++) {
        c = c << 1 | bits(1);
        if (c - tree.first[n] < tree.count[n]) return tree.symbols[tree.start[n] + c - tree.first[n]];
      }
      throw new Error("bad code");
    }
    function value(n) {
      if (!n) return 0;
      var v = n > 12 ? bits(n - 12) << 12 | bits(12) : bits(n);
      return v < 1 << n - 1 ? v - (1 << n) + 1 : v;
    }
    var y = parts[0], across = Math.ceil(w / (8 * y.h)), down = Math.ceil(h / (8 * y.v));
    for (i = 0; i < 3; i++) { parts[i].mean = []; parts[i].cols = across * parts[i].h; }
    var detail = [];
    for (var m = 0; m < across * down; m++) {
      if (every && m && m % every === 0) {
        hold = left = 0;
        while (at < data.length && !(data[at] === 0xff && data[at + 1] >= 0xd0 && data[at + 1] <= 0xd7)) at++;
        at += 2;
        for (i = 0; i < 3; i++) parts[i].last = 0;
      }
      for (i = 0; i < 3; i++) for (j = 0; j < parts[i].h * parts[i].v; j++) {
        var part = parts[i], steps = quant[part.q], sum = 0;
        part.last += value(symbol(part.dc));
        for (k = scans ? 64 : 1; k < 64; k++) {
          var run = symbol(part.ac), size = run & 15;
          if (!size) { if (run !== 0xf0) break; k += 15; continue; }
          k += run >> 4;
          var ac = value(size) * steps[k & 63];
          sum += ac * ac;
        }
        var spot = (Math.floor(m / across) * part.v + Math.floor(j / part.h)) * part.cols + m % across * part.h + j % part.h;
        part.mean[spot] = part.last * (1 << shift) * steps[0] / 8 + 128;
        if (i === 0) detail[spot] = sum / 64;
      }
    }
    // There the detail is guessed from the steps between neighbours.
    if (scans) for (i = 0; i < y.mean.length; i++) {
      var over = i % y.cols ? y.mean[i] - y.mean[i - 1] : 0, under = i >= y.cols ? y.mean[i] - y.mean[i - y.cols] : 0;
      detail[i] = (over * over + under * under) / 2;
    }
    return { w: w, h: h, cols: y.cols, mean: y.mean, detail: detail, hue: function (part, col, row) {
      return parts[part].mean[Math.floor(row * parts[part].v / y.v) * parts[part].cols + Math.floor(col * parts[part].h / y.h)];
    } };
  }
  // The box of a title of this size in a corner of the 1920x1080 screen.
  function wordsBox(place, size) {
    return { x: place === "br" ? 1920 - HERO_X - size.w : HERO_X, y: place === "tl" ? WORDS_TOP : WORDS_Y - size.h };
  }
  // How much a title would cover there: detail, skin tones, and light too
  // bright for a white logo.
  function busy(blocks, place, size) {
    var at = wordsBox(place, size), unit = 8 * 1920 / blocks.w, rows = Math.ceil(blocks.h / 8), pad = 24;
    var n = 0, sum = 0, squares = 0, detail = 0, skin = 0;
    for (var row = Math.max(0, Math.floor((at.y - pad) / unit)); row < rows && row * unit < at.y + size.h + pad; row++) {
      for (var col = Math.max(0, Math.floor((at.x - pad) / unit)); col < blocks.cols && col * unit < at.x + size.w + pad; col++) {
        var i = row * blocks.cols + col, light = blocks.mean[i], cb = blocks.hue(1, col, row), cr = blocks.hue(2, col, row);
        n++; sum += light; squares += light * light; detail += blocks.detail[i];
        if (light > 60 && cb > 85 && cb < 124 && cr > 136 && cr < 168) skin++;
      }
    }
    if (!n) return Infinity;
    var mean = sum / n;
    return Math.sqrt(Math.max(0, squares / n - mean * mean) + 2 * detail / n) + 30 * skin / n + Math.max(0, mean - 110) * 0.25;
  }
  // Bottom left is the usual place: another has to be clearly calmer.
  function calmest(blocks, size) {
    var best = "bl", least = blocks ? busy(blocks, "bl", size) * 0.8 - 2 : 0;
    for (var i = 1; blocks && i < PLACES.length; i++) {
      var score = busy(blocks, PLACES[i], size);
      if (score < least) { best = PLACES[i]; least = score; }
    }
    return best;
  }
  function wordsSize(entry) {
    return entry.logo ? logoSize(entry.logo.ratio) : { w: Math.min(1300, Math.round(entry.title.length * 29)), h: 65 };
  }
  // The model keys and the settings pages behind the Control Centre.
  var KEY_SLEEP = "kilby.sl2.i32.timerfunctions.hotelmode.sleep.timer";
  var KEY_MUTE = "kilby.sl2.i32.sound.main.mute";
  var KEY_SCREEN = "kilby.sl2.i32.system.audio.only";
  var ACTION_OFF = "kilby.action.system.switch.off.tv", OFF_TIMER = "2";
  var PAGE_NETWORK = "MenuTree_NET_0101", PAGE_ACCESS = "MenuTree_ACC_0700_01";
  var SLEEP_STEPS = [0, 15, 30, 60, 90, 120];
  // Inter Display (SIL Open Font License), baked in by the builder.
  var FONT = "'Alvidaa Inter', -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, 'Helvetica Neue', sans-serif";

  function messageOf(error) {
    if (error && error.message) return String(error.message);
    if (error === null || error === undefined) return "the TV answered with nothing";
    return String(error);
  }
  function isRepeat(event) {
    if (!event) return false;
    var r = event.repeat;
    if (r === true || r === 1) return true;
    if (typeof r === "string") return r === "1" || r === "true";
    return false;
  }
  function text(value) { return typeof value === "string" ? value.trim() : ""; }
  function px(n) { return n + "px"; }
  // The inputs the Control Centre keeps: the tuner, every HDMI port, AV and
  // the casting surfaces. The media and music share entries are app
  // shortcuts, not inputs.
  function keptInput(id) {
    return !/^(media|musicsharing|music\s*sharing|dlna|usb)$/i.test(id);
  }
  // LIVE means a physical port with a signal. The casting surfaces (AirPlay,
  // Screen Sharing) report a signal all the time (seen on the 43Q7QE).
  function physicalPort(id) {
    return /^(tv|atv|dtv|hdmi\s*[0-9]+|avs?|ypbpr|component|scart|vga)$/i.test(String(id == null ? "" : id));
  }
  function signalOf(input) {
    if (!input || typeof input !== "object" || !physicalPort(input.sourceId)) return false;
    function flag(v) { return v === 1 || v === "1" || v === true || v === "true"; }
    return flag(input.hasSignal) || flag(input.isSignal) ||
      flag(input.has_signal) || flag(input.is_signal) || flag(input.signal);
  }
  // The vendor icon allowlist: the store icon cache, a local path, an inline
  // raster and the vendor's own icon host. Nothing else is ever painted.
  function iconUrl(value) {
    if (typeof value !== "string" || !value) return "";
    if (/^var\/local\/storeAppIcon\//i.test(value)) return "file:///hisenseUI/" + value;
    if (/^file:\/\/\//i.test(value)) return value;
    if (/^\/(?!\/)/.test(value)) return value;
    if (/^data:image\/(png|jpeg|webp);base64,[A-Za-z0-9+/=]+$/i.test(value)) return value;
    if (/^https:\/\/([a-z0-9-]+\.)*vidaahub\.com\//i.test(value)) return value;
    return "";
  }
  // The banner allowlist is narrower: the vendor CDN only, over https.
  function bannerUrl(value) {
    if (typeof value !== "string") return "";
    return /^https:\/\/([a-z0-9-]+\.)*vidaahub\.com\/[^"'()\s\\]+$/i.test(value) ? value : "";
  }
  var BRAND_CACHE = Object.create(null);
  function brand(name) {
    var s = String(name || "").toLowerCase();
    if (BRAND_CACHE[s] !== undefined) return BRAND_CACHE[s];
    var c = "";
    if (/netflix/.test(s)) c = "#8f0c12";
    else if (/youtube/.test(s)) c = "#b3261e";
    else if (/prime|amazon/.test(s)) c = "#0f5f99";
    else if (/disney/.test(s)) c = "#0f2a8a";
    else if (/apple\s*tv/.test(s)) c = "#2a2a2e";
    else if (/^now\b/.test(s)) c = "#0b7d73";
    else if (/\brt[eé](?![a-z])/.test(s)) c = "#b0102e";
    else if (/spotify/.test(s)) c = "#178a43";
    else if (/plex/.test(s)) c = "#9a6a06";
    else if (/max\b|hbo/.test(s)) c = "#4a2577";
    else if (/paramount/.test(s)) c = "#0050c8";
    else if (/tv\s*channels|live\s*tv/.test(s)) c = "#0b6e9c";
    else if (/browser|web/.test(s)) c = "#2b4cc0";
    else if (/media|usb/.test(s)) c = "#3a3f58";
    else if (/sky|virgin/.test(s)) c = "#1d4ea8";
    BRAND_CACHE[s] = c;
    return c;
  }
  function hue(value) {
    var h = 0, s = String(value || "");
    for (var i = 0; i < s.length; i++) h = (h * 31 + s.charCodeAt(i)) % 360;
    return h;
  }
  function wash(name, alpha) {
    var c = brand(name);
    if (c && c.length === 7) {
      return "rgba(" + parseInt(c.slice(1, 3), 16) + "," + parseInt(c.slice(3, 5), 16) + "," +
        parseInt(c.slice(5, 7), 16) + "," + alpha + ")";
    }
    return "hsla(" + hue(name) + ", 40%, 34%, " + alpha + ")";
  }
  var CSS_CACHE = {};
  function cssUrl(uri) {
    if (!uri) return "none";
    var cached = CSS_CACHE[uri];
    if (cached !== undefined) return cached;
    CSS_CACHE[uri] = 'url("' + uri + '")';
    return CSS_CACHE[uri];
  }
  function round3(v) { return String(Math.round(v * 1000) / 1000); }

  // One @font-face rule per baked weight: it names a font and styles nothing.
  function installFont() {
    var font = root.AlvidaaTopshelfFont, doc = root.document;
    if (!font || !doc || !doc.head || typeof doc.createElement !== "function" ||
        doc.getElementById("alvidaa-inter")) return;
    try {
      var css = Object.keys(font).map(function (weight) {
        return /^[0-9]{3}$/.test(weight) && /^data:font\/woff2;base64,[A-Za-z0-9+\/=]+$/.test(font[weight]) ?
          "@font-face{font-family:'Alvidaa Inter';font-weight:" + weight + ";src:url(" + font[weight] + ") format('woff2')}" : "";
      }).join("");
      var node = doc.createElement("style");
      node.id = "alvidaa-inter";
      node.textContent = css;
      doc.head.appendChild(node);
    } catch (_) {}
  }

  function create(sdk) {
    var keys = (sdk && sdk.key && sdk.key.KEYMAP) || {};
    function keyOf(name) { return typeof keys[name] === "number" ? keys[name] : null; }
    function readPref(key, fallback) {
      if (!sdk || !sdk.storage || typeof sdk.storage.get !== "function") return fallback;
      try {
        var raw = sdk.storage.get(key);
        if (raw === undefined || raw === null) return fallback;
        if (typeof raw === "string") {
          try { var parsed = JSON.parse(raw); return parsed === undefined ? fallback : parsed; }
          catch (_) { return raw; }
        }
        return raw;
      } catch (_) { return fallback; }
    }
    function writePref(key, value) {
      if (!sdk || !sdk.storage || typeof sdk.storage.set !== "function") return;
      try { sdk.storage.set(key, JSON.stringify(value)); } catch (_) {}
    }
    // The engine's Date follows the TV's system zone, the wall clock the
    // owner expects; the SDK clock is only a fallback (see native-tvos.js).
    //
    // The engine knows one fixed offset per zone. For Europe/Dublin that is
    // the summer one, because its zone data calls summer time "standard" and
    // winter a step back: measured on the 43Q7QE on 2027-01-01, +01:00 (IST)
    // in January and in July, with the system clock right at GMT. So in an
    // Irish winter the hour is taken off here. An engine that gets it right
    // says +00:00 in winter and is left alone. Only the hours and minutes of
    // the answer are read, never its timestamp.
    function lastSunday(year, month) { // 01:00 UTC, when the EU changes its clocks
      var day = new Date(Date.UTC(year, month, 31, 1));
      return day.getTime() - day.getUTCDay() * 86400000;
    }
    function localNow() {
      var engine = new Date();
      if (!isNaN(engine.getTime())) {
        if (engine.getTimezoneOffset() === -60 && /\(IST\)/.test(String(engine))) {
          var at = engine.getTime(), year = engine.getUTCFullYear();
          if (at < lastSunday(year, 2) || at >= lastSunday(year, 9)) return new Date(at - 3600000);
        }
        return engine;
      }
      try {
        var dt = sdk && sdk.datetime;
        var local = dt && typeof dt.getLocalDate === "function" ? dt.getLocalDate(engine) : null;
        if (local && !isNaN(local.getTime())) {
          return new Date(local.getUTCFullYear(), local.getUTCMonth(), local.getUTCDate(),
            local.getUTCHours(), local.getUTCMinutes(), local.getUTCSeconds());
        }
      } catch (_) {}
      return engine;
    }
    var ART_RULES = null;
    function artRules() {
      if (ART_RULES) return ART_RULES;
      ART_RULES = [];
      var table = root.AlvidaaNativeDeviceArt;
      var rules = (table && table.pngRules) || [];
      for (var i = 0; i < rules.length; i++) {
        try { ART_RULES.push([new RegExp(rules[i][0], "i"), rules[i][1]]); } catch (_) {}
      }
      return ART_RULES;
    }
    function safeRaster(uri) {
      return typeof uri === "string" &&
        /^data:image\/(png|jpeg|webp);base64,[A-Za-z0-9+/=]+$/i.test(uri) ? uri : "";
    }
    var DOOR_URI = {};
    function doorArt(id) {
      if (DOOR_URI[id] !== undefined) return DOOR_URI[id];
      var table = root.AlvidaaNativeDeviceArt;
      DOOR_URI[id] = safeRaster(table && table.doors && table.doors[id]);
      return DOOR_URI[id];
    }
    // Light and shadow, baked by the builder (topshelf-glass.cjs).
    function glassArt(name) {
      var table = root.AlvidaaTopshelfGlass;
      return (table && safeRaster(table[name])) || "";
    }
    // The baked art pack, per app id: { tile, art, bg }, all checked rasters.
    var PACK_CACHE = {};
    function packArt(appId, kind) {
      var key = kind + ":" + appId;
      if (PACK_CACHE[key] !== undefined) return PACK_CACHE[key];
      var pack = root.AlvidaaTopshelfArt;
      var entry = pack && pack.apps && pack.apps[String(appId)];
      PACK_CACHE[key] = safeRaster(entry && entry[kind]);
      return PACK_CACHE[key];
    }
    return {
      name: "Launcher",
      data: function () {
        return {
          apps: [], sources: [],
          pane: "home", index: 0, listIndex: 0,
          // The page scroll (1920 base), and whether the top shelf shows (0/1).
          scroll: 0, shelfT: 1,
          // The Control Centre: open, the focused tile, on show (0/1).
          cc: false, ccIndex: 0, ccT: 0,
          // Its page: the tiles, or the list of inputs or sleep times.
          ccPage: "main", ccDirect: false, sleep: 0, muted: false,
          // The focus is on the button in the status pill.
          bar: false,
          // The key with the focus and the key that lost it (drawn between).
          focusKey: "", focusFrom: "",
          // The app on the top shelf, and its picture: the one on show, and
          // the pile it lies in while pictures fade (see syncSlide).
          heroKey: "", slideKey: "", pile: [],
          // The focus has rested a moment: time to get the next title ready.
          rested: false,
          // False for one render: a jump with no motion.
          motion: false,
          // The key pad of Live artwork.
          padIndex: 0, padText: "", padNote: "", padBusy: false,
          tmdbKey: (function (v) { return validKey(v) ? v : ""; }(readPref("topshelf_tmdb_key", ""))),
          region: (function (v) { return REGIONS.indexOf(v) >= 0 ? v : ""; }(readPref("topshelf_region", ""))),
          // Bumped when the live lists or pictures change.
          liveRev: 0, liveState: "",
          now: localNow(), width: (root && root.innerWidth) || 1920,
          menu: null, about: false,
          // Bumped to recreate the banner layer: the engine does not retry a
          // fetch that failed before the network came up (seen after a cold
          // boot), but a new element fetches again.
          bannerEpoch: 0,
          toast: "", toastUntil: 0,
          net: { state: "unknown", label: "Network", detail: "", source: "none", problem: "", ssid: "" },
          appearance: (function (v) { return v === "dark" || v === "light" ? v : "auto"; }(readPref("topshelf_appearance", "auto"))),
          clock24: readPref("topshelf_clock24", false) === true,
          banners: readPref("topshelf_banners", true) !== false,
          appleIcons: readPref("topshelf_apple_icons", true) !== false,
          prefs: { appOrder: readPref("topshelf_app_order", []) }
        };
      },
      mounted: function () { this.start(); },
      activated: function () { this.start(); this.routeFocus(); },
      deactivated: function () { this.stop(); },
      beforeDestroy: function () { this.stop(); },
      watch: { "$route": function () { this.routeFocus(); } },
      methods: {
        // ---- life cycle ------------------------------------------------------
        start: function () {
          if (this._running) return;
          this._running = true;
          installFont();
          var vm = this;
          this._platform = root.AlvidaaNativePlatform(sdk, function (data) {
            vm.apps = vm.filterApps(data.apps || []);
            vm.sources = vm.filterInputs(data.sources || []);
            vm.invalidate();
            vm.clamp();
            // A shorter list must not leave the page or the focus stranded
            // (the tvOS audit, finding 3): re-scroll and re-focus at once.
            vm.syncFocus(true);
            vm.exportApps();
            vm.refreshLive();
          });
          this._platform.start();
          this._clock = setInterval(function () { vm.tick(); }, 1000);
          this._resize = function () { vm.width = (root && root.innerWidth) || 1920; };
          if (root.addEventListener) root.addEventListener("resize", this._resize);
          this._keyDown = function (event) {
            if (!event) return;
            if (sdk.router && sdk.router.isCurrentPathEqualTo &&
                !sdk.router.isCurrentPathEqualTo("/Launcher")) return;
            if (event.__alvidaaHandled) return;
            var code = event.keyCode;
            // The screen was turned off from here: any key turns it on again.
            if (vm._screenOff) { vm.screenOn(); vm.swallow(event); return; }
            var toggle = code === keyOf("MENU_SRC") || code === keyOf("INFO") || code === keyOf("SOURCE");
            var at = Date.now();
            if (toggle && vm._toggleKey === code && at - vm._toggleAt < 700) { vm.swallow(event); return; }
            if (toggle) { vm._toggleKey = code; vm._toggleAt = at; }
            var repeat = isRepeat(event);
            if (!repeat && code === keyOf("ENTER") && vm._pressItem) repeat = true;
            if (vm.handleKey(code, repeat)) {
              try { event.__alvidaaHandled = true; } catch (_) {}
              vm.swallow(event);
              vm.announce();
            }
          };
          this._keyUp = function (event) {
            if (!event || event.keyCode !== keyOf("ENTER")) return;
            vm._menuHeld = false;
            if (vm._pressItem) vm.releasePress();
          };
          this.listen(true);
          try { this.readNetwork(); } catch (_) {}
          this.routeFocus();
          root.AlvidaaNativeActive = this;
        },
        stop: function () {
          this._running = false;
          this.cancelPress();
          this._liveGen = (this._liveGen || 0) + 1;
          this._liveBusy = false;
          clearTimeout(this._slideTimer);
          if (this._platform) this._platform.stop();
          clearInterval(this._clock);
          this.listen(false);
          if (root.removeEventListener) root.removeEventListener("resize", this._resize);
          if (root.AlvidaaNativeActive === this) root.AlvidaaNativeActive = null;
        },
        // The key must reach this Home before the vendor's handlers: the
        // window in the capture phase, the document, then the body.
        listen: function (on) {
          var add = on ? "addEventListener" : "removeEventListener";
          var targets = [[root, true], [root && root.document, true],
            [root && root.document && root.document.body, false]];
          for (var i = 0; i < targets.length; i++) {
            var t = targets[i][0];
            if (!t || typeof t[add] !== "function") continue;
            t[add]("key-down", this._keyDown, targets[i][1]);
            t[add]("key-up", this._keyUp, targets[i][1]);
          }
        },
        // The vendor re-opens the Home with a query when the input button is
        // pressed elsewhere: the Control Centre opens on that change.
        routeFocus: function () {
          var q = (this.$route && this.$route.query) || {};
          var wantsInputs = q.focusArea === "input" ||
            Number(q.value) === keyOf("SOURCE") || Number(q.value) === keyOf("KEYPAD_INPUT") ||
            (q.startLauncherFrom != null && q.startLauncherFrom ===
              (sdk.apc && sdk.apc.CMDMETHOD && sdk.apc.CMDMETHOD.KEY_INPUT_START));
          this.pane = "home";
          this.bar = false;
          if (wantsInputs && !this._wantsInputs) this.openControlCentre(true, "inputs");
          this._wantsInputs = wantsInputs;
          this.clamp();
          this.syncFocus(true);
        },
        // ---- the TV's lists -----------------------------------------------
        filterApps: function (apps) {
          return (apps || []).filter(function (app) {
            if (!app || app.appId == null || !text(app.appName)) return false;
            var id = String(app.appId);
            return id !== "vidaa-home" && id !== "206";
          });
        },
        filterInputs: function (sources) {
          return (sources || []).filter(function (input) {
            return input && input.sourceId != null && keptInput(String(input.sourceId));
          });
        },
        // What the art tool needs, written to this Home's own storage when
        // the list changes: topshelf-art.cjs reads it over the root lane.
        exportApps: function () {
          var list = this.apps.map(function (app) {
            return { id: String(app.appId), name: text(app.appName), img: app.img || "",
              http: app.httpIcon || "", preset: app.presetImg || "", promo: app.promotionalPic || "" };
          });
          var sig = JSON.stringify(list);
          if (sig === this._exportSig) return;
          this._exportSig = sig;
          writePref("topshelf_apps", sig);
        },
        invalidate: function () { this._ordered = null; this._items = null; },
        appName: function (app) {
          if (!app) return "App";
          var raw = text(app.appName);
          var cache = this._nameCache || (this._nameCache = Object.create(null));
          if (cache[raw] === undefined) {
            var name = raw.replace(/[\u25b6\u25ba\u25b8]+$/g, "").trim() || raw || "App";
            // "Spotify : Music & Podcasts" reads as "Spotify" under a tile.
            cache[raw] = name.replace(/\s+:\s+.*$/, "") || name;
          }
          return cache[raw];
        },
        sourceName: function (input) {
          if (!input) return "";
          var name = text(input.rename) || text(input.name) || text(input.deviceName) || String(input.sourceId);
          name = name.replace(/[\u25b6\u25ba\u25b8]+$/g, "").trim() || String(input.sourceId);
          var port = /^hdmi\s*([0-9]+)$/i.exec(name);
          if (port) return "HDMI " + port[1];
          if (/^tv$/i.test(name)) return "TV";
          if (/^avs?$/i.test(name)) return "AV";
          if (/^[A-Z]{2,4}[0-9]{4,}$/.test(name) && sdk.i18n && sdk.i18n.t) {
            try { var t = sdk.i18n.t(name); if (t && t !== name) name = t; } catch (_) {}
          }
          return name;
        },
        appIcon: function (app) {
          if (!app) return "";
          var cache = this._iconCache || (this._iconCache = Object.create(null));
          var id = String(app.appId);
          var sig = [app.img, app.presetImg, app.icon, app.appIcon, app.httpIcon].join("|");
          var hit = cache[id];
          if (hit && hit.sig === sig) return hit.url;
          var candidates = [app.img, app.presetImg, app.icon, app.appIcon, app.httpIcon];
          var url = "";
          for (var i = 0; i < candidates.length && !url; i++) url = iconUrl(candidates[i]);
          cache[id] = { sig: sig, url: url };
          return url;
        },
        appBanner: function (app) {
          return this.banners && app ? bannerUrl(app.promotionalPic) : "";
        },
        inputArt: function (input) {
          var table = root.AlvidaaNativeDeviceArt;
          if (!input || !table || !table.pngs) return "";
          var cache = this._artCache || (this._artCache = Object.create(null));
          var names = [this.sourceName(input), input.deviceName, input.displayname2,
            input.displayName, input.name];
          var sig = names.join("|");
          var id = String(input.sourceId);
          if (cache[id] && cache[id].sig === sig) return cache[id].uri;
          var rules = artRules(), asset = "";
          for (var n = 0; n < names.length && !asset; n++) {
            var label = text(names[n]).toLowerCase();
            if (!label) continue;
            for (var r = 0; r < rules.length; r++) {
              if (rules[r][0].test(label)) { asset = rules[r][1]; break; }
            }
          }
          if (!asset) asset = table.pngFallback || "";
          var uri = safeRaster(asset ? table.pngs[asset] : "");
          cache[id] = { sig: sig, uri: uri };
          return uri;
        },
        liveInputIndex: function () {
          for (var i = 0; i < this.sources.length; i++) if (signalOf(this.sources[i])) return i;
          return 0;
        },
        // The apps in the owner's order: the pinned ones first, then the rest
        // by name; a saved order (from the long-press menu) wins over both.
        orderedApps: function () {
          if (this._ordered) return this._ordered;
          var self = this, pinned = [], rest = [], i;
          for (i = 0; i < PINNED_APPS.length; i++) pinned.push([]);
          this.apps.forEach(function (app) {
            var name = self.appName(app);
            for (var p = 0; p < PINNED_APPS.length; p++) {
              if (PINNED_APPS[p].test(name)) { pinned[p].push(app); return; }
            }
            rest.push(app);
          });
          rest.sort(function (a, b) {
            var x = self.appName(a).toLowerCase(), y = self.appName(b).toLowerCase();
            return x < y ? -1 : (x > y ? 1 : 0);
          });
          var ordered = [];
          for (i = 0; i < pinned.length; i++) ordered = ordered.concat(pinned[i]);
          ordered = ordered.concat(rest);
          var saved = this.prefs.appOrder;
          if (Array.isArray(saved) && saved.length) {
            var rank = {}, base = {};
            for (i = 0; i < saved.length; i++) rank[String(saved[i])] = i;
            for (i = 0; i < ordered.length; i++) base[String(ordered[i].appId)] = i;
            ordered = ordered.slice().sort(function (a, b) {
              var ra = rank[String(a.appId)], rb = rank[String(b.appId)];
              if (ra === undefined && rb === undefined) return base[String(a.appId)] - base[String(b.appId)];
              if (ra === undefined) return 1;
              if (rb === undefined) return -1;
              return ra - rb;
            });
          }
          this._ordered = ordered;
          return ordered;
        },
        // The grid: every app, then the Settings tile.
        items: function () {
          if (this._items) return this._items;
          var list = [], apps = this.orderedApps();
          for (var i = 0; i < apps.length; i++) {
            list.push({ kind: "app", key: "app:" + apps[i].appId, app: apps[i], label: this.appName(apps[i]) });
          }
          list.push({ kind: "door", key: "door:settings", door: "settings", label: "Settings" });
          this._items = list;
          return list;
        },
        itemByKey: function (key) {
          var list = this.items();
          for (var i = 0; i < list.length; i++) if (list[i].key === key) return list[i];
          return null;
        },
        rows: function () { return Math.max(1, Math.ceil(this.items().length / COLS)); },
        rowOf: function (index) { return Math.floor(index / COLS); },
        // ---- focus ---------------------------------------------------------
        clamp: function () {
          function fit(v, n) { return Math.max(0, Math.min(v, n - 1)); }
          this.index = fit(this.index, this.items().length);
          this.listIndex = fit(this.listIndex, this.settingsItems().length);
          this.ccIndex = fit(this.ccIndex, this.ccItems().length);
          this.padIndex = fit(this.padIndex, this.padItems().length);
        },
        currentFocus: function () {
          if (this.cc) return "cc:" + this.ccIndex;
          if (this.pane === "settings") return "list:" + this.listIndex;
          if (this.pane === "tmdb") return "pad:" + this.padIndex;
          if (this.bar) return "bar";
          return "tile:" + this.index;
        },
        // The shelf belongs to the top row: only a top-row tile changes it.
        // The shelf is not a place the focus goes: it shows the focused app
        // of the top row, and the top row is always on screen under it.
        topRow: function () { return this.rowOf(this.index) === 0; },
        scrollFor: function () {
          if (this.topRow()) return 0;
          return rowY(this.rowOf(this.index)) - FOCUS_ROW_Y;
        },
        // After any move: the state the next render draws. The transitions in
        // the styles carry the screen there; `snap` jumps instead.
        syncFocus: function (snap) {
          var focus = this.currentFocus(), wasOff = this.shelfT === 0;
          this.motion = !snap;
          this.scroll = this.scrollFor();
          this.shelfT = this.topRow() ? 1 : 0;
          this.ccT = this.cc ? 1 : 0;
          if (focus !== this.focusKey) { this.focusFrom = snap ? "" : this.focusKey; this.focusKey = focus; }
          var items = this.items(), item = this.topRow() ? items[this.index] : this.itemByKey(this.heroKey);
          // The shelf keeps the last top-row app behind the lower rows.
          if (!item || items.indexOf(item) >= COLS) item = items[0];
          if (item.key !== this.heroKey) { this.heroKey = item.key; this._heroTicks = 0; this.rested = false; }
          this.syncSlide(snap, wasOff);
          this.warmLive();
        },
        // Put the focused app's picture on show. The pictures of a move lie in a
        // pile, oldest at the foot. A new one fades in on top; going back to one
        // in the pile fades out those above it. What lies under stays as it is,
        // so however fast the focus moves, nothing jumps and the plain surface
        // never shows through. `wasOff`: the shelf was hidden, so it comes back
        // with the new picture only.
        syncSlide: function (snap, wasOff) {
          var want = this.slideKeyOf(this.itemByKey(this.heroKey));
          if (want === this.slideKey) return;
          this.slideKey = want;
          var vm = this, turn = this._turn = (this._turn || 0) + 1, pile = [], found = false;
          if (!snap && this.shelfT === 1) {
            pile = this.pile.map(function (p) {
              var on = p.key === want ? true : found || wasOff ? false : p.on;
              if (p.key === want) found = true;
              return on === p.on ? p : { key: p.key, on: on, turn: turn };
            });
          }
          if (!found) pile.push({ key: want, on: true, turn: turn });
          this.pile = pile;
          if (pile.length > 1) setTimeout(function () { vm.settle(turn); }, MOTION.shelf + 120);
        },
        // The fades of this turn are over: take away what they cover and what
        // they faded out. Each turn settles on its own time, so an early move
        // never cuts a later fade short.
        settle: function (turn) {
          var foot = 0;
          for (var i = 0; i < this.pile.length; i++) if (this.pile[i].on && this.pile[i].turn <= turn) foot = i;
          this.pile = this.pile.filter(function (p, n) { return n >= foot && (p.on || p.turn > turn); });
        },
        // Where a picture lies in the pile, from 1; 0 when it is not in it.
        pileAt: function (key) {
          for (var i = 0; i < this.pile.length; i++) if (this.pile[i].key === key) return i + 1;
          return 0;
        },
        // ---- live artwork ------------------------------------------------------
        liveOf: function (item) {
          return (this.banners && this.tmdbKey && item && item.kind === "app" && this._live && this._live[String(item.app.appId)]) || null;
        },
        // Ready: the picture is here, its title has a place, and its logo is here
        // or will not come.
        liveReady: function (entry) {
          return !!(entry && this._ready && this._ready[entry.path] === true && this._place && this._place[entry.path] && (!entry.logo || this._ready[entry.logo.path]));
        },
        slideKeyOf: function (item) {
          if (!item) return "";
          var live = this.liveOf(item), entry = live && live.list[live.at];
          return this.liveReady(entry) ? item.key + "#" + entry.path : item.key;
        },
        // The pictures kept mounted: one per top-row app, those in the pile,
        // and the next one of the app on show. The order is fixed: a layer that
        // moves in the document loses its transition.
        slides: function () {
          var out = [], top = this.items().slice(0, COLS);
          for (var i = 0; i < top.length; i++) {
            var item = top[i], live = this.liveOf(item), want = this.slideKeyOf(item);
            var hero = item.key === this.heroKey;
            if (want === item.key || this.pileAt(item.key)) out.push({ key: item.key, item: item, live: null });
            for (var j = 0; live && j < live.list.length; j++) {
              var key = item.key + "#" + live.list[j].path;
              if (!this.liveReady(live.list[j])) continue;
              if (key === want || this.pileAt(key) ||
                  (hero && this.rested && j === (live.at + 1) % live.list.length)) out.push({ key: key, item: item, live: live.list[j] });
            }
          }
          return out;
        },
        regionOf: function () {
          if (this.region) return this.region;
          var names = this.apps.map(function (app) { return text(app.appName); }).join("|");
          if (/\brt[e\u00e9](?![a-z])|virgin media/i.test(names)) return "IE";
          if (/iplayer|\bitvx?\b/i.test(names)) return "GB";
          return "US";
        },
        tmdb: function (key, path, params, done) {
          var gen = this._liveGen || 0, vm = this, over = false;
          function finish(status, body) {
            if (over) return;
            over = true;
            if ((vm._liveGen || 0) === gen) done(status, body);
          }
          try {
            var query = "?api_key=" + key, names = Object.keys(params);
            for (var i = 0; i < names.length; i++) query += "&" + names[i] + "=" + encodeURIComponent(params[names[i]]);
            this.ask(TMDB_API + path + query, false, function (status, xhr) {
              var body = null;
              try { body = JSON.parse(xhr.responseText); } catch (_) {}
              finish(status, body);
            });
          } catch (_) { finish(0, null); }
        },
        ask: function (url, bytes, done) {
          var xhr = new root.XMLHttpRequest();
          xhr.open("GET", url);
          if (bytes) xhr.responseType = "arraybuffer";
          xhr.timeout = 12000;
          xhr.onload = function () { done(xhr.status, xhr); };
          xhr.onerror = xhr.ontimeout = function () { done(0, null); };
          xhr.send();
        },
        // Find the title's corner. Without an answer it is the usual one.
        findPlace: function (entry) {
          var vm = this, path = entry.path;
          this._place = this._place || {};
          if (this._place[path] !== undefined) return;
          this._place[path] = "";
          function here(place) {
            if (vm._place[path]) return;
            vm._place[path] = place;
            vm.arrived();
          }
          try {
            this.ask(liveSmall(path), true, function (status, xhr) {
              var place = "bl";
              try { if (status === 200) place = calmest(readBlocks(new Uint8Array(xhr.response)), wordsSize(entry)); } catch (_) {}
              here(place);
            });
          } catch (_) { here("bl"); }
        },
        placeOf: function (entry) { return (this._place && this._place[entry.path]) || "bl"; },
        useLive: function (apps) {
          var live = {}, old = this._live || {};
          Object.keys(apps || {}).forEach(function (id) {
            var list = (Array.isArray(apps[id]) ? apps[id] : []).filter(function (e) {
              return e && validPath(e.path) && typeof e.title === "string" &&
                (!e.logo || (validPath(e.logo.path) && e.logo.ratio > 0));
            }).slice(0, LIVE_COUNT);
            if (list.length) live[id] = { list: list, at: old[id] && old[id].at < list.length ? old[id].at : 0 };
          });
          this._live = live;
          this._ready = this._ready || {};
          this.liveRev++;
          this.warmLive();
        },
        // The lists, once a day: from the saved copy, or from TMDB.
        refreshLive: function (force) {
          var vm = this, region = this.regionOf(), now = Date.now();
          if (!this.tmdbKey || !this.banners || !this._running || this._liveBusy) return;
          var wanted = [];
          this.apps.forEach(function (app) {
            var name = text(app.appName);
            for (var i = 0; i < PROVIDERS.length; i++) {
              if (PROVIDERS[i][0].test(name)) { wanted.push({ id: String(app.appId), match: PROVIDERS[i][1] }); return; }
            }
          });
          if (!wanted.length) return;
          var sig = "2:" + region + ":" + wanted.map(function (w) { return w.id; }).sort().join(",");
          if (!this._live) {
            var saved = readPref("topshelf_live", null);
            if (saved && saved.sig === sig && saved.apps && Object.keys(saved.apps).length) { this.useLive(saved.apps); this._liveAt = Number(saved.at) || 0; this._liveSig = sig; }
          }
          if (!force && this._liveSig === sig && now - this._liveAt >= 0 && now - this._liveAt < LIVE_TTL) { this.liveState = "on"; return; }
          if (!force && this._liveTry && now - this._liveTry < LIVE_RETRY && this._liveTrySig === sig) return;
          this._liveTry = now;
          this._liveTrySig = sig;
          this._liveBusy = true;
          var key = this.tmdbKey, ids = { tv: {}, movie: {} }, found = {}, jobs = [], apps = null, missed = 0;
          function fail(status) {
            vm._liveBusy = false;
            vm.liveState = status === 401 ? "refused" : "offline";
          }
          function next() {
            var job = jobs.shift();
            if (job) { job(); return; }
            if (apps) { finish(); return; }
            apps = {};
            wanted.forEach(function (w) {
              var tv = (found[w.id] || {}).tv || [], movie = (found[w.id] || {}).movie || [], list = [], seen = {};
              for (var i = 0; i < Math.max(tv.length, movie.length); i++) {
                [tv[i], movie[i]].forEach(function (e) { if (e && !seen[e.path]) { seen[e.path] = 1; list.push(e); } });
              }
              if (list.length) apps[w.id] = list.slice(0, LIVE_COUNT);
            });
            // Then the title logo of each, asked once per title.
            var asked = {};
            Object.keys(apps).forEach(function (id) {
              apps[id] = apps[id].map(function (e) {
                var entry = { path: e.path, title: e.title, logo: null }, at = e.type + "/" + e.id;
                if (asked[at]) asked[at].push(entry);
                else { asked[at] = [entry]; jobs.push(logo(at, asked[at])); }
                return entry;
              });
            });
            next();
          }
          function logo(at, entries) {
            return function () {
              vm.tmdb(key, "/" + at + "/images", { include_image_language: "en,null" }, function (status, body) {
                if (status !== 200 && status !== 404) missed++;
                var found = pickLogo(body);
                entries.forEach(function (e) { e.logo = found; });
                next();
              });
            };
          }
          function finish() {
            vm._liveBusy = false;
            vm.liveState = "on";
            vm.useLive(apps);
            // Nothing found is not an answer for a day: it is asked again.
            if (!Object.keys(apps).length) return;
            // With a logo unanswered, the lists are read again sooner.
            vm._liveAt = Date.now() - (missed ? LIVE_TTL - LIVE_RETRY : 0);
            vm._liveSig = sig;
            writePref("topshelf_live", { sig: sig, at: vm._liveAt, apps: apps });
          }
          function providers(type) {
            return function () {
              vm.tmdb(key, "/watch/providers/" + type, { watch_region: region }, function (status, body) {
                if (status !== 200 || !body || !Array.isArray(body.results)) { fail(status); return; }
                wanted.forEach(function (w) {
                  ids[type][w.id] = body.results.filter(function (p) {
                    return p && w.match.test(text(p.provider_name)) && Number(p.provider_id) > 0;
                  }).map(function (p) { return Number(p.provider_id); }).join("|");
                });
                next();
              });
            };
          }
          function popular(w, type) {
            return function () {
              if (!ids[type][w.id]) { next(); return; }
              vm.tmdb(key, "/discover/" + type, { watch_region: region, with_watch_providers: ids[type][w.id],
                with_watch_monetization_types: "flatrate|free|ads", sort_by: "popularity.desc", include_adult: "false"
              }, function (status, body) {
                if (status === 401 || status === 0) { fail(status); return; }
                var list = body && Array.isArray(body.results) ? body.results : [];
                found[w.id] = found[w.id] || {};
                found[w.id][type] = list.filter(function (r) {
                  return r && !r.adult && Number(r.id) > 0 && validPath(r.backdrop_path) && text(r.title || r.name);
                }).slice(0, LIVE_COUNT).map(function (r) {
                  return { path: r.backdrop_path, title: text(r.title || r.name).slice(0, 90), type: type, id: Number(r.id) };
                });
                next();
              });
            };
          }
          jobs.push(providers("tv"), providers("movie"));
          wanted.forEach(function (w) { jobs.push(popular(w, "tv"), popular(w, "movie")); });
          next();
        },
        // Load the pictures ahead of time: a picture is mounted once it is
        // here, and goes on show a moment later, so it never fades in empty.
        warmLive: function () {
          if (!this._live || !this.tmdbKey || !this.banners || typeof root.Image !== "function") return;
          var vm = this, top = this.items().slice(0, COLS);
          top.forEach(function (item) {
            var live = vm.liveOf(item);
            if (!live) return;
            vm.loadPicture(live.list[live.at]);
            if (item.key === vm.heroKey && vm.rested) vm.loadPicture(live.list[(live.at + 1) % live.list.length]);
          });
        },
        loadPicture: function (entry) {
          if (!entry) return;
          this.load(entry.path, livePicture(entry.path), false);
          this.findPlace(entry);
          if (entry.logo) this.load(entry.logo.path, liveLogo(entry.logo.path), true);
        },
        // Something a picture waited for is here: it goes on show a moment later.
        arrived: function () {
          var vm = this;
          this.liveRev++;
          clearTimeout(this._slideTimer);
          this._slideTimer = setTimeout(function () { if (vm._running) { vm.motion = true; vm.syncSlide(false); } }, 400);
        },
        // `optional`: a logo that fails does not hold its picture back; the
        // title is written out instead.
        load: function (path, url, optional) {
          var vm = this;
          if (this._ready[path] !== undefined) return;
          this._ready[path] = false;
          var image = new root.Image();
          function here(state) {
            vm._ready[path] = state;
            vm.arrived();
          }
          image.onload = function () { here(true); };
          image.onerror = function () {
            if (optional) here("failed");
            else vm._failed = (vm._failed || []).concat(path);
          };
          image.src = url;
        },
        // Once a second: move the shelf on to the app's next title while the
        // owner rests on the top row.
        turnLive: function () {
          if (this._ticks % 60 === 0) {
            // Pictures that failed (no network yet) get another chance.
            var failed = this._failed || [];
            for (var i = 0; i < failed.length; i++) { delete this._ready[failed[i]]; if (this._place) delete this._place[failed[i]]; }
            this._failed = [];
            this.warmLive();
            this.refreshLive();
          }
          if (this.pane !== "home" || this.cc || this.menu || !this.topRow()) { this._heroTicks = 0; return; }
          this._heroTicks = (this._heroTicks || 0) + 1;
          // Not during a fade: a picture is 8 MB to decode.
          if (this._heroTicks === 2) { this.rested = true; this.warmLive(); }
          var live = this.liveOf(this.itemByKey(this.heroKey));
          if (this._heroTicks < LIVE_TURN || !live || live.list.length < 2) return;
          this._heroTicks = 0;
          var next = (live.at + 1) % live.list.length;
          // A picture that will not load is passed over, not waited for.
          if (!this.liveReady(live.list[next]) && this.liveReady(live.list[live.at])) {
            live.list.splice(next, 1);
            if (next < live.at) live.at--;
            this.liveRev++;
            this.warmLive();
            return;
          }
          live.at = next;
          this.rested = false;
          this.motion = true;
          this.syncSlide(false);
          this.warmLive();
        },
        // ---- the key pad -----------------------------------------------------
        padItems: function () {
          var list = [];
          for (var i = 0; i < PAD_CHARS.length; i++) list.push({ ch: PAD_CHARS.charAt(i), label: PAD_CHARS.charAt(i) });
          list.push({ id: "delete", label: "Delete" }, { id: "clear", label: "Clear" }, { id: "save", label: "Save" });
          if (this.tmdbKey) list.push({ id: "remove", label: "Remove" });
          return list;
        },
        openPad: function () {
          this.pane = "tmdb";
          this.padIndex = 0;
          this.padText = "";
          this.padBusy = false;
          this.padNote = this.tmdbKey ? "A key is saved. Enter a new one to replace it." : "";
          this.syncFocus(false);
        },
        typeKey: function (ch) {
          if (this.padBusy || this.padText.length >= KEY_LENGTH) return;
          this.padText += ch;
          this.padNote = "";
          if (this.padText.length === KEY_LENGTH) { this.padIndex = PAD_CHARS.length + 2; this.syncFocus(false); }
        },
        padMove: function (code) {
          var k = keys, i = this.padIndex, chars = PAD_CHARS.length, count = this.padItems().length;
          if (i < chars) {
            var col = i % PAD_COLS;
            if (code === k.LEFT && col > 0) i--;
            if (code === k.RIGHT && col < PAD_COLS - 1) i++;
            if (code === k.UP && i >= PAD_COLS) i -= PAD_COLS;
            else if (code === k.DOWN) i = i + PAD_COLS < chars ? i + PAD_COLS : Math.min(count - 1, chars + Math.floor(col / 2));
          } else {
            if (code === k.LEFT && i > chars) i--;
            if (code === k.RIGHT && i < count - 1) i++;
            if (code === k.UP) i = chars - PAD_COLS + (i - chars) * 2;
          }
          this.padIndex = i;
          this.syncFocus(false);
        },
        padSelect: function () {
          var item = this.padItems()[this.padIndex];
          if (!item || this.padBusy) return;
          if (item.ch) this.typeKey(item.ch);
          else if (item.id === "delete") { this.padText = this.padText.slice(0, -1); this.padNote = ""; }
          else if (item.id === "clear") { this.padText = ""; this.padNote = ""; }
          else if (item.id === "save") this.saveKey();
          else if (item.id === "remove") this.removeKey();
        },
        // The key is tried against TMDB first: only a key that works is saved.
        saveKey: function () {
          var vm = this, key = this.padText;
          if (!validKey(key)) {
            this.padNote = "A TMDB API key has " + KEY_LENGTH + " characters. " + (KEY_LENGTH - key.length) + " to go.";
            return;
          }
          this.padBusy = true;
          this.padNote = "Checking the key with TMDB\u2026";
          this.tmdb(key, "/configuration", {}, function (status) {
            vm.padBusy = false;
            if (status === 401) { vm.padNote = "TMDB does not accept this key. Check it and try again."; return; }
            if (status !== 200) { vm.padNote = "TMDB did not answer. Check the network and try again."; return; }
            vm.tmdbKey = key;
            writePref("topshelf_tmdb_key", key);
            vm.padText = "";
            vm.banners = true;
            writePref("topshelf_banners", true);
            vm._liveTry = 0;
            vm.refreshLive(true);
            vm.say("Live artwork is on");
            if (vm.pane === "tmdb") { vm.pane = "settings"; vm.clamp(); vm.syncFocus(false); }
          });
        },
        removeKey: function () {
          this._liveGen = (this._liveGen || 0) + 1;
          this._liveBusy = false;
          this.tmdbKey = "";
          this._live = null;
          this._ready = {};
          this._liveAt = this._liveTry = 0;
          this.liveState = "";
          writePref("topshelf_tmdb_key", "");
          writePref("topshelf_live", "");
          this.say("The TMDB key is removed");
          this.pane = "settings";
          this.clamp();
          this.syncFocus(false);
        },
        // ---- the clock and the network --------------------------------------
        tick: function () {
          // A throw from a timer would freeze the clock for good (tvOS audit,
          // finding 2), so the whole body is guarded.
          try {
            var now = localNow();
            var key = now.getHours() * 60 + now.getMinutes();
            if (key !== this._clockKey) { this._clockKey = key; this.now = now; }
            this._netTick = (this._netTick || 0) + 1;
            if (this._netTick >= 5) { this._netTick = 0; this.readNetwork(); }
            this._ticks = (this._ticks || 0) + 1;
            if (this._ticks <= 120 && this._ticks % 15 === 0) this.bannerEpoch++;
            if (this.toast && this.toastUntil <= Date.now()) this.toast = "";
            this.turnLive();
            if (this.cc) this.readControls();
            // Something else turned the screen on again.
            if (this._screenOff && Number(root.modeljs.getIntValue(KEY_SCREEN)) === 0) this._screenOff = false;
          } catch (_) {}
        },
        readNetwork: function () {
          var state = "unknown", address = "", source = "none", problem = "", ssid = "", module = null;
          try {
            var registry = sdk.me || sdk;
            if (registry && typeof registry.network === "function") module = registry.network();
          } catch (error) { problem = messageOf(error); }
          if (module && typeof module.getNetworkAvailableState === "function") {
            try {
              var r = module.getNetworkAvailableState.call(module);
              var value = r != null && typeof r === "object" && "value" in r ? r.value : r;
              if (typeof value === "function") value = value();
              if (value === 1 || value === 0) { state = value === 1 ? "online" : "offline"; source = "sdk.network"; }
            } catch (error) { problem = problem || messageOf(error); }
          }
          try {
            var modeljs = root.modeljs;
            if (modeljs && typeof modeljs.getIntValue === "function") {
              var local = Number(modeljs.getIntValue("kilby.sl2.i32.local.network.available"));
              if (local === 1 || local === 0) { state = local === 1 ? "online" : "offline"; source = "modeljs"; }
            }
            if (modeljs && typeof modeljs.getStringValue === "function") {
              address = text(String(modeljs.getStringValue("kilby.sl2.str.network.ip-address") || ""));
              ssid = text(modeljs.getStringValue("kilby.sl2.str.network.ssid"));
            }
          } catch (error) { problem = problem || messageOf(error); }
          if (!address && module && typeof module.getIpAddress === "function") {
            try { address = text(module.getIpAddress.call(module)); } catch (_) {}
          }
          var label = state === "offline" ? "Offline" : (ssid ? "Wi-Fi" : (address ? "Ethernet" : "Network"));
          var c = this.net;
          if (state === "online" && c && c.state !== "online") this.bannerEpoch++;
          if (c && c.state === state && c.label === label && c.detail === address &&
              c.source === source && c.problem === problem && c.ssid === ssid) return;
          this.net = { state: state, label: label, detail: address, source: source, problem: problem, ssid: ssid };
        },
        netLine: function () {
          if (this.net.state === "offline") return "Not connected";
          if (this.net.state === "unknown") return "Network status unknown";
          return (this.net.ssid ? this.net.ssid : this.net.label) + (this.net.detail ? " \u00b7 " + this.net.detail : "");
        },
        aboutFacts: function () {
          return [
            "Home: tvOS-style Top Shelf (Lane 3)",
            "Apps: " + this.apps.length + " \u00b7 Inputs: " + this.sources.length,
            "Art pack: " + (root.AlvidaaTopshelfArt && root.AlvidaaTopshelfArt.apps ?
              Object.keys(root.AlvidaaTopshelfArt.apps).length + " apps" : "none"),
            "Live artwork: " + (this.tmdbKey ? "on, region " + this.regionOf() : "off"),
            "Network: " + this.netLine(),
            "Live artwork by TMDB. " + TMDB_NOTE,
            "Typeface: Inter, SIL Open Font License 1.1"
          ];
        },
        // Light or dark right now: the owner's choice, or in Auto the time of
        // day on the TV's own clock (light from 07:00 to 19:00).
        isLight: function () {
          if (this.appearance === "light") return true;
          if (this.appearance === "dark") return false;
          var h = this.now && typeof this.now.getHours === "function" ? this.now.getHours() : 12;
          return h >= LIGHT_FROM && h < LIGHT_UNTIL;
        },
        appearanceLabel: function () {
          return this.appearance === "light" ? "Light" : this.appearance === "dark" ? "Dark" : "Auto";
        },
        cycleAppearance: function () {
          var order = ["auto", "dark", "light"];
          this.appearance = order[(order.indexOf(this.appearance) + 1) % order.length];
          writePref("topshelf_appearance", this.appearance);
          this.say("Appearance: " + this.appearanceLabel());
        },
        // ---- actions ---------------------------------------------------------
        say: function (message) { this.toast = message; this.toastUntil = Date.now() + 2500; },
        run: function (action, okMessage) {
          var vm = this;
          var failed = function (error) { vm.say("Action failed: " + messageOf(error)); };
          try {
            var result = action();
            if (result && typeof result.then === "function") {
              result.then(function () { if (okMessage) vm.say(okMessage); }, failed);
            } else if (okMessage) this.say(okMessage);
          } catch (error) { failed(error); }
        },
        swallow: function (event) {
          try {
            if (event.stopPropagation) event.stopPropagation();
            if (event.stopImmediatePropagation) event.stopImmediatePropagation();
            if (event.preventDefault) event.preventDefault();
          } catch (_) {}
        },
        openItem: function (item) {
          var vm = this;
          if (!item) { this.say("Nothing to open yet"); return; }
          if (item.kind === "app") this.run(function () { return vm._platform.launchApp(item.app.appId); });
          else if (item.door === "settings") this.openSettings();
        },
        switchInput: function (input) {
          var vm = this;
          if (!input) { this.say("The TV reports no inputs"); return; }
          this.closeControlCentre(true);
          this.run(function () { return vm._platform.changeSource(input.sourceId); });
        },
        openSettings: function () {
          this.cc = false;
          this.bar = false;
          this.pane = "settings";
          this.about = false;
          this.listIndex = 0;
          this.clamp();
          this.syncFocus(false);
        },
        goHome: function () {
          this.pane = "home";
          this.clamp();
          this.syncFocus(false);
        },
        // ---- the Control Centre ------------------------------------------
        model: function () {
          var model = root.modeljs;
          if (!model || typeof model.setIntValue !== "function") throw new Error("this TV does not offer it");
          return model;
        },
        readControls: function () {
          try {
            var model = root.modeljs;
            if (!model || typeof model.getIntValue !== "function") return;
            this.sleep = Math.max(0, Number(model.getIntValue(KEY_SLEEP)) || 0);
            this.muted = Number(model.getIntValue(KEY_MUTE)) === 1;
          } catch (_) {}
        },
        sleepLabel: function (minutes) { return minutes > 0 ? minutes + " min" : "Off"; },
        // The items of the page on show. `at` is the place on the grid:
        // column, row, columns wide, rows high.
        ccItems: function () {
          var list = [], i, vm = this;
          if (this.ccPage === "inputs") {
            for (i = 0; i < this.sources.length; i++) {
              var input = this.sources[i];
              list.push({ id: "in:" + input.sourceId, kind: "input", input: input, label: this.sourceName(input),
                note: signalOf(input) ? "Live" : physicalPort(input.sourceId) ? "" : "Ready", at: [0, i, 4, 1] });
            }
            return list;
          }
          if (this.ccPage === "sleep") {
            var steps = SLEEP_STEPS.slice();
            // A time set elsewhere (the TV's Settings takes any) has its own row.
            if (steps.indexOf(this.sleep) < 0) steps.push(this.sleep);
            return steps.sort(function (a, b) { return a - b; }).map(function (minutes, n) {
              return { id: "sleep:" + minutes, kind: "sleep", minutes: minutes, label: minutes ? minutes + " minutes" : "Off",
                on: minutes === vm.sleep, at: [0, n, 4, 1] };
            });
          }
          var live = null;
          for (i = 0; i < this.sources.length && !live; i++) if (signalOf(this.sources[i])) live = this.sources[i];
          var wired = this.net.label === "Ethernet";
          return [
            { id: "power", label: "Power Off", icon: "power", at: [0, 0, 2, 2] },
            { id: "network", label: wired ? "Ethernet" : "Wi-Fi", icon: wired ? "wired" : "wifi", blue: this.net.state !== "offline",
              note: this.net.state === "offline" ? "Not connected" : this.net.ssid || (wired ? "Connected" : "Network"), at: [2, 0, 2, 1] },
            { id: "screen", label: "Screen Off", icon: "moon", note: "Sound only", at: [2, 1, 2, 1] },
            { id: "input", label: "Input", icon: "input", note: live ? this.sourceName(live) :
              this.sources.length ? this.sources.length + " to choose from" : "None", at: [0, 2, 2, 1] },
            { id: "timer", label: "Sleep Timer", icon: "timer", blue: this.sleep > 0, note: this.sleepLabel(this.sleep), at: [2, 2, 2, 1] },
            { id: "mute", label: this.muted ? "Sound On" : "Mute", icon: this.muted ? "muted" : "sound", at: [0, 3, 1, 1] },
            { id: "access", label: "Accessibility", icon: "person", at: [1, 3, 1, 1] },
            { id: "home-settings", label: "Home Settings", icon: "house", at: [2, 3, 1, 1] },
            { id: "tv-settings", label: "TV Settings", icon: "gear", at: [3, 3, 1, 1] }
          ];
        },
        // `page` "inputs" opens the list at once: then BACK closes the panel
        // rather than showing the tiles.
        openControlCentre: function (snap, page) {
          this.cc = true;
          this.ccDirect = !!page;
          this.readControls();
          this.turnPage(page || "main", snap);
        },
        turnPage: function (page, snap) {
          var back = this.ccPage === "inputs" ? "input" : this.ccPage === "sleep" ? "timer" : "";
          this.ccPage = page;
          this.ccIndex = 0;
          if (page === "inputs") this.ccIndex = this.liveInputIndex();
          else {
            var list = this.ccItems();
            // Apple opens on the first small choice, never on Power Off.
            for (var i = 0; i < list.length; i++) if (page === "sleep" ? list[i].on : list[i].id === (back || "network")) this.ccIndex = i;
          }
          this.clamp();
          this.syncFocus(!!snap);
        },
        closeControlCentre: function (snap) {
          this.cc = false;
          this.syncFocus(!!snap);
        },
        ccBack: function () {
          if (this.ccPage !== "main" && !this.ccDirect) this.turnPage("main", false);
          else this.closeControlCentre(false);
        },
        openPage: function (id) { return sdk.me.req("setting").open("settings", { id: id, from: "launcher", vk: "T" }); },
        screenOn: function () {
          this._screenOff = false;
          try { this.model().setIntValue(KEY_SCREEN, 0); } catch (_) {}
        },
        ccSelect: function () {
          var vm = this, item = this.ccItems()[this.ccIndex];
          if (!item) return;
          var id = item.id;
          if (item.kind === "input") this.switchInput(item.input);
          else if (item.kind === "sleep") {
            this.run(function () {
              vm.model().setIntValue(KEY_SLEEP, item.minutes);
              vm.sleep = item.minutes;
            }, item.minutes ? "The TV turns off in " + item.minutes + " minutes" : "Sleep timer: off");
            this.turnPage("main", false);
          } else if (id === "input") this.turnPage("inputs", false);
          else if (id === "timer") this.turnPage("sleep", false);
          else if (id === "mute") {
            this.run(function () {
              vm.model().setIntValue(KEY_MUTE, vm.muted ? 0 : 1);
              vm.muted = !vm.muted;
            });
          } else if (id === "home-settings") this.openSettings();
          else {
            this.closeControlCentre(true);
            this.run(function () {
              if (id === "power") vm.model().invoke(ACTION_OFF, [OFF_TIMER]);
              else if (id === "screen") { vm.model().setIntValue(KEY_SCREEN, 1); vm._screenOff = true; }
              else if (id === "network") return vm.openPage(PAGE_NETWORK);
              else if (id === "access") return vm.openPage(PAGE_ACCESS);
              else return vm._platform.openSettings();
            });
          }
        },
        // The nearest item in the direction of the key, by its place.
        ccMove: function (code) {
          var k = keys, list = this.ccItems(), here = list[this.ccIndex];
          if (!here) return;
          if (this.ccPage !== "main" && code === k.LEFT) { if (!this.ccDirect) this.ccBack(); return; }
          var side = code === k.LEFT || code === k.RIGHT, sign = code === k.LEFT || code === k.UP ? -1 : 1;
          function mid(at, axis) { return at[axis] + at[axis + 2] / 2; }
          var best = -1, least = 1e9;
          for (var i = 0; i < list.length; i++) {
            var ahead = (mid(list[i].at, side ? 0 : 1) - mid(here.at, side ? 0 : 1)) * sign;
            var aside = Math.abs(mid(list[i].at, side ? 1 : 0) - mid(here.at, side ? 1 : 0));
            var reach = (list[i].at[side ? 2 : 3] + here.at[side ? 2 : 3]) / 2;
            if (ahead < reach - 0.01) continue;
            // Sideways stays in the row.
            if (side && aside >= (list[i].at[3] + here.at[3]) / 2) continue;
            if (ahead + aside * 2 < least) { least = ahead + aside * 2; best = i; }
          }
          if (best >= 0) this.ccIndex = best;
          this.syncFocus(false);
        },
        // ---- settings ------------------------------------------------------
        settingsItems: function () {
          var keyed = !!this.tmdbKey;
          return SETTINGS_ITEMS.filter(function (item) { return item.id !== "region" || keyed; });
        },
        runSetting: function (item) {
          var vm = this;
          if (!item) return;
          if (item.id === "tv-settings") this.run(function () { return vm._platform.openSettings(); });
          else if (item.id === "appearance") this.cycleAppearance();
          else if (item.id === "banners") {
            this.banners = !this.banners;
            writePref("topshelf_banners", this.banners);
            this.syncSlide(true);
            this.refreshLive();
            this.say(this.banners ? "Top Shelf pictures: on" : "Top Shelf pictures: off");
          } else if (item.id === "apple") {
            this.appleIcons = !this.appleIcons;
            writePref("topshelf_apple_icons", this.appleIcons);
            this.say(this.appleIcons ? "Apple-style icons: on" : "Apple-style icons: off");
          } else if (item.id === "live") this.openPad();
          else if (item.id === "region") {
            this.region = REGIONS[(REGIONS.indexOf(this.regionOf()) + 1) % REGIONS.length];
            writePref("topshelf_region", this.region);
            // Read the new country's lists once the owner stops on one.
            var region = this.region;
            clearTimeout(this._regionTimer);
            this._regionTimer = setTimeout(function () { if (vm._running && vm.region === region) vm.refreshLive(); }, 1500);
          } else if (item.id === "clock") {
            this.clock24 = !this.clock24;
            writePref("topshelf_clock24", this.clock24);
            this.say(this.clock24 ? "Clock: 24-hour" : "Clock: 12-hour");
          } else if (item.id === "refresh") {
            this.run(function () { return vm._platform.refresh(); });
            this.say("Reading the TV again");
          } else if (item.id === "about") this.about = !this.about;
        },
        settingValue: function (item) {
          if (item.id === "appearance") return this.appearanceLabel();
          if (item.id === "banners") return this.banners ? "On" : "Off";
          if (item.id === "apple") return this.appleIcons ? "On" : "Off";
          if (item.id === "live") {
            if (!this.tmdbKey) return "Off";
            return this.liveState === "refused" ? "Key refused" : this.liveState === "offline" ? "No answer" : "On";
          }
          if (item.id === "region") return this.regionOf();
          if (item.id === "clock") return this.clock24 ? "24-hour" : "12-hour";
          return "";
        },
        announce: function () {
          if (!sdk.tts || typeof sdk.tts.isEnable !== "function" || !sdk.tts.isEnable()) return;
          var label = "";
          if (this.cc) {
            var c = this.ccItems()[this.ccIndex];
            label = c ? c.label + (c.note ? ", " + c.note : "") : "";
          } else if (this.pane === "settings") label = this.settingsItems()[this.listIndex].label;
          else if (this.pane === "tmdb") label = this.padItems()[this.padIndex].label;
          else if (this.bar) label = "Control Centre";
          else { var item = this.items()[this.index]; label = item ? item.label : ""; }
          if (label && typeof sdk.tts.speak === "function") sdk.tts.speak(label);
        },
        // ---- the long press ------------------------------------------------
        focusedApp: function () {
          if (this.pane !== "home" || this.cc || this.bar) return null;
          var item = this.items()[this.index];
          return item && item.kind === "app" ? item : null;
        },
        armPress: function (item) {
          var vm = this;
          this.cancelPress();
          this._pressItem = item;
          this._pressTimer = setTimeout(function () {
            vm._pressTimer = null;
            var pending = vm._pressItem;
            vm._pressItem = null;
            if (pending) vm.openMenu(pending.app);
          }, HOLD_MS);
        },
        cancelPress: function () {
          if (this._pressTimer) { clearTimeout(this._pressTimer); this._pressTimer = null; }
          this._pressItem = null;
        },
        releasePress: function () {
          var item = this._pressItem;
          this.cancelPress();
          if (item) this.openItem(item);
        },
        openMenu: function (app) {
          if (!app) return;
          this.menu = { app: app, appId: String(app.appId), name: this.appName(app), index: 0, confirm: false };
          // The OK button is still down: ignore ENTER until it comes back up,
          // or an engine without a repeat flag would pick an item on its own
          // (tvOS audit, finding 1).
          this._menuHeld = true;
        },
        closeMenu: function () { this.menu = null; this._menuHeld = false; },
        appOrderIds: function () {
          var apps = this.orderedApps(), ids = [];
          for (var i = 0; i < apps.length; i++) ids.push(String(apps[i].appId));
          return ids;
        },
        menuItems: function () {
          var m = this.menu;
          if (!m) return [];
          if (m.confirm) return ["Uninstall " + m.name, "Keep " + m.name];
          var ids = this.appOrderIds(), at = ids.indexOf(m.appId), items = [];
          if (at > 0) items.push("Move left");
          if (at >= 0 && at < ids.length - 1) items.push("Move right");
          items.push("Uninstall");
          items.push("Reset the order");
          items.push("Cancel");
          return items;
        },
        moveApp: function (appId, delta) {
          var ids = this.appOrderIds(), at = ids.indexOf(String(appId)), to = at + delta;
          if (at < 0 || to < 0 || to >= ids.length) return false;
          ids.splice(at, 1);
          ids.splice(to, 0, String(appId));
          this.prefs.appOrder = ids;
          writePref("topshelf_app_order", ids);
          this.invalidate();
          this.index = Math.max(0, Math.min(this.index + delta, this.items().length - 1));
          this.clamp();
          this.syncFocus(false);
          return true;
        },
        activateMenu: function () {
          var m = this.menu, vm = this;
          if (!m) return;
          var label = this.menuItems()[m.index];
          if (m.confirm) {
            if (m.index === 0) {
              if (!this._platform || typeof this._platform.removeApp !== "function") this.say("This build cannot remove apps");
              else {
                this.run(function () { return vm._platform.removeApp(m.app); }, "Removing " + m.name);
                if (typeof this._platform.refresh === "function") this._platform.refresh();
              }
            }
            this.closeMenu();
            return;
          }
          if (label === "Move left" || label === "Move right") {
            this.moveApp(m.appId, label === "Move left" ? -1 : 1);
            var items = this.menuItems(), keep = items.indexOf(label);
            m.index = keep >= 0 ? keep : 0;
          } else if (label === "Uninstall") { m.confirm = true; m.index = 1; }
          else if (label === "Reset the order") {
            this.prefs.appOrder = [];
            writePref("topshelf_app_order", []);
            this.invalidate();
            this.clamp();
            this.syncFocus(true);
            this.say("The apps are back in their first order");
            this.closeMenu();
          } else this.closeMenu();
        },
        // ---- keys ------------------------------------------------------------
        handleKey: function (code, repeat) {
          var k = keys;
          var arrow = code === k.LEFT || code === k.RIGHT || code === k.UP || code === k.DOWN;
          if (this.menu) {
            if (code === k.BACK) { this.closeMenu(); return true; }
            if (code === k.ENTER) { if (!repeat && !this._menuHeld) this.activateMenu(); return true; }
            if (code === k.UP) { this.menu.index = Math.max(0, this.menu.index - 1); return true; }
            if (code === k.DOWN) { this.menu.index = Math.min(this.menuItems().length - 1, this.menu.index + 1); return true; }
            if (arrow) return true;
            if (code === keyOf("ALLAPP") || code === keyOf("MENU_SRC") ||
                code === keyOf("SOURCE") || code === keyOf("INFO")) return true;
            return false;
          }
          if (this.cc) {
            if (code === k.BACK) { this.ccBack(); return true; }
            if (code === keyOf("SOURCE") && this.ccPage !== "inputs") { this.ccDirect = true; this.turnPage("inputs", false); return true; }
            if (code === keyOf("SOURCE") || code === keyOf("INFO")) { this.closeControlCentre(false); return true; }
            if (code === k.ENTER) { if (!repeat) this.ccSelect(); return true; }
            if (arrow) { this.ccMove(code); return true; }
            if (code === keyOf("ALLAPP") || code === keyOf("MENU_SRC")) return true;
            return false;
          }
          if (code === keyOf("SOURCE")) { this.openControlCentre(false, "inputs"); return true; }
          if (code === keyOf("INFO")) { this.openControlCentre(false); return true; }
          if (code === keyOf("MENU_SRC")) { this.openSettings(); return true; }
          if (code === k.BACK) {
            if (this._pressItem) this.cancelPress();
            if (this.pane === "tmdb") { this.pane = "settings"; this.clamp(); this.syncFocus(false); return true; }
            if (this.pane !== "home") { this.goHome(); return true; }
            if (this.bar) { this.bar = false; this.syncFocus(false); return true; }
            if (this.rowOf(this.index) > 0) {
              // tvOS: BACK climbs to the top of the Home first.
              this.index = this.index % COLS;
              this.syncFocus(false);
              return true;
            }
            return false; // the vendor owns BACK on the top row
          }
          if (code === k.ENTER) {
            var held = this.focusedApp();
            if (held) { if (!repeat) this.armPress(held); return true; }
            if (!repeat) this.select();
            return true;
          }
          if (code === keyOf("ALLAPP")) {
            this.pane = "home";
            this.bar = false;
            if (this.rows() > 1 && this.rowOf(this.index) === 0) this.index = Math.min(this.items().length - 1, COLS + this.index);
            this.clamp();
            this.syncFocus(false);
            return true;
          }
          if (arrow) { this.cancelPress(); this.move(code); return true; }
          if (this.pane === "tmdb") {
            // The number keys of the remote type straight into the key.
            for (var d = 0; d <= 9; d++) {
              if (code === keyOf("VK_" + d) || code === keyOf("NUMPAD" + d)) { if (!repeat) this.typeKey(String(d)); return true; }
            }
          }
          return false; // volume, channel, mute, power, colour, playback: the TV's
        },
        select: function () {
          if (this.pane === "settings") { this.runSetting(this.settingsItems()[this.listIndex]); return; }
          if (this.pane === "tmdb") { this.padSelect(); return; }
          if (this.bar) { this.openControlCentre(false); return; }
          this.openItem(this.items()[this.index]);
        },
        move: function (code) {
          var k = keys;
          if (this.pane === "tmdb") { this.padMove(code); return; }
          var left = code === k.LEFT, right = code === k.RIGHT, up = code === k.UP, down = code === k.DOWN;
          if (this.pane === "settings") {
            if (up) this.listIndex--;
            if (down) this.listIndex++;
          } else if (this.bar) {
            if (down) this.bar = false;
          } else {
            var count = this.items().length, col = this.index % COLS;
            if (left && col > 0) this.index--;
            if (right && col < COLS - 1 && this.index + 1 < count) this.index++;
            // UP on the top row reaches the button in the status pill.
            if (up && this.index < COLS) this.bar = true;
            else if (up) this.index -= COLS;
            if (down) {
              if (this.index + COLS < count) this.index += COLS;
              else if (this.rowOf(this.index) < this.rowOf(count - 1)) this.index = count - 1;
            }
          }
          this.clamp();
          this.syncFocus(false);
        }
      },
      render: function (h) {
        var vm = this;
        var scale = (this.width || 1920) / 1920;
        function S(n) { return px(Math.round(n * scale * 100) / 100); }
        // A keyed element. Every layer goes through here: see Motion above.
        function el(key, attrs, style, children) {
          return h("div", { key: key, attrs: attrs || {}, style: style }, children || []);
        }
        function box(x, y, w, hgt, more) {
          var style = { position: "absolute", left: S(x), top: S(y) };
          if (w != null) style.width = S(w);
          if (hgt != null) style.height = S(hgt);
          if (more) {
            var names = Object.keys(more);
            for (var i = 0; i < names.length; i++) {
              var v = more[names[i]];
              style[names[i]] = typeof v === "number" ? S(v) : v;
            }
          }
          return style;
        }
        function line(key, x, y, w, size, value, color, weight, more) {
          var opts = { fontSize: size, lineHeight: Math.round(size * 1.25), color: color,
            fontWeight: String(weight || 500), whiteSpace: "nowrap", overflow: "hidden", textOverflow: "ellipsis" };
          if (more) { var names = Object.keys(more); for (var i = 0; i < names.length; i++) opts[names[i]] = more[names[i]]; }
          return el(key, null, box(x, y, w, null, opts), [value]);
        }
        function full(more) {
          var style = { position: "absolute", left: "0", top: "0", width: "100%", height: "100%" };
          if (more) { var names = Object.keys(more); for (var i = 0; i < names.length; i++) style[names[i]] = more[names[i]]; }
          return style;
        }
        // The transitions. `shelf` starts and lands softly: a whole screen that
        // changes quickly reads as a flash.
        function moves(list) { return vm.motion ? list : "none"; }
        var T = {
          scroll: moves("transform " + MOTION.scroll + "ms " + CURVE),
          focus: moves("transform " + MOTION.focus + "ms " + CURVE),
          glow: moves("opacity " + MOTION.focus + "ms ease-out"),
          tint: moves("transform " + MOTION.focus + "ms " + CURVE + ", background-color " + MOTION.focus + "ms ease-out"),
          ink: moves("color " + MOTION.focus + "ms ease-out"),
          fade: moves("opacity " + MOTION.hero + "ms ease-out"),
          shelf: moves("opacity " + MOTION.shelf + "ms ease-in-out"),
          panel: moves("opacity " + MOTION.panel + "ms ease-out, transform " + MOTION.panel + "ms " + CURVE)
        };

        var items = this.items();
        var heroItem = this.itemByKey(this.heroKey);
        var light = vm.isLight();
        var home = this.pane === "home", shelfOn = this.shelfT === 1, ccOn = this.ccT === 1;
        // The theme: one place for every colour that changes with it.
        var th = light ? {
          base: "#e9e9ef", dock: "rgba(255,255,255,0.80)",
          ink: "#1c1c1e", sub: "rgba(28,28,30,0.62)", panel: "rgba(246,246,248,0.97)",
          chip: "rgba(255,255,255,0.55)", pane: "rgba(236,236,242,0.80)"
        } : {
          base: "#1a1b20", dock: "rgba(255,255,255,0)",
          ink: "#f5f5f7", sub: "rgba(235,235,245,0.62)", panel: "rgba(38,40,48,0.97)",
          chip: "rgba(255,255,255,0.11)", pane: "rgba(10,11,15,0.66)"
        };
        // The Control Centre: dark tiles on a grey sheet, in both appearances.
        var glass = { ink: "#f5f5f7", sub: "rgba(235,235,245,0.66)", chip: "rgba(20,18,17,0.74)", radius: 22,
          onInk: "#0b0d12", onSub: "rgba(11,13,18,0.60)" };
        // An app's wide tile; for some of the TV's own apps there is an Apple one.
        function tileArt(appId) { return (vm.appleIcons && packArt(appId, "apple")) || packArt(appId, "tile"); }
        function blurOf(slide) {
          if (!slide) return "";
          if (slide.live) return liveBlur(slide.live.path);
          return slide.item.kind === "app" ? packArt(slide.item.app.appId, "bg") : "";
        }

        // One tile. It is laid out once, at rest; the focus scales it.
        function tile(item, index, x, y) {
          var key = "tile:" + index, on = key === vm.focusKey;
          var radius = TILE_W * ICON_RADIUS * scale + "px";
          var face = { borderRadius: radius, backgroundColor: "#15181f" };
          var inner = [];
          if (item.kind === "app") {
            var art = tileArt(item.app.appId);
            if (art) {
              face.backgroundImage = cssUrl(art);
              face.backgroundSize = "100% 100%";
            } else {
              var url = vm.appIcon(item.app);
              face.backgroundImage = "linear-gradient(160deg, " + wash(item.label, 1) + " 0%, rgba(8,10,16,1) 130%)";
              if (url) {
                // No pack art: the icon's own edge colour fills the tile and
                // the icon is drawn no bigger than its native ~134 px.
                inner.push(el("edge", null, box(0, 0, TILE_W, TILE_H, {
                  backgroundImage: cssUrl(url), backgroundSize: "8000% 8000%",
                  backgroundPosition: "2% 50%", backgroundRepeat: "no-repeat"
                })));
                var icon = Math.min(TILE_H * 0.78, 134);
                inner.push(el("icon", null, box((TILE_W - icon) / 2, (TILE_H - icon) / 2, icon, icon, {
                  backgroundImage: cssUrl(url), backgroundSize: "contain",
                  backgroundPosition: "center", backgroundRepeat: "no-repeat"
                })));
              } else {
                inner.push(el("name", null, box(0, 0, TILE_W, TILE_H, {
                  display: "flex", alignItems: "center", justifyContent: "center", textAlign: "center",
                  fontSize: 30, fontWeight: "700", color: "#ffffff", whiteSpace: "nowrap", overflow: "hidden"
                }), [item.label]));
              }
            }
          } else {
            var doorTile = packArt("door:" + item.door, "tile"), door = doorArt(item.door);
            face.backgroundImage = doorTile ? cssUrl(doorTile) : "linear-gradient(160deg, #565b68 0%, #1b1d24 100%)";
            if (doorTile) face.backgroundSize = "100% 100%";
            else if (door) {
              inner.push(el("door", null, box((TILE_W - TILE_H) / 2, (TILE_H - TILE_H * 176 / 260) / 2, TILE_H, TILE_H * 176 / 260, {
                backgroundImage: cssUrl(door), backgroundSize: "contain",
                backgroundPosition: "center", backgroundRepeat: "no-repeat"
              })));
            } else {
              inner.push(el("gear", null, box(0, 0, TILE_W, TILE_H, {
                display: "flex", alignItems: "center", justifyContent: "center", fontSize: 54, color: "rgba(241,245,249,0.92)"
              }), ["\u2699"]));
            }
          }
          if (inner.length) face.overflow = "hidden";
          // The focus lifts the tile over a shadow and light falls on it.
          return el(item.key, { role: "button", "aria-label": item.label, tabindex: on ? "0" : "-1" },
            box(x, y, TILE_W, TILE_H, {
              zIndex: on ? "3" : key === vm.focusFrom ? "2" : "1",
              transform: "scale(" + (on ? 1 + FOCUS_GROW : 1) + ")", transition: T.focus
            }), [
              el("lift", { "data-glass": "lift" }, box(-LIFT, -LIFT, TILE_W + LIFT * 2, TILE_H + LIFT * 2, {
                backgroundImage: cssUrl(glassArt("lift")), backgroundSize: "100% 100%",
                opacity: on ? "1" : "0", transition: T.glow
              })),
              el("face", { "data-face": "true" }, box(0, 0, TILE_W, TILE_H, face), inner),
              el("glare", { "data-glass": "glare" }, box(0, 0, TILE_W, TILE_H, {
                backgroundImage: cssUrl(glassArt("glare")), backgroundSize: "100% 100%",
                opacity: on ? "1" : "0", transition: T.glow
              }))
            ]);
        }

        var layers = [];
        // ---- the top shelf: the focused top-row app's picture, full width ---
        // Each slide is a blur with the crisp picture over it, and lies above the
        // whole slide before it in the pile. They belong to the top row: the lower rows sit on the plain
        // surface, dark or light.
        var blurs = [], crisp = [], words = [], frosts = [], current = null, shaded = "";
        // The engine lets go of a layer's picture whenever its style changes, and
        // takes it up again at once. But its picture cache is full (32 MB; the
        // shelf needs about 70), so a picture nobody holds in between is thrown
        // away, and loaded and decoded again in the middle of the fade: a flash.
        // Each picture has a keeper, a hidden dot whose style never changes.
        var keepers = [];
        function keep(name, slide, url) {
          if (url) keepers.push(el(name + ":" + slide.key, { "data-keeper": name }, { position: "absolute", left: "0", top: "0",
            width: "1px", height: "1px", opacity: "0", backgroundImage: cssUrl(url) }));
        }
        var slides = this.slides();
        slides.forEach(function (slide) { if (slide.key === vm.slideKey) current = slide; });
        slides.forEach(function (slide) {
          var on = slide.key === vm.slideKey, at = vm.pileAt(slide.key), up = at > 0 && vm.pile[at - 1].on;
          var item = slide.item, isApp = item.kind === "app";
          var z = at * 2;
          // Out of the pile it is covered, so it goes at once: it must start
          // from nothing when it comes back on top.
          var shown = { opacity: up && shelfOn ? "1" : "0", transition: shelfOn && !at ? "none" : T.shelf };
          // A live picture covers the whole screen: no blur is drawn behind it.
          var bg = blurOf(slide);
          keep("bg", slide, bg);
          blurs.push(el("blur:" + slide.key, { "data-shelf-backdrop": slide.key }, full({
            zIndex: String(z), opacity: slide.live ? "0" : shown.opacity, transition: shown.transition,
            backgroundImage: bg ? cssUrl(bg) : "linear-gradient(115deg, " +
              (isApp ? wash(item.label, 0.82) : "rgba(60,66,82,0.75)") +
              " 0%, rgba(6,8,12,0.35) 60%, rgba(6,8,12,0.15) 100%)",
            // Solid, or the picture under it would show until it is taken away.
            backgroundColor: th.base,
            backgroundSize: "100% 100%"
          })));
          if (bg) {
            // Its own rounded rectangle, with the part of the picture that
            // lies under it: a clipped child costs a slow pass per frame.
            frosts.push(el("frost:" + slide.key, { "data-frost": slide.key }, box(0, 0, DOCK.w, DOCK.h, {
              // Under a picture without a blur the glass is clear.
              zIndex: String(z), opacity: blurOf(current) ? shown.opacity : "0", transition: shown.transition, borderRadius: DOCK.r * scale + "px",
              backgroundImage: cssUrl(bg), backgroundSize: S(1920) + " " + S(1080),
              backgroundPosition: S(-DOCK.x) + " " + S(-DOCK.y), backgroundRepeat: "no-repeat"
            })));
          }
          var art = isApp && vm.banners && !slide.live ? packArt(item.app.appId, "art") : "";
          var banner = isApp && !art && !slide.live ? vm.appBanner(item.app) : "";
          var top = { zIndex: String(z + 1), opacity: shown.opacity, transition: shown.transition };
          keep("picture", slide, slide.live ? livePicture(slide.live.path) : art || banner || (isApp ? tileArt(item.app.appId) : ""));
          if (slide.live) {
            crisp.push(el("live:" + slide.key, { "data-shelf-live": slide.key }, full({
              zIndex: top.zIndex, opacity: top.opacity, transition: top.transition,
              backgroundImage: cssUrl(livePicture(slide.live.path)), backgroundSize: "100% 100%"
            })));
            // The words leave at once: two titles never overlap.
            var word = { opacity: on && shelfOn && home ? "1" : "0",
              transition: on ? T.fade : moves("opacity 120ms ease-out"), textShadow: "0 " + S(2) + " " + S(12) + " rgba(0,0,0,0.55)" };
            // The title's own logo, as on tvOS; written out when it has none.
            var mark = slide.live.logo && vm._ready[slide.live.logo.path] === true ? slide.live.logo : null;
            // In the calmest corner of its picture.
            var place = vm.placeOf(slide.live);
            if (on && shelfOn && home) shaded = place;
            if (mark) {
              keep("mark", slide, liveLogo(mark.path));
              var size = logoSize(mark.ratio), corner = wordsBox(place, size);
              words.push(el("mark:" + slide.key, { "data-title-logo": slide.live.title, "data-place": place }, box(corner.x, corner.y, size.w, size.h, {
                opacity: word.opacity, transition: word.transition,
                backgroundImage: cssUrl(liveLogo(mark.path)), backgroundSize: "100% 100%"
              })));
            } else {
              word.textAlign = place === "br" ? "right" : "left";
              var foot = wordsBox(place, { w: 1300, h: 65 });
              words.push(line("title:" + slide.key, foot.x, foot.y, 1300, 52, slide.live.title, "#ffffff", 700, word));
            }
          } else if (art) {
            crisp.push(el("art:" + slide.key, { "data-shelf-art": slide.key }, box(0, 0, 1920, ART_H, {
              zIndex: top.zIndex, opacity: top.opacity, transition: top.transition,
              backgroundImage: cssUrl(art), backgroundSize: "100% 100%"
            })));
          } else if (banner) {
            // The banner, from the top of the screen to the apps. Its last
            // FEATHER px are thin slices of the same image with falling
            // opacity: a soft edge without masks. The key carries the retry
            // epoch (the engine does not refetch a banner that failed before
            // the network came up).
            var epoch = ":" + vm.bannerEpoch;
            var solid = BAN_H - FEATHER, slice = FEATHER / SLICES;
            var bannerSize = S(BAN_W) + " " + S(BAN_H);
            var bannerX = S(-Math.round((BAN_W - 1920) / 2));
            var parts = [el("ban" + epoch, { "data-shelf-banner-image": banner }, box(0, 0, 1920, solid, {
              backgroundImage: cssUrl(banner), backgroundSize: bannerSize, backgroundPosition: bannerX + " 0",
              backgroundRepeat: "no-repeat"
            }))];
            for (var k = 0; k < SLICES; k++) {
              parts.push(el("ban:" + k + epoch, null, box(0, solid + k * slice, 1920, slice + 1, {
                opacity: round3(1 - (k + 1) / (SLICES + 1)),
                backgroundImage: cssUrl(banner), backgroundSize: bannerSize,
                backgroundPosition: bannerX + " " + S(-(solid + k * slice)), backgroundRepeat: "no-repeat"
              })));
            }
            crisp.push(el("banner:" + slide.key, { "data-shelf-banner": slide.key }, full(top), parts));
          } else {
            // No picture at all: the app's own wide tile, as its logo.
            var logo = isApp ? tileArt(item.app.appId) : "";
            if (logo) {
              crisp.push(el("logo:" + slide.key, { "data-shelf-logo": slide.key }, box(HERO_X, 200, 360, 216, {
                zIndex: top.zIndex, opacity: top.opacity, transition: top.transition,
                borderRadius: 360 * ICON_RADIUS * scale + "px",
                backgroundImage: cssUrl(logo), backgroundSize: "100% 100%",
                boxShadow: "0 " + S(18) + " " + S(40) + " rgba(0,0,0,0.45)"
              })));
            }
          }
        });
        layers.push(el("shelf", { "data-shelf": "true" }, full({ zIndex: "0" }), blurs.concat(crisp)));
        layers.push(el("keepers", null, full(), keepers));
        // The scrim: the picture darkens towards the dock.
        layers.push(el("scrim", { "data-scrim": "true" }, box(0, 1080 - SCRIM_H, 1920, SCRIM_H, {
          opacity: shelfOn ? "1" : "0", transition: T.fade,
          backgroundImage: cssUrl(glassArt("scrim")), backgroundSize: "100% 100%"
        })));
        // A soft shade in the title's corner, so it reads on a bright picture:
        // one picture, turned over for the other corners.
        words = PLACES.map(function (place) {
          return el("shade:" + place, { "data-words-shade": place }, box(place === "br" ? 720 : 0, place === "tl" ? -60 : 1080 - SCRIM_H - 140, 1200, SCRIM_H + 140, {
            opacity: shaded === place ? "1" : "0", transition: T.fade,
            transform: place === "br" ? "scaleX(-1)" : place === "tl" ? "scaleY(-1)" : "none",
            backgroundImage: cssUrl(glassArt("shade")), backgroundSize: "100% 100%"
          }));
        }).concat(words);
        layers.push(el("words", { "data-shelf-words": "true" }, full(), words));

        // ---- the page: the dock and the grid, scrolled vertically ------------
        // The glass dock behind the top row. Frosted: the blurred picture,
        // lined up with the screen, under the baked body and light of the
        // glass; in Light, over the lower rows, a white veil. One layer per element: the engine ignores the size of a second
        // background, and box-sizing.
        var page = [el("dock", { "data-dock": "true" }, box(DOCK.x, DOCK.y, DOCK.w, DOCK.h, {
          borderRadius: DOCK.r * scale + "px", zIndex: "0",
          backgroundColor: blurOf(current) || !shelfOn ? "rgba(255,255,255,0)" : "rgba(255,255,255,0.14)",
          transition: moves("background-color " + MOTION.shelf + "ms ease-in-out")
        }), [
          el("frosts", null, full({ zIndex: "0" }), frosts),
          el("light", { "data-glass": "dock" }, box(0, 0, DOCK.w, DOCK.h, {
            zIndex: "1", backgroundImage: cssUrl(glassArt("dock")), backgroundSize: "100% 100%"
          })),
          el("veil", null, box(0, 0, DOCK.w, DOCK.h, {
            zIndex: "2", borderRadius: DOCK.r * scale + "px",
            backgroundColor: shelfOn ? "rgba(255,255,255,0)" : th.dock,
            transition: moves("background-color " + MOTION.hero + "ms ease-out")
          }))
        ])];
        if (!this.apps.length) {
          page.push(line("empty", GRID_X, ROW0_Y - 70, 1000, 24, "The TV has not reported its apps yet", "rgba(226,232,240,0.85)", 500));
        }
        var names = [];
        items.forEach(function (item, index) {
          var row = vm.rowOf(index), x = GRID_X + (index % COLS) * (TILE_W + GAP_X), y = rowY(row);
          page.push(tile(item, index, x, y));
          // The name under the focused tile; on the top row the shelf says it.
          if (row > 0) {
            var named = vm.focusKey === "tile:" + index;
            names.push(line("name:" + item.key, x - 60, y + TILE_H + 28, TILE_W + 120, 26, item.label, th.ink, 600, {
              zIndex: "4", textAlign: "center", opacity: named ? "1" : "0", transition: T.glow
            }));
          }
        });
        layers.push(el("page", { "data-page": "true" }, full({
          zIndex: "0", transform: "translateY(" + S(-this.scroll) + ")", transition: T.scroll
        }), page.concat(names)));

        // ---- the status pill: the time and the Control Centre button --------
        var now = this.now;
        var hours = now.getHours(), minutes = ("0" + now.getMinutes()).slice(-2);
        var timeText = this.clock24 ? ("0" + hours).slice(-2) + ":" + minutes :
          (hours % 12 === 0 ? 12 : hours % 12) + ":" + minutes;
        var ampm = this.clock24 ? "" : (hours >= 12 ? "PM" : "AM");
        var clockParts = [h("span", { attrs: { "data-time": "true" }, style: { fontSize: S(28), fontWeight: "600", color: "#f5f5f7" } }, [timeText])];
        if (ampm) clockParts.push(h("span", { attrs: { "data-ampm": "true" }, style: { fontSize: S(28), fontWeight: "600",
          color: "#f5f5f7", marginLeft: S(5) } }, [ampm]));
        var timeW = (this.clock24 ? 82 : hours % 12 === 0 || hours % 12 > 9 ? 136 : 120);
        var pillW = 26 + timeW + 20 + PILL.button + 8;
        var barOn = this.focusKey === "bar";
        layers.push(el("clock", { "data-clock": "true" }, box(DOCK.x + DOCK.w - pillW, PILL.y, pillW, PILL.h, {
          zIndex: "3", borderRadius: PILL.h / 2 * scale + "px", backgroundColor: "rgba(52,51,52,0.72)",
          opacity: ccOn || (home && shelfOn) ? "1" : "0", transition: T.fade
        }), [
          el("time", null, box(26, 0, timeW, PILL.h, { lineHeight: PILL.h, textAlign: "center", whiteSpace: "nowrap" }), clockParts),
          el("button", { role: "button", "aria-label": "Control Centre", "data-cc-button": ccOn ? "open" : "closed", tabindex: barOn ? "0" : "-1" },
            box(pillW - PILL.button - 8, (PILL.h - PILL.button) / 2, PILL.button, PILL.button, {
              borderRadius: PILL.button / 2 * scale + "px",
              backgroundColor: barOn ? "rgba(255,255,255,0.96)" : ccOn ? "rgba(12,11,11,0.86)" : "rgba(12,11,11,0)",
              transform: "scale(" + (barOn ? 1.14 : 1) + ")", transition: T.tint
            }), [el("icon", null, box(9, 9, PILL.button - 18, PILL.button - 18, {
              backgroundImage: cssUrl(glassArt("switches-" + (barOn ? "dark" : "light"))), backgroundSize: "100% 100%"
            }))])
        ]));

        // ---- Settings and the key pad ----------------------------------------
        // A glass row or key: white with the focus, and a little larger.
        function control(key, id, label, x, y, w, hgt, grow, colors, attrs, children) {
          var on = vm.focusKey === id;
          var a = { role: "button", "aria-label": label, tabindex: on ? "0" : "-1" };
          if (attrs) Object.keys(attrs).forEach(function (n) { a[n] = attrs[n]; });
          return el(key, a, box(x, y, w, hgt, {
            zIndex: on ? "2" : "1", borderRadius: (colors.radius || Math.min(hgt / 2, 34)) * scale + "px", overflow: "hidden",
            backgroundColor: on ? "rgba(255,255,255,0.96)" : colors.chip,
            transform: "scale(" + (on ? grow : 1) + ")", transition: T.tint
          }), children(on ? glass.onInk : colors.ink, on ? glass.onSub : colors.sub));
        }
        // Over the top row, its blurred picture; over the lower rows, none.
        var blurNow = shelfOn ? blurOf(current) : "";
        function blurred(key, tone, base) {
          return [
            el(key + ":blur", null, full({ backgroundColor: base, backgroundImage: blurNow ? cssUrl(blurNow) : "none",
              backgroundSize: "100% 100%" })),
            el(key + ":tone", null, full({ backgroundColor: tone }))
          ];
        }
        var inList = this.pane === "settings", inPad = this.pane === "tmdb";
        {
          // The two panes share a place; the one not on show is out of the way.
          var rows = this.settingsItems(), at = rows[this.listIndex] || rows[0];
          var gear = packArt("door:settings", "tile");
          var list = [
            line("head", 360, 84, 1200, 52, "Settings", th.ink, 700, { textAlign: "center" }),
            el("gear", null, box(210, 262, 560, 336, {
              borderRadius: 560 * ICON_RADIUS * scale + "px", backgroundColor: "#565b68",
              backgroundImage: gear ? cssUrl(gear) : "linear-gradient(160deg, #565b68 0%, #1b1d24 100%)", backgroundSize: "100% 100%",
              boxShadow: "0 " + S(20) + " " + S(50) + " rgba(0,0,0,0.30)"
            }))
          ];
          var facts = at.id === "about" ? (this.about ? this.aboutFacts() : ["tvOS-style Top Shelf", "Press OK for the details."]) : [at.hint];
          facts.forEach(function (fact, i) {
            var small = facts.length > 2;
            list.push(el("fact:" + i, null, box(140, 640 + i * (small ? 50 : 36), 700, null, {
              fontSize: small ? 19 : 24, lineHeight: small ? 25 : 32, color: th.sub, textAlign: "center", fontWeight: "500"
            }), [fact]));
          });
          rows.forEach(function (item, index) {
            var value = vm.settingValue(item);
            list.push(control("row:" + item.id, "list:" + index, item.label, LIST.x, LIST.y + index * LIST.pitch, LIST.w, LIST.h, 1.035, th, null,
              function (ink, sub) {
                return [
                  line("label", 34, (LIST.h - 34) / 2, LIST.w - 330, 27, item.label, ink, 600, { transition: T.ink }),
                  line("value", LIST.w - 334, (LIST.h - 30) / 2, 300, 24, value || (item.id === "tv-settings" ? "\u203a" : ""), sub, 500,
                    { textAlign: "right", transition: T.ink })
                ];
              }));
          });
          var typed = this.padText.replace(/(.{4})(?=.)/g, "$1 ");
          var pad = [
            line("head", 360, 84, 1200, 52, "Live Artwork", th.ink, 700, { textAlign: "center" })
          ];
          ["Shows what is popular in each app, full screen.",
            "1.  Make a free account at themoviedb.org",
            "2.  There, open Settings, then API, and ask for a key",
            "3.  Enter the \u201cAPI Key\u201d here: 32 characters, 0\u20139 and a\u2013f",
            "The number buttons of the remote work too."].forEach(function (words, i) {
            pad.push(line("how:" + i, 480, 176 + i * 38, 1000, 25, words, i === 0 || i === 4 ? th.sub : th.ink, 500));
          });
          pad.push(el("field", { "data-key-field": "true" }, box(480, 392, 960, 80, {
            borderRadius: 24 * scale + "px", backgroundColor: th.chip, textAlign: "center", whiteSpace: "nowrap",
            fontSize: 33, lineHeight: 80, fontWeight: "600", color: typed ? th.ink : th.sub
          }), [typed || (KEY_LENGTH + " characters")]));
          pad.push(line("note", 480, 490, 960, 23, this.padNote || (this.padText.length ? this.padText.length + " of " + KEY_LENGTH : ""),
            th.sub, 500, { textAlign: "center" }));
          this.padItems().forEach(function (item, i) {
            var chars = PAD_CHARS.length, isKey = i < chars;
            var w = isKey ? 106 : 226, hgt = isKey ? 86 : 78;
            var x = isKey ? 480 + (i % PAD_COLS) * 122 : 480 + (i - chars) * 244;
            var y = isKey ? 548 + Math.floor(i / PAD_COLS) * 102 : 766;
            pad.push(control("pad:" + (item.ch || item.id), "pad:" + i, item.label, x, y, w, hgt, 1.10, th, null, function (ink) {
              return [line("label", 0, (hgt - 40) / 2, w, isKey ? 32 : 26, item.label, ink, 600, { textAlign: "center", transition: T.ink, lineHeight: 40 })];
            }));
          });
          pad.push(line("credit", 360, 960, 1200, 20, TMDB_NOTE, th.sub, 500, { textAlign: "center" }));
          layers.push(el("settings", { "data-pane": this.pane }, full({
            zIndex: "1", overflow: "hidden", opacity: inList || inPad ? "1" : "0", transition: T.panel
          }), blurred("pane", th.pane, th.base).concat([
            el("list", { "data-settings-list": "true" }, full({ opacity: inList ? "1" : "0", transition: T.panel,
              transform: "translateX(" + S(inPad ? -60 : 0) + ")" }), list),
            el("pad", { "data-key-pad": "true" }, full({ opacity: inPad ? "1" : "0", transition: T.panel,
              transform: "translateX(" + S(inPad ? 0 : 60) + ")" }), pad)
          ])));
        }

        // ---- the Control Centre ---------------------------------------------
        // A frosted sheet under the pill. The screen behind stays as it is.
        var ccList = this.ccItems(), main = this.ccPage === "main";
        var inner = CC.w - CC.pad * 2, step = CC.unit + CC.gap, rowStep = CC.rowH + CC.rowGap;
        var firstRow = main ? 0 : Math.max(0, Math.min(this.ccIndex - CC.rows + 1, ccList.length - CC.rows));
        var shownRows = Math.max(1, Math.min(ccList.length, CC.rows));
        var sheetH = main ? CC.pad * 2 + step * 4 - CC.gap : CC.pad * 2 + CC.head + shownRows * rowStep - CC.rowGap;
        var cc = [
          el("frost", null, box(0, 0, CC.w, sheetH, {
            borderRadius: 42 * scale + "px", backgroundColor: blurNow ? "#2b2a2b" : "#56565c", backgroundImage: blurNow ? cssUrl(blurNow) : "none",
            backgroundSize: S(1920) + " " + S(1080), backgroundPosition: S(-CC.x) + " " + S(-CC.y), backgroundRepeat: "no-repeat"
          })),
          el("sheet", null, box(0, 0, CC.w - 2, sheetH - 2, {
            borderRadius: 42 * scale + "px", backgroundColor: blurNow ? "rgba(88,86,86,0.66)" : "rgba(88,86,86,0.20)",
            border: S(1) + " solid rgba(255,255,255,0.14)"
          }))
        ];
        function icon(key, name, ink, x, y, size) {
          return el(key, { "data-icon": name }, box(x, y, size, size, {
            backgroundImage: cssUrl(glassArt(name + "-" + ink)), backgroundSize: "100% 100%"
          }));
        }
        if (main) {
          ccList.forEach(function (it, i) {
            var w = it.at[2] * step - CC.gap, hgt = it.at[3] * step - CC.gap;
            var on = vm.focusKey === "cc:" + i, tone = it.blue ? "blue" : on ? "dark" : "light";
            cc.push(control("do:" + it.id, "cc:" + i, it.label, CC.pad + it.at[0] * step, CC.pad + it.at[1] * step, w, hgt, 1.05, glass,
              { "data-cc": it.id }, function (ink, sub) {
                if (it.at[3] === 2) return [icon("icon", it.icon, tone, (w - 112) / 2, 36, 112),
                  line("label", 0, hgt - 58, w, 23, it.label, ink, 500, { textAlign: "center", transition: T.ink })];
                if (it.at[2] === 1) return [icon("icon", it.icon, tone, (w - 50) / 2, (hgt - 50) / 2, 50)];
                return [
                  icon("icon", it.icon, tone, 20, (hgt - 46) / 2, 46),
                  line("label", 80, hgt / 2 - 28, w - 90, 21, it.label, ink, 500, { transition: T.ink }),
                  line("note", 80, hgt / 2, w - 90, 20, it.note, sub, 500, { transition: T.ink })
                ];
              }));
          });
        } else {
          cc.push(line("head", 0, CC.pad + 4, CC.w, 25, this.ccPage === "inputs" ? "Input" : "Sleep Timer", glass.ink, 600, { textAlign: "center" }));
          if (!this.ccDirect) cc.push(icon("back", "back", "light", CC.pad + 4, CC.pad + 4, 32));
          if (!ccList.length) cc.push(line("none", 0, CC.pad + CC.head + 20, CC.w, 21, "The TV reports no inputs", glass.sub, 500, { textAlign: "center" }));
          ccList.slice(firstRow, firstRow + CC.rows).forEach(function (it, n) {
            var i = firstRow + n, on = vm.focusKey === "cc:" + i, isInput = it.kind === "input";
            cc.push(control(it.id, "cc:" + i, it.label, CC.pad, CC.pad + CC.head + n * rowStep, inner, CC.rowH, 1.04, glass,
              isInput ? { "data-cc-input": String(it.input.sourceId) } : { "data-cc": it.id }, function (ink, sub) {
                var x = isInput ? 82 : 26;
                return (isInput ? [el("art", null, box(18, (CC.rowH - 48) / 2, 48, 48, {
                  backgroundImage: cssUrl(vm.inputArt(it.input)), backgroundSize: "contain", backgroundPosition: "center", backgroundRepeat: "no-repeat"
                }))] : []).concat([
                  line("label", x, (CC.rowH - 28) / 2, inner - x - 110, 22, it.label, ink, 500, { transition: T.ink }),
                  line("note", inner - 124, (CC.rowH - 25) / 2, 100, 20, it.note || "", it.note === "Live" ? "#30b455" : sub, 500, { textAlign: "right", transition: T.ink })
                ], it.on ? [icon("check", "check", on ? "blue" : "light", inner - 56, (CC.rowH - 32) / 2, 32)] : []);
              }));
          });
        }
        layers.push(el("cc", { "data-control-centre": ccOn ? this.ccPage : "closed" }, box(CC.x, CC.y, CC.w, sheetH, {
          zIndex: "3", opacity: ccOn ? "1" : "0", transform: "translateY(" + S(ccOn ? 0 : -24) + ")", transition: T.panel
        }), cc));

        // ---- the long-press menu -------------------------------------------
        if (this.menu) {
          var menu = this.menu, entries = this.menuItems();
          var mw = 560, mh = 120 + entries.length * 70;
          var mx = (1920 - mw) / 2, my = (1080 - mh) / 2;
          var menuChildren = [line("head", 36, 30, mw - 72, 28, menu.name, th.ink, 700, { textAlign: "center" })];
          entries.forEach(function (entry, index) {
            var on = index === menu.index;
            menuChildren.push(el("entry:" + index, { role: "button", "aria-label": entry }, box(24, 88 + index * 70, mw - 48, 58, {
              borderRadius: 29 * scale + "px", backgroundColor: on ? "rgba(255,255,255,0.96)" : light ? "rgba(0,0,0,0.07)" : th.chip
            }), [line("label", 24, 14, mw - 96, 23, entry, on ? glass.onInk : th.ink, 600, { textAlign: "center" })]));
          });
          layers.push(el("menu-dim", null, full({ zIndex: "4", backgroundColor: "rgba(3,4,7,0.62)" })));
          layers.push(el("menu", { "data-app-menu": "true" }, box(mx, my, mw, mh, {
            zIndex: "5", borderRadius: 40 * scale + "px", overflow: "hidden", backgroundColor: th.panel,
            boxShadow: "0 " + S(26) + " " + S(60) + " rgba(0,0,0,0.5)"
          }), menuChildren));
        }

        // ---- toast -----------------------------------------------------------
        if (this.toast && this.toastUntil > Date.now()) {
          layers.push(el("toast", { "data-toast": "true" }, box(1920 / 2 - 320, 1000, 640, 54, {
            zIndex: "6", borderRadius: 27 * scale + "px", overflow: "hidden", backgroundColor: "rgba(44,46,54,0.97)",
            textAlign: "center", fontSize: 21, lineHeight: 54, fontWeight: "500", color: "#f8fafc", whiteSpace: "nowrap", textOverflow: "ellipsis"
          }), [this.toast]));
        }

        return h("div", {
          attrs: { id: "alvidaa-tvos-topshelf", "aria-label": "Top Shelf Home", "data-surface": light ? "light" : "dark", "data-live": String(this.liveRev) },
          style: {
            position: "absolute", left: "0", top: "0", width: "100%", height: "100%",
            overflow: "hidden", backgroundColor: th.base, color: "#f8fafc", fontFamily: FONT
          }
        }, layers);
      }
    };
  }

  root.AlvidaaNativeHome = create;
  root.AlvidaaNativeComponent = create;
}(typeof self !== "undefined" ? self : this));
