"use strict";
const fs = require("fs");
const targets = [
  "/APPS/pkgs/tv.vidaa.jsservice.system/CHA/services/pkgmgr/Authority.js",
  "/APPS/pkgs/tv.vidaa.jsservice.system/CHA/services/pkgmgr/SuperwatchCtrl.js",
  "/APPS/pkgs/tv.vidaa.jsservice.system/CHA/services/pkgmgr/index.js"
];
module.exports = async function () {
  const out = { uid: process.getuid(), files: {} };
  for (const path of targets) {
    try {
      const source = fs.readFileSync(path, "utf8");
      const matches = [];
      const re = /superwatch|authorized|authorize|unauthorized|RunIpkInstall|sendMsgToSuperwatch|82:|83:|85:/ig;
      let m;
      while ((m = re.exec(source)) && matches.length < 18) {
        matches.push(source.slice(Math.max(0, m.index - 220), Math.min(source.length, m.index + 420)));
      }
      out.files[path] = { bytes: Buffer.byteLength(source), matches, error: matches.length ? undefined : "no selected strings" };
    } catch (e) { out.files[path] = { error: e.code || e.message }; }
  }
  return { ret: true, msg: JSON.stringify(out) };
};
