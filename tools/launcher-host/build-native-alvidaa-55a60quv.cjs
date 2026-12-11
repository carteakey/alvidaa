#!/usr/bin/env node
'use strict';
// Build the 55A6NV native Home candidate against its pinned U09.60L bundle.
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const { hash } = require('./native-trial.cjs');
const wallpaper = require('./wallpaper.cjs');

const STOCK_HASH = '5c9e0aeaa2eb5653cc8fda0fab7690ed0bacefd2f3801c8f61be9e99c41720d3';
const PARTS = ['native-platform-75u8qtuk.js', 'native-alvidaa.js', 'native-entry.js'];
const MARKER = 'ALVIDAA_NATIVE_HOME_55A60QUV_V1';

function build(stockFile, output, expect = STOCK_HASH, options) {
  assert.match(String(expect || ''), /^[0-9a-f]{64}$/,
    'expected sha256 of the stock bundle');
  const stock = fs.readFileSync(stockFile);
  assert.equal(hash(stock), expect, 'stock bundle does not match the pinned revision');

  // The pack without the default wallpaper in it: the builder inlines
  // that wallpaper on its own, and shipping it twice cost a quarter of the
  // bundle for one picture.
  const wallBundle = wallpaper.bundleRef();
  let art = 'self.AlvidaaNativeWallpaper=' + JSON.stringify(wallpaper.dataUri()) + ';' +
    '\nself.AlvidaaNativeWallpapers=' + JSON.stringify(wallBundle) + ';';
  const inputArt = options && options.inputArt;
  if (inputArt && typeof inputArt === 'object' && Object.keys(inputArt).length) {
    art += '\nself.AlvidaaNativeInputArt=' + JSON.stringify(inputArt) + ';';
  }
  const deviceArt = options && options.deviceArt;
  if (deviceArt && typeof deviceArt === 'object' && deviceArt.icons) {
    art += '\nself.AlvidaaNativeDeviceArt=' + JSON.stringify(deviceArt) + ';';
  }
  const appColours = options && options.appColours;
  if (appColours && typeof appColours === 'object' && Object.keys(appColours).length) {
    art += '\nself.AlvidaaNativeAppColours=' + JSON.stringify(appColours) + ';';
  }

  const candidate = '/* ' + MARKER + ' */\n' + art + '\n' + stock + '\n;\n' +
    PARTS.map(file => fs.readFileSync(path.join(__dirname, file), 'utf8')).join('\n;\n');
  new vm.Script(candidate, { filename: 'native-candidate-55a60quv.js' });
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
    'Usage: build-native-alvidaa-55a60quv.cjs private-stock.js private-output.js <expected-sha256>');
  const candidate = build(stock, output, expect);
  console.log('Built 55A60QUV candidate: ' + Buffer.byteLength(candidate) +
    ' bytes; sha256 ' + hash(candidate));
}

module.exports = { build, STOCK_HASH, PARTS, MARKER };
