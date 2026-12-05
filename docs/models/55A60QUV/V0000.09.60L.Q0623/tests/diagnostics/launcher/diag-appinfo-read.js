"use strict";
/*
 * diag-appinfo-read.js — read-only registry probe for the 55A60QUV.
 *
 * Staged by diag-appinfo-read.html through the same FaaS fetchFile lane the
 * installer uses (uid 314). It reads the web-app registry and the native
 * package registry, reports shape/metadata/ids, and deletes itself before
 * returning. No writes to either registry.
 */
const fs = require("fs");
const SOURCE = __filename;
let selfDeleted = false;
try {
  fs.unlinkSync(SOURCE);
  selfDeleted = !fs.existsSync(SOURCE);
} catch (e) {
  selfDeleted = "ERR:" + e.code;
}

function statInfo(p) {
  try {
    const st = fs.statSync(p);
    return {
      path: p, exists: true, size: st.size, uid: st.uid, gid: st.gid,
      mode: (st.mode & 0o777).toString(8), mtime: st.mtime.toISOString()
    };
  } catch (e) {
    return { path: p, exists: false, error: e.code || String(e) };
  }
}

function readJson(p) {
  try {
    return { ok: true, value: JSON.parse(fs.readFileSync(p, "utf8")) };
  } catch (e) {
    return { ok: false, error: e.code || String(e) };
  }
}

module.exports = async function () {
  const out = {
    selfDeleted,
    uid: typeof process.getuid === "function" ? process.getuid() : null,
    gid: typeof process.getgid === "function" ? process.getgid() : null,
    targets: []
  };

  for (const p of ["/APPS/websdk/Appinfo.json", "/APPS/pkgs/appinfo.json"]) {
    const rec = statInfo(p);
    if (rec.exists) {
      const parsed = readJson(p);
      if (parsed.ok && parsed.value && Array.isArray(parsed.value.AppInfo)) {
        const list = parsed.value.AppInfo;
        rec.appInfoCount = list.length;
        rec.ids = list.map(a => a && a.Id);
        rec.homeEntries = list.filter(a => a && (
          a.Id === "vidaa-home" || a.AppName === "Home" || a.Title === "Home"));
        rec.customEntries = list.filter(a => a && a.StoreType === "custom");
      } else if (parsed.ok) {
        rec.parse = "no AppInfo array";
        rec.topKeys = Object.keys(parsed.value || {});
      } else {
        rec.parseError = parsed.error;
      }
    }
    out.targets.push(rec);
  }

  out.directory = statInfo("/APPS/websdk");
  out.sibling = statInfo("/APPS/websdk/hasgamehub.json");
  try {
    out.websdkDir = fs.readdirSync("/APPS/websdk").slice(0, 60);
  } catch (e) {
    out.websdkDirError = e.code || String(e);
  }

  return out;
};
