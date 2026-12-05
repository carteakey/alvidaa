"use strict";
const fs = require("fs");
const path = "/var/local/.alvidaa-lane2-probe";
module.exports = async function () {
  const out = { uid: process.getuid(), gid: process.getgid(), path, steps: [] };
  try {
    const st = fs.statSync("/var/local");
    out.varLocal = { uid: st.uid, gid: st.gid, mode: (st.mode & 0o7777).toString(8), directory: st.isDirectory() };
  } catch (e) { out.varLocalError = e.code || e.message; }
  try {
    fs.writeFileSync(path, "alvidaa lane2 permission probe\n", { flag: "wx", mode: 0o600 });
    out.steps.push({ step: "create", ok: true });
    out.content = fs.readFileSync(path, "utf8");
    out.steps.push({ step: "readback", ok: out.content === "alvidaa lane2 permission probe\n" });
    fs.unlinkSync(path);
    out.steps.push({ step: "cleanup", ok: !fs.existsSync(path) });
  } catch (e) {
    out.steps.push({ step: "write-or-cleanup", ok: false, error: e.code || e.message });
    try { if (fs.existsSync(path)) fs.unlinkSync(path); out.cleanupAfterError = true; }
    catch (cleanupError) { out.cleanupAfterError = cleanupError.code || cleanupError.message; }
  }
  return { ret: out.steps.length > 0 && out.steps.every(s => s.ok), msg: JSON.stringify(out) };
};
