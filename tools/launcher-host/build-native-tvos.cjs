#!/usr/bin/env node
'use strict';
/* Build the tvOS native Home candidate for this TV.
 *
 * The stock launcher bundle is vendor code and never enters the repo, so the
 * expected sha256 of the stock revision is a required argument: a build that
 * cannot state which revision it targets is a build that cannot be rolled
 * back safely. The wallpaper pack is inlined as data URIs, so the candidate
 * stays one self-contained offline file.
 */
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const { hash } = require('./native-trial.cjs');
const wallpaper = require('./wallpaper.cjs');
const deviceArt = require('./device-art.cjs');
const PARTS = ['native-platform.js', 'native-tvos.js', 'native-entry.js'];
const MARKER = 'ALVIDAA_TVOS_NATIVE_V1';

function build(stockFile, output, expect, options) {
  assert.match(String(expect || ''), /^[0-9a-f]{64}$/,
    'expected sha256 of the stock bundle is required');
  const stock = fs.readFileSync(stockFile);
  assert.equal(hash(stock), expect, 'stock bundle does not match the pinned revision');
  // The pack without the default wallpaper: it is inlined on its own
  // below, and shipping it twice cost a quarter of the bundle.
  const pack = wallpaper.bundleRef();
  const art = 'self.AlvidaaNativeWallpaper=' + JSON.stringify(wallpaper.dataUri()) + ';' +
    '\nself.AlvidaaNativeWallpapers=' + JSON.stringify(pack) + ';' +
    '\nself.AlvidaaNativeDeviceArt=' + JSON.stringify(deviceArt.bundle()) + ';';
  const candidate = '/* ' + MARKER + '\n * variant: native-tvos.js\n */\n' + art + '\n' +
    stock + '\n;\n' +
    PARTS.map(file => fs.readFileSync(path.join(__dirname, file), 'utf8')).join('\n;\n');
  new vm.Script(candidate, { filename: 'native-candidate-tvos.js' });
  if (output) {
    const target = path.resolve(output);
    const privateRoot = path.resolve(__dirname, '../../firmware') + path.sep;
    assert.ok(target.startsWith(privateRoot) || target.startsWith('/tmp/'),
      'vendor-containing output must stay private');
    fs.mkdirSync(path.dirname(target), { recursive: true });
    fs.writeFileSync(target, candidate, { mode: 0o600 });
    fs.chmodSync(target, 0o600);
  }
  return candidate;
}

if (require.main === module) {
  const [stock, output, expect] = process.argv.slice(2);
  assert.ok(stock && output && expect,
    'Usage: build-native-tvos.cjs private-stock.js private-output.js expected-sha256');
  const candidate = build(stock, output, expect);
  console.log('Built tvOS native candidate: ' + Buffer.byteLength(candidate) +
    ' bytes; sha256 ' + hash(candidate));
}

module.exports = { build, PARTS, MARKER };
