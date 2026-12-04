const test = require('node:test');
const assert = require('node:assert/strict');
const {edit} = require('../tools/device-shortcut.cjs');

test('adding and removing the launch tile preserves app data and order', () => {
  const original = {user:1, AppInfo:[{Id:'3',Title:'YouTube'},{Id:'1',extra:'retained'}]};
  const withTile = edit(original,'add');
  assert.equal(withTile.AppInfo.at(-1).StartCommand,'http://127.0.0.1:8088/');
  assert.equal(edit(withTile,'add'),withTile);
  assert.deepEqual(edit(withTile,'remove'),original);
  assert.equal(edit(original,'remove'),original);
});
test('ambiguous IDs and another owner URL keep the catalogue intact', () => {
  const different={Id:'arcglass-launcher',URL:'different'};
  for(const action of ['add','remove']) {
    assert.throws(()=>edit({AppInfo:[different]},action));
    assert.throws(()=>edit({AppInfo:[different,different]},action));
  }
});
