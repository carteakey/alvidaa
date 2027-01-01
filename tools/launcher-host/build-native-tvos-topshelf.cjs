#!/usr/bin/env node
'use strict';
/* Build the tvOS Top Shelf native Home candidate (variant tvos-topshelf).
 *
 * The stock launcher bundle is vendor code and never enters the repo, so the
 * expected sha256 of the stock revision is a required argument: a build that
 * cannot state which revision it targets is a build that cannot be rolled
 * back safely. The device art and the art pack are inlined as data URIs, so the candidate
 * stays one self-contained offline file.
 */
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const { hash } = require('./native-trial.cjs');
const deviceArt = require('./device-art.cjs');
const glass = require('./topshelf-glass.cjs');
const PARTS = ['native-platform.js', 'native-tvos-topshelf.js', 'native-entry.js'];
const MARKER = 'ALVIDAA_TVOS_TOPSHELF_NATIVE_V1';

function build(stockFile, output, expect, options) {
  assert.match(String(expect || ''), /^[0-9a-f]{64}$/,
    'expected sha256 of the stock bundle is required');
  const stock = fs.readFileSync(stockFile);
  assert.equal(hash(stock), expect, 'stock bundle does not match the pinned revision');
  // The private Top Shelf art pack (topshelf-art.cjs): wide tiles and
  // backdrops per app. Optional: without it the Home falls back to the
  // vendor icons. It is vendor-derived, so it lives under firmware/.
  const packFile = (options && options.topshelfArt) || process.env.ALVIDAA_TOPSHELF_ART ||
    path.resolve(__dirname, '../../firmware/topshelf-art.json');
  let artPack = null;
  if (packFile !== 'none' && fs.existsSync(packFile)) {
    artPack = JSON.parse(fs.readFileSync(packFile, 'utf8'));
    assert.ok(artPack && artPack.apps && typeof artPack.apps === 'object', 'art pack has no apps');
    for (const [id, entry] of Object.entries(artPack.apps)) {
      for (const kind of Object.keys(entry)) {
        assert.ok(['tile', 'apple', 'art', 'bg'].includes(kind), 'unexpected art kind ' + kind + ' for ' + id + ' (an old pack? run topshelf-art.cjs again)');
        assert.match(entry[kind], /^data:image\/(png|jpeg);base64,[A-Za-z0-9+/=]+$/, 'art for ' + id + ' is not an inline raster');
      }
    }
  }
  // Inter Display, two weights, as data URIs (fonts/README.md).
  const font = {};
  for (const [weight, name] of [[500, 'Medium'], [700, 'Bold']]) {
    font[weight] = 'data:font/woff2;base64,' + fs.readFileSync(path.join(__dirname, 'fonts', 'InterDisplay-' + name + '.woff2')).toString('base64');
  }
  const art = 'self.AlvidaaTopshelfFont=' + JSON.stringify(font) + ';\nself.AlvidaaTopshelfGlass=' + JSON.stringify(Object.assign(glass.bundle(), glass.icons())) + ';\n' + (artPack ? 'self.AlvidaaTopshelfArt=' + JSON.stringify({ schema: artPack.schema || 1, apps: artPack.apps }) + ';\n' : '') +
    // No wallpaper pack: the Home has Dark, Light and Auto surfaces instead.
    'self.AlvidaaNativeDeviceArt=' + JSON.stringify(deviceArt.bundle()) + ';';
  const candidate = '/* ' + MARKER + '\n * variant: native-tvos-topshelf.js\n */\n' + art + '\n' +
    stock + '\n;\n' +
    PARTS.map(file => fs.readFileSync(path.join(__dirname, file), 'utf8')).join('\n;\n');
  new vm.Script(candidate, { filename: 'native-candidate-tvos-topshelf.js' });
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
    'Usage: build-native-tvos-topshelf.cjs private-stock.js private-output.js expected-sha256');
  const candidate = build(stock, output, expect);
  console.log('Built tvOS Top Shelf native candidate: ' + Buffer.byteLength(candidate) +
    ' bytes; sha256 ' + hash(candidate));
}

module.exports = { build, PARTS, MARKER };
