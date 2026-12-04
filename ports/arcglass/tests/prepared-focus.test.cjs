'use strict';
const test=require('node:test'), assert=require('node:assert/strict');
const prepare=require('../native/stock-host/prepared-focus.js');
function fixture(supportsAnimation=true){
  const ids=['a'.repeat(64),'b'.repeat(64)], nodes=[];
  const doc={defaultView:{getComputedStyle(){return {animationName:supportsAnimation?'arcglass-dock-right':'none'};}},
    createElement(tag){const el={tag,style:{},listeners:new Map(),setAttribute(){},
      addEventListener(k,f){this.listeners.set(k,f);},removeEventListener(k){this.listeners.delete(k);}};
      nodes.push(el);return el;}};
  const root={ownerDocument:doc,appendChild(el){el.parentNode=this;},removeChild(el){el.parentNode=null;}};
  const player=prepare(root,{baseSHA256:ids[0],frameSHA256:[ids[1]],sheetWidth:256,sheetHeight:32},'/owned/focus.png');
  const [layer,image]=nodes;
  function load(){image.naturalWidth=256;image.naturalHeight=32;image.onload();}
  return {ids,player,layer,image,load};
}
test('only an admitted and preloaded image pair animates, and leaving Home retains its settled state',async()=>{
  const {ids,player,layer,load}=fixture();
  assert.equal(player.play(...ids),false);load();assert.ok(await player.ready);
  assert.equal(player.play(ids[1],ids[0]),false);assert.ok(player.play(...ids));assert.equal(player.status,'playing');
  assert.ok(layer.style.backgroundImage.includes('/owned/focus.png'));player.settle();assert.equal(player.status,'settled');
  player.clear();assert.equal(player.status,'ready');player.close();assert.equal(layer.parentNode,null);
});
test('unmount during decode and missing CSS animation have deterministic outcomes',async()=>{
  const a=fixture(),late=a.image.onload;a.player.close();late();assert.equal(await a.player.ready,false);
  const b=fixture(false);b.load();assert.ok(await b.player.ready);assert.ok(b.player.play(...b.ids));assert.equal(b.player.status,'settled');
  b.player.close();
});

test('a recreated view can show the settled frame immediately and move back',async()=>{
  const {ids,player,load}=fixture();
  assert.equal(player.restore(...ids),false);
  load();assert.ok(await player.ready);
  assert.equal(player.restore(ids[1],ids[0]),false);
  assert.equal(player.restore(...ids),true);
  assert.equal(player.status,'settled');
  player.clear();assert.equal(player.status,'ready');
});
