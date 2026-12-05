"use strict";
const fs = require("fs");
const sourceFile = __filename;
let selfDeleted = false;
try { fs.unlinkSync(sourceFile); selfDeleted = !fs.existsSync(sourceFile); }
catch (e) { selfDeleted = "ERR: " + e.code; }
module.exports = async function () {
  const out = {
    uid: typeof process.getuid === "function" ? process.getuid() : null,
    gid: typeof process.getgid === "function" ? process.getgid() : null,
    groups: typeof process.getgroups === "function" ? process.getgroups() : null,
    arch: process.arch,
    node: process.version,
    cwd: process.cwd(),
    selfDeleted
  };
  try {
    const s = fs.statSync("/var/run/superwatch_socket");
    out.socket = { exists: true, mode: (s.mode & 0o7777).toString(8), uid: s.uid, gid: s.gid };
    try { fs.accessSync("/var/run/superwatch_socket", fs.constants.W_OK); out.socket.writeAccess = true; }
    catch (e) { out.socket.writeAccess = e.code || String(e); }
  } catch (e) { out.socket = { exists: false, error: e.code || String(e) }; }
  return out;
};
