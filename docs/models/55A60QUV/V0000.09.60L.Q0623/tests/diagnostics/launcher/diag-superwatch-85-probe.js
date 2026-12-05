"use strict";
const fs = require("fs");
const net = require("net");
const crypto = require("crypto");
const RESULT = "/tmp/ipk_check_used_result";
const BUSY = [RESULT, "/tmp/ipk_install_status", "/tmp/ipk_uninstall_status"];
const sourceFile = __filename;
let selfDeleted = false;
try { fs.unlinkSync(sourceFile); selfDeleted = !fs.existsSync(sourceFile); }
catch (e) { selfDeleted = "ERR: " + e.code; }

module.exports = async function () {
  const busy = BUSY.filter(p => fs.existsSync(p));
  const out = { selfDeleted, busyBefore: busy };
  if (busy.length) { out.skipped = "temporary operation/result file already exists"; return out; }
  const sid = crypto.randomBytes(4).readUInt32LE(0) % 90 + 10;
  const message = `${sid}:85:${sid}`;
  out.sessionId = sid;
  out.request = "Superwatch 85 size query";
  return await new Promise(resolve => {
    let sock, buf = Buffer.alloc(0), expected = 0, done = false;
    const timer = setTimeout(() => finish({ socketError: "timeout" }), 9000);
    function finish(extra) {
      if (done) return;
      done = true; clearTimeout(timer);
      try { sock && sock.destroy(); } catch (_) {}
      Object.assign(out, extra || {});
      resolve(out);
    }
    try {
      sock = net.createConnection("/var/run/superwatch_socket", () => {
        const body = Buffer.from(message, "utf8"), header = Buffer.alloc(4);
        header.writeUInt32LE(body.length, 0);
        sock.write(Buffer.concat([header, body]));
      });
      sock.on("data", chunk => {
        buf = Buffer.concat([buf, chunk]);
        if (!expected && buf.length >= 4) { expected = buf.readUInt32LE(0); buf = buf.subarray(4); }
        if (expected > 0 && buf.length >= expected) {
          const response = buf.subarray(0, expected).toString("utf8");
          const parts = response.split(":");
          out.socketReply = response;
          if (parts.length === 2 && Number(parts[0]) === sid && Number(parts[1]) === 0) {
            setTimeout(() => {
              try {
                if (!fs.existsSync(RESULT)) { finish({ resultFile: "not created" }); return; }
                const raw = fs.readFileSync(RESULT, "utf8");
                const parsed = JSON.parse(raw);
                if (parsed.sessionId !== sid) { finish({ resultFile: "session mismatch; left untouched" }); return; }
                fs.unlinkSync(RESULT);
                finish({ result: parsed.result, resultCode: parsed.code ?? 0, resultFileCleaned: !fs.existsSync(RESULT) });
              } catch (e) { finish({ resultFileError: e.code || String(e) }); }
            }, 250);
          } else finish({ resultFile: "not read because socket reply was not session:0" });
        }
      });
      sock.on("error", e => finish({ socketError: `${e.code || "ERR"}: ${e.message}` }));
      sock.on("end", () => { if (!out.socketReply) finish({ socketError: "closed without complete reply" }); });
    } catch (e) { finish({ socketError: String(e) }); }
  });
};
