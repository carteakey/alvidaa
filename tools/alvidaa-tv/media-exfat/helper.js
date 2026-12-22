// ALVIDAA-EXFAT helper for the VIDAA Media app (hi-media).
//
// Injected by tools/alvidaa-tv/media-exfat/patch-media-app.py into
// apps/hi-media/js/app.js.  The stock Media app only shows the volumes the
// platform mounted itself, and on this firmware the platform cannot mount
// exFAT.  Our FUSE driver mounts the stick at the platform USB path
// (/mnt/usb/sda), so this helper:
//
//   - adds that volume to the app's device list (the tile),
//   - answers the file reads for it from tvfiles, the loopback file service
//     on the TV (127.0.0.1:8099).  The service is the only thing that can
//     see the FUSE mount: the platform file api returns nothing for it.
//   - follows the stick: when it is ejected the tile goes away and the app
//     closes the file browser it opened on the drive, when the drive comes
//     back the tile returns.
//
// The volume label comes from the same service, so the tile carries the
// name of the partition without the app having to know it.

window.__alvidaaExfat = (function () {
  "use strict";

  var CFG = {
    deviceId: "FSL2://6B23-85FB",
    uuid: "6B23-85FB",
    mount: "/mnt/usb/sda",
    base: "http://127.0.0.1:8099"
  };

  var LOG_PATH = "HiMedia/alvidaa-exfat.log";

  // The platform's own USB event constants (MODELJS_DEFINE):
  //   USB_STATE_ADDED = 1, USB_STATE_REMOVED = 2
  // The Media app only reacts to a removal when it is handed
  // USB_STATE_REMOVED, so the eject has to use 2.
  var USB_STATE_ADDED = 1;
  var USB_STATE_REMOVED = 2;

  var label = "USB";     // the volume label, from the service
  var present = null;    // null = not known yet
  var sdk = null;        // the app module: XC.toast, ag.t
  var refresh = null;    // the app's refreshDeviceList
  var timer = null;
  var logLines = [];
  var logger = null;

  function fileApi() {
    try {
      var biz = self._V_SDK_ && self._V_SDK_.biz;
      if (biz && biz.file) { return biz.file; }
    } catch (e) {}
    return null;
  }

  // The app's own log file, next to the other files the app writes in the
  // UI root, so the diagnostics can be read without the system log.
  function writeLogFile(line) {
    try {
      var f = fileApi();
      if (!f || !f.writeSync || !f.PATH) { return; }
      logLines.push(line);
      if (logLines.length > 200) { logLines.shift(); }
      f.writeSync(LOG_PATH, logLines.join("\n"), f.PATH.UI);
    } catch (e) {}
  }

  function log() {
    var msg = "[ALVIDAA-EXFAT]";
    for (var i = 0; i < arguments.length; i++) {
      var a = arguments[i];
      msg += " " + (typeof a === "string" ? a : JSON.stringify(a));
    }
    try {
      var l = logger;
      if (!l) {
        var biz = self._V_SDK_ && self._V_SDK_.biz;
        if (biz && biz.Logger) { l = logger = new biz.Logger("alvidaa-exfat"); }
      }
      if (l && l.always) { l.always(msg); } else { console.log(msg); }
    } catch (e) {
      try { console.log(msg); } catch (e2) {}
    }
    writeLogFile(msg);
  }

  function owns(dev) {
    if (!dev) { return false; }
    var s = String(dev);
    return s === CFG.deviceId || s === CFG.uuid || s === CFG.mount ||
      s.indexOf(CFG.uuid) >= 0;
  }

  // The stock app walks folders by handing the folder row path back to the
  // reader as the sub path.  Our rows carry a URL, so the sub path can come
  // back in several shapes; normalise them all to a path under the mount.
  function rel(sub) {
    var s = String(sub === null || sub === undefined ? "/" : sub);
    s = s.replace(/^file:\/\//, "");
    if (s.indexOf(CFG.mount) === 0) { s = s.substring(CFG.mount.length); }
    if (s.indexOf(CFG.deviceId) === 0) { s = s.substring(CFG.deviceId.length); }
    if (s.charAt(0) !== "/") { s = "/" + s; }
    while (s.length > 1 && s.charAt(s.length - 1) === "/") { s = s.substring(0, s.length - 1); }
    return s || "/";
  }

  // DIRECTORY.FIELD_TYPE_* as the app uses them: folder 64, video 4,
  // audio 8, photo 16, text 256.
  var TYPES = {
    video: 4, audio: 8, photo: 16, text: 256, dir: 64
  };

  // The native player reads the FUSE mount straight from the platform USB
  // path, so that is the URL the rows carry.
  function urlFor(p) {
    return "file://" + CFG.mount + p;
  }

  function httpGet(url) {
    return new Promise(function (resolve, reject) {
      var done = false;
      function finish(ok, body) {
        if (done) { return; }
        done = true;
        if (ok) { resolve(body); } else { reject(new Error("request failed: " + body)); }
      }
      try {
        if (typeof XMLHttpRequest === "function") {
          var x = new XMLHttpRequest();
          var to = setTimeout(function () { finish(false, "timeout"); }, 4000);
          // Only onload finishes the request: in this runtime the readyState
          // 4 event can arrive before the status is known, and finishing there
          // would throw a good response away.
          x.onload = function () {
            clearTimeout(to);
            finish(x.status >= 200 && x.status < 300, x.responseText);
          };
          x.onerror = function () {
            clearTimeout(to);
            finish(false, "xhr error");
          };
          x.open("GET", url, true);
          x.send(null);
          return;
        }
      } catch (e) {
        log("XMLHttpRequest threw: " + (e && e.message));
      }
      finish(false, "no http client in this runtime");
    });
  }

  function row(p, name, type, size, mtime) {
    return {
      fileType: TYPES[type] === undefined ? 256 : TYPES[type],
      tempPath: urlFor(p),
      tempName: name,
      tempTime: mtime || 0,
      tempSize: size || 0
    };
  }

  // The runtime may hand the body over wrapped in a JSON array, so take the
  // first object out of it instead of trusting the shape.
  function parseJsonLoose(t) {
    var s = String(t);
    var i = s.indexOf("{");
    var j = s.lastIndexOf("}");
    if (i >= 0 && j > i) { return JSON.parse(s.substring(i, j + 1)); }
    return JSON.parse(s);
  }

  function listRel(r) {
    var url = CFG.base + "/list?path=" + encodeURIComponent(r);
    return httpGet(url).then(function (t) {
      var j = parseJsonLoose(t);
      var items = (j && j.items) || [];
      var out = [];
      for (var i = 0; i < items.length; i++) {
        var it = items[i];
        var p = (r === "/" ? "" : r) + "/" + it.name;
        out.push(row(p, it.name, it.type, it.size, it.mtime));
      }
      return out;
    });
  }

  // A stand-in for the platform reader: the app only uses read() and
  // destroy() on it.
  function reader(dev, sub, keyword, limit) {
    return {
      read: function () {
        return listRel(rel(sub)).then(function (rows) {
          if (keyword) {
            var k = String(keyword).toLowerCase();
            rows = rows.filter(function (r) {
              return String(r.tempName).toLowerCase().indexOf(k) >= 0;
            });
          }
          if (limit > 0 && rows.length > limit) { rows = rows.slice(0, limit); }
          log("reader " + rel(sub) + " rows " + rows.length);
          return rows;
        }).catch(function (e) {
          // The drive cannot be read (the service is down, the mount is
          // gone): say so, the platform's own way, instead of showing an
          // empty folder with no explanation.
          log("reader failed: " + (e && e.message));
          toastKey("DMP0341");
          return [];
        });
      },
      destroy: function () {}
    };
  }

  // The platform's own USB entries carry path (the FSL2 locator), usbUrl
  // (the mount point), DiskUUID, name and deviceName (the volume name).
  // The Media app reads deviceName for the tile and deviceId for the
  // locator, so the entry has to look like the stock one.
  function deviceEntry() {
    return {
      deviceId: CFG.deviceId,
      deviceName: label,
      name: label,
      deviceType: "usb",
      path: CFG.deviceId,
      usbUrl: CFG.mount,
      DiskUUID: CFG.uuid
    };
  }

  // The device list the Media app shows comes from the system-ui usb app,
  // which only knows the volumes the platform mounted.  Add ours, once, and
  // only while the stick is really there.
  function withDevice(list) {
    var out = [];
    if (list && list.length) {
      for (var i = 0; i < list.length; i++) {
        if (!owns(list[i] && list[i].deviceId)) { out.push(list[i]); }
      }
    }
    if (present !== false) { out.push(deviceEntry()); }
    return out;
  }

  // The uuid -> mount point map the app uses to turn a locator into a
  // file:// URL.
  function withPathMap(m) {
    try {
      if (!m || !m.set) { m = new Map(); }
      m.set(CFG.uuid, CFG.mount);
      m.set(CFG.deviceId, CFG.mount);
    } catch (e) { log("withPathMap failed: " + (e && e.message)); }
    return m;
  }

  // The platform's own wording, from the language pack the app already
  // loads: DMP0196 "[Device name] has been connected", DMP0341 "No USB
  // device".
  function i18n(key) {
    try {
      return sdk && sdk.ag && sdk.ag.t ? sdk.ag.t(key) : "";
    } catch (e) { return ""; }
  }

  // The toast takes a key or a text - XC.toast({k:...}) / XC.toast({txt:...}).
  function toastKey(key) {
    try {
      if (sdk && sdk.XC && sdk.XC.toast) { sdk.XC.toast({ k: key }); }
    } catch (e) { log("toast failed: " + (e && e.message)); }
  }

  function toastText(text) {
    try {
      if (sdk && sdk.XC && sdk.XC.toast) { sdk.XC.toast({ txt: text }); }
    } catch (e) { log("toast failed: " + (e && e.message)); }
  }

  function applyPresence(mounted, newLabel) {
    var renamed = false;
    if (newLabel && newLabel !== label) {
      label = newLabel;
      renamed = true;
    }
    if (present === mounted) {
      // The tile carries the volume name, so a new label has to be pushed
      // into the device list as well.
      if (renamed) { rebuild(); }
      return;
    }
    present = mounted;
    log("usb " + (mounted ? "inserted" : "ejected") + " (" + label + ")");
    if (refresh) {
      try {
        // The refresh rebuilds the device list (our entry is added or
        // dropped) and, on a removal, makes the app close the file browser
        // it opened on the drive.
        refresh({
          eventType: mounted ? USB_STATE_ADDED : USB_STATE_REMOVED,
          devicePath: CFG.deviceId
        });
      } catch (e) { log("refresh failed: " + (e && e.message)); }
    }
    if (mounted) {
      var s = i18n("DMP0196");
      if (s) { toastText(s.replace(/\[.*?\]/g, label)); }
    } else {
      toastKey("DMP0341");
    }
  }

  // Ask the app to rebuild its device list (the tile names).
  function rebuild() {
    if (!refresh) { return; }
    try {
      refresh({ eventType: USB_STATE_ADDED, devicePath: CFG.deviceId });
    } catch (e) { log("rebuild failed: " + (e && e.message)); }
  }

  function poll() {
    httpGet(CFG.base + "/status").then(function (t) {
      var j = parseJsonLoose(t);
      applyPresence(!!j.mounted, j.label);
    }).catch(function (e) {
      log("status poll failed: " + (e && e.message));
    });
  }

  function startPoll() {
    if (timer) { return; }
    poll();
    timer = setInterval(poll, 3000);
  }

  // Called from the patched refreshDeviceList: it hands us the app module
  // (for the toast and the language pack) and the refresh function itself.
  function onList(sdkModule, refreshFn) {
    sdk = sdkModule;
    refresh = refreshFn;
    startPoll();
  }

  function probe() {
    listRel("/").then(function (rows) {
      log("listing ok: " + rows.length + " rows");
    }).catch(function (e) {
      log("listing failed: " + (e && e.message));
    });
  }

  return {
    owns: owns,
    reader: reader,
    withDevice: withDevice,
    withPathMap: withPathMap,
    onList: onList,
    probe: probe
  };
})();
