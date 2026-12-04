/* ARCGLASS_STOCK_ALPHA_PROBE_V1
 * Composition feasibility only: transparent Home plus a small identifying
 * input counter. No artwork, platform reads, application or source commands.
 */
(function (root) {
  "use strict";
  function counters() {
    if (!root.ArcGlassStockDebug) root.ArcGlassStockDebug = {
      instancesCreated: 0, activations: 0, deactivations: 0,
      currentInstance: null, lastActivationAt: null, handledCount: 0
    };
    return root.ArcGlassStockDebug;
  }
  function create(sdk, hooks) {
    hooks = hooks || {};
    var keys = sdk && sdk.key && sdk.key.KEYMAP || {};
    function is(code, name) { return keys[name] != null && code === keys[name]; }
    function active(vm) {
      return vm.active && vm._running &&
        (typeof hooks.isActive !== "function" || hooks.isActive(vm.$route)) &&
        sdk.router && sdk.router.isCurrentPathEqualTo("/Launcher");
    }
    function record(type, instance) {
      if (typeof hooks.record === "function") {
        try { hooks.record(type, String(instance)); } catch (_) { /* diagnostics cannot block keys */ }
      }
    }
    return {
      name: "ArcGlassAlphaControl",
      props: { active: { type: Boolean, default: true } },
      data: function () { return { instanceSerial: ++counters().instancesCreated, handledCount: 0 }; },
      mounted: function () { if (this.active) this.start(); },
      activated: function () { if (this.active) this.start(); },
      deactivated: function () { this.stop(); },
      beforeDestroy: function () { this.stop(); },
      watch: { active: function (value) { if (value) this.start(); else this.stop(); } },
      methods: {
        start: function () {
          if (this._running || !this.active) return;
          var vm = this;
          this._running = true;
          counters().activations++;
          counters().currentInstance = this.instanceSerial;
          counters().lastActivationAt = Date.now();
          this._keyDown = function (event) {
            if (!active(vm)) return;
            var code = event.keyCode;
            if (!is(code, "LEFT") && !is(code, "RIGHT") && !is(code, "UP") && !is(code, "DOWN") && !is(code, "ENTER")) return;
            vm.handledCount++;
            counters().handledCount = vm.handledCount;
            // Keep the embedded SDK's normal handled-result acknowledgment;
            // system keys continue through the vendor without interception.
            event.stopPropagation();
          };
          if (root.document && root.document.body) root.document.body.addEventListener("key-down", this._keyDown);
          root.ArcGlassStockScene = this;
          record("alpha-start", this.instanceSerial);
        },
        stop: function () {
          if (!this._running) return;
          this._running = false;
          counters().deactivations++;
          if (root.document && root.document.body && this._keyDown) root.document.body.removeEventListener("key-down", this._keyDown);
          this._keyDown = null;
          if (root.ArcGlassStockScene === this) root.ArcGlassStockScene = null;
          record("alpha-stop", this.instanceSerial);
        }
      },
      render: function (h) {
        return h("div", {
          attrs: { "data-arcglass-alpha-probe": String(this.instanceSerial) },
          style: { position: "absolute", left: "0", top: "0", width: "100%", height: "100%",
            backgroundColor: "rgba(0,0,0,0)", backgroundImage: "none", pointerEvents: "none" }
        }, [h("div", {
          attrs: { "data-arcglass-alpha-badge": String(this.instanceSerial), role: "status" },
          style: { position: "absolute", right: "30px", top: "24px", padding: "8px 14px",
            color: "#ffffff", backgroundColor: "rgba(0,0,0,.8)", border: "2px solid #ffffff",
            fontFamily: "Arial, sans-serif", fontSize: "24px", lineHeight: "30px", whiteSpace: "nowrap" }
        }, ["ArcGlass control \u00b7 " + this.instanceSerial + " \u00b7 Right/Left " + this.handledCount])]);
      }
    };
  }
  if (typeof module !== "undefined" && module.exports) module.exports = create;
  else root.ArcGlassStockComponent = create;
}(typeof self !== "undefined" ? self : this));
