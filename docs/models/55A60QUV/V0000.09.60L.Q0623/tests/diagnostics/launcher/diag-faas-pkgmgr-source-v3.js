"use strict";
const fs = require("fs");
module.exports = async function () {
  const out = { uid: process.getuid(), excerpts: {} };
  const path = "/APPS/pkgs/tv.vidaa.jsservice.system/CHA/services/pkgmgr/Authority.js";
  try {
    const src = fs.readFileSync(path, "utf8"), calls = [];
    const re = /sendMsgToSuperwatch\s*\(/g; let m;
    while ((m = re.exec(src)) && calls.length < 16) calls.push(src.slice(Math.max(0, m.index - 800), Math.min(src.length, m.index + 1300)));
    out.excerpts.authorityCalls = calls;
  } catch(e) { out.excerpts.authorityError = e.code || e.message; }
  try {
    const src = fs.readFileSync("/APPS/pkgs/tv.vidaa.jsservice.system/CHA/services/pkgmgr/SuperwatchCtrl.js", "utf8");
    const at = src.indexOf("function sendMsgToSuperwatch(");
    out.excerpts.superwatchHandler = at < 0 ? "not found" : src.slice(at, Math.min(src.length, at + 5300));
  } catch(e) { out.excerpts.superwatchError = e.code || e.message; }
  return { ret: true, msg: JSON.stringify(out) };
};
