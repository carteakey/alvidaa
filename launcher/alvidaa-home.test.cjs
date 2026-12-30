"use strict";
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const vm = require("node:vm");

function loadScript(relName, tempDir) {
  const srcPath = path.join(__dirname, relName);
  const target = path.join(tempDir, "Appinfo.json");
  const backup = path.join(tempDir, "Appinfo.json.alvidaa-home.bak");
  const staged = path.join(tempDir, "staged-" + relName);
  let code = fs.readFileSync(srcPath, "utf8")
    .replaceAll("/APPS/websdk/Appinfo.json.alvidaa-home.bak", backup)
    .replaceAll("/APPS/websdk/Appinfo.json.alvidaa-home.before-ip-update-", path.join(tempDir, "Appinfo.json.alvidaa-home.before-ip-update-"))
    .replaceAll("/APPS/websdk/Appinfo.json", target);
  fs.writeFileSync(staged, code, "utf8");
  const mod = { exports: {} };
  const fn = vm.runInThisContext(
    `(function (exports, require, module, __filename, __dirname) {\n${code}\n})`,
    { filename: staged }
  );
  fn(mod.exports, require, mod, staged, tempDir);
  return { run: mod.exports, target, backup, staged };
}

test("install, migrate, and remove succeed with build-specific owner and mode 0660 (#117)", async (t) => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), "alvidaa-home-"));
  t.after(() => fs.rmSync(dir, { recursive: true, force: true }));

  const target = path.join(dir, "Appinfo.json");
  const initial = JSON.stringify({ AppInfo: [{ Id: "1", AppName: "Netflix" }] });
  fs.writeFileSync(target, initial, { mode: 0o660 });
  fs.chmodSync(target, 0o660);

  const inst = loadScript("install-alvidaa-home.js", dir);
  const resInstall = await inst.run({ homeUrl: "http://192.168.1.10:8765/" });
  assert.equal(resInstall.error, undefined);
  assert.equal(resInstall.installed, true);
  assert.equal(resInstall.appCount, 2);
  assert.equal(resInstall.targetMetadata.mode, "660");
  assert.equal(fs.existsSync(inst.backup), true);
  assert.equal(fs.existsSync(inst.staged), false);

  const mig = loadScript("migrate-alvidaa-home-url.js", dir);
  const resMig = await mig.run({ homeUrl: "http://192.168.1.20:8765/" });
  assert.equal(resMig.error, undefined);
  assert.equal(resMig.updated, true);
  assert.equal(resMig.oldUrl, "http://192.168.1.10:8765/");

  const rem = loadScript("remove-alvidaa-home.js", dir);
  const resRem = await rem.run({});
  assert.equal(resRem.error, undefined);
  assert.equal(resRem.removed, true);
  assert.equal(resRem.restoredExactBackup, true);
  assert.equal(resRem.backupRemoved, true);
  assert.equal(fs.readFileSync(target, "utf8"), initial);
});

test("install refuses symlinks and mismatched expectedMetadata", async (t) => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), "alvidaa-home-guard-"));
  t.after(() => fs.rmSync(dir, { recursive: true, force: true }));

  const realFile = path.join(dir, "real.json");
  const target = path.join(dir, "Appinfo.json");
  fs.writeFileSync(realFile, JSON.stringify({ AppInfo: [] }), { mode: 0o660 });
  fs.symlinkSync(realFile, target);

  const symInst = loadScript("install-alvidaa-home.js", dir);
  const symRes = await symInst.run({ homeUrl: "http://192.168.1.10:8765/" });
  assert.match(symRes.error, /not a regular file/);

  fs.unlinkSync(target);
  fs.writeFileSync(target, JSON.stringify({ AppInfo: [] }), { mode: 0o660 });
  fs.chmodSync(target, 0o660);

  const metaInst = loadScript("install-alvidaa-home.js", dir);
  const badMeta = await metaInst.run({
    homeUrl: "http://192.168.1.10:8765/",
    expectedMetadata: { mode: "664" },
  });
  assert.match(badMeta.error, /registry metadata changed/);

  const st = fs.lstatSync(target);
  const okInst = loadScript("install-alvidaa-home.js", dir);
  const okRes = await okInst.run({
    homeUrl: "http://192.168.1.10:8765/",
    expectedMetadata: { uid: st.uid, gid: st.gid, mode: 0o660 },
  });
  assert.equal(okRes.installed, true);
});

function loadCommonJs(relName) {
  const srcPath = path.join(__dirname, relName);
  const code = fs.readFileSync(srcPath, "utf8");
  const mod = { exports: {} };
  const fn = vm.runInThisContext(
    `(function (exports, require, module, __filename, __dirname) {\n${code}\n})`,
    { filename: srcPath }
  );
  fn(mod.exports, require, mod, srcPath, __dirname);
  return mod.exports;
}

test("custom web app drafts reject unsafe or incomplete addresses (#43)", () => {
  const custom = loadCommonJs("custom-apps.js");

  const rejected = [
    ["javascript:alert(1)", "url must start with http:// or https://"],
    ["file:///var/etc/passwd", "url must start with http:// or https://"],
    ["data:text/html,<b>x</b>", "url must start with http:// or https://"],
    ["example.com", "url must start with http:// or https://"],
    ["http:example.com", "url must start with http:// or https://"],
    ["http://", "url must start with http:// or https://"],
    ["http://exa mple.com/", "url must not contain spaces"],
    ["", "url is required"],
  ];
  for (const [url, expected] of rejected) {
    assert.equal(custom.validateDraft({ name: "X", url }).error, expected,
      `url ${JSON.stringify(url)} must be rejected with ${JSON.stringify(expected)}`);
  }

  assert.equal(custom.validateDraft({ name: "", url: "https://example.com/" }).error,
    "name is required");
  assert.equal(custom.validateDraft({ name: "   ", url: "https://example.com/" }).error,
    "name is required");
  assert.equal(custom.validateDraft({ name: "X", url: "https://example.com/", glyph: "toolongglyph" }).error,
    "glyph must be at most 8 characters");

  assert.deepEqual(
    { ...custom.validateDraft({ name: " Home Assistant ", url: " https://ha.example.com/ " }).value },
    { name: "Home Assistant", url: "https://ha.example.com/", glyph: "" });
  assert.equal(custom.validateDraft({ name: "X", url: "http://127.0.0.1:8770/doom" }).value.url,
    "http://127.0.0.1:8770/doom");
});

test("Backspace deletes text in a field instead of leaving the settings page (#43)", () => {
  const custom = loadCommonJs("custom-apps.js");

  assert.equal(custom.leavesPage("Backspace", "INPUT"), false);
  assert.equal(custom.leavesPage("Backspace", "TEXTAREA"), false);
  assert.equal(custom.leavesPage("Backspace", "BUTTON"), true);
  assert.equal(custom.leavesPage("Backspace", "BODY"), true);
  assert.equal(custom.leavesPage("Backspace", undefined), true);

  for (const key of ["Escape", "GoBack", "BrowserBack", "Back"]) {
    assert.equal(custom.leavesPage(key, "INPUT"), true, `${key} must leave the page from a field`);
  }
  for (const key of ["Enter", "ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight", "a"]) {
    assert.equal(custom.leavesPage(key, "BUTTON"), false, `${key} must not leave the page`);
  }

  const page = fs.readFileSync(path.join(__dirname, "settings.html"), "utf8");
  assert.ok(page.includes("CA.leavesPage(event.key"), "settings.html must use the shared guard");
});

test("custom tiles render after installed TV apps and stay badged apart (#43)", () => {
  const custom = loadCommonJs("custom-apps.js");
  const shortcuts = [
    { name: "Doom", url: "http://127.0.0.1:8770/doom" },
    { name: "Home Assistant", url: "https://ha.example.com/", glyph: "\u2302", custom: true },
    { name: "", url: "https://ignored.example/" },
  ];
  const tvApps = [{ name: "Netflix" }, { name: "YouTube" }, { name: "" }];

  const parts = custom.partition(shortcuts);
  assert.deepEqual(parts.custom.map((row) => row.name), ["Home Assistant"]);
  assert.deepEqual(parts.configured.map((row) => row.name), ["Doom"]);

  const rows = custom.tileRows(tvApps, shortcuts);
  assert.deepEqual(rows.map((row) => row.label),
    ["Netflix", "YouTube", "Doom", "Home Assistant"]);
  assert.deepEqual(rows.map((row) => row.kind), ["tv", "tv", "configured", "web"]);
  assert.deepEqual(rows.map((row) => row.badge), ["TV app", "TV app", "Configured", "Web app"]);
  assert.equal(rows[3].url, "https://ha.example.com/");

  assert.deepEqual(custom.tileRows(null, []), []);
});

test("settings page serves the custom web app manager (#43)", () => {
  const page = fs.readFileSync(path.join(__dirname, "settings.html"), "utf8");
  for (const marker of ['id="app-name"', 'id="app-url"', 'id="app-glyph"', 'id="add"',
                        'id="custom-list"', 'id="tile-list"', 'src="/custom-apps.js"',
                        "Custom web apps"]) {
    assert.ok(page.includes(marker), `settings.html must contain ${marker}`);
  }
  assert.ok(page.includes("/api/shortcuts"), "settings.html must call the shortcuts API");
  assert.ok(page.includes("Home button delay"), "the watcher control must stay on the page");
});
