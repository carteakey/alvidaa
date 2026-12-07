'use strict';
/* Tests for the installer pages' writeFile() (issue #137): the success flag
 * must come from the fetcher's ret, not from indexOf("true") on the log
 * line — a failure msg can contain the word "true".
 *
 * Nothing is reimplemented: the page's inline <script> is loaded verbatim
 * into a vm context with a stubbed vowOS.service.syncExecute, and writeFile
 * is exercised directly. syncExecute is stubbed per-test; the page's
 * auto-start setTimeout is a no-op so the rest of the flow never runs.
 */
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const HERE = path.join(__dirname, 'web');
const PAGES = ['install.html', 'install-u909.html'];

/* Load a page's inline script in a stubbed context and hand back the
 * sandbox so each test can swap syncExecute before calling writeFile. */
function loadPage(file) {
  const html = fs.readFileSync(path.join(HERE, file), 'utf8');
  const m = html.match(/<script>([\s\S]*?)<\/script>/);
  assert.ok(m, file + ': inline <script> not found');
  const sandbox = {
    document: { getElementById: function () { return { textContent: '' }; } },
    location: { host: 'tv.local' },
    vowOS: { service: { syncExecute: function () { return { ret: true, msg: 'ok' }; } } },
    XMLHttpRequest: function () { throw new Error('no XHR under test'); },
    WebSocket: function () { throw new Error('no WebSocket under test'); },
    setTimeout: function () { return 0; } /* swallow the auto-start */
  };
  vm.createContext(sandbox);
  vm.runInContext(m[1], sandbox, { filename: file });
  assert.equal(typeof sandbox.writeFile, 'function', file + ': writeFile not found');
  return sandbox;
}

for (const page of PAGES) {
  test(page + ': writeFile ok=true when ret is boolean true', async () => {
    const sb = loadPage(page);
    sb.vowOS.service.syncExecute = function () { return { ret: true, msg: 'ok' }; };
    const r = await sb.writeFile('sw2.js', '/APPS/sw2.js', 420);
    assert.equal(r.ok, true);
    assert.equal(r.text, 'sw2.js -> true "ok"');
  });

  test(page + ': writeFile ok=true when ret is the string "true"', async () => {
    const sb = loadPage(page);
    sb.vowOS.service.syncExecute = function () { return { ret: 'true', msg: 'ok' }; };
    const r = await sb.writeFile('sw2.js', '/APPS/sw2.js', 420);
    assert.equal(r.ok, true);
    assert.equal(r.text, 'sw2.js -> "true" "ok"');
  });

  /* The regression from #137: ret says failure, but the msg contains the
   * word "true". The old indexOf("true") check called this a success. */
  test(page + ': writeFile ok=false when ret is false and msg contains "true"', async () => {
    const sb = loadPage(page);
    sb.vowOS.service.syncExecute = function () {
      return { ret: false, msg: 'fetchFile failed: got error true inside body' };
    };
    const r = await sb.writeFile('sw2.js', '/APPS/sw2.js', 420);
    assert.equal(r.ok, false);
    assert.equal(r.text, 'sw2.js -> false "fetchFile failed: got error true inside body"');
  });

  test(page + ': writeFile ok=false and EXC text on a throw', async () => {
    const sb = loadPage(page);
    sb.vowOS.service.syncExecute = function () { throw new Error('boom'); };
    const r = await sb.writeFile('sw2.js', '/APPS/sw2.js', 420);
    assert.equal(r.ok, false);
    assert.equal(r.text, 'sw2.js EXC boom');
  });
}