/* Loads the inline script from tools/u7q/web/install.html (and install-u909.html)
   in a vm with a stubbed vowOS and asserts writeFile's ok/text contract. */
const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

function loadWriteFile(htmlPath, stub) {
  const html = fs.readFileSync(htmlPath, 'utf8');
  const m = html.match(/<script>([\s\S]*)<\/script>/);
  assert.ok(m, 'inline <script> not found');
  const context = {
    console,
    document: { getElementById: () => ({ textContent: '' }) },
    location: { host: 'tv.test' },
    setTimeout: () => {}, // do not run the installer body
    XMLHttpRequest: function() {},
    WebSocket: function() {},
    vowOS: { service: { syncExecute: stub } },
  };
  vm.createContext(context);
  vm.runInContext(m[1], context);
  return context.writeFile;
}

const here = path.join(__dirname, 'web');
const files = ['install.html', 'install-u909.html'].map(f => path.join(here, f));

for (const f of files) {
  test(f + ': ok true when ret is boolean true', async () => {
    const writeFile = loadWriteFile(f, () => ({ ret: true, msg: 'fine' }));
    const r = await writeFile('sw2.js', '/APPS/x', 420);
    assert.strictEqual(r.ok, true);
    assert.match(r.text, /^sw2\.js -> /);
  });

  test(f + ': ok true when ret is string "true"', async () => {
    const writeFile = loadWriteFile(f, () => ({ ret: 'true', msg: 'fine' }));
    const r = await writeFile('sw2.js', '/APPS/x', 420);
    assert.strictEqual(r.ok, true);
  });

  test(f + ': not ok when ret is false but msg contains "true"', async () => {
    const writeFile = loadWriteFile(f, () => ({ ret: false, msg: 'got error: true? no' }));
    const r = await writeFile('sw2.js', '/APPS/x', 420);
    assert.strictEqual(r.ok, false);
    assert.match(r.text, /sw2\.js -> /); // text preserved
  });

  test(f + ': not ok on throw', async () => {
    const writeFile = loadWriteFile(f, () => { throw new Error('boom'); });
    const r = await writeFile('sw2.js', '/APPS/x', 420);
    assert.strictEqual(r.ok, false);
    assert.match(r.text, /EXC boom/);
  });
}
