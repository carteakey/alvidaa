'use strict';
const test=require('node:test'),assert=require('node:assert/strict');
const fs=require('node:fs'),os=require('node:os'),path=require('node:path');
const {NativeCatalog,NativeCatalogArtwork}=require('./native_catalog.cjs');
const {NativeArtwork,planArtwork}=require('./native_artwork.cjs');
const name='00000000-0000-0000-0000-000000000001';
function asset(){const b=Buffer.alloc(12+96*96*4);b.write('FRA1');b.writeUInt32LE(96,4);b.writeUInt32LE(96,8);return b;}
function fixture(t,decode=async()=>asset()){
 const root=fs.mkdtempSync(path.join(os.tmpdir(),'native-publisher-')),state=root+'/state',cache=root+'/cache';
 fs.mkdirSync(state,{mode:0o700});fs.mkdirSync(cache,{mode:0o700});
 const docs={AllAppsData:{columns:[{tiles:[{appInfo:{unifiedAppName:'42',url:'NOT-AUTHORITY'},showInfo:{title:'Plex',frontPic:'cached'}}]}]},'cache_appindex.json':[{original_url:'cached',local_url:'file:///APPS/hisenseUI_applications/UI/launcher/cache/'+name}]};
 for(const [file,doc]of Object.entries(docs))fs.writeFileSync(root+'/'+file,JSON.stringify(doc),{mode:0o600});
 fs.writeFileSync(cache+'/'+name,'encoded',{mode:0o600});
 const open=fs.openSync,stat=fs.fstatSync,vendor=new Set();
 t.mock.method(fs,'openSync',(file,flags,mode)=>{
  if(String(file).startsWith('/APPS/')){const f=path.basename(file);if(!Object.hasOwn(docs,f))throw Object.assign(Error('missing'),{code:'ENOENT'});const fd=open(root+'/'+f,flags,mode);vendor.add(fd);return fd;}
  const fd=open(file,flags,mode);vendor.delete(fd);return fd;
 });
 t.mock.method(fs,'fstatSync',fd=>{const st=stat(fd);if(vendor.has(fd)){st.uid=311;st.gid=311;}return st;});
 const importer=new NativeArtwork({directory:state,cache,decode,uid:process.getuid(),gid:process.getgid()});
 const publisher=new NativeCatalog(state,{apps:[{id:'42',iconKey:'packaged'}],inputs:[]},{planArtwork});
 let owned=true;
 const lifecycle=new NativeCatalogArtwork(publisher,importer,{admit:()=>owned});
 t.after(async()=>{await lifecycle.close();t.mock.restoreAll();fs.rmSync(root,{recursive:true,force:true});});
 return {root,state,cache,docs,importer,publisher,lifecycle,owned:v=>{owned=v;},catalog:()=>JSON.parse(fs.readFileSync(state+'/catalog.json'))};
}
test('real native catalog publishes decoded FRA1; returned/replaced/removed maps remain readable',async t=>{
 const f=fixture(t);assert.equal(await f.lifecycle.tick(),true);
 const first=f.catalog().apps[0].iconKey;assert.match(first,/^photo_/);assert.equal(fs.statSync(f.state+'/'+first+'.rgba').mode&0o777,0o444);
 fs.writeFileSync(f.cache+'/'+name,'replacement');await f.lifecycle.tick();
 const second=f.catalog().apps[0].iconKey;assert.notEqual(second,first);
 fs.writeFileSync(f.root+'/cache_appindex.json','[]');await f.lifecycle.tick();
 assert.equal(f.catalog().apps[0].iconKey,'packaged');
 for(const record of f.importer.files.values())record.time=0;f.importer.collect();
 assert.ok(fs.existsSync(f.state+'/'+first+'.rgba'));assert.ok(fs.existsSync(f.state+'/'+second+'.rgba'));
 assert.ok(!JSON.stringify(f.catalog()).includes('NOT-AUTHORITY'));
});
test('failed catalog replacement cannot release assets still referenced on disk',async t=>{
 const f=fixture(t);await f.lifecycle.tick();const first=f.catalog().apps[0].iconKey;
 fs.writeFileSync(f.cache+'/'+name,'replacement');const rename=fs.renameSync;
 t.mock.method(fs,'renameSync',()=>{throw Error('disk failure');});
 assert.equal(await f.lifecycle.tick(),false);assert.equal(f.publisher.artwork.get('42'),first);
 for(const r of f.importer.files.values())r.time=0;f.importer.collect();assert.ok(fs.existsSync(f.state+'/'+first+'.rgba'));
 fs.renameSync=rename;
});
test('cancel and rapid reacquire fences decoder completion from the prior drawing lease',async t=>{
 let finish;const f=fixture(t,()=>new Promise(resolve=>{finish=resolve;}));
 const pending=f.lifecycle.tick();assert.equal(f.lifecycle.tick(),pending);
 f.owned(false);f.lifecycle.cancel();f.owned(true);finish(asset());
 assert.equal(await pending,false);assert.equal(f.catalog().apps[0].iconKey,'packaged');
 assert.equal(f.publisher.artwork.size,0);
});
test('release waits for decoder settlement and never publishes after close',async t=>{
 let finish;const f=fixture(t,()=>new Promise(resolve=>{finish=resolve;}));
 const pending=f.lifecycle.tick();let closed=false;const ending=f.lifecycle.close().then(()=>{closed=true;});
 await Promise.resolve();assert.equal(closed,false);finish(asset());await ending;await pending;
 assert.equal(f.catalog().apps[0].iconKey,'packaged');assert.equal(f.importer.output,null);
 assert.equal(await f.lifecycle.tick(),false);
});
test('denied ownership/resource admission and corrupt/missing cache preserve fallback and fresh locks',async t=>{
 let calls=0;const f=fixture(t,async()=>{calls++;throw Error('corrupt');});
 f.owned(false);await f.lifecycle.tick();assert.equal(calls,0);assert.equal(f.catalog().apps[0].iconKey,'packaged');
 f.owned(true);await f.lifecycle.tick();assert.equal(calls,1);assert.equal(f.catalog().apps[0].iconKey,'packaged');
 fs.unlinkSync(f.cache+'/'+name);await f.lifecycle.tick();assert.equal(calls,1);
 fs.writeFileSync(f.root+'/cache_appindex.json','invalid');await f.lifecycle.tick();assert.equal(f.publisher.artworkPlan.size,0);
});
test('replaced or missing published inode is not reused and cleanup never unlinks the replacement',async t=>{
 const f=fixture(t);await f.lifecycle.tick();const key=f.catalog().apps[0].iconKey,file=f.state+'/'+key+'.rgba';
 fs.renameSync(file,file+'.original');fs.writeFileSync(file,'foreign');await f.lifecycle.tick();
 assert.equal(f.catalog().apps[0].iconKey,'packaged');for(const r of f.importer.files.values())r.time=0;f.importer.collect();
 assert.equal(fs.readFileSync(file,'utf8'),'foreign');fs.unlinkSync(file);await f.lifecycle.tick();assert.equal(f.catalog().apps[0].iconKey,'packaged');
});
test('192-file lifetime quota retains usable old artwork instead of deleting published assets',async t=>{
 const f=fixture(t);
 for(let i=0;i<193;i++){fs.writeFileSync(f.cache+'/'+name,'image-'+i);assert.equal(await f.lifecycle.tick(),true);}
 assert.equal(f.importer.files.size,192);assert.equal(fs.readdirSync(f.state).filter(x=>x.endsWith('.rgba')).length,192);
 const key=f.catalog().apps[0].iconKey;assert.ok(fs.existsSync(f.state+'/'+key+'.rgba'));
});
test('actual private takeover block wires native publisher, admission floor, cancellation and teardown',async t=>{
 const f=fixture(t);const source=fs.readFileSync(path.join(__dirname,'tv-runner/takeover.cjs'),'utf8');
 const start=source.indexOf('    if(data.nativeCatalog){'),end=source.indexOf("    emit({stage:'ui-ready'",start);
 let timer,decoderOptions;
 const art={planArtwork,NativeArtwork:class {constructor(){return f.importer;}},createDecoder:(_file,options)=>{decoderOptions=options;return async()=>asset();}};
 const artSource='module.exports=require("host-test-art");';
 const data={nativeCatalog:fs.readFileSync(path.join(__dirname,'native_catalog.cjs'),'utf8'),nativeArtwork:artSource,uiFiles:[{name:'assets/image-asset',sha256:'a'.repeat(64)}]};
 const run=new Function('data','require','state','catalog','recovery','fs','identity','same','setInterval','emit',`let artwork=null,catalogArtwork=null,catalogTimer=null,browserApps=null,nativeDrawing=true,artworkStopped=false,closed=false,childId={pid:7};${source.slice(start,end)}return {get lifecycle(){return catalogArtwork;},set drawing(v){nativeDrawing=v;}};`);
 let memory=262143,ownerUid=311;
 const instance=run(data,id=>id==='host-test-art'?art:require(id),f.state,Buffer.from(JSON.stringify(f.publisher.seed)),{uiRoot:f.root},{readFileSync:()=>`MemAvailable: ${memory} kB\n`},()=>({pid:7,uids:[ownerUid,ownerUid,ownerUid,ownerUid]}),()=>true,fn=>{timer=fn;return 1;},()=>{});
 assert.equal(decoderOptions.sha256,'a'.repeat(64));assert.equal(decoderOptions.admit(),false);
 await timer();assert.equal(f.importer.files.size,0);memory=262144;assert.equal(decoderOptions.admit(),true);
 ownerUid=0;assert.equal(decoderOptions.admit(),false);ownerUid=311;
 timer();await instance.lifecycle.pending;assert.match(f.catalog().apps[0].iconKey,/^photo_/);
 const previous=f.catalog().apps[0].iconKey;let finish;
 f.importer.decode=()=>new Promise(resolve=>{finish=resolve;});fs.writeFileSync(f.cache+'/'+name,'late-image');
 timer();const pending=instance.lifecycle.pending;
 const release=source.split('\n').find(line=>line.includes("if(event.stage==='graphics-released'||"));
 const receipt=new Function('event','catalogArtwork',`let nativeDrawing=true;${release};return nativeDrawing;`);
 assert.equal(receipt({stage:'graphics-released'},instance.lifecycle),false);
 finish(asset());await pending;assert.equal(f.catalog().apps[0].iconKey,previous);
 assert.equal(receipt({stage:'session',action:'phase',detail:'native'},instance.lifecycle),false);
 instance.drawing=false;assert.equal(decoderOptions.admit(),false);await instance.lifecycle.close();
 assert.match(source,/graphics-released[^\n]+catalogArtwork\.cancel\(\)/);
 assert.match(source,/closed=true;if\(catalogArtwork\)catalogArtwork.cancel\(\)/);
 assert.match(source,/if\(catalogArtwork\)await catalogArtwork.close\(\)/);
});
test('owner identity lost during decode prevents publication even without a release receipt',async t=>{
 let finish;const f=fixture(t,()=>new Promise(resolve=>{finish=resolve;}));
 const pending=f.lifecycle.tick();f.owned(false);finish(asset());await pending;
 assert.equal(f.catalog().apps[0].iconKey,'packaged');assert.equal(f.publisher.artwork.size,0);
});
test('pending decode does not stall fresh catalog locks',async t=>{
 let finish;const f=fixture(t,()=>new Promise(resolve=>{finish=resolve;}));
 const pending=f.lifecycle.tick();
 f.docs.lockedAppsData={'42':true};fs.writeFileSync(f.root+'/lockedAppsData',JSON.stringify(f.docs.lockedAppsData));
 f.lifecycle.tick();const locked=f.catalog().apps[0].locked;
 finish(asset());await pending;assert.equal(locked,true);
});
test('ownership loss during publication file work prevents the final rename',async t=>{
 const f=fixture(t);const write=fs.writeFileSync;
 t.mock.method(fs,'writeFileSync',(fd,bytes,...args)=>{
  const result=write(fd,bytes,...args);
  if(typeof bytes==='string'&&bytes.includes('photo_'))f.owned(false);
  return result;
 });
 assert.equal(await f.lifecycle.tick(),false);
 assert.equal(f.catalog().apps[0].iconKey,'packaged');assert.equal(f.publisher.artwork.size,0);
});
test('unexposed stale file cleanup is inode-safe and returned maps survive collection',async t=>{
 const f=fixture(t),key='photo_'+'b'.repeat(64),file=f.state+'/'+key+'.rgba';
 f.importer.publish(key,asset());f.importer.files.get(key).time=0;
 fs.renameSync(file,file+'.original');fs.writeFileSync(file,'foreign');f.importer.collect();
 assert.equal(fs.readFileSync(file,'utf8'),'foreign');assert.equal(f.importer.files.has(key),false);
 await f.lifecycle.tick();const icons=await f.importer.refresh(new Map());
 assert.equal(icons.size,0);for(const r of f.importer.files.values())r.time=0;f.importer.collect();
 assert.ok(fs.existsSync(f.state+'/'+f.catalog().apps[0].iconKey+'.rgba'));
});
