"use strict";
const fs = require("fs");
const paths = [
  "/bin/sh", "/bin/bash", "/openbox/bin/bash", "/usr/bin/bash", "/bin/busybox",
  "/usr/bin/busybox", "/usr/local/bin/busybox", "/usr/local/bin/iptables", "/sbin/iptables", "/usr/sbin/iptables", "/usr/local/bin/openssh",
  "/usr/local/bin/openssh/sshd", "/usr/local/bin/openssh/dropbear",
  "/usr/local/bin/openssh/startsshd.sh", "/usr/local/bin/openssh/starttelnetd.sh",
  "/APPS/doom.ipk", "/APPS/pkgs/tv.vidaa.app.alvidaa.doom/CHA/dropbear",
  "/APPS/pkgs/tv.vidaa.app.alvidaa.doom/CHA/dropbearkey",
  "/APPS/.re_sshd/dropbear-root", "/APPS/.alvidaa-doom/dropbear",
  "/var/local/tvtools/dropbear", "/var/local/alvidaa-doom/dropbear"
];
module.exports = async function () {
  const out = { uid: process.getuid(), paths: {} };
  for (const path of paths) {
    try {
      const s = fs.statSync(path);
      let link = null; try { link = fs.readlinkSync(path); } catch (_) {}
      out.paths[path] = { exists: true, uid: s.uid, gid: s.gid, mode: (s.mode & 0o7777).toString(8), size: s.size, directory: s.isDirectory(), link };
    } catch (e) { out.paths[path] = { exists: false, error: e.code || e.message }; }
  }
  try { out.rootPasswdEntry = fs.readFileSync("/etc/passwd", "utf8").split("\n").find(line => line.startsWith("root:")) || null; }
  catch (e) { out.rootPasswdError = e.code || e.message; }
  try { out.etcShells = fs.readFileSync("/etc/shells", "utf8").split("\n").filter(Boolean); }
  catch (e) { out.etcShellsError = e.code || e.message; }
  try { out.cpuinfo = fs.readFileSync("/proc/cpuinfo", "utf8").slice(0, 1200); }
  catch (e) { out.cpuinfoError = e.code || e.message; }
  try { out.busyboxElfHeader = fs.readFileSync("/usr/local/bin/busybox").subarray(0, 20).toString("hex"); }
  catch (e) { out.busyboxElfError = e.code || e.message; }
  return { ret: true, msg: JSON.stringify(out) };
};
