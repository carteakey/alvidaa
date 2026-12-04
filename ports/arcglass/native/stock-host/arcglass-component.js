/* ArcGlass scene for the existing VIDAA UI host.
 * The route wrapper owns the name Launcher and the vendor keep-alive contract.
 * This component owns only ArcGlass visuals and navigation; the injected
 * platform owns application checks and vendor dispatch. No external bridge.
 */
(function (root) {
  "use strict";
  var BRANDS = [
    { key: "stremio", id: "2568", name: "Stremio", match: /stremio/i, color: "#11101d", trim: 8.2 },
    { key: "nuvio", id: "sidee_nuvio_linux", name: "Nuvio", match: /nuvio/i, color: "#151125", trim: 3.8 },
    { key: "youtube", id: "3", name: "YouTube", match: /youtube/i, color: "#101010" },
    { key: "appletv", id: "351", name: "Apple TV", match: /apple\s*tv/i, color: "#0b0c0f" },
    { key: "netflix", id: "1", name: "Netflix", match: /netflix/i, color: "#111111" },
    { key: "spotify", id: "2256", name: "Spotify", match: /spotify/i, color: "#101513" }
  ];
  var COLS = 6;
  function string(value) { return typeof value === "string" ? value : ""; }
  function brandOf(app) {
    var id = app && app.appId != null ? String(app.appId) : "";
    for (var j = 0; j < BRANDS.length; j++) if (BRANDS[j].id === id) return BRANDS[j];
    var name = string(app && app.appName);
    for (var i = 0; i < BRANDS.length; i++) if (BRANDS[i].match.test(name)) return BRANDS[i];
    return null;
  }
  function allowedImage(value) {
    if (typeof value !== "string") return "";
    if (/^data:image\/(?:png|jpeg|webp|svg\+xml);base64,[a-z0-9+/=]+$/i.test(value)) return value;
    if (/^file:\/\/\/[^\r\n<>"']+$/.test(value)) return value;
    if (/^\/(?!\/)[^\r\n<>"']+$/.test(value)) return value;
    return "";
  }
  function debug() {
    if (!root.ArcGlassStockDebug) root.ArcGlassStockDebug = {
      instancesCreated: 0, activations: 0, deactivations: 0,
      currentInstance: null, lastActivationAt: null, lastLaunchAppId: null
    };
    return root.ArcGlassStockDebug;
  }
  function create(sdk, hooks) {
    hooks = hooks || {};
    var keys = sdk && sdk.key && sdk.key.KEYMAP || {};
    var assets = hooks.assets || root.ArcGlassStockAssets || {};
    // The trusted build art is large. Validate and construct CSS once, outside
    // Vue's render hot path; equal wallpaper styles retain the same string.
    function preparedArt(value) {
      var image = allowedImage(value);
      return { image: image, css: image ? "url(\"" + image + "\")" : "none" };
    }
    var wallpaper = preparedArt(assets.wallpaper), frost = preparedArt(assets.frost);
    var banners = Object.create(null), bannerInput = assets.banners || {};
    Object.keys(bannerInput).forEach(function (key) { banners[key] = preparedArt(bannerInput[key]); });
    var wallpaperCss = wallpaper.image ? wallpaper.css : "linear-gradient(145deg,#283959,#685d75 40%,#152a3b)";
    var frostCss = frost.image ? frost.css + " center / cover" : "rgba(4,6,12,.55)";
    var noArt = { image: "", css: "none" };
    function record(type, detail) {
      if (typeof hooks.record !== "function") return;
      try { hooks.record(type, detail); } catch (_) { /* diagnostics cannot block the UI */ }
    }
    function is(code, key) { return keys[key] != null && code === keys[key]; }
    function routeActive(vm) {
      if (!vm.active || !vm._running) return false;
      if (typeof hooks.isActive === "function" && !hooks.isActive(vm.$route)) return false;
      return !sdk.router || !sdk.router.isCurrentPathEqualTo || sdk.router.isCurrentPathEqualTo("/Launcher");
    }
    return {
      name: "ArcGlassScene",
      props: { active: { type: Boolean, default: true } },
      data: function () {
        return {
          instanceSerial: ++debug().instancesCreated,
          apps: [], catalogDebug: null, zone: "deck", dockIndex: 0, gridIndex: 0,
          confirmStock: false, confirmIndex: 0,
          width: root.innerWidth || 1920, height: root.innerHeight || 1080,
          now: new Date(), toast: "", toastUntil: 0
        };
      },
      mounted: function () { if (this.active) this.start(); },
      activated: function () { if (this.active) this.start(); },
      deactivated: function () { this.stop(); },
      beforeDestroy: function () { this.stop(); },
      watch: {
        active: function (value) { if (value) this.start(); else this.stop(); }
      },
      methods: {
        start: function () {
          if (this._running || !this.active) return;
          var vm = this;
          this._running = true;
          debug().activations++;
          debug().currentInstance = this.instanceSerial;
          debug().lastActivationAt = Date.now();
          record("scene-start", String(this.instanceSerial));
          try {
            if (!this._platform) {
              var factory = hooks.platformFactory || root.ArcGlassStockPlatform;
              if (typeof factory !== "function") throw new Error("TV control adapter is unavailable");
              this._platform = factory(sdk, function (data) {
                if (!vm._running) return;
                if (hooks.diagnostics === true) vm.catalogDebug = data.catalog && data.catalog.debug || null;
                vm._appArtwork = Object.create(null);
                vm.apps = (data.apps || []).filter(function (app) {
                  return app && app.appId != null &&
                    String(app.appId) !== "206" && String(app.appId) !== "vidaa-home";
                }).map(function (app) {
                  var copy = {}, brand = brandOf(app);
                  Object.keys(app).forEach(function (key) { copy[key] = app[key]; });
                  copy.appName = string(app.appName).trim() || (brand ? brand.name : String(app.appId));
                  var candidates = [app.img, app.presetImg, app.icon, app.appIcon, app.icon_local_url, app.iconLocalUrl, app.localIcon];
                  var art = noArt;
                  for (var i = 0; i < candidates.length; i++) {
                    var candidateArt = preparedArt(candidates[i]);
                    if (candidateArt.image) { art = candidateArt; break; }
                  }
                  vm._appArtwork[String(app.appId)] = art;
                  return copy;
                });
                vm.clamp();
                if (data.errors && data.errors.length) vm.notify(data.errors.join("; "));
              });
            }
            this._platform.start();
            this._keyDown = function (event) {
              if (!routeActive(vm) || !vm.handleKey(event.keyCode)) return;
              // The host turns propagation into its native handled result.
              // Unhandled system keys retain the vendor's normal path.
              event.stopPropagation();
            };
            if (root.document && root.document.body) root.document.body.addEventListener("key-down", this._keyDown);
            this._resize = function () {
              vm.width = root.innerWidth || 1920;
              vm.height = root.innerHeight || 1080;
            };
            if (root.addEventListener) root.addEventListener("resize", this._resize);
            this._clock = setInterval(function () {
              var next = new Date();
              // Only HH:mm is displayed. Fifty-nine unchanged seconds must
              // not invalidate the artwork, deck and app-grid virtual DOM.
              if (next.getHours() !== vm.now.getHours() || next.getMinutes() !== vm.now.getMinutes()) vm.now = next;
              if (vm.toast && Date.now() >= vm.toastUntil) vm.toast = "";
            }, 1000);
            root.ArcGlassStockScene = this;
          } catch (error) {
            this.notify(error.message || String(error));
            this.stop();
          }
        },
        stop: function () {
          if (!this._running) return;
          this._running = false;
          debug().deactivations++;
          record("scene-stop", String(this.instanceSerial));
          try { if (this._platform) this._platform.stop(); }
          catch (error) { this.notify(error.message || String(error)); }
          if (root.document && root.document.body && this._keyDown) root.document.body.removeEventListener("key-down", this._keyDown);
          if (root.removeEventListener && this._resize) root.removeEventListener("resize", this._resize);
          clearInterval(this._clock);
          this._clock = null;
          this._keyDown = null;
          this._resize = null;
          if (root.ArcGlassStockScene === this) root.ArcGlassStockScene = null;
        },
        notify: function (message) { this.toast = String(message).slice(0, 220); this.toastUntil = Date.now() + 4000; },
        commandResult: function (result) {
          var vm = this;
          if (result && typeof result.then === "function") {
            result.then(null, function (error) {
              if (vm._running) vm.notify(error && error.message || String(error));
            });
          }
          return result;
        },
        deckItems: function () {
          var apps = this.apps;
          return BRANDS.map(function (brand) {
            for (var j = 0; j < apps.length; j++) if (String(apps[j].appId) === brand.id) return { kind: "app", app: apps[j], brand: brand };
            for (var i = 0; i < apps.length; i++) if (brand.match.test(apps[i].appName)) return { kind: "app", app: apps[i], brand: brand };
            return { kind: "missing", name: brand.name, brand: brand };
          });
        },
        gridItems: function () {
          return this.apps.map(function (app) { return { kind: "app", app: app, brand: brandOf(app) }; }).concat([
            { kind: "sources", name: "Sources", color: "#213b52" },
            { kind: "settings", name: "Settings", color: "#293647" },
            { kind: "stock", name: "Stock Home", color: "#2a2d39" }
          ]);
        },
        clamp: function () {
          this.dockIndex = Math.max(0, Math.min(5, this.dockIndex));
          this.gridIndex = Math.max(0, Math.min(this.gridItems().length - 1, this.gridIndex));
        },
        appArtwork: function (item) {
          if (item.brand && banners[item.brand.key] && banners[item.brand.key].image) return banners[item.brand.key];
          return item.app && this._appArtwork && this._appArtwork[String(item.app.appId)] || noArt;
        },
        appImage: function (item) { return this.appArtwork(item).image; },
        activateItem: function (item) {
          if (!this._platform || !routeActive(this)) return;
          try {
            if (item.kind === "app") {
              this.commandResult(this._platform.launchApp(item.app.appId));
              debug().lastLaunchAppId = String(item.app.appId);
              debug().lastLaunchAt = Date.now();
              record("scene-launch", String(item.app.appId));
            } else if (item.kind === "settings") this.commandResult(this._platform.openSettings());
            else if (item.kind === "sources") {
              if (typeof hooks.showStockInputs !== "function") throw new Error("Stock Sources is unavailable");
              this.commandResult(hooks.showStockInputs());
            } else if (item.kind === "stock") {
              this.confirmStock = true;
              this.confirmIndex = 0;
            } else this.notify((item.name || "App") + " is not installed");
          } catch (error) { this.notify(error.message || String(error)); }
        },
        handleKey: function (code) {
          if (!routeActive(this)) return false;
          if (this.confirmStock) {
            if (is(code, "BACK") || is(code, "RETURN")) { this.confirmStock = false; return true; }
            if (is(code, "LEFT") || is(code, "RIGHT")) { this.confirmIndex = this.confirmIndex ? 0 : 1; return true; }
            if (is(code, "UP") || is(code, "DOWN")) return true;
            if (!is(code, "ENTER")) return false;
            if (this.confirmIndex === 0) this.confirmStock = false;
            else {
              try {
                if (typeof hooks.showStockHome !== "function") throw new Error("Stock Home is unavailable");
                this.commandResult(hooks.showStockHome());
                this.confirmStock = false;
              } catch (error) { this.notify(error.message || String(error)); }
            }
            return true;
          }
          if (is(code, "BACK") || is(code, "RETURN")) {
            if (this.zone === "grid") { this.zone = "deck"; return true; }
            if (this.zone === "settings") { this.zone = "deck"; return true; }
            return false;
          }
          if (is(code, "ENTER")) {
            if (this.zone === "settings") this.activateItem({ kind: "settings" });
            else this.activateItem(this.zone === "deck" ? this.deckItems()[this.dockIndex] : this.gridItems()[this.gridIndex]);
            return true;
          }
          if (is(code, "DOWN")) {
            if (this.zone === "settings") this.zone = "deck";
            else if (this.zone === "deck") { this.zone = "grid"; this.gridIndex = Math.min(this.dockIndex, this.gridItems().length - 1); }
            else this.gridIndex += COLS;
          } else if (is(code, "UP")) {
            if (this.zone === "deck") this.zone = "settings";
            else if (this.zone === "grid" && this.gridIndex < COLS) this.zone = "deck";
            else if (this.zone === "grid") this.gridIndex -= COLS;
          } else if (is(code, "LEFT")) {
            if (this.zone === "deck") this.dockIndex--;
            else if (this.zone === "grid") this.gridIndex--;
          } else if (is(code, "RIGHT")) {
            if (this.zone === "deck") this.dockIndex++;
            else if (this.zone === "grid") this.gridIndex++;
          } else return false;
          this.clamp();
          return true;
        }
      },
      render: function (h) {
        var vm = this;
        var width = this.width || 1920, height = this.height || 1080;
        var scale = Math.min(width / 1280, height / 720);
        function box(x, y, w, height, more) {
          var style = { position: "absolute", left: x + "px", top: y + "px", width: w + "px", height: height + "px", boxSizing: "border-box" };
          Object.keys(more || {}).forEach(function (key) { style[key] = more[key]; });
          return style;
        }
        function card(item, index, focused) {
          var art = vm.appArtwork(item), image = art.image;
          var name = item.name || item.app && item.app.appName || "App";
          return h("div", {
            key: item.kind + ":" + (item.app ? String(item.app.appId) : item.name),
            attrs: { role: "button", "aria-label": name, "aria-disabled": item.kind === "missing" ? "true" : "false" },
            style: {
              width: "171px", height: "90px", borderRadius: "16px", overflow: "hidden", position: "relative",
              background: item.brand ? item.brand.color : item.color || "#192735",
              // Cobalt's image-node path is not reliable on every firmware.
              // Use the same local art as a CSS background for every card;
              // retain the existing enlarged crop for the two trimmed banners.
              backgroundImage: image ? art.css : "none",
              backgroundSize: item.brand && item.brand.trim ? "100% 130%" : item.brand ? "cover" : "contain",
              backgroundPosition: "center", backgroundRepeat: "no-repeat",
              display: "flex", alignItems: "center", justifyContent: "center", flex: "none",
              color: "#eef2f8", fontSize: "19px", fontWeight: "600", textAlign: "center",
              transform: focused ? "scale(1.07)" : "scale(1)",
              transition: "transform .09s ease-out", outline: "none", border: "0",
              boxShadow: focused ? "0 10px 30px rgba(0,0,0,.55)" : "none",
              opacity: item.kind === "missing" ? ".55" : "1", zIndex: focused ? "2" : "1"
            }
          }, image ? [] : [name]);
        }
        var grid = this.zone === "grid" ? this.gridItems() : [];
        var rows = 4;
        var topRow = Math.min(Math.max(0, Math.floor(this.gridIndex / COLS) - 1), Math.max(0, Math.ceil(grid.length / COLS) - rows));
        var first = topRow * COLS;
        // Four rows fit the viewport. Hidden rows create no image nodes and
        // never ask Cobalt to decode their icons on a simple deck key press.
        var gridCards = grid.slice(first, first + rows * COLS).map(function (item, offset) {
          var index = first + offset;
          return h("div", { key: index, style: box((index % COLS) * 203, (Math.floor(index / COLS) - topRow) * 106, 171, 90) }, [card(item, index, vm.gridIndex === index)]);
        });
        var deck = h("div", { style: box(32, 520, 1216, 127, {
          borderRadius: "27px", background: "linear-gradient(180deg,rgba(255,255,255,.13),rgba(255,255,255,.06) 45%,rgba(255,255,255,.05))",
          backdropFilter: "blur(14px) saturate(1.25)", WebkitBackdropFilter: "blur(14px) saturate(1.25)",
          boxShadow: "inset 0 1.5px 0 rgba(255,255,255,.25),0 14px 40px rgba(0,0,0,.45)"
        }) }, this.deckItems().map(function (item, index) {
          // Explicit coordinates also work on host engines without flex gap.
          return h("div", { key: index, style: box(15 + index * 203, 18.5, 171, 90) }, [card(item, index, vm.zone === "deck" && index === vm.dockIndex)]);
        }));
        var content = h("div", { style: {
          position: "absolute", left: "0", top: "0", width: "1280px", height: "1600px",
          transform: this.zone === "grid" ? "translateY(-440px)" : "translateY(0px)",
          transition: "transform .08s cubic-bezier(.2,.8,.2,1)"
        } }, [deck, h("div", { style: box(48, 688, 1216, 480, { overflow: "hidden" }) }, [
          h("div", { style: { margin: "0 0 18px 8px", fontSize: "24px", fontWeight: "600", color: "rgba(238,242,248,.85)" } }, ["All apps"]),
          this.zone === "grid" ? h("div", { style: box(0, 48, 1216, 410, { overflow: "hidden" }) }, gridCards) : null
        ])]);
        var time = (this.now.getHours() < 10 ? "0" : "") + this.now.getHours() + ":" + (this.now.getMinutes() < 10 ? "0" : "") + this.now.getMinutes();
        var stage = h("div", { style: { position: "absolute", width: "1280px", height: "720px", overflow: "hidden", left: (width - scale * 1280) / 2 + "px", top: (height - scale * 720) / 2 + "px", transform: "scale(" + scale + ")", transformOrigin: "0 0" } }, [
          h("div", { style: box(0, 0, 1280, 720, { background: "linear-gradient(180deg,rgba(4,6,12,.42),rgba(4,6,12,.1) 45%,rgba(4,6,12,.70))" }) }),
          h("div", { style: box(0, 0, 1280, 720, { background: frostCss, opacity: this.zone === "grid" ? "1" : "0", transition: "opacity .08s ease-out" }) }),
          content,
          h("div", { attrs: { role: "button", "aria-label": "Settings" }, style: box(43, 20, 44, 34, { borderRadius: "17px", background: this.zone === "settings" ? "rgba(255,255,255,.2)" : "transparent", fontSize: "26px", textAlign: "center" }) }, ["\u2699"]),
          hooks.diagnostics === true ? h("div", { attrs: { "data-arcglass-preview": String(this.instanceSerial) }, style: box(650, 25, 410, 30, { padding: "5px 10px", borderRadius: "8px", background: "rgba(4,6,12,.65)", color: "#d7e6ff", fontSize: "12px", textAlign: "center" }) }, ["ArcGlass \u00b7 TV-local preview \u00b7 " + this.instanceSerial + " \u00b7 " + this.apps.length + " apps" + (this.catalogDebug ? " \u00b7 H" + (typeof this.catalogDebug.hotelBlockCount === "number" ? this.catalogDebug.hotelBlockCount : "?") + " D" + (typeof this.catalogDebug.deletedCount === "number" ? this.catalogDebug.deletedCount : "?") : "")]) : null,
          h("div", { style: box(1090, 24, 140, 34, { fontSize: "21px", fontWeight: "700", textAlign: "right", textShadow: "0 1px 6px rgba(0,0,0,.75)" }) }, [time]),
          this.toast ? h("div", { attrs: { role: "status" }, style: box(290, 66, 700, 54, { borderRadius: "12px", padding: "14px 18px", textAlign: "center", background: "rgba(10,12,16,.9)", fontSize: "17px" }) }, [this.toast]) : null,
          this.confirmStock ? h("div", { style: box(0, 0, 1280, 720, { background: "rgba(4,6,12,.8)", display: "flex", alignItems: "center", justifyContent: "center" }) }, [h("div", { attrs: { role: "dialog", "aria-label": "Return to stock Home?" }, style: { width: "560px", padding: "32px", borderRadius: "24px", background: "#121b2a", textAlign: "center", boxShadow: "0 24px 70px rgba(0,0,0,.45)" } }, [
            h("div", { style: { fontSize: "25px", marginBottom: "30px" } }, ["Return to stock Home?"]),
            h("div", { style: { display: "flex", justifyContent: "center", gap: "24px" } }, ["Cancel", "Return to stock Home"].map(function (label, index) {
              return h("div", { attrs: { role: "button", "aria-label": label }, style: { padding: "16px", borderRadius: "12px", background: vm.confirmIndex === index ? "#3b5373" : "#202c3d", transform: vm.confirmIndex === index ? "scale(1.04)" : "none", fontSize: "18px" } }, [label]);
            }))
          ])]) : null
        ]);
        return h("div", { attrs: { "data-arcglass-instance": String(this.instanceSerial) }, style: { position: "absolute", left: "0", top: "0", right: "0", bottom: "0", overflow: "hidden", color: "#eef2f8", backgroundColor: "#04060c", backgroundImage: wallpaperCss, backgroundSize: "cover", backgroundPosition: "center", fontFamily: "Roboto, Segoe UI, Helvetica Neue, Arial, sans-serif", userSelect: "none" } }, [stage]);
      }
    };
  }
  if (typeof module !== "undefined" && module.exports) module.exports = create;
  else root.ArcGlassStockComponent = create;
}(typeof self !== "undefined" ? self : this));
