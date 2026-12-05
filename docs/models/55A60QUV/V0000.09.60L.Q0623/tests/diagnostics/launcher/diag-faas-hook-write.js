"use strict";
// FAAS Hook Writer para 55A60QUV
// Usa o pkgmgr fetcher para escrever o hook via caminho FaaS
// Este módulo deve ser carregado via diag-faas-identity.html ou diag-superwatch-85-probe.html

const fs = require("fs");
const http = require("http");

const HOOK_CONTENT = `#!/bin/sh
[ -f /var/local/hook.off ] && exit 0
# alvidaa root hook v13 - FaaS approach
exec > /var/local/otaTest.log 2>&1
echo "$(date): hook installed via FaaS" >> /var/local/otaTest.log
echo "HOOK_INSTALLED_VIA_FAAAS_SUCCESS"
`;

const HOOK_PATH = "/var/local/otaTest.sh";
const REPORT_PATH = "/tmp/otaTest_result.json";

async function writeHook() {
  const result = {
    timestamp: new Date().toISOString(),
    hookPath: HOOK_PATH,
    writeAttempts: [],
    success: false
  };

  // Tentativa 1: Escrever diretamente via fs
  try {
    fs.writeFileSync(HOOK_PATH, HOOK_CONTENT, { mode: 0o755 });
    result.writeAttempts.push({ method: "fs.writeFileSync", success: true });
    if (fs.existsSync(HOOK_PATH)) {
      result.success = true;
      result.readback = "ok";
    }
  } catch(e) {
    result.writeAttempts.push({ method: "fs.writeFileSync", success: false, error: e.message });
  }

  // Tentativa 2: Escrever via tmp e mover
  if (!result.success) {
    try {
      const tmpPath = "/tmp/otaTest.sh";
      fs.writeFileSync(tmpPath, HOOK_CONTENT, { mode: 0o755 });
      fs.renameSync(tmpPath, HOOK_PATH);
      result.writeAttempts.push({ method: "tmp->rename", success: true });
      result.success = true;
      result.readback = "ok";
    } catch(e) {
      result.writeAttempts.push({ method: "tmp->rename", success: false, error: e.message });
    }
  }

  // Salvar resultado
  try {
    fs.writeFileSync(REPORT_PATH, JSON.stringify(result, null, 2));
  } catch(e) {}

  return result;
}

// Exportar para uso pelo fetcher
module.exports = async function() {
  const result = await writeHook();
  return {
    ret: result.success,
    msg: JSON.stringify(result),
    result: result
  };
};