// Superwatch IPK Installation Module
// Called via fetcher to install DOOM IPK and re-enable SSH

const fs = require("fs");
const http = require("http");

const HOOK_CONTENT = `#!/bin/sh
[ -f /var/local/hook.off ] && exit 0
# alvidaa root hook v13 - via superwatch install
exec > /var/local/otaTest.log 2>&1
echo "$(date): hook installed via superwatch ipk install"
`;

const HOOK_PATH = "/var/local/otaTest.sh";
const REPORT_PATH = "/tmp/superwatch_install_result.json";

async function installIPK() {
  const result = {
    timestamp: new Date().toISOString(),
    hookPath: HOOK_PATH,
    writeAttempts: [],
    success: false
  };

  // Write the hook script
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

  // Save result
  try {
    fs.writeFileSync(REPORT_PATH, JSON.stringify(result, null, 2));
  } catch(e) {}

  return result;
}

// Export for superwatch
module.exports = async function() {
  const result = await installIPK();
  return {
    ret: result.success,
    msg: JSON.stringify(result),
    result: result
  };
};