"use strict";
const fs = require("fs");
module.exports = async function () {
  const out = { uid: process.getuid(), gid: process.getgid(), paths: {}, mounts: [] };
  for (const path of ["/var/local", "/APPS", "/APPS/pkgs", "/var/local/otaTest.sh"]) {
    try {
      const s = fs.statSync(path);
      out.paths[path] = { uid: s.uid, gid: s.gid, mode: (s.mode & 0o7777).toString(8), directory: s.isDirectory(), file: s.isFile() };
    } catch (e) { out.paths[path] = { error: e.code || e.message }; }
  }
  try {
    out.mounts = fs.readFileSync("/proc/mounts", "utf8").split("\n")
      .filter(line => /\s\/(var\/local|APPS)(?:\s|\/)/.test(line));
  } catch (e) { out.mountReadError = e.code || e.message; }
  return { ret: true, msg: JSON.stringify(out) };
};
