"use strict";
const fs = require("fs");
module.exports = async function () {
  const out = { uid: process.getuid(), excerpts: {} };
  const specs = [
    ["superwatch", "/APPS/pkgs/tv.vidaa.jsservice.system/CHA/services/pkgmgr/SuperwatchCtrl.js", [/async function sendMsgToSuperwatch/, /function sendMsgToSuperwatch/, /sendMsgToSuperwatch\s*=/]],
    ["authority", "/APPS/pkgs/tv.vidaa.jsservice.system/CHA/services/pkgmgr/Authority.js", [/RunIpkInstall/, /installApps\s*\(/, /sendMsgToSuperwatch\(cmd, ['\"]82/]]
  ];
  for (const [name, path, patterns] of specs) {
    try {
      const src = fs.readFileSync(path, "utf8"), snippets = [];
      for (const re of patterns) {
        const m = re.exec(src);
        snippets.push({ pattern: String(re), text: m ? src.slice(Math.max(0, m.index - 400), Math.min(src.length, m.index + 3200)) : "not found" });
      }
      out.excerpts[name] = snippets;
    } catch (e) { out.excerpts[name] = { error: e.code || e.message }; }
  }
  return { ret: true, msg: JSON.stringify(out) };
};
