/* tvos native Home: an Apple tvOS-shaped launcher for VIDAA.
 *
 * The stock VIDAA Home on this build is a content carousel with a single row
 * of recommendation tiles and no menu of its own: the source list lives in a
 * separate system page and the app list is one swipe away. The tvOS Home is
 * the opposite - a deliberate, small set of destinations with the app row as
 * the primary surface and the inputs as a quiet line underneath it.
 *
 * This is lane 3 (a native Home variant), like native-alvidaa.js: it replaces
 * one component of the vendor launcher bundle, keeps the vendor shell, the
 * vendor remote handling and the vendor TV Settings, and talks to the vendor
 * SDK through the shared adapter native-platform.js.
 *
 * Layout, 1920x1080 base (every coordinate scales with the viewport):
 *   - top left:  network indicator - a pill with a link state the owner can
 *                read at a glance, plus the transport type and the address
 *   - top right: the date, and the clock just below it - both read from the
 *                vendor SDK's own clock
 *   - upper:     the hero - the focused app, in large type
 *   - a gap:     the empty band between the two halves of the screen
 *   - lower:     the app band (primary) - wide plates in a grid, the band
 *                moving DOWN to reach the apps that do not fit on one line
 *   - bottom:    the input line - one chip per source with its live state
 *
 * There is no top menu bar. The owner rejected it (2026-12-09): the two
 * destinations it held are doors at the end of the app band instead - All
 * Apps and Settings - the way the alvidaa Home ends its own row.
 *
 * Remote keys, mapped against this build's own key map (measured on the
 * device: HOME 36, LAUNCHER 547, SOURCE 505, KEYPAD_INPUT 610, ALLAPP 615,
 * MENU_SRC 409, INFO 410, ENTER 13, BACK 8, arrows 37-40):
 *   - consumed here: arrows, ENTER, BACK, ALLAPP, MENU_SRC, INFO, SOURCE
 *   - deliberately NOT consumed: HOME, LAUNCHER, KEYPAD_INPUT (the vendor
 *     owns those; the Home is re-opened with the input area focused through
 *     the route, not by swallowing the key), and every transport key
 *     (volume, channel, mute, power, colour, playback, picture, sound).
 *   - MENU_SRC opens the UI settings pane, SOURCE opens the input manager.
 *
 * No canvas, no iframe, no SVG, no global CSS, no XHR. Every icon paints via
 * a vendor-local path or a build-time PNG data URI.
 */
(function (root) {
  "use strict";
  // The app band: the primary surface, and now a band at the bottom of the
  // screen. The owner asked for this shape (2026-12-09): the icons wide
  // instead of square, the gap between them half of what it was (75 -> 38),
  // and no sideways slide - the band moves DOWN to reach the apps that do
  // not fit on one line.
  var PLATE_W = 320, PLATE_H = 150, PLATE_GAP = 38, PLATE_ROW_GAP = 30;
  var PLATE_X = 84, PLATE_Y = 900, BAND_PIN = 7;
  // The band window covers the WHOLE screen. A line that is leaving the slot
  // rises over the background and dissolves there, instead of being cut in
  // half by a hard edge (the owner, 2026-12-09: "the apps move up and then
  // get cropped by the hero section - i want them to keep moving up and come
  // over the background, like a real tvOS").
  var BAND_VIEW_TOP = 0, BAND_VIEW_H = 1080;
  // The input line: one quiet chip per source, the last line of the column.
  // The chip carries the port's icon at the size the app plates use (110),
  // so the input line reads like the band above it (owner, 2026-12-11:
  // "increase the inputs icons size to the same as the apps icons size").
  // The chip grew with the icon: 72 was the old height, and the line sits
  // at y=941 on the screen when the band is panned to it, so 128 is the
  // tallest that still fits above the bottom edge.
  var CHIP_W = 330, CHIP_H = 128, CHIP_GAP = 20, CHIP_X = 112;
  var CHIP_ICON = 110, CHIP_ICON_X = 14, CHIP_ICON_Y = 9, CHIP_TEXT_X = 144;
  // The input manager: a horizontal shelf of big tiles, the way the app
  // drawer reads (the owner asked for it, 2026-12-09). The shelf scrolls
  // sideways only when the TV reports more inputs than fit.
  var IN_TILE = 156, IN_GAP = 34, IN_PAD = 120, IN_TOP = 392;
  // The ports the input list keeps: every HDMI input the TV reports and
  // the AV/SV port. Everything else the TV reports is dropped - the tuner,
  // the media and music share entries, and the two casting entries (owner,
  // 2026-12-11). The casting entries come back when the cast switch on
  // the TV says so.
  // The list is a RULE, not a fixed table: a TV with four HDMI ports
  // reports HDMI4, and a fixed table drops it (audit finding 5).
  function keptPort(id) {
    return /^hdmi[0-9]+$/.test(id) || id === "avs";
  }
  // The cast switch: a flag file the root lane writes, read through the
  // engine's own file API. The API takes a file name and a root NUMBER,
  // and the name is relative to that root: root 8 is /var (the vendor's
  // own SDK reads /var/tvservice/... as root 8), so the file is
  // "local/alvidaa_cast.flags". The other candidates are the same file
  // seen from the other roots, tried in turn.
  var CAST_FLAGS_FILE = "alvidaa_cast.flags";
  var CAST_CANDIDATES = [
    [8, "local/" + CAST_FLAGS_FILE],
    [3, CAST_FLAGS_FILE],
    [8, CAST_FLAGS_FILE]
  ];
  // The All Apps drawer: a grid of square plates over a dimmed Home. Six
  // columns of a bigger cell than the band - the drawer is where the app
  // ICONS read, so a bigger icon is the whole point of it.
  var GRID_CELL = 156, GRID_GAP = 34, GRID_COLS = 6, GRID_ROWS = 3;
  var GRID_TOP = 250, GRID_LABEL_H = 30, GRID_ICON = 122;
  // The row is built so a WHOLE row always fits: the plate, the room its
  // focused state grows into, the name, and the gap under it. The window is
  // a whole number of rows, so a row is never cut in half.
  var GRID_GROW = 16, GRID_ROW_GAP = 26, GRID_PAD_TOP = 4;
  // The long press. The stock Home opens an app's own menu when the OK
  // button is HELD on it - uninstall, re-arrange - and the owner asked for
  // that back (2026-12-09). The stock Home does it the SDK's way: the
  // `v-long-press:1300.ENTER` directive, a HOLD TIMER of 1.3 seconds on
  // the key-down, with the tap handled on the key-UP by `v-press`. The
  // engine's own `repeat` flag is NOT what the stock Home uses - on this
  // firmware the flag arrives as a number, and the repeats come far too
  // fast to be a hold - so the hold is a timer, exactly as the vendor
  // does it, and the same 1300 ms.
  var HOLD_MS = 1300;
  // What a thrown value says. The vendor's native modules can throw a
  // null or an undefined, and reading .message off that throws again -
  // inside the catch, where nobody is looking (audit finding 2).
  function messageOf(error) {
    if (error && error.message) return String(error.message);
    if (error === null || error === undefined) return "the TV answered with nothing";
    return String(error);
  }
  // Is this key-down the engine repeating a key that is already down? The
  // value arrives as a NUMBER on the 2024+ build, so a strict `=== true`
  // misses it. A repeat is part of the hold that is already running: it
  // must not start a second one.
  function isRepeat(event) {
    if (!event) return false;
    var r = event.repeat;
    if (r === true || r === 1) return true;
    if (typeof r === "string") return r === "1" || r === "true";
    return false;
  }
  // The vertical rhythm, 1920x1080. Every band hangs off the one above it, so
  // the Home breathes instead of crowding the top of the screen. Measured on
  // the device (2026-12-08): the first cut packed the hero, the APPS label and
  // the app row into the top half and left the bottom third empty.
  var RHYTHM = {
    netY: 44,          // the network pill
    dateY: 30,         // the date, on top (the owner asked for it, 2026-12-09)
    clockY: 62         // the clock, just below the date
  };
  // The order the owner asked for (2026-12-09): the apps that get used
  // every day come first, in exactly this order, and everything else follows
  // them by name. The HDMI quick tile sits in front of all of them.
  var PINNED_APPS = [
    { key: "youtube", pattern: /youtube/i },
    { key: "hotstar", pattern: /hotstar/i },
    { key: "netflix", pattern: /netflix/i },
    { key: "prime", pattern: /prime\s*video/i },
    { key: "sony liv", pattern: /sony\s*liv/i },
    { key: "media", pattern: /^media$/i },
    { key: "tv browser", pattern: /tv\s*browser/i }
  ];
  var SETTINGS_ITEMS = [
    { id: "tv-settings", label: "TV Settings", hint: "The vendor settings page" },
    { id: "network", label: "Network", hint: "Connection state and address" },
    { id: "refresh", label: "Refresh apps & inputs", hint: "Read the TV again" },
    { id: "wallpaper", label: "Wallpaper", hint: "The backdrop behind this Home" },
    { id: "about", label: "About", hint: "What this Home is" }
  ];

  function create(sdk) {
    var keys = (sdk && sdk.key && sdk.key.KEYMAP) || {};

    function text(value) { return typeof value === "string" ? value.trim() : ""; }
    function keyOf(name) {
      var code = keys[name];
      return typeof code === "number" ? code : null;
    }
    // The brand colour of a name, memoised. The table is static, but the
    // render asks for a colour once per plate per frame, and each ask ran
    // eleven regexes over the name.
    var BRAND_CACHE = Object.create(null);
    function brand(name) {
      var s = String(name || "").toLowerCase();
      if (BRAND_CACHE[s] !== undefined) return BRAND_CACHE[s];
      var colour = "#2b3a4f";
      if (/netflix/.test(s)) colour = "#b20710";
      else if (/youtube/.test(s)) colour = "#c4302b";
      else if (/prime|amazon/.test(s)) colour = "#17689c";
      else if (/disney/.test(s)) colour = "#113ccf";
      else if (/spotify/.test(s)) colour = "#1db954";
      else if (/plex/.test(s)) colour = "#e5a00d";
      else if (/apple\s*tv/.test(s)) colour = "#1d1d1f";
      else if (/max\b|hbo/.test(s)) colour = "#5b2c8d";
      else if (/paramount/.test(s)) colour = "#0064ff";
      else if (/tv\s*channels|live\s*tv/.test(s)) colour = "#0ea5e9";
      BRAND_CACHE[s] = colour;
      return colour;
    }
    function hue(value) {
      var h = 0, s = String(value || "");
      for (var i = 0; i < s.length; i++) h = (h * 31 + s.charCodeAt(i)) % 360;
      return h;
    }
    // The colour of an app with no icon of its own: the brand colour when
    // the name is a brand we know, a stable hash of the name when it is
    // not. Memoised for the same reason as the brand colour.
    var FALLBACK_CACHE = Object.create(null);
    function fallbackColour(name) {
      var s = String(name || "");
      if (FALLBACK_CACHE[s] !== undefined) return FALLBACK_CACHE[s];
      var known = brand(s);
      var colour = known === "#2b3a4f" ? "hsl(" + hue(s) + ", 42%, 36%)" : known;
      FALLBACK_CACHE[s] = colour;
      return colour;
    }
    // The brand colour as a translucent halo, the way the alvidaa Home lights
    // the focused tile.
    function brandGlow(name, alpha) {
      var c = brand(name);
      var a = alpha != null ? alpha : 0.16;
      if (c && c.charAt(0) === "#" && c.length === 7) {
        var r = parseInt(c.slice(1, 3), 16);
        var g = parseInt(c.slice(3, 5), 16);
        var b = parseInt(c.slice(5, 7), 16);
        return "rgba(" + r + "," + g + "," + b + "," + a + ")";
      }
      return "rgba(56,189,248," + a + ")";
    }
    // The vendor icon allowlist: the store icon cache, an absolute local path
    // and the vendor's own icon host. Nothing else is fetched.
    function iconUrl(value) {
      if (typeof value !== "string" || !value) return "";
      if (/^var\/local\/storeAppIcon\//i.test(value)) {
        return "file:///hisenseUI/" + value.replace(/^var\//, "var/");
      }
      if (/^file:\/\/\//i.test(value)) return value;
      if (/^\/(?!\/)/.test(value)) return value;
      if (/^data:image\/(png|jpeg|webp);base64,[A-Za-z0-9+/=]+$/i.test(value)) return value;
      if (/^https:\/\/([a-z0-9-]+\.)*vidaahub\.com\//i.test(value)) return value;
      return "";
    }
    function signalOf(input) {
      if (!input || typeof input !== "object") return false;
      function flag(v) { return v === 1 || v === "1" || v === true || v === "true"; }
      return flag(input.hasSignal) || flag(input.isSignal) ||
        flag(input.has_signal) || flag(input.is_signal) || flag(input.signal);
    }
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
    // The cast switch. The casting entries (AirPlay, screen sharing) are
    // out of this build, and the TV can put them back: a flag file the
    // root lane writes, read here through the engine's own file API
    // (hisense.file reads a file by name and root; root 8 is /var/local).
    // The API is a native binding, so it is probed and every failure is
    // swallowed: a TV without it keeps the casting entries out, which is
    // the safe default. The read is cached - the file is read on a
    // change, not on every frame.
    var castCache = { at: 0, sig: "", api: false, raw: "", src: "", flags: { airplay: false, screencast: false } };

    function readCastFlags() {
      var now = Date.now();
      if (now - castCache.at < 3000) return castCache;
      castCache.at = now;
      var api = false, raw = "", src = "";
      try {
        if (typeof hisense !== "undefined" && hisense.file && typeof hisense.file.read === "function") {
          api = true;
          for (var i = 0; i < CAST_CANDIDATES.length; i++) {
            var root = CAST_CANDIDATES[i][0], name = CAST_CANDIDATES[i][1];
            var value = hisense.file.read(name, root);
            if (value === null || value === undefined || value === "") continue;
            raw = String(value);
            src = root + ":" + name;
            break;
          }
        }
      } catch (_) { raw = ""; }
      var airplay = /^\s*airplay\s*=\s*1\s*$/im.test(raw);
      var screencast = /^\s*screencast\s*=\s*1\s*$/im.test(raw);
      var sig = (api ? "1" : "0") + (airplay ? "a" : "-") + (screencast ? "s" : "-") + src;
      if (sig !== castCache.sig) {
        castCache.sig = sig;
        castCache.api = api;
        castCache.raw = raw;
        castCache.src = src;
        castCache.flags.airplay = airplay;
        castCache.flags.screencast = screencast;
      }
      return castCache;
    }
    // The clock. The engine's own Date follows the TV's SYSTEM zone - the
    // zone the hardening loop detects from the public IP - and that is the
    // wall clock the owner expects. Measured on this unit (2026-12-10):
    // the engine read 12:14 with an offset of -330, which is the system's
    // IST.
    //
    // The vendor SDK's datetime service does NOT follow the system zone: it
    // answers with the TV's MARKET zone (Myanmar, +06:30 on this set)
    // stamped as if it were UTC, so its UTC fields read 13:14 when the wall
    // clock was 12:14. Reading those fields as the wall time is what put
    // the Home's clock an hour out, so the SDK is no longer the first
    // source - it stays only for an engine that cannot make a date at all.
    //
    // The one limit: the engine carries no time zone database of its own,
    // so in a market with daylight saving it follows the system's zone
    // without the summer hour. That is the engine's limit, not this one -
    // and the SDK's answer cannot fix it either, because the SDK's zone is
    // the market's, not the system's.
    function localNow() {
      var engine = new Date();
      if (!isNaN(engine.getTime())) return engine;
      try {
        var datetime = sdk && sdk.datetime;
        var local = datetime && typeof datetime.getLocalDate === "function"
          ? datetime.getLocalDate(engine) : null;
        if (local && !isNaN(local.getTime())) {
          return new Date(local.getUTCFullYear(), local.getUTCMonth(), local.getUTCDate(),
            local.getUTCHours(), local.getUTCMinutes(), local.getUTCSeconds());
        }
      } catch (_) { /* keep the engine's time */ }
      return engine;
    }

    // The CSS url() wrapper for a data URI, memoised. The device art is a
    // 30KB base64 string per tile and the wallpaper a 100KB one: building
    // that string again on every render was the single biggest cost in this
    // component, because the engine rebuilds the whole tree on every frame
    // and a pan is forty frames a second.
    var CSS_CACHE = {};
    function cssUrl(uri) {
      if (!uri) return "none";
      var cached = CSS_CACHE[uri];
      if (cached !== undefined) return cached;
      var built = 'url("' + uri + '")';
      CSS_CACHE[uri] = built;
      return built;
    }

    // The device-art rules, compiled once. They used to be compiled per
    // input per render - nine inputs, seven candidate names each, twelve
    // rules each - which was hundreds of RegExp objects per frame.
    var ART_RULES = null;
    function artRules() {
      if (ART_RULES) return ART_RULES;
      ART_RULES = [];
      var table = root.AlvidaaNativeDeviceArt;
      var rules = (table && table.pngRules) || [];
      for (var i = 0; i < rules.length; i++) {
        try { ART_RULES.push([new RegExp(rules[i][0], "i"), rules[i][1]]); }
        catch (_) { /* a rule this engine cannot compile is skipped */ }
      }
      return ART_RULES;
    }

    // The checked data URI per art asset. The check is a regex over the whole
    // 30KB base64 string, so it is done once per asset, not once per render.
    var ART_URI = {};

    return {
      name: "Launcher",
      data: function () {
        return {
          apps: [], sources: [],
          pane: "home", zone: "apps",
          rowIndex: 0, appIndex: 0, inputIndex: 0, listIndex: 0,
          now: localNow(), width: (root && root.innerWidth) || 1920,
          // The live pan of the band, in the 1920 base. The focused line
          // sits BAND_PIN below the top of the window, so the line above it
          // slides up and out of the window entirely.
          bandPan: -BAND_PIN,
          // The drawer's own pan: the grid slides down like a page, so the
          // row above leaves as the next row comes up.
          gridPan: 0,
          // Where the drawer's focus sits, in the 1920 base. The focus
          // TRAVELS between the cells: a grid of plates that jumped from
          // cell to cell read as a stutter on a big panel.
          gridSelX: 0, gridSelY: 0,
          // The app's own menu, open under a long press.
          menu: null,
          // The input shelf's pan: the row of input tiles slides sideways.
          inputPan: 0,
          toast: "", toastUntil: 0,
          info: false,
          // The About block in the settings pane.
          about: false,
          net: { state: "unknown", label: "Network", detail: "", source: "none" },
          wallpaper: readPref("tvos_wallpaper", "fjord"),
          prefs: {
            // The owner's own order of the apps, when they arrange them.
            appOrder: readPref("tvos_app_order", [])
          }
        };
      },
      mounted: function () { this.start(); },
      activated: function () { this.start(); this.routeFocus(); },
      deactivated: function () { this.stop(); },
      beforeDestroy: function () { this.stop(); },
      watch: {
        "$route": function () { this.routeFocus(); }
      },
      methods: {
        start: function () {
          if (this._running) return;
          this._running = true;
          var vm = this;
          this._platform = root.AlvidaaNativePlatform(sdk, function (data) {
            vm.apps = vm.filterApps(data.apps || []);
            // The raw list is kept: the cast switch can change while
            // the Home is up, and the list is filtered again from it.
            vm.rawSources = data.sources || [];
            vm.sources = vm.filterInputs(vm.rawSources);
            vm.clamp();
            // The band follows the focus: a shorter app list moves the
            // focused line, and the band has to move with it (audit
            // finding 3).
            vm.snapPan();
            vm.diagnose();
          });
          this._platform.start();
          this._clock = setInterval(function () { vm.tick(); }, 1000);
          this._resize = function () { vm.width = (root && root.innerWidth) || 1920; };
          if (root.addEventListener) root.addEventListener("resize", this._resize);
          this.routeFocus();
          // The key must reach this Home before the vendor's own handlers see
          // it: the vendor shell consumes MENU_SRC and the launcher root
          // consumes SOURCE. So the handler is bound on the window in the
          // capture phase - the first hook in the event path - then on the
          // document, and finally on the body as the fallback the engine has
          // always honoured.
          this._keyDown = function (event) {
            if (!event) return;
            if (sdk.router && sdk.router.isCurrentPathEqualTo &&
                !sdk.router.isCurrentPathEqualTo("/Launcher")) return;
            if (event.__alvidaaHandled) return;
            var code = event.keyCode;
            // The remote auto-repeats a held key. A toggle must not fire
            // twice, so its repeat is swallowed.
            var toggle = code === keyOf("MENU_SRC") || code === keyOf("INFO");
            var now = Date.now();
            if (toggle && vm._toggleKey === code && now - vm._toggleAt < 700) {
              vm.swallow(event);
              return;
            }
            if (toggle) { vm._toggleKey = code; vm._toggleAt = now; }
            // The engine marks a HELD key in two ways: a `repeat` flag on
            // the event, and the same key coming down again while it is
            // still down. The flag alone is not enough on this build -
            // its value is a number, not a boolean - so a second
            // key-down of the button we are already holding counts too.
            var repeat = isRepeat(event);
            if (!repeat && code === keyOf("ENTER") && vm._pressApp) repeat = true;
            if (vm.handleKey(code, repeat)) {
              try { event.__alvidaaHandled = true; } catch (_) { /* a frozen event */ }
              vm.swallow(event);
              vm.announce();
            }
          };
          // The key coming back up. A press that was held opens the app's
          // menu; a press that comes back up straight away is a tap, and
          // the app launches then.
          this._keyUp = function (event) {
            if (!event) return;
            if (event.keyCode !== keyOf("ENTER")) return;
            // The button is back up: a menu that the hold opened can take
            // an OK again.
            vm._menuHeld = false;
            if (!vm._pressApp) return;
            vm.releasePress();
          };
          if (root.addEventListener) root.addEventListener("key-down", this._keyDown, true);
          if (root.addEventListener) root.addEventListener("key-up", this._keyUp, true);
          if (root.document && root.document.addEventListener) {
            root.document.addEventListener("key-down", this._keyDown, true);
            root.document.addEventListener("key-up", this._keyUp, true);
          }
          if (root.document && root.document.body) {
            root.document.body.addEventListener("key-down", this._keyDown);
            root.document.body.addEventListener("key-up", this._keyUp);
          }
          // The first network read must not take the Home down with it.
          try { this.readNetwork(); } catch (_) { /* the pill says unknown */ }
          root.AlvidaaNativeActive = this;
        },
        stop: function () {
          this._running = false;
          this.stopPan();
          this.cancelPress();
          if (this._platform) this._platform.stop();
          clearInterval(this._clock);
          if (root.addEventListener) {
            root.removeEventListener("key-down", this._keyDown, true);
            root.removeEventListener("key-up", this._keyUp, true);
          }
          if (root.document && root.document.removeEventListener) {
            root.document.removeEventListener("key-down", this._keyDown, true);
            root.document.removeEventListener("key-up", this._keyUp, true);
          }
          if (root.document && root.document.body) {
            root.document.body.removeEventListener("key-down", this._keyDown);
            root.document.body.removeEventListener("key-up", this._keyUp);
          }
          if (root.removeEventListener) root.removeEventListener("resize", this._resize);
          if (root.AlvidaaNativeActive === this) root.AlvidaaNativeActive = null;
        },
        // The vendor re-opens the Home with a query that says where the focus
        // belongs. SOURCE and KEYPAD_INPUT land here, so the Home comes back
        // with the input manager up: the owner asked for the input button to
        // pop the source list, not to move a focus ring down a line.
        routeFocus: function () {
          var q = (this.$route && this.$route.query) || {};
          var wantsInputs = q.focusArea === "input" ||
            Number(q.value) === keyOf("SOURCE") || Number(q.value) === keyOf("KEYPAD_INPUT") ||
            q.startLauncherFrom === (sdk.apc && sdk.apc.CMDMETHOD && sdk.apc.CMDMETHOD.KEY_INPUT_START);
          // The query stays on the route, so the manager opens on the change
          // into it - not on every later return to the Home.
          if (wantsInputs && !this._wantsInputs) this.openInputManager();
          this._wantsInputs = wantsInputs;
          if (this.pane !== "input-manager") {
            this.setPane("home");
            this.zone = "apps";
          }
          this.clamp();
        },
        filterApps: function (apps) {
          var list = (apps || []).filter(function (app) {
            if (!app || app.appId == null || !text(app.appName)) return false;
            var id = String(app.appId);
            // The vendor's own home screens are not apps the owner
            // launches from here.
            if (id === "vidaa-home" || id === "206") return false;
            return true;
          });
          return list;
        },
        // The input list: the ports the owner keeps, and the casting
        // entries when the TV's own cast switch has them on. The tuner,
        // the media and music share entries are dropped (owner,
        // 2026-12-11: "only want hdmi and SV port in inputs").
        filterInputs: function (sources) {
          var cast = this.castFlags();
          return (sources || []).filter(function (input) {
            if (!input || input.sourceId == null) return false;
            var id = String(input.sourceId).toLowerCase();
            if (keptPort(id)) return true;
            if (id === "airplay" && cast.airplay) return true;
            if (id === "anyviewcast" && cast.screencast) return true;
            return false;
          });
        },
        // The cast switch, read from the TV. The casting entries are out
        // of this build by default and the root lane can put them back.
        castFlags: function () {
          return readCastFlags().flags;
        },
        // What the TV reports and what the cast switch says, kept in the
        // Home's own store: a support run reads it off the engine's
        // storage file. It is written when it changes, not on a timer.
        diagnose: function () {
          var cache = readCastFlags();
          var state = {
            ports: (this.rawSources || []).map(function (input) {
              return { id: String(input.sourceId), name: this.sourceName(input) };
            }, this),
            kept: (this.sources || []).map(function (input) { return String(input.sourceId); }),
            cast: {
              api: cache.api ? 1 : 0,
              airplay: cache.flags.airplay ? 1 : 0,
              screencast: cache.flags.screencast ? 1 : 0,
              src: cache.src || "",
              raw: cache.raw || ""
            }
          };
          var sig = JSON.stringify(state);
          if (sig === this._diagSig) return;
          this._diagSig = sig;
          writePref("alvidaa_diag", state);
        },
        // Clean display title: the vendor ships "TV Channels\u25b6"; the arrow
        // glyph is decoration, not part of the name, and it collides with the
        // label under the tile (seen on the device, 2026-12-08).
        cleanDisplayName: function (raw) {
          return String(raw || "").replace(/[\u25b6\u25ba\u25b8]+$/g, "").trim() || String(raw || "");
        },
        // The name of an app, memoised: the render asks for it once per
        // plate per frame, and each ask cleaned the raw name again.
        appName: function (app) {
          if (!app) return "App";
          var raw = text(app.appName);
          var cache = this._nameCache || (this._nameCache = Object.create(null));
          if (cache[raw] !== undefined) return cache[raw];
          var name = this.cleanDisplayName(raw) || "App";
          cache[raw] = name;
          return name;
        },
        // The name of an input, memoised: the render asks for it once per
        // chip and once per tile, on every frame.
        sourceName: function (input) {
          if (!input) return "";
          var cache = this._sourceCache || (this._sourceCache = Object.create(null));
          // The memo is keyed by the port, but it keeps the values it was
          // made from: a port that is renamed - a console plugged in later -
          // gets its own name.
          var id = input.sourceId == null ? "" : String(input.sourceId);
          var v0 = input.rename, v1 = input.name, v2 = input.deviceName;
          var entry = cache[id];
          if (entry && entry.v0 === v0 && entry.v1 === v1 && entry.v2 === v2) return entry.name;
          var name = text(v0) || text(v1) || text(v2) || String(input.sourceId);
          // The ports are shown with a space: "HDMI 1", not "HDMI1"
          // (owner, 2026-12-11). Display only - the sourceId stays
          // "HDMI1", because changeSourceTo and quickInput match on it.
          // A name the owner set in the TV's own settings ("PlayStation
          // 5") is left alone: only the vendor's HDMI spelling is fixed.
          var port = /^hdmi\s*([0-9]+)$/i.exec(name);
          if (port) name = "HDMI " + port[1];
          if (/^[A-Z]{2,4}[0-9]{4,}$/.test(name) && sdk.i18n && sdk.i18n.t) {
            try {
              var translated = sdk.i18n.t(name);
              if (translated && translated !== name) name = translated;
            } catch (_) { /* keep the raw name */ }
          }
          cache[id] = { v0: v0, v1: v1, v2: v2, name: name };
          return name;
        },
        // The icon of an app, memoised. This was the most expensive call in
        // the render: five candidates, each checked against four patterns,
        // for every plate on the screen, on every frame.
        appIcon: function (app) {
          if (!app) return "";
          var v0 = app.img, v1 = app.presetImg, v2 = app.icon;
          var v3 = app.appIcon, v4 = app.httpIcon;
          var cache = this._iconCache || (this._iconCache = Object.create(null));
          var id = app.appId == null ? "" : String(app.appId);
          var entry = cache[id];
          if (entry && entry.v0 === v0 && entry.v1 === v1 && entry.v2 === v2 &&
              entry.v3 === v3 && entry.v4 === v4) return entry.url;
          var url = "";
          var candidates = [v0, v1, v2, v3, v4];
          for (var i = 0; i < candidates.length; i++) {
            url = iconUrl(candidates[i]);
            if (url) break;
          }
          cache[id] = { v0: v0, v1: v1, v2: v2, v3: v3, v4: v4, url: url };
          return url;
        },
        // The device render for an input: the same build-time PNG set the
        // alvidaa Home uses, matched against the name the TV reports.
        deviceArtPngMatch: function (name) {
          var table = root.AlvidaaNativeDeviceArt;
          if (!table || !table.pngs || typeof table.pngs !== "object") return "";
          var label = text(name).toLowerCase();
          if (!label) return "";
          var rules = artRules();
          for (var i = 0; i < rules.length; i++) {
            if (rules[i][0].test(label)) return rules[i][1];
          }
          return "";
        },
        inputArt: function (input) {
          var table = root.AlvidaaNativeDeviceArt;
          if (!table || !table.pngs || typeof table.pngs !== "object") return "";
          var candidates = input && typeof input === "object"
            ? [this.sourceName(input), input.deviceName, input.displayname2,
               input.displayname, input.displayName, input.rename, input.name]
            : [""];
          // The match is memoised: it ran twelve patterns over seven names
          // for every chip and every tile, on every frame. The memo keeps
          // the names it was matched from, so a port that is renamed - a
          // console plugged in later - gets its own render.
          var cache = this._artCache || (this._artCache = Object.create(null));
          var id = input && input.sourceId != null ? String(input.sourceId) : "";
          var entry = cache[id];
          if (entry && entry.candidates.length === candidates.length) {
            var same = true;
            for (var c = 0; c < candidates.length; c++) {
              if (entry.candidates[c] !== candidates[c]) { same = false; break; }
            }
            if (same) return entry.uri;
          }
          var asset = "";
          var named = false;
          for (var i = 0; i < candidates.length && !asset; i++) {
            if (text(candidates[i])) named = true;
            asset = this.deviceArtPngMatch(candidates[i]);
          }
          // An input the TV describes with no name at all gets no render:
          // the HDMI fallback would claim a device that may not be there.
          if (!named) { cache[id] = { candidates: candidates, uri: "" }; return ""; }
          if (!asset) asset = table.pngFallback || "";
          var uri = ART_URI[asset];
          if (uri === undefined) {
            uri = asset ? table.pngs[asset] : "";
            if (typeof uri !== "string" ||
                !/^data:image\/(png|jpeg|webp);base64,[A-Za-z0-9+/=]+$/i.test(uri)) uri = "";
            ART_URI[asset] = uri;
          }
          cache[id] = { candidates: candidates, uri: uri };
          return uri;
        },
        liveInputIndex: function () {
          for (var i = 0; i < this.sources.length; i++) {
            if (signalOf(this.sources[i])) return i;
          }
          return 0;
        },
        // The network indicator.
        //
        // Two sources, both the vendor's own: the SDK's network module
        // (a thunk on the module registry) and the model state the stock Home
        // reads for the very same indicator. The module is asked with its own
        // receiver, because its getters are bound to the module. When neither
        // answers, the indicator says "unknown" - it never guesses.
        readNetwork: function () {
          var state = "unknown", address = "", label = "Network", source = "none", problem = "", ssid = "";
          var module = null;
          try {
            var registry = sdk.me || sdk;
            if (registry && typeof registry.network === "function") module = registry.network();
          } catch (error) { problem = messageOf(error); module = null; }
          function valueOf(result) {
            if (result == null) return null;
            var value = (typeof result === "object" && "value" in result) ? result.value : result;
            if (typeof value === "function") {
              try { value = value(); } catch (error) { return null; }
            }
            return value;
          }
          if (module && typeof module.getNetworkAvailableState === "function") {
            try {
              var value = valueOf(module.getNetworkAvailableState.call(module));
              if (value === 1 || value === 0) {
                state = value === 1 ? "online" : "offline";
                source = "sdk.network";
              }
            } catch (error) { problem = problem || messageOf(error); }
          }
          try {
            var modeljs = root.modeljs;
            if (modeljs) {
              if (typeof modeljs.getIntValue === "function") {
                var local = Number(modeljs.getIntValue("kilby.sl2.i32.local.network.available"));
                if (local === 1 || local === 0) {
                  state = local === 1 ? "online" : "offline";
                  source = "modeljs";
                }
              }
              if (typeof modeljs.getStringValue === "function") {
                var ip = modeljs.getStringValue("kilby.sl2.str.network.ip-address");
                if (ip) address = text(String(ip));
                ssid = text(modeljs.getStringValue("kilby.sl2.str.network.ssid"));
              }
            }
          } catch (error) { problem = problem || error.message; }
          if (!address && module && typeof module.getIpAddress === "function") {
            try { address = text(module.getIpAddress.call(module)); } catch (error) { /* keep what we have */ }
          }
          // The transport type follows the address, so it is read last: a
          // named network is Wi-Fi, an address without a name is a wire.
          label = state === "offline" ? "Offline" : (ssid ? "Wi-Fi" : (address ? "Wired" : "Network"));
          // Only a change is written. A new object every second made the
          // engine rebuild the whole tree once a second, for a pill that did
          // not move.
          var current = this.net;
          if (current && current.state === state && current.label === label &&
              current.detail === address && current.source === source &&
              current.problem === problem) return;
          this.net = { state: state, label: label, detail: address, source: source, problem: problem };
        },
        // What the About says, in the pane.
        aboutFacts: function () {
          return [
            "Home: tvos native",
            "Apps: " + this.apps.length + " \u00b7 Inputs: " + this.sources.length,
            "OK to open \u00b7 BACK to go back \u00b7 MENU for this pane"
          ];
        },
        // The facts the Home shows about itself. The settings pane and the
        // info card read the same list, so the two cannot drift apart.
        netFacts: function () {
          var facts = [
            "State: " + this.net.state + " (" + this.net.source + ")",
            "Type: " + this.net.label,
            "Address: " + (this.net.detail || "unknown"),
            "Apps: " + this.apps.length + " \u00b7 Inputs: " + this.sources.length
          ];
          if (this.net.problem) facts.push("Note: " + this.net.problem);
          return facts;
        },
        // Once a second: the clock, and the network now and then. The Home
        // shows minutes, not seconds, so the time is only written when the
        // minute turns over - the tree is not rebuilt sixty times a minute
        // for a clock that has not moved.
        tick: function () {
          // The tick runs straight from a timer, so an exception here
          // would stop the clock, the network poll and the toast for good,
          // with nothing on the screen to say so. The whole body is
          // guarded (audit finding 2).
          try {
            var now = localNow();
            var key = now.getHours() * 60 + now.getMinutes();
            if (key !== this._clockKey) {
              this._clockKey = key;
              this.now = now;
            }
            this._netTick = (this._netTick || 0) + 1;
            if (this._netTick >= 5) {
              this._netTick = 0;
              this.readNetwork();
              // The cast switch is a file on the TV: the root lane can
              // change it while the Home is up, and the casting entries
              // follow it - no restart, no new bundle.
              var before = castCache.sig;
              readCastFlags();
              if (before !== castCache.sig) {
                this.sources = this.filterInputs(this.rawSources || []);
                this.clamp();
                // The band follows the focus (audit finding 3).
                this.snapPan();
                this.diagnose();
              }
            }
            // The toast goes when its time is up. Nothing else would write
            // to the screen, and it would sit there until the next key.
            if (this.toast && this.toastUntil <= Date.now()) this.toast = "";
          } catch (_) { /* one bad answer must not freeze the Home */ }
        },
        clamp: function () {
          var sources = this.sources.length;
          if (this.pane === "settings") {
            this.listIndex = Math.max(0, Math.min(this.listIndex, SETTINGS_ITEMS.length - 1));
          }
          if (this.pane === "home" && this.zone === "apps") {
            this.rowIndex = Math.max(0, Math.min(this.rowIndex, this.rowItems().length - 1));
          }
          if (this.pane === "home" && this.zone === "inputs") {
            this.inputIndex = Math.max(0, Math.min(this.inputIndex, sources - 1));
          }
          if (this.pane === "input-manager") {
            this.inputIndex = Math.max(0, Math.min(this.inputIndex, sources - 1));
          }
          if (this.pane === "apps") {
            this.appIndex = Math.max(0, Math.min(this.appIndex, this.gridItems().length - 1));
          }
        },
        // The apps in the order the owner asked for: the pinned ones
        // first, in their own order, then everything else by name.
        orderedApps: function () {
          // The order is computed once per app list, not once per call: the
          // render asks for it a dozen times a frame, and each ask used to
          // sort the whole list again.
          if (this._orderedApps && this._orderedFor === this.apps) return this._orderedApps;
          var self = this;
          var apps = this.apps.slice();
          var pinned = [];
          var rest = [];
          for (var i = 0; i < PINNED_APPS.length; i++) {
            pinned.push([]);
          }
          apps.forEach(function (app) {
            var name = self.appName(app);
            var placed = false;
            for (var p = 0; p < PINNED_APPS.length; p++) {
              if (PINNED_APPS[p].pattern.test(name)) { pinned[p].push(app); placed = true; break; }
            }
            if (!placed) rest.push(app);
          });
          rest.sort(function (a, b) {
            var x = self.appName(a).toLowerCase();
            var y = self.appName(b).toLowerCase();
            return x < y ? -1 : (x > y ? 1 : 0);
          });
          var ordered = [];
          for (var q = 0; q < pinned.length; q++) ordered = ordered.concat(pinned[q]);
          this._orderedFor = this.apps;
          this._orderedApps = ordered.concat(rest);
          // The owner's own order wins: the apps they moved sit where they
          // put them, and the rest keep the order above.
          var saved = this.prefs && this.prefs.appOrder;
          if (Array.isArray(saved) && saved.length) {
            var rank = {};
            for (var r = 0; r < saved.length; r++) rank[String(saved[r])] = r;
            this._orderedApps = this._orderedApps.slice().sort(function (a, b) {
              var ra = rank[String(a.appId)], rb = rank[String(b.appId)];
              if (ra === undefined && rb === undefined) return 0;
              if (ra === undefined) return 1;
              if (rb === undefined) return -1;
              return ra - rb;
            });
          }
          return this._orderedApps;
        },
        // The order changed: the cached lists are stale.
        invalidateOrder: function () {
          this._orderedApps = null;
          this._orderedFor = null;
          this._rowItems = null;
          this._rowItemsFor = null;
          this._rowItemsSources = null;
          this._gridItems = null;
          this._gridItemsFor = null;
        },
        // The owner's own order of the apps, as a list of app ids. Before
        // the first move it is the order the Home already uses.
        appOrder: function () {
          var saved = this.prefs && this.prefs.appOrder;
          var apps = this.orderedApps();
          var ids = [];
          var known = {};
          var i;
          if (Array.isArray(saved)) {
            for (i = 0; i < saved.length; i++) {
              var id = String(saved[i]);
              if (!known[id]) { known[id] = true; ids.push(id); }
            }
          }
          for (i = 0; i < apps.length; i++) {
            var aid = String(apps[i].appId);
            if (!known[aid]) { known[aid] = true; ids.push(aid); }
          }
          return ids;
        },
        // Move an app one place forward or backward in the owner's order.
        // The order is ours: it lives in this Home's own storage, so it
        // can be put back the way it was.
        moveApp: function (appId, delta) {
          var ids = this.appOrder();
          var at = -1;
          for (var i = 0; i < ids.length; i++) {
            if (ids[i] === String(appId)) at = i;
          }
          if (at < 0) return false;
          var to = at + delta;
          if (to < 0 || to >= ids.length) return false;
          ids.splice(at, 1);
          ids.splice(to, 0, String(appId));
          this.prefs.appOrder = ids;
          writePref("tvos_app_order", ids);
          this.invalidateOrder();
          this.clamp();
          return true;
        },
        // The app band's contents: the quick HDMI tile, then the apps the TV
        // reports in the owner's order, then the two doors that replace the
        // menu bar - All Apps and Settings - the way the alvidaa Home ends
        // its own row.
        rowItems: function () {
          // Same once per list: the band asks for its items on every frame.
          if (this._rowItems && this._rowItemsFor === this.apps &&
              this._rowItemsSources === this.sources) return this._rowItems;
          var items = [];
          var quick = this.quickInput();
          if (quick) items.push({ kind: "input", input: quick, label: this.sourceName(quick) });
          var apps = this.orderedApps();
          for (var i = 0; i < apps.length; i++) {
            // The live TV app does not belong on the band (owner, 2026-12-09);
            // it is still in the All Apps grid.
            if (this.isLiveTvApp(apps[i])) continue;
            items.push({ kind: "app", app: apps[i], label: this.appName(apps[i]) });
          }
          // The All Apps door is gone: the owner does not want it in the
          // band (2026-12-11). The All Apps page itself is still there -
          // the ALLAPP key opens it.
          items.push({ kind: "settings", label: "Settings" });
          this._rowItemsFor = this.apps;
          this._rowItemsSources = this.sources;
          this._rowItems = items;
          return items;
        },
        // The live TV app: the owner does not want it on the Home band.
        isLiveTvApp: function (app) {
          return /tv\s*channels/i.test(this.appName(app));
        },
        // The quick switch to the setup box: the HDMI 1 input, as a tile in
        // the band (the owner asked for it, 2026-12-09).
        quickInput: function () {
          var sources = this.sources || [];
          var i;
          for (i = 0; i < sources.length; i++) {
            if (/^hdmi\s*1$/i.test(String(sources[i].sourceId == null ? "" : sources[i].sourceId))) {
              return sources[i];
            }
          }
          for (i = 0; i < sources.length; i++) {
            if (/^hdmi\s*1$/i.test(this.sourceName(sources[i]))) return sources[i];
          }
          return null;
        },
        // How many wide plates fit on one line of the band at this width.
        bandCols: function () {
          var scale = (this.width || 1920) / 1920;
          var room = (this.width || 1920) - PLATE_X * 2 * scale;
          return Math.max(1, Math.floor((room + PLATE_GAP * scale) / ((PLATE_W + PLATE_GAP) * scale)));
        },
        // The band is a grid: the apps and the two doors, in lines.
        bandRows: function () {
          return Math.max(1, Math.ceil(this.rowItems().length / this.bandCols()));
        },
        // The line the focused item sits on.
        bandRow: function () {
          return Math.floor(this.rowIndex / this.bandCols());
        },
        // The column of lines: the app lines, then the input line at the end.
        columnLines: function () {
          return this.bandRows() + 1;
        },
        // The line the focus is on: an app line, or the input line.
        focusLine: function () {
          return this.zone === "inputs" ? this.bandRows() : this.bandRow();
        },
        // Where the band has to be: the focused line sits in the window and
        // the line above it slides up and OUT of it. The window is one whole
        // line tall, so a line is never cut in half (the owner, 2026-12-09:
        // the band was cropped instead of moving up). The band never slides
        // sideways either.
        bandOffset: function () {
          return this.focusLine() * (PLATE_H + PLATE_ROW_GAP) - BAND_PIN;
        },
        // The pan is driven from here, not by a CSS transition: the engine
        // rebuilds the tree on every render, and a brand new element cannot
        // transition - it would jump from one line to the next instead of
        // sliding like a page.
        panTo: function (target) { this.panProp("bandPan", target); },
        panGrid: function (target) { this.panProp("gridPan", target); },
        panShelf: function (target) { this.panProp("inputPan", target); },
        // One pan, two surfaces: the band and the drawer both slide like a
        // page, and neither of them can use a CSS transition - the engine
        // rebuilds the tree on every render, so a brand new element cannot
        // transition. It would jump from one row to the next.
        panProp: function (prop, target) {
          if (this[prop] === target) return;
          var props = {};
          props[prop] = target;
          // The pans are short: the engine rebuilds the whole tree on
          // every frame of a pan, so a long pan is a long queue of full
          // redraws - and the focus feels slow while it runs (the owner,
          // 2026-12-11: "reduce the animations and effects").
          this.tween(props, 150);
        },
        snapPan: function () {
          this.stopPan();
          this.bandPan = this.bandOffset();
        },
        snapGrid: function () {
          this.stopPan();
          this.gridPan = this.gridOffset();
          var cell = this.gridCell(this.appIndex);
          this.gridSelX = cell.x;
          this.gridSelY = cell.y;
          this._gridSelReady = true;
        },
        stopPan: function () {
          this.stopTween(["bandPan", "gridPan", "inputPan"]);
        },
        // ---- the frame callback -------------------------------------------
        // The engine rebuilds the tree on every render, so a value that
        // moves over time has to be driven by the component: a brand new
        // element cannot carry a CSS transition. The pans used to run on a
        // 25 ms timer - forty steps a second, and the steps fell BETWEEN
        // the display's refreshes, so a pan juddered. The engine's own
        // frame callback puts every step on a refresh; without one, a
        // 16 ms timer is the closest the engine gets.
        scheduleFrame: function (fn) {
          var vm = this;
          if (root && typeof root.requestAnimationFrame === "function") {
            this._frameRaf = true;
            this._frameId = root.requestAnimationFrame(function () {
              vm._frameId = null;
              fn();
            });
            return;
          }
          this._frameRaf = false;
          this._frameId = setTimeout(function () {
            vm._frameId = null;
            fn();
          }, 16);
        },
        cancelFrame: function () {
          if (this._frameId === null || this._frameId === undefined) return;
          if (this._frameRaf && root && typeof root.cancelAnimationFrame === "function") {
            root.cancelAnimationFrame(this._frameId);
          } else {
            clearTimeout(this._frameId);
          }
          this._frameId = null;
          this._framePending = false;
        },
        // One frame callback drives every value that is moving: the band
        // pan, the shelf pan and the drawer's focus slide share it, so a
        // frame never paints twice.
        tween: function (props, span) {
          var keys = Object.keys(props);
          var from = {};
          var i;
          for (i = 0; i < keys.length; i++) from[keys[i]] = this[keys[i]];
          // A value that is already moving keeps its place in the queue:
          // the new target starts from where the old one is now.
          var live = [];
          var tweens = this._tweens || [];
          for (i = 0; i < tweens.length; i++) {
            var clash = false;
            for (var j = 0; j < keys.length; j++) {
              if (Object.prototype.hasOwnProperty.call(tweens[i].props, keys[j])) clash = true;
            }
            if (!clash) live.push(tweens[i]);
          }
          live.push({ props: props, from: from, started: Date.now(), span: span || 240 });
          this._tweens = live;
          this.tweenFrame();
        },
        tweenFrame: function () {
          var vm = this;
          if (this._framePending) return;
          this._framePending = true;
          var step = function () {
            vm._framePending = false;
            var now = Date.now();
            var live = [];
            for (var i = 0; i < vm._tweens.length; i++) {
              var tw = vm._tweens[i];
              var keys = Object.keys(tw.props);
              var t = (now - tw.started) / tw.span;
              if (t >= 1) {
                for (var j = 0; j < keys.length; j++) vm[keys[j]] = tw.props[keys[j]];
              } else {
                // Linear, and that is the point. The panel gives us about
                // eight frames for a scroll (the engine's frame callback is
                // the refresh rate, ~19ms a frame on this set), and an
                // eased curve over eight frames is a jump followed by a
                // crawl - the first frame covers a third of the move and
                // the last one is a pixel. It reads as jitter, not as a
                // scroll (the owner, 2026-12-11). Every frame now moves
                // the same distance.
                var eased = t;
                for (var k = 0; k < keys.length; k++) {
                  vm[keys[k]] = tw.from[keys[k]] + (tw.props[keys[k]] - tw.from[keys[k]]) * eased;
                }
                live.push(tw);
              }
            }
            vm._tweens = live;
            if (live.length) vm.tweenFrame();
          };
          this.scheduleFrame(step);
        },
        stopTween: function (keys) {
          var live = [];
          var tweens = this._tweens || [];
          for (var i = 0; i < tweens.length; i++) {
            var clash = false;
            for (var j = 0; j < keys.length; j++) {
              if (Object.prototype.hasOwnProperty.call(tweens[i].props, keys[j])) clash = true;
            }
            if (!clash) live.push(tweens[i]);
          }
          this._tweens = live;
          if (!live.length) this.cancelFrame();
        },
        // The input shelf: one horizontal row of big tiles. It is laid out
        // once here, so the render and the pan agree on where a tile sits.
        inputPitch: function () { return IN_TILE + IN_GAP; },
        inputLayout: function () {
          var count = this.sources.length;
          var total = count > 0 ? count * this.inputPitch() - IN_GAP : 0;
          var room = 1920 - IN_PAD * 2;
          var maxPan = Math.max(0, total - room);
          // A shelf that fits is centred; one that does not scrolls.
          var base = total <= room ? (1920 - total) / 2 : IN_PAD;
          return { count: count, total: total, room: room, maxPan: maxPan, base: base };
        },
        // Where the shelf has to be: the focused tile is always on screen.
        inputPanTarget: function () {
          var lay = this.inputLayout();
          if (!lay.count) return 0;
          var left = this.inputIndex * this.inputPitch();
          var target = left + IN_TILE - (1920 - IN_PAD);
          if (target > lay.maxPan) target = lay.maxPan;
          if (target < 0) target = 0;
          return target;
        },
        // The drawer's contents: every app the TV reports, in the owner's
        // order - the same order the band uses, so the two surfaces agree.
        gridItems: function () {
          // Same once per list: the drawer asks for its items on every
          // frame, and each ask rebuilt the whole list.
          if (this._gridItems && this._gridItemsFor === this.apps) return this._gridItems;
          var apps = this.orderedApps();
          var items = [];
          for (var i = 0; i < apps.length; i++) {
            items.push({ kind: "app", app: apps[i], label: this.appName(apps[i]) });
          }
          this._gridItemsFor = this.apps;
          this._gridItems = items;
          return items;
        },
        // The row the focused plate sits on.
        gridRow: function () { return Math.floor(this.appIndex / GRID_COLS); },
        // The vertical pitch of one row of plates: the plate, the room its
        // focused state grows into, the name, and the gap under it.
        gridRowPitch: function () {
          return GRID_CELL + GRID_GROW + GRID_LABEL_H + GRID_ROW_GAP;
        },
        // The window is a whole number of rows, so no row is ever cut.
        gridViewHeight: function () {
          return GRID_PAD_TOP + GRID_ROWS * this.gridRowPitch();
        },
        // The first row the drawer shows. The focused row is always on
        // screen; the row above it stays as context, and the window never
        // scrolls past the last page.
        gridFirstRow: function () {
          var rows = Math.max(1, Math.ceil(this.gridItems().length / GRID_COLS));
          var maxRow = Math.max(0, rows - GRID_ROWS);
          var focus = this.gridRow();
          var first = Math.max(0, Math.min(focus - 1, maxRow));
          // The focused row must be inside the window.
          if (focus < first) first = focus;
          if (focus > first + GRID_ROWS - 1) first = focus - GRID_ROWS + 1;
          return Math.max(0, Math.min(first, maxRow));
        },
        // Where the drawer has to be: the row above the focused one slides
        // up out of the way, exactly like the band.
        gridOffset: function () {
          return this.gridFirstRow() * this.gridRowPitch();
        },
        // Where a cell of the drawer sits, in the 1920 base: the top left
        // of the plate, when it is the focused one.
        gridCell: function (index) {
          var col = index % GRID_COLS;
          var row = Math.floor(index / GRID_COLS);
          var gridX = (1920 - (GRID_COLS * GRID_CELL + (GRID_COLS - 1) * GRID_GAP)) / 2;
          return {
            x: gridX + col * (GRID_CELL + GRID_GAP) - GRID_GROW / 2,
            y: GRID_PAD_TOP + row * this.gridRowPitch()
          };
        },
        // The focus TRAVELS between the cells. A grid of sixteen plates
        // that jumped from cell to cell read as a stutter on a big panel
        // (the owner, 2026-12-09: "they are very jittery when we move in
        // app drawer from top to down"), so the focused plate slides.
        slideGridTo: function (index) {
          var cell = this.gridCell(index);
          if (!this._gridSelReady) {
            this.gridSelX = cell.x;
            this.gridSelY = cell.y;
            this._gridSelReady = true;
            return;
          }
          this.tween({ gridSelX: cell.x, gridSelY: cell.y }, 150);
        },
        visibleChips: function () {
          var scale = (this.width || 1920) / 1920;
          var room = (this.width || 1920) - CHIP_X * 2 * scale;
          return Math.max(1, Math.floor((room + CHIP_GAP * scale) / ((CHIP_W + CHIP_GAP) * scale)));
        },
        chipStart: function (visible) {
          var start = this._chipStart || 0;
          if (this.inputIndex < start) start = this.inputIndex;
          if (this.inputIndex >= start + visible) start = this.inputIndex - visible + 1;
          start = Math.max(0, Math.min(start, Math.max(0, this.sources.length - visible)));
          this._chipStart = start;
          return start;
        },
        // ---- the long press -------------------------------------------------
        // The stock Home opens an app's own menu when the OK button is HELD
        // on it - uninstall, re-arrange - and the owner asked for that back
        // (2026-12-09). The engine marks a held key with `repeat`, so the
        // repeat is the long press, and the key-up is a plain tap.
        focusedApp: function () {
          if (this.pane === "apps") {
            var item = this.gridItems()[this.appIndex];
            return item && item.kind === "app" ? item.app : null;
          }
          if (this.pane === "home" && this.zone === "apps") {
            var band = this.rowItems()[this.rowIndex];
            return band && band.kind === "app" ? band.app : null;
          }
          return null;
        },
        openMenu: function (app) {
          if (!app) return;
          this.menu = {
            app: app,
            appId: String(app.appId),
            name: this.appName(app),
            index: 0,
            confirm: false
          };
          // The menu was opened by a HOLD: the OK button is still down and
          // the engine keeps repeating it. On a build that sends no repeat
          // flag, the next key-down looks like a fresh press and picks the
          // first menu item - and for an app that is not in the owner's
          // order that item is "Uninstall" (audit finding 1). So the menu
          // ignores OK until the button comes back up.
          this._menuHeld = true;
        },
        closeMenu: function () { this.menu = null; this._menuHeld = false; },
        // What the menu offers. An app in the middle of the order can move
        // both ways; the first and the last can only move one way.
        menuItems: function () {
          var m = this.menu;
          if (!m) return [];
          if (m.confirm) return ["Uninstall " + m.name, "Keep " + m.name];
          var items = [];
          var ids = this.appOrder();
          var at = -1;
          for (var i = 0; i < ids.length; i++) if (ids[i] === m.appId) at = i;
          if (at > 0) items.push("Move forward");
          if (at >= 0 && at < ids.length - 1) items.push("Move backward");
          items.push("Uninstall");
          // The way back: the owner arranged the apps and wants the
          // order the Home starts with.
          items.push("Reset the order");
          items.push("Cancel");
          return items;
        },
        activateMenu: function () {
          var m = this.menu;
          if (!m) return;
          var items = this.menuItems();
          var label = items[m.index];
          if (m.confirm) {
            if (m.index === 0) this.uninstallApp(m.app, m.name);
            this.closeMenu();
            return;
          }
          if (label === "Move forward") {
            if (this.moveApp(m.appId, -1)) {
              this.say(m.name + " moved forward");
              this.menuFocus("Move forward");
            } else this.say(m.name + " is already first");
          } else if (label === "Move backward") {
            if (this.moveApp(m.appId, 1)) {
              this.say(m.name + " moved backward");
              this.menuFocus("Move backward");
            } else this.say(m.name + " is already last");
          } else if (label === "Uninstall") {
            m.confirm = true;
            m.index = 0;
          } else if (label === "Reset the order") {
            this.prefs.appOrder = [];
            writePref("tvos_app_order", []);
            this.invalidateOrder();
            this.say("The apps are back in the order they came");
            this.closeMenu();
          } else {
            this.closeMenu();
          }
        },
        // Keep the menu on the same action after a move: the item the owner
        // was on may have changed its place in the list.
        menuFocus: function (label) {
          var items = this.menuItems();
          var at = items.indexOf(label);
          if (at < 0) {
            // The action is gone - the app is first or last now - so the
            // other way takes its place.
            var other = label === "Move forward" ? "Move backward" : "Move forward";
            at = items.indexOf(other);
          }
          this.menu.index = at < 0 ? 0 : at;
        },
        // The vendor's own uninstall: the same call the stock Home makes
        // when the owner takes an app away from it. The app service wants
        // the app itself - its id AND its url - so the whole app goes.
        uninstallApp: function (app, name) {
          var vm = this;
          if (!this._platform || typeof this._platform.removeApp !== "function") {
            this.say("This build cannot remove apps");
            return;
          }
          this.run(function () { return vm._platform.removeApp(app); }, "Removing " + name);
          // The service tells the launcher when the list changes; read it
          // again as well, so the app leaves the Home either way.
          if (typeof this._platform.refresh === "function") this._platform.refresh();
        },
        // ---- the press ------------------------------------------------------
        // A press on an app is the stock Home's own: the key-down starts a
        // HOLD timer, the key-up before it ends is a tap and launches the
        // app, and a key-up after it ends is a long press and opens the
        // app's own menu - the way the vendor's v-long-press:1300.ENTER
        // directive does it.
        armPress: function (app) {
          var vm = this;
          this.cancelPress();
          this._pressApp = app;
          this._pressTimer = setTimeout(function () {
            vm._pressTimer = null;
            // The button has been held down: the app's own menu opens,
            // and the key that comes back up must NOT launch it.
            var pending = vm._pressApp;
            vm._pressApp = null;
            if (pending) vm.openMenu(pending);
          }, HOLD_MS);
        },
        cancelPress: function () {
          if (this._pressTimer) { clearTimeout(this._pressTimer); this._pressTimer = null; }
          this._pressApp = null;
        },
        // The key came back up before the hold ended: that is a tap, and
        // the app launches.
        releasePress: function () {
          var app = this._pressApp;
          this.cancelPress();
          if (app) this.launchApp(app);
        },
        // Launch the app the press was on.
        launchApp: function (app) {
          var vm = this;
          if (!app) return;
          this.run(function () { return vm._platform.launchApp(app.appId); });
        },
        select: function () {
          var vm = this;
          if (this.pane === "input-manager") {
            var picked = this.sources[this.inputIndex];
            if (!picked) { this.say("No inputs reported by the TV"); return; }
            this.closeInputManager();
            this.run(function () { return vm._platform.changeSource(picked.sourceId); });
            return;
          }
          if (this.pane === "home" && this.zone === "apps") {
            var item = this.rowItems()[this.rowIndex];
            if (!item) { this.say("No apps reported by the TV"); return; }
            if (item.kind === "settings") {
              this.setPane("settings");
              this.listIndex = 0;
              this.clamp();
              return;
            }
            if (item.kind === "input") {
              this.run(function () { return vm._platform.changeSource(item.input.sourceId); });
              return;
            }
            var app = item.app;
            this.run(function () { return vm._platform.launchApp(app.appId); });
            return;
          }
          if (this.pane === "home" && this.zone === "inputs") {
            var input = this.sources[this.inputIndex];
            if (!input) { this.say("No inputs reported by the TV"); return; }
            this.run(function () { return vm._platform.changeSource(input.sourceId); });
            return;
          }
          if (this.pane === "apps") {
            var gridItem = this.gridItems()[this.appIndex];
            if (!gridItem) { this.say("No apps reported by the TV"); return; }
            this.run(function () { return vm._platform.launchApp(gridItem.app.appId); });
            return;
          }
          if (this.pane === "settings") this.runSetting(SETTINGS_ITEMS[this.listIndex]);
        },
        // The pane changed. The floating card belongs to the Home, and the
        // About block belongs to the settings pane: neither follows the
        // other, so a card can never float over another panel or outlive
        // the pane it was opened from (the owner, 2026-12-09).
        setPane: function (pane) {
          this.pane = pane;
          this.info = false;
          if (pane !== "settings") this.about = false;
        },
        // The UI settings: this Home's own settings pane. The MENU button
        // opens it (the owner asked for it, 2026-12-09).
        openSettings: function () {
          this.setPane("settings");
          this.listIndex = 0;
          this.clamp();
          this.snapPan();
        },
        // The input manager: the source list, over the Home. The SOURCE button
        // opens it (the owner asked for it, 2026-12-09).
        openInputManager: function () {
          this.setPane("input-manager");
          this.inputIndex = this.liveInputIndex();
          this.clamp();
          this.inputPan = this.inputPanTarget();
        },
        closeInputManager: function () {
          this.setPane("home");
          this.zone = "apps";
          this.clamp();
          this.panTo(this.bandOffset());
        },
        // Stop the vendor from seeing a key this Home has taken. The event
        // path is stopped too, so the vendor's own handler cannot undo what
        // the Home just did.
        swallow: function (event) {
          try {
            if (event.stopPropagation) event.stopPropagation();
            if (event.stopImmediatePropagation) event.stopImmediatePropagation();
            if (event.preventDefault) event.preventDefault();
          } catch (_) { /* an engine without these is still fine */ }
        },
        runSetting: function (item) {
          var vm = this;
          if (!item) return;
          if (item.id === "tv-settings") {
            this.run(function () { return vm._platform.openSettings(); });
          } else if (item.id === "network") {
            this.readNetwork();
            this.about = false;
          } else if (item.id === "refresh") {
            this.run(function () { return vm._platform.refresh(); });
            this.say("Reading the TV again");
          } else if (item.id === "wallpaper") {
            this.cycleWallpaper();
          } else if (item.id === "about") {
            // The About says what this Home is IN the pane. It used to
            // open the floating card as well, so the pane and the card
            // were two panels at once - and the card stayed up after the
            // pane was closed (the owner, 2026-12-09).
            this.about = true;
          }
        },
        cycleWallpaper: function () {
          var pack = root.AlvidaaNativeWallpapers;
          var order = (pack && pack.order) || [];
          if (!order.length) { this.say("No wallpapers in this build"); return; }
          var index = order.indexOf(this.wallpaper);
          if (index < 0) index = 0;
          this.wallpaper = order[(index + 1) % order.length];
          writePref("tvos_wallpaper", this.wallpaper);
          var labels = (pack && pack.labels) || {};
          this.say("Wallpaper: " + (labels[this.wallpaper] || this.wallpaper));
        },
        say: function (message) {
          this.toast = message;
          this.toastUntil = Date.now() + 2500;
        },
        // Run an action and say what happened. The success message is
        // only said when the action really worked: a failure that a
        // success message overwrites reads as a success.
        run: function (action, okMessage) {
          var vm = this;
          var failed = function (error) {
            vm.say("Action failed: " + (error && error.message ? error.message : String(error)));
          };
          try {
            var result = action();
            if (result && typeof result.then === "function") {
              result.then(function () { if (okMessage) vm.say(okMessage); }, failed);
            } else if (okMessage) this.say(okMessage);
          } catch (error) {
            failed(error);
          }
        },
        announce: function () {
          if (!sdk.tts || !sdk.tts.isEnable || !sdk.tts.isEnable()) return;
          if (sdk.router && sdk.router.isCurrentPathEqualTo &&
              !sdk.router.isCurrentPathEqualTo("/Launcher")) return;
          var label = "";
          if (this.pane === "home" && this.zone === "apps") {
            var rowItem = this.rowItems()[this.rowIndex];
            if (rowItem) label = rowItem.label;
          }
          else if (this.pane === "input-manager") label = this.sourceName(this.sources[this.inputIndex]);
          else if (this.pane === "home" && this.zone === "inputs") label = this.sourceName(this.sources[this.inputIndex]);
          else if (this.pane === "apps") {
            var drawerItem = this.gridItems()[this.appIndex];
            label = drawerItem ? drawerItem.label : "";
          }
          else if (this.pane === "settings") label = SETTINGS_ITEMS[this.listIndex].label;
          if (label) sdk.tts.speak(label);
        },
        // The key router. Returns true when this Home consumed the key.
        // `repeat` is the engine's flag for a HELD key: that is the long
        // press, and it opens the app's own menu.
        handleKey: function (code, repeat) {
          var k = keys;
          // The menu takes every key while it is open.
          if (this.menu) {
            if (code === k.BACK) { this.closeMenu(); return true; }
            // A HELD button must not pick a menu item on its own: the
            // hold that opened the menu keeps repeating.
            if (code === k.ENTER) { if (!repeat && !this._menuHeld) this.activateMenu(); return true; }
            if (code === k.UP) { this.menu.index = Math.max(0, this.menu.index - 1); return true; }
            if (code === k.DOWN) {
              this.menu.index = Math.min(this.menuItems().length - 1, this.menu.index + 1);
              return true;
            }
            // The keys this Home uses for its own panes are swallowed
            // while the menu is up, so the menu stays modal. Every other
            // key - the volume, the mute, the power - belongs to the TV:
            // the menu must not lock the remote.
            if (code === k.ALLAPP || code === keyOf("MENU_SRC") ||
                code === keyOf("SOURCE") || code === keyOf("INFO")) return true;
            return false;
          }
          if (code === k.BACK) {
            if (this.pane === "input-manager") { this.closeInputManager(); return true; }
            if (this.pane !== "home" || this.zone !== "apps") {
              this.setPane("home");
              this.zone = "apps";
              this.clamp();
              return true;
            }
            return false; // The vendor owns Back from the main Home.
          }
          if (this.pane === "input-manager") {
            // The shelf is horizontal: left and right walk it, OK picks.
            // Up and down walk it too, so the old habit still works.
            if (code === k.ENTER) { this.select(); return true; }
            if (code === k.LEFT || code === k.RIGHT || code === k.UP || code === k.DOWN) {
              this.move(code);
              return true;
            }
            return false;
          }
          if (code === k.ENTER) {
            // A hold on an app opens the app's own menu - the stock Home
            // does the same - so the launch waits for the key to come
            // back up. A repeat is the SAME hold, still running: it
            // must not start the timer again.
            var app = this.focusedApp();
            if (app) {
              if (!repeat) this.armPress(app);
              return true;
            }
            this.select(); return true;
          }
          if (code === keyOf("ALLAPP")) {
            this.setPane("apps"); this.zone = "apps"; this.appIndex = 0;
            this.clamp(); this.snapGrid(); return true;
          }
          if (code === keyOf("MENU_SRC")) { this.openSettings(); return true; }
          if (code === keyOf("SOURCE")) { this.openInputManager(); return true; }
          // The floating card belongs to the Home: it is a quick look at the
          // network, not a panel of the settings pane.
          if (code === keyOf("INFO")) {
            if (this.pane === "home") this.info = !this.info;
            return true;
          }
          var arrow = code === k.LEFT || code === k.RIGHT || code === k.UP || code === k.DOWN;
          if (!arrow) return false; // Volume, channel, mute, power, colour, playback: the vendor's.
          this.move(code);
          return true;
        },
        move: function (code) {
          var k = keys;
          var left = code === k.LEFT, right = code === k.RIGHT, up = code === k.UP, down = code === k.DOWN;
          var wasApp = this.appIndex;
          if (this.pane === "input-manager") {
            if (left || up) this.inputIndex--;
            if (right || down) this.inputIndex++;
            this.clamp();
            this.panShelf(this.inputPanTarget());
            return;
          }
          if (this.pane === "home") {
            if (this.zone === "apps") {
              // The band is a grid of wide plates. LEFT and RIGHT walk the
              // line, UP and DOWN walk the lines: the band moves down to
              // reach the apps that do not fit, it never slides sideways.
              var cols = this.bandCols();
              var count = this.rowItems().length;
              var col = this.rowIndex % cols;
              if (left && col > 0) this.rowIndex--;
              if (right && col < cols - 1 && this.rowIndex < count - 1) this.rowIndex++;
              if (up && this.rowIndex >= cols) this.rowIndex -= cols;
              if (down) {
                // The plate below, in the same column. The LAST line of the
                // band can be SHORT - it holds the two doors and nothing
                // else - so there may be no plate in this column on the
                // line below. The focus then takes the nearest plate that
                // line does have (the last one on it), and only a band
                // already on its last line hands the focus to the input
                // line (the owner, 2026-12-11).
                var below = this.rowIndex + cols;
                if (below < count) {
                  this.rowIndex = below;
                } else if (Math.floor(this.rowIndex / cols) + 1 < Math.ceil(count / cols)) {
                  this.rowIndex = count - 1;
                } else {
                  this.zone = "inputs"; this.inputIndex = this.liveInputIndex();
                }
              }
            } else if (this.zone === "inputs") {
              if (left) this.inputIndex--;
              if (right) this.inputIndex++;
              if (up) { this.zone = "apps"; }
              if (down) return;
            }
          } else if (this.pane === "apps") {
            // The drawer is one flat list of plates: RIGHT past the end of a
            // row lands on the first plate of the next row, and LEFT back
            // over the edge lands on the last plate of the row above.
            if (left) this.appIndex--;
            if (right) this.appIndex++;
            if (up) this.appIndex -= GRID_COLS;
            if (down) this.appIndex += GRID_COLS;
          } else if (this.pane === "settings") {
            if (up) this.listIndex--;
            if (down) this.listIndex++;
          }
          this.clamp();
          // The band and the drawer each pan their own surface, and the
          // drawer's focus travels to the cell it landed on.
          if (this.pane === "apps") {
            this.panGrid(this.gridOffset());
            if (this.appIndex !== wasApp) this.slideGridTo(this.appIndex);
          }
          else this.panTo(this.bandOffset());
        }
      },
      render: function (h) {
        var vm = this;
        var scale = (this.width || 1920) / 1920;
        var days = ["SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY", "FRIDAY", "SATURDAY"];
        // The short month name (the owner, 2026-12-17: "instead of showing
        // \"Thursday . December 17\" just short the month name like
        // \"Thursday . Dec 17\"").
        var months = ["JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL",
          "AUG", "SEP", "OCT", "NOV", "DEC"];
        var dateText = days[this.now.getDay()] + " \u00b7 " + months[this.now.getMonth()] + " " + this.now.getDate();
        // The clock is 12 hour, with the AM/PM mark beside it. It was
        // reading both - "15:50 PM" (the owner, 2026-12-09: "it is showing
        // both 24 hr format and am/pm format, keep the time in 12 hr am/pm
        // format"). Midnight and noon both read 12.
        var hours24 = this.now.getHours();
        var hours = hours24 % 12;
        if (hours === 0) hours = 12;
        var clockText = {
          h: String(hours),
          m: ("0" + this.now.getMinutes()).slice(-2),
          ampm: hours24 >= 12 ? "PM" : "AM"
        };

        function box(x, y, w, height, more) {
          var style = { position: "absolute", left: x * scale + "px", top: y * scale + "px" };
          if (w != null) style.width = w * scale + "px";
          if (height != null) style.height = height * scale + "px";
          // The keys are read into an array once and walked with a plain
          // loop: no closure is built for every element, on every frame.
          if (more) {
            var keys = Object.keys(more);
            for (var i = 0; i < keys.length; i++) {
              var key = keys[i];
              style[key] = typeof more[key] === "number" ? more[key] * scale + "px" : more[key];
            }
          }
          return style;
        }
        function label(x, y, size, value, color, weight, more) {
          var opts = { fontSize: size, lineHeight: size + 6, color: color, fontWeight: String(weight || 500) };
          if (more) {
            var keys = Object.keys(more);
            for (var i = 0; i < keys.length; i++) opts[keys[i]] = more[keys[i]];
          }
          return h("div", { style: box(x, y, null, null, opts) }, [value]);
        }
        // A pill: the shape the tvOS Home uses for every small badge.
        // The engine this runs in is the same one the alvidaa Home ships to,
        // so nothing newer than ES5 is used here.
        function pill(x, y, w, height, fill, border, children, extra) {
          var style = {
            borderRadius: height * scale / 2, backgroundColor: fill,
            border: (border || "none") + "", display: "flex", alignItems: "center",
            justifyContent: "center", overflow: "hidden"
          };
          if (extra) {
            var keys = Object.keys(extra);
            for (var i = 0; i < keys.length; i++) style[keys[i]] = extra[keys[i]];
          }
          return h("div", { style: box(x, y, w, height, style) }, children || []);
        }
        function dot(x, y, size, colour) {
          return h("div", { style: box(x, y, size, size, {
            borderRadius: size * scale / 2, backgroundColor: colour
          }) });
        }

        var layers = [];

        // ---- the backdrop ---------------------------------------------------
        // The build bakes the wallpaper pack as {default, order, labels, items}.
        var wallpaper = "";
        try {
          var pack = root.AlvidaaNativeWallpapers;
          if (pack && pack.items) {
            var pick = pack.items[this.wallpaper] ? this.wallpaper : pack.default;
            wallpaper = pack.items[pick] || "";
          }
          if (!wallpaper) wallpaper = root.AlvidaaNativeWallpaper || "";
        } catch (_) { wallpaper = ""; }
        // The wallpaper and the vignette are the Home's backdrop. The drawer
        // and the input manager paint their own surface over them, so
        // there the backdrop is not drawn at all: a frame that repaints a
        // full screen image and a full screen gradient under a panel that
        // covers it is a frame the panel cannot afford.
        var ownSurface = this.pane === "apps" || this.pane === "input-manager";
        if (!ownSurface) {
          layers.push(h("div", { style: {
            position: "absolute", left: "0", top: "0", width: "100%", height: "100%",
            backgroundImage: cssUrl(wallpaper),
            backgroundSize: "cover", backgroundPosition: "center"
          } }));
          // The alvidaa vignette: the upper wallpaper stays luminous, the lower
          // half darkens so the hero, the app row and the input line read.
          layers.push(h("div", { style: {
            position: "absolute", left: "0", top: "0", width: "100%", height: "100%",
            pointerEvents: "none",
            backgroundImage: "linear-gradient(180deg, rgba(5,7,12,0.10) 0%, rgba(5,7,12,0.34) 42%, rgba(5,7,12,0.74) 100%)"
          } }));
        }

        // ---- the pane's own surface -------------------------------------------
        // The drawer and the input manager are pages of their own, so the
        // wallpaper steps back and they paint over it. The surface goes
        // UNDER the top bar, so the clock and the network pill still read as
        // the Home's own.
        if (this.pane === "apps" || this.pane === "input-manager") {
          layers.push(h("div", {
            attrs: { "data-app-drawer": "true" },
            style: {
              position: "absolute", left: "0", top: "0", width: "100%", height: "100%",
              backgroundColor: "rgba(6,8,13,0.94)", pointerEvents: "none"
            }
          }));
        }

        // ---- top left: the network indicator --------------------------------
        var netColour = this.net.state === "online" ? "#34d399" :
          this.net.state === "offline" ? "#f87171" : "#94a3b8";
        var netLabel = this.net.state === "online" ? this.net.label :
          this.net.state === "offline" ? "Offline" : "Network";
        var netText = this.net.state === "unknown" ? "Network" :
          netLabel + (this.net.detail ? " \u00b7 " + this.net.detail : "");
        // The pill is a positioned ancestor, so its contents are placed
        // relative to the pill - not to the root of the Home.
        layers.push(pill(64, RHYTHM.netY, 268, 46, "rgba(12,16,24,0.72)", "1px solid rgba(255,255,255,0.14)", [
          dot(16, 18, 10, netColour),
          h("div", { style: box(38, 6, 214, 34, {
            fontSize: 20, lineHeight: 34, color: "rgba(226,232,240,0.92)", letterSpacing: s(0.4)
          }) }, [netText])
        ]));

        // ---- top right: the date, then the clock ----------------------------
        // The owner asked for the date on top and the time just below it
        // (2026-12-09): one stack, right-aligned to the same edge. The colon
        // sits back so the numbers read as one time.
        var clockParts = [
          h("span", { style: { color: "#f8fafc" } }, [clockText.h]),
          h("span", { style: { color: "rgba(255,255,255,0.34)" } }, [":"]),
          h("span", { style: { color: "rgba(255,255,255,0.90)" } }, [clockText.m])
        ];
        if (clockText.ampm) {
          clockParts.push(h("span", { style: {
            fontSize: 22, fontWeight: "500", letterSpacing: s(1.5),
            color: "rgba(148,163,184,0.75)", marginLeft: s(8)
          } }, [clockText.ampm]));
        }
        layers.push(h("div", {
          attrs: { "data-date": "true" },
          style: box(1920 - 64 - 528, RHYTHM.dateY, 528, 26, {
            fontSize: 20, lineHeight: 26, fontWeight: "600",
            color: "#94a3b8", letterSpacing: s(2), textAlign: "right"
          })
        }, [dateText]));
        layers.push(h("div", {
          attrs: { "data-clock": "true" },
          style: box(1920 - 64 - 528, RHYTHM.clockY, 528, 62, {
            textAlign: "right", fontSize: 52, lineHeight: 58, fontWeight: "300",
            letterSpacing: s(-1.2)
          })
        }, clockParts));

        // ---- the app band (primary) -----------------------------------------
        // The band is the bottom of the screen: ONE line of wide plates, and
        // everything else below the fold. The owner asked for it (2026-12-09):
        // the first five apps on screen, the rest hidden below and reached by
        // scrolling down. The band never slides sideways.
        if (this.pane === "home") {
          var cols = this.bandCols();
          var bandItems = this.rowItems();
          var appLines = this.bandRows();
          var bandWidth = cols * PLATE_W + (cols - 1) * PLATE_GAP;
          var bandX = (1920 - bandWidth) / 2;
          var linePitch = PLATE_H + PLATE_ROW_GAP;
          // The quiet counter above the band: what is on screen, and how much
          // there is.
          var bandFirst = this.bandRow() * cols + 1;
          var bandLast = Math.min(bandItems.length, (this.bandRow() + 1) * cols);
          var bandChildren = [];
          // Only the lines that are on screen are drawn. The engine rebuilds
          // the tree on every frame, and the lines below the fold are never
          // seen. The line that has risen stays: it is the one the owner
          // asked to keep in front.
          var firstRow = Math.max(0, Math.floor((-PLATE_Y - PLATE_H + vm.bandPan) / linePitch) + 1);
          var lastRow = Math.ceil((1080 - PLATE_Y + vm.bandPan) / linePitch) - 1;
          bandItems.forEach(function (item, index) {
            var col = index % cols;
            var row = Math.floor(index / cols);
            if (row < firstRow || row > lastRow) return;
            // The focus belongs to ONE zone.  When the focus is on the
            // input line, the band must not keep a ring on the app it came
            // from: the owner saw the selector stuck on the third row while
            // the input chip was lit (2026-12-11).
            var focused = vm.zone === "apps" && vm.rowIndex === index;
            var name = item.label;
            var url = item.kind === "app" ? vm.appIcon(item.app) : "";
            // An input with a signal: the port is live.
            var liveInput = item.kind === "input" && signalOf(item.input);
            var x = bandX + col * (PLATE_W + PLATE_GAP);
            var y = row * linePitch;
            var iconSize = 110;
            var plateChildren = [];
            if (focused) {
              // The alvidaa glow: a soft brand-coloured halo behind the
              // focused plate, so the eye lands on it without a hard ring.
              plateChildren.push(h("div", { style: box(0, 0, PLATE_W, PLATE_H, {
                pointerEvents: "none",
                backgroundImage: "radial-gradient(circle at 18% 50%, " +
                  (item.kind === "app" ? brandGlow(name, 0.26) : "rgba(56,189,248,0.28)") +
                  ", rgba(255,255,255,0.03) 46%, rgba(255,255,255,0) 74%)"
              }) }));
            }
            if (item.kind === "app") {
              var iconStyle = {
                borderRadius: 20 * scale, overflow: "hidden",
                backgroundColor: "rgba(255,255,255,0.06)"
              };
              if (url) {
                iconStyle.backgroundImage = cssUrl(url);
                iconStyle.backgroundSize = "contain";
                iconStyle.backgroundPosition = "center";
                iconStyle.backgroundRepeat = "no-repeat";
              } else {
                iconStyle.backgroundColor = fallbackColour(name);
                iconStyle.display = "flex";
                iconStyle.alignItems = "center";
                iconStyle.justifyContent = "center";
                iconStyle.fontSize = (iconSize * 0.4 * scale) + "px";
                iconStyle.fontWeight = "700";
                iconStyle.color = "#ffffff";
              }
              plateChildren.push(h("div", {
                style: box(18, (PLATE_H - iconSize) / 2, iconSize, iconSize, iconStyle)
              }, url ? [] : [name.slice(0, 1).toUpperCase()]));
            } else if (item.kind === "input") {
              // The quick switch tile: the device render of the input, the
              // same one the input chips use.
              var quickArt = vm.inputArt(item.input);
              var quickStyle = {
                borderRadius: 20 * scale, overflow: "hidden",
                backgroundColor: "rgba(255,255,255,0.08)"
              };
              if (quickArt) {
                quickStyle.backgroundImage = cssUrl(quickArt);
                quickStyle.backgroundSize = "contain";
                quickStyle.backgroundPosition = "center";
                quickStyle.backgroundRepeat = "no-repeat";
              }
              plateChildren.push(h("div", {
                style: box(18, (PLATE_H - iconSize) / 2, iconSize, iconSize, quickStyle)
              }));
            } else {
              plateChildren.push(h("div", { style: box(18, (PLATE_H - iconSize) / 2, iconSize, iconSize, {
                display: "flex", alignItems: "center", justifyContent: "center",
                fontSize: (iconSize * 0.5 * scale) + "px", color: "rgba(226,232,240,0.94)"
              }) }, ["\u2699"]));
            }
            // The name, in the wide half of the plate. A live input gives
            // the name its own line and a red LIVE under it, so the owner
            // sees at a glance which port is active (2026-12-09).
            plateChildren.push(h("div", { style: box(18 + iconSize + 26,
              liveInput ? 24 : 0, PLATE_W - iconSize - 62, liveInput ? 46 : PLATE_H, {
              display: "flex", alignItems: "center",
              fontSize: 24, fontWeight: focused ? "600" : "500",
              color: focused ? "#f8fafc" : "rgba(203,213,225,0.86)",
              whiteSpace: "nowrap", overflow: "hidden", textOverflow: "ellipsis"
            }) }, [name]));
            if (liveInput) {
              plateChildren.push(h("div", { style: box(18 + iconSize + 26, 74,
                PLATE_W - iconSize - 62, 22, {
                fontSize: 14, lineHeight: 22, letterSpacing: s(1.4), fontWeight: "600",
                color: "#f87171"
              }) }, ["LIVE"]));
            }
            bandChildren.push(h("div", {
              attrs: { role: "button", "aria-label": name, tabindex: focused ? "0" : "-1" },
              style: box(x, y, PLATE_W, PLATE_H, {
                borderRadius: 20 * scale, overflow: "hidden",
                // No fade: a line on its way out stays whole and stays in
                // front. It is pulled up over the background and over the
                // top bar - the owner asked for exactly that (2026-12-09:
                // "don't hide the app scroll ... keep the app in front and
                // pull up in front of the UI").
                backgroundColor: item.kind === "app" ? "rgba(10,14,22,0.70)" : "rgba(12,16,24,0.82)",
                border: focused ? "2px solid rgba(125,211,252,0.60)" :
                  (liveInput ? "1px solid rgba(248,113,113,0.55)" : "1px solid rgba(255,255,255,0.10)"),
                // Only the focused plate keeps a shadow. The engine
                // redraws the whole tree on every frame of a pan, and a
                // blurred shadow on every plate is the most expensive
                // thing in it (the owner, 2026-12-11).
                boxShadow: focused ? "0 14px 34px rgba(0,0,0,0.55)" : "none"
              }),
              on: { click: function () { vm.rowIndex = index; vm.select(); } }
            }, plateChildren));
          });
          if (!this.apps.length) {
            layers.push(label(bandX, PLATE_Y + 40, 24, "The TV reports no apps", "rgba(148,163,184,0.8)", 500));
          }
          // The input line: the LAST line of the column, below the apps. It
          // is only drawn when it is on screen: the line below the band is
          // never seen, and the engine rebuilds the tree on every frame.
          if (appLines >= firstRow && appLines <= lastRow) {
            var chips = this.visibleChips();
            var chipStart = this.chipStart(chips);
            var inputLineY = appLines * linePitch;
            bandChildren.push(label(CHIP_X, inputLineY + 4, 16, "INPUTS", "rgba(148,163,184,0.62)", 600, {
              letterSpacing: s(2.4)
            }));
            this.sources.slice(chipStart, chipStart + chips).forEach(function (input, offset) {
              var index = chipStart + offset;
              var focused = vm.zone === "inputs" && vm.inputIndex === index;
              var live = signalOf(input);
              var name = vm.sourceName(input);
              var x = CHIP_X + offset * (CHIP_W + CHIP_GAP);
              var art = vm.inputArt(input);
              bandChildren.push(h("div", {
                attrs: { role: "button", "aria-label": name, tabindex: focused ? "0" : "-1" },
                style: box(x, inputLineY + 34, CHIP_W, CHIP_H, {
                  borderRadius: 18 * scale,
                  backgroundColor: focused ? "rgba(56,189,248,0.14)" : "rgba(12,16,24,0.66)",
                  border: focused ? "1px solid rgba(125,211,252,0.55)" : "1px solid rgba(255,255,255,0.10)",
                  // No padding and no box-sizing: the engine does not honour
                  // box-sizing, so a padded box measured 312px on a 300px pitch
                  // and the chips overlapped (measured on the device, 2026-12-09).
                  // The contents are placed absolutely, so they need no padding.
                  overflow: "hidden",
                  boxShadow: focused ? "0 12px 28px rgba(0,0,0,0.48)" : "0 8px 18px rgba(0,0,0,0.32)"
                }),
                on: { click: function () { vm.inputIndex = index; vm.zone = "inputs"; vm.select(); } }
              }, [
                // The icon, at the size the app plates use.
                h("div", { style: box(CHIP_ICON_X, CHIP_ICON_Y, CHIP_ICON, CHIP_ICON, {
                  borderRadius: 20 * scale, overflow: "hidden",
                  backgroundColor: "rgba(255,255,255,0.06)",
                  backgroundImage: cssUrl(art),
                  backgroundSize: "contain", backgroundPosition: "center", backgroundRepeat: "no-repeat"
                }) }),
                h("div", { style: box(CHIP_TEXT_X, 34, CHIP_W - CHIP_TEXT_X - 16, 30, {
                  fontSize: 22, lineHeight: 30, fontWeight: focused ? "600" : "500",
                  color: "rgba(248,250,252,0.95)",
                  whiteSpace: "nowrap", overflow: "hidden", textOverflow: "ellipsis"
                }) }, [name]),
                h("div", { style: box(CHIP_TEXT_X, 68, CHIP_W - CHIP_TEXT_X - 16, 20, {
                  fontSize: 14, lineHeight: 20, letterSpacing: s(1.4), fontWeight: "600",
                  color: live ? "#f87171" : "rgba(148,163,184,0.70)"
                }) }, [live ? "LIVE" : "STANDBY"])
              ]));
            });
            if (!this.sources.length) {
              bandChildren.push(label(CHIP_X, inputLineY + 40, 24, "The TV reports no inputs", "rgba(148,163,184,0.8)", 500));
            }
          }
          // The band: a clipped viewport that pans down, the way the alvidaa
          // Home pans its own panel on this engine.
          // The counter rides in the gap ABOVE the focused line, inside the
          // band: a line that has risen sits over the wallpaper, and a counter
          // floating over a plate would read as a smudge.
          bandChildren.push(label(1920 - 64 - 900, this.focusLine() * linePitch - 26, 15,
            bandItems.length > cols
              ? bandFirst + "\u2013" + bandLast + " of " + bandItems.length
              : "1\u2013" + bandItems.length + " of " + bandItems.length,
            "rgba(148,163,184,0.55)", 500, { textAlign: "right" }));
          layers.push(h("div", {
            attrs: { "data-app-band": "true" },
            style: box(BAND_VIEW_TOP, BAND_VIEW_TOP, 1920, BAND_VIEW_H, { overflow: "hidden" })
          }, [
            h("div", { style: {
              position: "absolute", left: "0", top: (PLATE_Y * scale) + "px", width: "100%",
              height: (this.columnLines() * linePitch) * scale + "px",
              transform: "translateY(" + (-this.bandPan * scale) + "px)"
            } }, bandChildren)
          ]));
        }

        // ---- the All Apps drawer ---------------------------------------------
        // A page of its own, the way the tvOS apps page reads: big square
        // plates, the name under each one, and the grid sliding down like a
        // page - the row above leaves the top as the next row comes up.
        if (this.pane === "apps") {
          var drawerItems = this.gridItems();
          var gridX = (1920 - (GRID_COLS * GRID_CELL + (GRID_COLS - 1) * GRID_GAP)) / 2;
          var gridWidth = GRID_COLS * GRID_CELL + (GRID_COLS - 1) * GRID_GAP;
          var rowPitch = this.gridRowPitch();
          var firstRow = this.gridFirstRow();
          // The header: the page names itself, and says how many apps are on it.
          layers.push(label(gridX, GRID_TOP - 84, 34, "ALL APPS", "#f8fafc", "700", {
            letterSpacing: s(3)
          }));
          layers.push(label(gridX + gridWidth - 360, GRID_TOP - 72, 20,
            drawerItems.length + (drawerItems.length === 1 ? " app" : " apps"),
            "rgba(148,163,184,0.80)", 600, { textAlign: "right" }));
          // The grid: a clipped window that pans down, the way the band pans.
          var gridChildren = [];
          var gridRows = Math.max(1, Math.ceil(drawerItems.length / GRID_COLS));
          drawerItems.forEach(function (item, index) {
            var focused = vm.appIndex === index;
            var col = index % GRID_COLS;
            var row = Math.floor(index / GRID_COLS);
            // Only the rows the window shows are drawn: the engine rebuilds
            // the tree on every frame, and the rows under the window are
            // never seen. The focus plate is drawn on its own, above them.
            if (row < firstRow || row > firstRow + GRID_ROWS - 1) return;
            // Every plate is the same size: the focus is a plate that
            // TRAVELS over them, so the grid never changes shape under it.
            var x = gridX + col * (GRID_CELL + GRID_GAP);
            var y = GRID_PAD_TOP + row * rowPitch + GRID_GROW / 2;
            var name = item.label;
            var url = vm.appIcon(item.app);
            var tileChildren = [];
            if (url) {
              tileChildren.push(h("div", { style: box(0, 0, GRID_CELL, GRID_CELL, {
                borderRadius: 26 * scale, overflow: "hidden",
                backgroundImage: cssUrl(url),
                backgroundSize: "contain", backgroundPosition: "center", backgroundRepeat: "no-repeat"
              }) }));
            } else {
              tileChildren.push(h("div", { style: box(0, 0, GRID_CELL, GRID_CELL, {
                borderRadius: 26 * scale, overflow: "hidden", backgroundColor: fallbackColour(name),
                display: "flex", alignItems: "center", justifyContent: "center",
                fontSize: (GRID_CELL * 0.34 * scale) + "px", fontWeight: "700", color: "#ffffff"
              }) }, [name.slice(0, 1).toUpperCase()]));
            }
            // The focused cell keeps a plate of its own under the travelling
            // one, so the cell is never empty while the focus is on its way.
            gridChildren.push(h("div", {
              attrs: focused ? { "aria-hidden": "true" } :
                { role: "button", "aria-label": name, tabindex: "-1" },
              style: box(x, y, GRID_CELL, GRID_CELL, {
                borderRadius: 26 * scale, overflow: "hidden",
                backgroundColor: "rgba(10,14,22,0.72)",
                border: "1px solid rgba(255,255,255,0.10)"
              }),
              on: { click: function () { vm.appIndex = index; vm.select(); } }
            }, tileChildren));
            // The name, under the plate, centred on it.
            gridChildren.push(h("div", { style: box(x, GRID_PAD_TOP + row * rowPitch + GRID_CELL + GRID_GROW + 10, GRID_CELL, GRID_LABEL_H, {
              fontSize: 19, lineHeight: GRID_LABEL_H, textAlign: "center",
              fontWeight: focused ? "600" : "500",
              color: focused ? "#f8fafc" : "rgba(203,213,225,0.78)",
              whiteSpace: "nowrap", overflow: "hidden", textOverflow: "ellipsis"
            }) }, [name]));
          });
          // The focus: ONE plate that travels between the cells. It is drawn
          // last, so it lies over the grid, and it carries the label - the
          // cell it sits on keeps its own plate underneath.
          if (drawerItems.length) {
            var focusItem = drawerItems[vm.appIndex];
            var focusName = focusItem.label;
            var focusUrl = vm.appIcon(focusItem.app);
            var focusSize = GRID_CELL + GRID_GROW;
            var focusChildren = [];
            // No halo: the brand glow was a radial gradient behind the
            // focused plate, and the engine paints it again on every
            // frame of the travel. The ring carries the focus now (the
            // owner, 2026-12-11).
            if (focusUrl) {
              focusChildren.push(h("div", { style: box(0, 0, focusSize, focusSize, {
                borderRadius: 26 * scale, overflow: "hidden",
                backgroundImage: cssUrl(focusUrl),
                backgroundSize: "contain", backgroundPosition: "center", backgroundRepeat: "no-repeat"
              }) }));
            } else {
              focusChildren.push(h("div", { style: box(0, 0, focusSize, focusSize, {
                borderRadius: 26 * scale, overflow: "hidden", backgroundColor: fallbackColour(focusName),
                display: "flex", alignItems: "center", justifyContent: "center",
                fontSize: (focusSize * 0.34 * scale) + "px", fontWeight: "700", color: "#ffffff"
              }) }, [focusName.slice(0, 1).toUpperCase()]));
            }
            gridChildren.push(h("div", {
              attrs: { role: "button", "aria-label": focusName, tabindex: "0" },
              style: box(vm.gridSelX, vm.gridSelY, focusSize, focusSize, {
                borderRadius: 26 * scale, overflow: "hidden",
                backgroundColor: "rgba(10,14,22,0.72)",
                border: "3px solid rgba(125,211,252,0.60)",
                boxShadow: "0 14px 34px rgba(0,0,0,0.55)"
              }),
              on: { click: function () { vm.select(); } }
            }, focusChildren));
          }
          layers.push(h("div", {
            attrs: { "data-app-grid": "true" },
            style: box(0, GRID_TOP, 1920, this.gridViewHeight(), { overflow: "hidden" })
          }, [
            h("div", { style: {
              position: "absolute", left: "0", top: "0", width: "100%",
              height: (GRID_PAD_TOP + gridRows * rowPitch) * scale + "px",
              transform: "translateY(" + (-vm.gridPan * scale) + "px)"
            } }, gridChildren)
          ]));
          if (!drawerItems.length) {
            layers.push(label(gridX, GRID_TOP + 40, 24, "The TV reports no apps", "rgba(148,163,184,0.8)", 500));
          }
          // The hint: what the remote does here.
          layers.push(label(gridX, GRID_TOP + this.gridViewHeight() + 18, 18,
            "OK to open \u00b7 BACK to go back \u00b7 the grid scrolls with the focus",
            "rgba(148,163,184,0.55)", 500));
        }

        // ---- the settings pane -----------------------------------------------
        if (this.pane === "settings") {
          SETTINGS_ITEMS.forEach(function (item, index) {
            var focused = vm.listIndex === index;
            layers.push(h("div", {
              attrs: { role: "button", "aria-label": item.label, tabindex: focused ? "0" : "-1" },
              style: box(140, 400 + index * 96, 460, 76, {
                borderRadius: 20 * scale, backgroundColor: focused ? "rgba(56,189,248,0.16)" : "rgba(12,16,24,0.66)",
                border: focused ? "3px solid #79a9ff" : "1px solid rgba(255,255,255,0.10)",
                overflow: "hidden"
              }),
              on: { click: function () { vm.listIndex = index; vm.runSetting(item); } }
            }, [
              h("div", { style: box(20, 12, 420, 30, {
                fontSize: 26, lineHeight: 30, color: "rgba(248,250,252,0.96)", fontWeight: "600"
              }) }, [item.label]),
              h("div", { style: box(20, 42, 420, 24, {
                fontSize: 18, lineHeight: 24, color: "rgba(148,163,184,0.85)"
              }) }, [item.hint])
            ]));
          });
          // One topic at a time: the network facts, or the About. The pane
          // shows one of them, never both.
          if (vm.about) {
            layers.push(label(660, 400, 22, "About", "rgba(248,250,252,0.9)", 600));
            vm.aboutFacts().forEach(function (fact, i) {
              layers.push(label(660, 434 + i * 30, 20, fact, "rgba(148,163,184,0.9)", 500));
            });
          } else {
            layers.push(label(660, 400, 22, "Network", "rgba(248,250,252,0.9)", 600));
            vm.netFacts().forEach(function (fact, i) {
              layers.push(label(660, 434 + i * 30, 20, fact, "rgba(148,163,184,0.9)", 500));
            });
          }
        }

        // ---- the input manager ------------------------------------------------
        // The sources, over the Home, as a HORIZONTAL shelf of big tiles -
        // the way the app drawer reads (the owner asked for it, 2026-12-09).
        // The SOURCE button opens it.
        if (this.pane === "input-manager") {
          var lay = this.inputLayout();
          var pitch = this.inputPitch();
          // The header: the page names itself, and the hint says what the
          // remote does here.
          layers.push(label(IN_PAD, IN_TOP - 150, 34, "INPUTS", "#f8fafc", "700", {
            letterSpacing: s(3)
          }));
          layers.push(label(IN_PAD, IN_TOP - 104, 19,
            "OK to switch \u00b7 BACK to go back \u00b7 \u2190 \u2192 to move",
            "rgba(148,163,184,0.80)", 500));
          layers.push(label(1920 - IN_PAD - 300, IN_TOP - 142, 20,
            lay.count + (lay.count === 1 ? " input" : " inputs"),
            "rgba(148,163,184,0.80)", 600, { textAlign: "right" }));
          // The shelf: a clipped window that slides sideways.
          var shelfChildren = [];
          this.sources.forEach(function (input, index) {
            var focused = vm.inputIndex === index;
            var live = signalOf(input);
            var name = vm.sourceName(input);
            var art = vm.inputArt(input);
            var size = focused ? IN_TILE + 16 : IN_TILE;
            var x = lay.base + index * pitch + (IN_TILE - size) / 2;
            var tileChildren = [];
            if (focused) {
              tileChildren.push(h("div", { style: box(0, 0, size, size, {
                pointerEvents: "none",
                backgroundImage: "radial-gradient(circle at 50% 44%, rgba(56,189,248,0.34)" +
                  ", rgba(255,255,255,0.05) 44%, rgba(255,255,255,0) 72%)"
              }) }));
            }
            // The device render: the same build-time silhouette the input
            // chips use, drawn big.
            if (art) {
              tileChildren.push(h("div", { style: box(0, 0, size, size, {
                borderRadius: 26 * scale, overflow: "hidden",
                backgroundImage: cssUrl(art),
                backgroundSize: "contain", backgroundPosition: "center", backgroundRepeat: "no-repeat"
              }) }));
            } else {
              tileChildren.push(h("div", { style: box(0, 0, size, size, {
                borderRadius: 26 * scale, overflow: "hidden", backgroundColor: "rgba(255,255,255,0.07)",
                display: "flex", alignItems: "center", justifyContent: "center",
                fontSize: (size * 0.30 * scale) + "px", fontWeight: "700", color: "rgba(226,232,240,0.9)"
              }) }, [name.slice(0, 2).toUpperCase()]));
            }
            shelfChildren.push(h("div", {
              attrs: { role: "button", "aria-label": name, tabindex: focused ? "0" : "-1" },
              style: box(x, IN_TOP, size, size, {
                borderRadius: 26 * scale, overflow: "hidden",
                backgroundColor: "rgba(10,14,22,0.72)",
                border: focused ? "3px solid rgba(125,211,252,0.60)" :
                  (live ? "1px solid rgba(248,113,113,0.55)" : "1px solid rgba(255,255,255,0.10)"),
                boxShadow: focused ? "0 14px 34px rgba(0,0,0,0.55)" : "0 8px 18px rgba(0,0,0,0.32)"
              }),
              on: { click: function () { vm.inputIndex = index; vm.select(); } }
            }, tileChildren));
            // The name under the tile, and its live state.
            shelfChildren.push(h("div", { style: box(x, IN_TOP + IN_TILE + 16, size, 30, {
              fontSize: 21, lineHeight: 30, textAlign: "center",
              fontWeight: focused ? "600" : "500",
              color: focused ? "#f8fafc" : "rgba(203,213,225,0.82)",
              whiteSpace: "nowrap", overflow: "hidden", textOverflow: "ellipsis"
            }) }, [name]));
            shelfChildren.push(h("div", { style: box(x, IN_TOP + IN_TILE + 50, size, 22, {
              fontSize: 15, lineHeight: 22, textAlign: "center", letterSpacing: s(1.6),
              fontWeight: "600", color: live ? "#f87171" : "rgba(148,163,184,0.70)"
            }) }, [live ? "LIVE" : "STANDBY"]));
          });
          layers.push(h("div", {
            attrs: { "data-input-manager": "true" },
            style: box(0, 0, 1920, 1080, { overflow: "hidden" })
          }, [
            h("div", { style: {
              position: "absolute", left: "0", top: "0", width: "100%", height: "100%",
              transform: "translateX(" + (-vm.inputPan * scale) + "px)"
            } }, shelfChildren)
          ]));
          if (!this.sources.length) {
            layers.push(label(IN_PAD, IN_TOP + 40, 24, "The TV reports no inputs",
              "rgba(148,163,184,0.85)", 500));
          }
        }

        // ---- the info overlay -------------------------------------------------
        if (this.info && this.pane === "home") {
          // A card, not a pill: the pill's radius is half its height, and at
          // 250px tall that curve cropped the title on the device.
          var facts = this.netFacts();
          var cardH = 96 + facts.length * 30 + 30;
          var cardChildren = [
            h("div", { style: box(32, 28, 356, 28, {
              fontSize: 24, lineHeight: 28, color: "#f8fafc", fontWeight: "700"
            }) }, ["Network"])
          ];
          facts.forEach(function (fact, i) {
            cardChildren.push(h("div", { style: box(32, 68 + i * 30, 356, 24, {
              fontSize: 19, lineHeight: 24, color: "rgba(203,213,225,0.9)"
            }) }, [fact]));
          });
          cardChildren.push(h("div", { style: box(32, 68 + facts.length * 30, 356, 24, {
            fontSize: 19, lineHeight: 24, color: "rgba(203,213,225,0.9)"
          }) }, ["Home: tvos native"]));
          layers.push(h("div", {
            style: box(1920 - 64 - 420, 150, 420, cardH, {
              borderRadius: 20 * scale, overflow: "hidden",
              backgroundColor: "rgba(8,11,18,0.94)",
              border: "1px solid rgba(255,255,255,0.16)",
              boxShadow: "0 18px 44px rgba(0,0,0,0.45)"
            })
          }, cardChildren));
        }

        // ---- the app's own menu ----------------------------------------------
        // The stock Home opens an app's own menu when the OK button is held
        // on it: uninstall, re-arrange. The owner asked for that back, and
        // the menu floats over the Home, the way a menu does.
        if (this.menu) {
          var menu = this.menu;
          var menuItems = this.menuItems();
          var menuW = 520, menuH = 132 + menuItems.length * 58;
          var menuX = 1920 / 2 - menuW / 2, menuY = 1080 / 2 - menuH / 2;
          var menuChildren = [];
          menuChildren.push(h("div", { style: box(30, 26, menuW - 60, 34, {
            fontSize: 25, lineHeight: 34, fontWeight: "700", color: "#f8fafc"
          }) }, [menu.name]));
          menuItems.forEach(function (text, index) {
            var on = index === menu.index;
            menuChildren.push(h("div", {
              attrs: { role: "button", "aria-label": text },
              style: box(18, 80 + index * 58, menuW - 36, 50, {
                borderRadius: 14 * scale,
                backgroundColor: on ? "rgba(56,189,248,0.16)" : "rgba(12,16,24,0.66)",
                border: on ? "3px solid #79a9ff" : "1px solid rgba(255,255,255,0.10)",
                display: "flex", alignItems: "center", paddingLeft: 20 * scale
              }),
              on: { click: function () { menu.index = index; vm.activateMenu(); } }
            }, [h("div", { style: {
              fontSize: 21, lineHeight: 50, fontWeight: on ? "600" : "500",
              color: on ? "#f8fafc" : "rgba(203,213,225,0.85)"
            } }, [text])]));
          });
          layers.push(h("div", { style: box(0, 0, 1920, 1080, {
            backgroundColor: "rgba(4,6,10,0.74)"
          }) }));
          layers.push(h("div", {
            attrs: { "data-app-menu": "true" },
            style: box(menuX, menuY, menuW, menuH, {
              borderRadius: 22 * scale, overflow: "hidden",
              backgroundColor: "rgba(8,11,18,0.97)",
              border: "1px solid rgba(255,255,255,0.18)",
              boxShadow: "0 24px 60px rgba(0,0,0,0.55)"
            })
          }, menuChildren));
        }

        // ---- the toast --------------------------------------------------------
        if (this.toast && this.toastUntil > Date.now()) {
          layers.push(pill(1920 / 2 - 260, 1010, 520, 56, "rgba(8,11,18,0.92)",
            "1px solid rgba(255,255,255,0.16)", [
              h("div", { style: box(0, 12, 520, 32, {
                fontSize: 22, lineHeight: 32, textAlign: "center", color: "rgba(248,250,252,0.95)"
              }) }, [this.toast])
            ]));
        }

        return h("div", {
          attrs: { id: "alvidaa-tvos-native", "aria-label": "tvOS style Home" },
          style: {
            position: "absolute", left: "0", top: "0", width: "100%", height: "100%",
            overflow: "hidden", backgroundColor: "#07080c", color: "#f8fafc",
            fontFamily: "-apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif"
          }
        }, layers);
      }
    };
  }
  function s(n) { return n + "px"; }

  root.AlvidaaNativeHome = create;
  root.AlvidaaNativeComponent = create;
}(typeof self !== "undefined" ? self : this));
