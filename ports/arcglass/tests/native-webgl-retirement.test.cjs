'use strict';
// No actual GL, browser or networking. Observe a real WASM Memory's lifetime
// while the document and all its event listeners deliberately remain alive.
const test=require('node:test'),assert=require('node:assert/strict'),vm=require('node:vm'),fs=require('node:fs');
const source=fs.readFileSync(require('node:path').join(__dirname,'../tools/native-webgl-host.js'),'utf8');
const turn=()=>new Promise(resolve=>setImmediate(resolve));
async function collect(){for(let i=0;i<8;i++){await turn();global.gc();}await turn();}
function fixture({delayedCompile=false}={}){
 let memoryRef,instantiations=0,compileFinish;
 const compilation=delayedCompile?new Promise(resolve=>{compileFinish=resolve;}):Promise.resolve({});
 const metricValues=[1,5,4,1,0,0,0,0,0,1];
 const gl={getExtension:()=>({loseContext(){}})};
 const canvas={addEventListener(){},getContext:()=>gl,focus(){}};
 const listeners=[];const message={};
 const document={hidden:false,visibilityState:'visible',title:'',currentScript:{src:'http://127.0.0.1:8088/host.js'},
 querySelector:s=>s==='canvas'?canvas:message,addEventListener:(...args)=>listeners.push(args)};
 const context={document,location:{search:'',pathname:'/'},window:{ArcGlassTextureStream:{load:async()=>({bytes:1})}},
 URL,URLSearchParams,TextEncoder,TextDecoder,AbortController,performance,Date,Uint8Array,Int32Array,
 requestAnimationFrame:()=>1,cancelAnimationFrame(){},setTimeout,clearTimeout,setInterval,clearInterval,
 fetch:async()=>({ok:true,arrayBuffer:async()=>new ArrayBuffer(1)}),
 WebAssembly:{Module:{imports:()=>[]},compile:()=>compilation,instantiate:async()=>{
  instantiations++;const memory=new WebAssembly.Memory({initial:1});memoryRef=new WeakRef(memory);
  return {exports:{memory,_initialize(){},alloc:()=>1,release(){},catalog_load:()=>1,
  prepare:()=>1,metric:i=>metricValues[i],shutdown(){metricValues[9]=0;return 1;}}};
 }}};
 vm.runInNewContext(source,context);
 return {context,listeners,demo:context.window.ArcGlassDemo,ref:()=>memoryRef,count:()=>instantiations,
 compileFinish:()=>compileFinish({})};
}
test('explicit retirement releases WASM memory while preserving final evidence and document listeners',async()=>{
 assert.equal(typeof global.gc,'function','Run this test with node --expose-gc');
 const f=fixture();for(let i=0;i<8&&!f.demo.snapshot().ready;i++)await turn();
 assert.equal(f.demo.snapshot().ready,true);assert.ok(f.listeners.length>0);
 await collect();assert.ok(f.ref().deref());await turn();
 await f.demo.stop('explicit-exit');const result=f.demo.snapshot();
 assert.equal(result.nativeMemoryReferenceReleased,true);assert.equal(result.prepares,1);
 assert.equal(result.rendererAlive,false);assert.equal(result.ownContextLost,true);
 await collect();assert.equal(f.ref().deref(),undefined);
 assert.ok(f.context.window.ArcGlassDemo);assert.ok(f.listeners.length>0);
});
test('retirement during compilation prevents a late native instance and GL startup',async()=>{
 const f=fixture({delayedCompile:true});await turn();await f.demo.stop('loading-cancelled');
 f.compileFinish();for(let i=0;i<4;i++)await turn();
 assert.equal(f.count(),0);assert.equal(f.demo.snapshot().contextGeneration,0);
 assert.equal(f.demo.snapshot().stopped,true);
});
