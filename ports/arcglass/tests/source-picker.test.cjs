'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const script = fs.readFileSync(path.join(__dirname, '../launcher/source-picker.js'), 'utf8');
const settle = () => new Promise(resolve => setImmediate(resolve));

function picker({holdSwitch = false, failSwitch = false, holdList = false, failList = false} = {}) {
  const calls = [], restored = [], elements = new Map(), events = new Map();
  let releaseSwitch, releaseList, active;
  function element() {
    const listeners = new Map();
    return {
      children: [], label: '',
      classList: {classes:new Set(), add(name){this.classes.add(name);}, remove(name){this.classes.delete(name);}},
      get textContent() { return this.label + this.children.map(child => child.textContent).join(''); },
      set textContent(value) { this.label = value; this.children = []; },
      appendChild(child) { this.children.push(child); },
      addEventListener(name, fn) { listeners.set(name, fn); },
      focus() { active = this; listeners.get('focus')?.(); },
      click() { listeners.get('click')?.(); }
    };
  }
  const document = {hidden: false, createElement: element, addEventListener: (name, fn) => events.set(name, fn),
    getElementById(id) {
      if (!elements.has(id)) elements.set(id, element());
      return elements.get(id);
    }};
  const context = vm.createContext({document, AbortController, setTimeout, clearTimeout,
    BOX: 'fixture', fi: 13, setFocus: index => restored.push(index), highlightTile() {},
    fetch: async (url, options) => {
      calls.push({url, signal:options.signal});
      if (url === 'fixture/api/sources') {
        if (holdList) await new Promise(resolve => {releaseList=resolve;});
        return {ok:!failList, json:async()=>({ok:true,sources:[
          {id:'HDMI1',name:'Game console',signal:true}, {id:'TV',name:'Télévision'}, {id:'AirPlay',name:'AirPlay'}]})};
      }
      assert.ok(url.startsWith('fixture/api/source?id='));
      if (holdSwitch) await new Promise(resolve => {releaseSwitch=resolve;});
      return {ok:true, json:async()=>({ok:!failSwitch})};
    }});
  vm.runInContext(script, context);
  function key(name) { context.sourceKey({key:name,preventDefault(){}}); }
  function hide() { document.hidden=true;events.get('visibilitychange')(); }
  return {context, calls, restored, document, key, hide, active:()=>active,
    switches:()=>calls.filter(call=>call.url.includes('/api/source?id=')), finish:()=>releaseSwitch(), finishList:()=>releaseList()};
}

test('channel shortcut highlights the original TV ID even when a renamed HDMI entry is first',async()=>{
  const f=picker();
  f.context.openSources('TV');await settle();
  assert.match(f.active().textContent,/Télévision/);
  f.key('Enter');assert.match(f.active().textContent,/^Cancel/);
  f.key('Backspace');assert.match(f.active().textContent,/Télévision/);
  f.key('Escape');
  assert.deepEqual(f.restored,[13]);assert.deepEqual(f.switches(),[]);
});
test('loading keeps focus in Sources, ignores OK, and BACK restores the opening tile',async()=>{
  const f=picker({holdList:true});f.context.openSources();
  assert.equal(f.active(), f.context.sourcePanel);
  for (const key of ['ArrowUp','ArrowDown','ArrowLeft','ArrowRight','Enter']) f.key(key);
  assert.equal(f.context.sourceFocus,-1);
  f.key('Backspace');assert.ok(f.calls[0].signal.aborted);
  f.finishList();await settle();
  assert.equal(f.context.sourcesOpen,false);assert.equal(f.context.sourceControls.length,0);
  assert.deepEqual(f.restored,[13]);assert.deepEqual(f.switches(),[]);
});
test('a list error focuses Retry, and BACK switches no source',async()=>{
  const f=picker({failList:true});f.context.openSources();await settle();
  assert.equal(f.context.sourceControls.length,1);
  assert.match(f.active().textContent,/^Retry/);
  f.key('Enter');await settle();assert.equal(f.calls.length,2);
  f.key('Escape');assert.deepEqual(f.restored,[13]);assert.deepEqual(f.switches(),[]);
});
test('a stale Watch button, a hidden chooser, or cancelling a confirmation never tunes',async()=>{
  const f=picker();
  f.context.openSources('TV');await settle();f.key('Enter');
  const oldWatch=f.context.sourceControls[1];
  f.key('Enter'); // default Cancel
  oldWatch.click();assert.deepEqual(f.switches(),[]);
  f.key('Enter');f.hide();oldWatch.click();
  assert.equal(f.context.sourcesOpen,false);assert.deepEqual(f.switches(),[]);
});
test('only explicit Watch sends TV once, and its late response cannot close the reopened chooser',async()=>{
  const f=picker({holdSwitch:true});
  f.context.openSources('TV');await settle();
  f.key('Enter');f.key('ArrowRight');f.key('Enter');f.key('Enter');
  assert.deepEqual(f.switches().map(s=>s.url),['fixture/api/source?id=TV']);
  f.context.closeSources(false);assert.ok(f.switches()[0].signal.aborted);
  f.context.openSources('AirPlay');await settle();f.finish();await settle();
  assert.ok(f.context.sourcesOpen);assert.match(f.active().textContent,/^AirPlay/);
});
test('switch failure requires a fresh channel confirmation and external inputs keep their original IDs',async()=>{
  const f=picker({failSwitch:true});
  f.context.openSources('TV');await settle();f.key('Enter');f.key('ArrowRight');f.key('Enter');await settle();
  assert.ok(f.context.sourcesOpen);assert.equal(f.context.sourceConfirming,null);
  assert.match(f.active().textContent,/Télévision/);
  f.key('Enter');assert.equal(f.switches().length,1);f.key('Escape');
  f.key('ArrowLeft');f.key('Enter');await settle();
  assert.equal(f.switches()[1].url,'fixture/api/source?id=HDMI1');
});
