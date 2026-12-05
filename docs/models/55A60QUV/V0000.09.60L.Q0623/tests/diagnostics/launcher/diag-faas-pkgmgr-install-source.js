"use strict";
const fs = require("fs");
module.exports = async function () {
  const out = { uid: process.getuid(), files: {} };
  const base = "/APPS/pkgs/tv.vidaa.jsservice.system/CHA/services/pkgmgr/";
  for (const name of ["PackageInstall.js", "PackageInstallQueue.js", "StateMachine.js"]) {
    const path = base + name;
    try {
      const src = fs.readFileSync(path, "utf8"), snippets = [], re = /sendMsgToSuperwatch|installNewApps|debugInstall|installApplication|opkg_install|commandId|appconfig|appConfig/ig;
      let m;
      while ((m = re.exec(src)) && snippets.length < 12) snippets.push(src.slice(Math.max(0, m.index - 500), Math.min(src.length, m.index + 1300)));
      out.files[name] = { bytes: Buffer.byteLength(src), snippets };
    } catch(e) { out.files[name] = { error: e.code || e.message }; }
  }
  return { ret: true, msg: JSON.stringify(out) };
};
