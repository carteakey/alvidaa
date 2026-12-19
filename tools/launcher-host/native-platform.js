/* Native VIDAA data adapter. No browser/bridge transport.
 * This is the adapter the native Homes read the TV through: it asks the
 * vendor's own app-service and all-inputs modules for the lists, and it
 * tells the component when they change. The contracts are source-verified
 * against the vendor bundle; the hardware behaviour is in the findings.
 */
(function (root) {
  "use strict";
  function createNativePlatform(sdk, onUpdate) {
    var events = [
      "o2n://sdk/init-finished",
      "o2n://app-service/all-apps-changed",
      "o2n://all-inputs/inputs-data-changed",
      "o2n://sdk/str-resuming",
      "o2n://launcher/show"
    ];
    var delays = [250, 500, 1000, 2000, 4000, 8000];
    var apps = [], sources = [], running = false, reading = false, timer = null, attempt = 0, resuming = false;
    // The app service's own vocabulary moved with the firmware: 09.62
    // dropped getCurrentShowApps for getAppList({sceneCode:"launcher"}) and
    // removeOneAppByLauncher for removeApp (the 09.62 contract). The key that
    // answers the app list names the generation, so the other call follows
    // it instead of guessing.
    var appKey = "getCurrentShowApps";

    function readList(module, key, argument) {
      var response = sdk.me.req(module).getData(key, argument);
      if (!response || !Array.isArray(response.result)) {
        throw new Error(module + "." + key + " did not return a list");
      }
      return response.result.slice();
    }
    // One read that never throws: a key this firmware does not know must
    // not hide the answer the other key has. The problems are kept for the
    // error the Home shows when neither key answers.
    function attemptList(module, key, argument, problems) {
      try {
        var response = sdk.me.req(module).getData(key, argument);
        if (!response || !Array.isArray(response.result)) {
          problems.push(module + "." + key + " did not return a list");
          return null;
        }
        return response.result.slice();
      } catch (error) {
        problems.push(module + "." + key + ": " + error.message);
        return null;
      }
    }
    // The app list: the older key first, because the generations that
    // answer it must keep exactly the behaviour they had. When it is gone
    // (09.62) the newer key answers instead. An empty list is a real answer
    // only when both keys are empty - the Home must not say "the TV reports
    // no apps" on a TV that has them.
    function readApps() {
      var problems = [];
      var older = attemptList("app-service", "getCurrentShowApps", "Launcher", problems);
      if (older && older.length) { appKey = "getCurrentShowApps"; return older; }
      var newer = attemptList("app-service", "getAppList", { sceneCode: "launcher" }, problems);
      if (newer && newer.length) { appKey = "getAppList"; return newer; }
      // Both answers empty: the generation is the one the service knows,
      // and the newer key wins - the older one only answers on a
      // firmware that still has it, and a key the service does not know
      // answers with an empty list on some builds.
      if (newer) { appKey = "getAppList"; return newer; }
      if (older) { appKey = "getCurrentShowApps"; return older; }
      throw new Error(problems.join("; ") || "app-service did not return an app list");
    }
    // The record of one app. 09.62 renamed the call: getAppInfoByAppId is
    // gone there and getAppInfo({appId,url,checkRange}) answers instead
    // (the 09.62 contract). The app list key names the generation, so the matching
    // call is asked first and the other one is the fallback.
    function readAppInfo(appId) {
      var argument = { appId: String(appId), url: "", checkRange: 1 };
      var calls = appKey === "getAppList"
        ? [["getAppInfo", argument], ["getAppInfoByAppId", argument]]
        : [["getAppInfoByAppId", argument], ["getAppInfo", argument]];
      for (var i = 0; i < calls.length; i++) {
        try {
          var response = sdk.me.req("app-service").getData(calls[i][0], calls[i][1]);
          if (response && response.result) return response.result;
        } catch (error) { /* the other key may still answer */ }
      }
      return null;
    }
    // How a home tile starts an app moved with the firmware: the older
    // generations start it with REMOTECONTROL, the 09.6x ones with the
    // launcher's own recommendation method ("52"). The apc service ignores
    // a start that carries the wrong one, so the app never opens (finding
    // 41).
    function launchMethod() {
      var methods = sdk.apc && sdk.apc.CMDMETHOD;
      if (appKey === "getAppList") {
        if (methods && methods.LAUNCHER_RECOMMEND != null) return methods.LAUNCHER_RECOMMEND;
        return "52";
      }
      return methods ? methods.REMOTECONTROL : 0;
    }
    function cancelTimer() {
      clearTimeout(timer);
      timer = null;
    }
    function refresh() {
      if (!running) return;
      cancelTimer();
      var errors = [];
      reading = true;
      // Keep the last good list on a failed read, but accept a successful empty
      // list (e.g. all apps removed). One failed service must not hide the other.
      try { apps = readApps(); }
      catch (error) { errors.push("Apps: " + error.message); }
      try { sources = readList("all-inputs", "getAllInputsData"); }
      catch (error) { errors.push("Inputs: " + error.message); }
      reading = false;
      var wasResuming = resuming;
      resuming = false;
      var waiting = errors.length > 0 || apps.length === 0 || sources.length === 0;
      // The retry does not give up while the TV has not answered yet: a slow
      // boot must not leave the Home saying "the TV reports no apps" on a TV
      // that has them (audit finding 6). The delay list is the fast start;
      // after it the retry settles down to one every 30 seconds.
      var retrying = waiting;
      if (retrying) {
        var delay = attempt < delays.length ? delays[attempt] : 30000;
        attempt++;
        timer = setTimeout(refresh, delay);
      }
      var payload = { apps: apps.slice(), sources: sources.slice(), errors: errors,
        waiting: waiting, retrying: retrying };
      if (wasResuming) payload.resuming = true;
      onUpdate(payload);
    }
    function changed() {
      if (!running || reading) return;
      // Coalesce notifications. Ignore synchronous notifications caused by our
      // own reads: otherwise lazy initialization can reset the retry budget.
      attempt = 0;
      cancelTimer();
      timer = setTimeout(refresh, 0);
    }
    function onStrResuming() {
      resuming = true;
      changed();
    }
    function stop() {
      if (!running) return;
      running = false;
      resuming = false;
      cancelTimer();
      events.forEach(function (event) {
        sdk.message.off(event, event === "o2n://sdk/str-resuming" ? onStrResuming : changed);
      });
    }
    return {
      start: function () {
        if (running) return;
        running = true;
        attempt = 0;
        try {
          events.forEach(function (event) {
            sdk.message.on(event, event === "o2n://sdk/str-resuming" ? onStrResuming : changed);
          });
          refresh();
        } catch (error) { stop(); throw error; }
      },
      stop: stop,
      refresh: changed,
      openSettings: function () {
        // 09.62 opens the settings without the virtual-key hint; the older
        // generations want it.
        if (appKey === "getAppList") return sdk.me.req("setting").open("settings");
        return sdk.me.req("setting").open("settings", { vk: "T" });
      },
      launchApp: function (appId) {
        if (!apps.some(function (app) { return app && String(app.appId) === String(appId); })) {
          throw new Error("App is not in the current native app list");
        }
        var app = readAppInfo(appId);
        if (!app || String(app.appId) !== String(appId)) throw new Error("App is unavailable or restricted");
        // APC owns parental PIN, EULA and hotel-mode checks. Never propagate
        // bypass flags from a UI record or invoke the lower-level app service.
        return sdk.apc.start({ name: app.appName || "", appId: app.appId,
          url: app.url || "",
          storeType: app.storeType != null ? app.storeType : app.openMode,
          startMethod: launchMethod(), typeCode: "600002", rateInfo: "" });
      },
      // The vendor's own uninstall, the call the stock Home makes when the
      // owner takes an app away from it (the app entrance's remove button:
      // invoke("removeOneAppByLauncher", {appId, url}) - the argument is the
      // APP, not a bare id, and the url is part of it). The app service
      // owns the store checks; nothing here bypasses them.
      removeApp: function (app) {
        if (!app || app.appId == null) throw new Error("No app to remove");
        var argument = { appId: String(app.appId), url: app.url || "" };
        // 09.62 renamed the vendor's remove call: removeOneAppByLauncher is
        // gone and removeApp takes the app plus the scene it came from. The
        // app list key names the generation, so use the matching call first
        // and fall back to the other one if this firmware refuses it.
        var newer = { appId: argument.appId, url: argument.url, from: "launcher" };
        var calls = appKey === "getAppList"
          ? [["removeApp", newer], ["removeOneAppByLauncher", argument]]
          : [["removeOneAppByLauncher", argument], ["removeApp", newer]];
        var failure = null;
        for (var i = 0; i < calls.length; i++) {
          try {
            return sdk.me.req("app-service").invoke(calls[i][0], calls[i][1]);
          } catch (error) { failure = error; }
        }
        throw failure || new Error("The TV refused to remove the app");
      },
      changeSource: function (sourceId) {
        var validId = (typeof sourceId === "string" && sourceId.trim() !== "") ||
          (typeof sourceId === "number" && isFinite(sourceId));
        if (!validId || !sources.some(function (source) { return source && source.sourceId === sourceId; })) {
          throw new Error("Input is not in the current native source list");
        }
        return sdk.me.req("all-inputs").invoke("changeSourceTo", sourceId, "launcher");
      }
    };
  }
  if (typeof module !== "undefined" && module.exports) module.exports = createNativePlatform;
  else root.AlvidaaNativePlatform = createNativePlatform;
}(typeof self !== "undefined" ? self : this));
