"use strict";
const fs = require("fs");
const paths = ["/etc/rc.d/rc.local", "/etc/rc.local", "/etc/init.d/rcS", "/usr/local/scripts/start-hisense.sh", "/var/local/otaTest.sh"];
module.exports = async function () {
  const out = { uid: process.getuid(), gid: process.getgid(), paths: [] };
  for (const path of paths) {
    const item = { path };
    try {
      const st = fs.statSync(path);
      item.stat = { uid: st.uid, gid: st.gid, mode: (st.mode & 0o7777).toString(8), size: st.size };
      try {
        const content = fs.readFileSync(path, "utf8");
        item.readable = true;
        item.bytes = content.length;
        item.lines = content.split(/\r?\n/).filter(line => /otaTest|rc\.local|\/var\/local/i.test(line)).slice(0, 20);
      } catch (e) { item.readError = e.code || e.message; }
    } catch (e) { item.statError = e.code || e.message; }
    out.paths.push(item);
  }
  return { ret: true, msg: JSON.stringify(out) };
};
