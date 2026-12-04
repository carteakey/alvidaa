'use strict';
const test=require('node:test'),assert=require('node:assert/strict');
const {load}=require('../tools/native-webgl-stream.js');
function fixture(parts,sizes=[17,4,33],options={}){
  const expected=Uint8Array.from({length:sizes.reduce((a,b)=>a+b,0)},(_,i)=>i);
  const publications=[],freed=[];let position=0,allocations=0,cancelled=0,released=0,address=32;
  const memory={buffer:new ArrayBuffer(64)};
  const native={memory,texture_bytes:i=>sizes[i],alloc:length=>{
    allocations++;if(options.allocationFail===allocations)return 0;
    if(address+length>memory.buffer.byteLength){const previous=new Uint8Array(memory.buffer);memory.buffer=new ArrayBuffer(256);new Uint8Array(memory.buffer).set(previous);}
    const pointer=address;address+=length;return pointer;
  },texture_put:(index,pointer,length)=>{
    if(options.publicationFail===index)return 0;
    publications.push(new Uint8Array(memory.buffer).slice(pointer,pointer+length));return 1;
  },release:pointer=>freed.push(pointer)};
  const reader={read:async()=>position<parts.length?{done:false,value:parts[position++]}:{done:true},
    cancel:async()=>{cancelled++;},releaseLock:()=>{released++;}};
  return {expected,native,response:{ok:true,body:{getReader:()=>reader}},publications,freed,stats:()=>({allocations,cancelled,released})};
}
test('streams arbitrary chunk boundaries into growing native memory',async()=>{
  const all=Uint8Array.from({length:54},(_,i)=>i),parts=[];let at=0;
  for(const size of [1,8,2,25,18]){parts.push(all.slice(at,at+size));at+=size;}
  const f=fixture(parts);assert.deepEqual(await load(f.response,f.native,3),{count:3,bytes:54});
  assert.deepEqual(Buffer.concat(f.publications.map(v=>Buffer.from(v))),Buffer.from(all));
  assert.deepEqual(f.freed,[]);assert.deepEqual(f.stats(),{allocations:3,cancelled:0,released:1});
});
test('truncation cancels transport and frees only the unfinished allocation',async()=>{
  const f=fixture([new Uint8Array(19)]);
  await assert.rejects(load(f.response,f.native,3),/truncated/);
  assert.equal(f.publications.length,1);assert.deepEqual(f.freed,[49]);assert.equal(f.stats().cancelled,1);
});
test('extra bytes are rejected before graphics preparation',async()=>{
  const f=fixture([new Uint8Array(55)]);
  await assert.rejects(load(f.response,f.native,3),/exceeds catalog/);
  assert.equal(f.publications.length,0);assert.deepEqual(f.freed,[32]);
});
test('allocation and publication failures preserve ownership',async()=>{
  const a=fixture([new Uint8Array(54)],undefined,{allocationFail:1});
  await assert.rejects(load(a.response,a.native,3),/allocation/);assert.deepEqual(a.freed,[]);
  const b=fixture([new Uint8Array(54)],undefined,{publicationFail:0});
  await assert.rejects(load(b.response,b.native,3),/publication/);assert.deepEqual(b.freed,[32]);
});
test('catalog limits are checked before allocating native memory',async()=>{
  const f=fixture([], [33554433]);
  await assert.rejects(load(f.response,f.native,1),/size rejected/);assert.equal(f.stats().allocations,0);
});
