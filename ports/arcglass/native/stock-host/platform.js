/* ArcGlass embedded platform adapter, 50A6Q / V0000.09.61B.Q0721.
 * Source contracts verified against private target files; no vendor code here.
 * Based on alvidaa native-platform-75u8qtuk.js at 4bbf060.
 *
 * MIT License
 * Copyright (c) 2026 Kartikey Chauhan
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
(function (root) {
  "use strict";
  var EVENTS = ["o2n://sdk/init-finished", "o2n://app-service/all-apps-changed",
    "o2n://all-inputs/inputs-data-changed", "o2n://sdk/str-resuming"];
  var DELAYS = [250, 500, 1000, 2000, 4000, 8000];
  // Identities accepted on this TV in the earlier six-app native trials.
  // Display labels are fallbacks; these never insert or authorize an app.
  var LABELS = { "2568": "Stremio Lite", "sidee_nuvio_linux": "Nuvio Linux",
    "3": "YouTube", "351": "Apple TV", "1": "Netflix", "2256": "Spotify" };
  function identifier(value) {
    return (typeof value === "string" && value.trim() !== "") ||
      (typeof value === "number" && isFinite(value));
  }
  function text(value) { return typeof value === "string" ? value.trim() : ""; }
  function knownLabel(appId) {
    var key = String(appId);
    return Object.prototype.hasOwnProperty.call(LABELS, key) ? LABELS[key] : "";
  }
  function displayName(row, appId) {
    // The actual SDK contract is appName. Installed metadata originates in
    // Title, and cloud metadata originates in showInfo.title. Do not stringify
    // localization objects as '[object Object]' or discard their valid app ID.
    return text(row.appName) || text(row.AppName) || text(row.Title) || text(row.showInfo && row.showInfo.title) ||
      knownLabel(appId) || String(appId);
  }
  function normalizeApps(raw) {
    var result = [], seen = Object.create(null);
    var summary = { rawAppCount: raw.length, appCount: 0, invalidIdCount: 0,
      appNameTypes: { string: 0, object: 0, other: 0 }, knownIds: [] };
    raw.forEach(function (row) {
      if (!row || typeof row !== "object" || !identifier(row.appId)) { summary.invalidIdCount++; return; }
      var kind = typeof row.appName === "string" ? "string" : row.appName && typeof row.appName === "object" ? "object" : "other";
      summary.appNameTypes[kind]++;
      var key = String(row.appId);
      if (seen[key]) return;
      seen[key] = true;
      var app = {};
      Object.keys(row).forEach(function (field) {
        if (field !== "__proto__" && field !== "constructor" && field !== "prototype") app[field] = row[field];
      });
      app.appName = displayName(row, row.appId);
      // The source-backed allAppsInfo cache uses these capitalized fields.
      // Support them if a native record supplies them, preserving exact values
      // and preserving an explicit lowercase empty URL or zero store type.
      if (row.url == null && row.URL != null) app.url = row.URL;
      if (row.storeType == null && row.StoreType != null) app.storeType = row.StoreType;
      result.push(app);
      if (Object.prototype.hasOwnProperty.call(LABELS, key)) summary.knownIds.push(key);
    });
    summary.appCount = result.length;
    return { apps: result, summary: summary };
  }
  function create(sdk, onUpdate, options) {
    options = options || {};
    if (!sdk || !sdk.me || !sdk.message || typeof onUpdate !== "function") {
      throw new Error("Embedded SDK and update callback are required");
    }
    // Q0721 emits this during stock Home activation. Delivery to this adapter
    // still needs a device test. Use it only to refresh the catalog.
    var events = EVENTS.slice();
    if (options.launcherShowEvent === true) events.push("o2n://launcher/show");
    var running = false, reading = false, timer = null, attempt = 0;
    var subscriptions = [], apps = [], sources = [], catalog = null, diagnosticSamples = 0, lastDiagnostic = null;
    function knownIds(list, records) {
      var found = [], seen = Object.create(null);
      for (var i = 0; i < list.length && i < 512; i++) {
        var id = records ? list[i] && list[i].appId : list[i];
        if (!identifier(id)) continue;
        var key = String(id);
        if (!seen[key] && Object.prototype.hasOwnProperty.call(LABELS, key)) { seen[key] = true; found.push(key); }
      }
      return found;
    }
    function readDiagnostics() {
      if (options.diagnostics !== true || diagnosticSamples >= 3) return null;
      var data = { sample: ++diagnosticSamples, hotelBlockCount: null, hotelBlockKnownIds: [],
        deletedType: "unavailable", deletedCount: null, deletedKnownIds: [], errors: [] };
      try {
        var hotel = list("app-service", "getAppList", { sceneCode: "HotelBlock" });
        data.hotelBlockCount = hotel.length; data.hotelBlockKnownIds = knownIds(hotel, true);
      } catch (_) { data.errors.push("hotelBlock"); }
      try {
        if (typeof options.readDeletedData !== "function") throw new Error("Missing read-only storage reader");
        var deleted = options.readDeletedData();
        data.deletedType = deleted === null ? "null" : Array.isArray(deleted) ? "array" : typeof deleted;
        if (Array.isArray(deleted)) { data.deletedCount = deleted.length; data.deletedKnownIds = knownIds(deleted, false); }
      } catch (_) { data.errors.push("delData"); }
      return data;
    }
    function cancel() { if (timer !== null) clearTimeout(timer); timer = null; }
    function list(module, key, arg) {
      var reply = sdk.me.req(module).getData(key, arg);
      if (!reply || !Array.isArray(reply.result)) throw new Error(module + "." + key + " returned no list");
      return reply.result.slice();
    }
    function stop() {
      running = false;
      cancel();
      var subscribed = subscriptions;
      subscriptions = [];
      subscribed.forEach(function (event) { sdk.message.off(event, changed); });
    }
    function refresh() {
      if (!running) return;
      cancel();
      reading = true;
      var errors = [];
      try {
        var parsed = normalizeApps(list("app-service", "getAppList", { sceneCode: "launcher" }));
        apps = parsed.apps;
        catalog = parsed.summary;
        // Successful main read guarantees app-service has constructed its SDK.
        // Extra reads are diagnostic only and never supply launchable records.
        var diagnostic = readDiagnostics();
        if (diagnostic) lastDiagnostic = diagnostic;
        if (lastDiagnostic) catalog.debug = lastDiagnostic;
      }
      catch (error) { errors.push("Apps: " + String(error.message || error).slice(0, 256)); }
      try { sources = list("all-inputs", "getAllInputsData"); }
      catch (error) { errors.push("Inputs: " + String(error.message || error).slice(0, 256)); }
      reading = false;
      var waiting = errors.length > 0 || apps.length === 0 || sources.length === 0;
      var retrying = waiting && attempt < DELAYS.length;
      if (retrying) timer = setTimeout(refresh, DELAYS[attempt++]);
      try { onUpdate({ apps: apps.slice(), sources: sources.slice(), errors: errors,
        waiting: waiting, retrying: retrying, catalog: catalog }); }
      catch (_) { /* Keep SDK listeners independently stoppable after UI errors. */ }
    }
    function changed() {
      if (!running || reading) return;
      attempt = 0;
      cancel();
      timer = setTimeout(refresh, 0);
    }
    function active() { if (!running) throw new Error("ArcGlass platform is inactive"); }
    function pick(detail, item, key, fallback) {
      if (detail[key] != null) return detail[key];
      if (item[key] != null) return item[key];
      return fallback;
    }
    function pickAlias(detail, item, key, alias, fallback) {
      if (detail[key] != null) return detail[key];
      if (detail[alias] != null) return detail[alias];
      if (item[key] != null) return item[key];
      if (item[alias] != null) return item[alias];
      return fallback;
    }
    return {
      start: function () {
        if (running) return;
        running = true;
        attempt = 0;
        try {
          events.forEach(function (event) {
            sdk.message.on(event, changed);
            subscriptions.push(event);
          });
          refresh();
        } catch (error) { stop(); throw error; }
      },
      stop: stop,
      refresh: changed,
      openSettings: function () {
        active();
        return sdk.me.req("setting").open("settings");
      },
      launchApp: function (appId) {
        active();
        if ((typeof appId !== "string" && typeof appId !== "number") || String(appId).trim() === "" ||
          (typeof appId === "number" && !isFinite(appId))) {
          throw new Error("Invalid app ID");
        }
        var item = apps.filter(function (app) { return app && String(app.appId) === String(appId); })[0];
        if (!item) throw new Error("App is not in the current native app list");
        var response = sdk.me.req("app-service").getData("getAppInfo",
          { appId: String(appId), url: "", checkRange: 1 });
        var info = response && response.result;
        if (info !== true && (!info || typeof info !== "object" || Array.isArray(info))) {
          throw new Error("App is unavailable or restricted");
        }
        var detail = info === true ? {} : info;
        if (detail.appId != null && String(detail.appId) !== String(appId)) throw new Error("App details do not match");
        if ((detail.AppId != null && String(detail.AppId) !== String(appId)) ||
          (detail.Id != null && String(detail.Id) !== String(appId))) throw new Error("App details do not match");
        var url = pickAlias(detail, item, "url", "URL", "");
        if (typeof url !== "string") throw new Error("Native app URL is not a string");
        var storeType = pickAlias(detail, item, "storeType", "StoreType", pick(detail, item, "openMode", 0));
        if (!(typeof storeType === "string" || typeof storeType === "number" && isFinite(storeType))) {
          throw new Error("Native app store type is not a scalar");
        }
        var command = sdk.apc && sdk.apc.CMDMETHOD && sdk.apc.CMDMETHOD.LAUNCHER_RECOMMEND;
        // APC keeps its parental PIN, EULA and hotel checks. Never set bypass flags.
        return sdk.apc.start({ name: displayName(detail, appId) === String(appId) ? item.appName : displayName(detail, appId),
          appId: pick(detail, item, "appId", appId), url: url,
          storeType: storeType,
          startMethod: command == null ? "52" : command,
          typeCode: String(pick(detail, item, "typeCode", "600002")), rateInfo: "" });
      },
      changeSource: function (sourceId) {
        active();
        if (!((typeof sourceId === "string" && sourceId.trim() !== "") ||
          (typeof sourceId === "number" && isFinite(sourceId))) ||
          !sources.some(function (source) { return source && source.sourceId === sourceId; })) {
          throw new Error("Input is not in the current native source list");
        }
        return sdk.me.req("all-inputs").invoke("changeSourceTo", sourceId, "launcher");
      }
    };
  }
  if (typeof module !== "undefined" && module.exports) module.exports = create;
  else root.ArcGlassStockPlatform = create;
}(typeof self !== "undefined" ? self : this));
