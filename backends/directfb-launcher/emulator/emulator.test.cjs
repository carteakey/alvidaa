'use strict';
const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const os=require('node:os');
const path=require('node:path');
const {TVEmulator}=require('./tv.cjs');
const {build}=require('./build.cjs');
const {serve}=require('./server.cjs');
const {spawn}=require('node:child_process');
const {once}=require('node:events');
const directory=fs.mkdtempSync(path.join(os.tmpdir(),'alvidaa-emulator-tests-'));
const binary=build(directory);
test.after(()=>fs.rmSync(directory,{recursive:true,force:true}));
async function until(check,timeout=5000){const start=Date.now();while(!check()){if(Date.now()-start>timeout)throw Error('emulator test timed out');await new Promise(resolve=>setTimeout(resolve,10));}}
async function create(t,options={}){const tv=new TVEmulator({binary,...options});t.after(()=>tv.close());tv.start();return tv;}
function pixel(file,x,y){const bytes=fs.readFileSync(file);assert.equal(bytes.toString('ascii',0,2),'BM');assert.equal(bytes.readUInt32LE(18),1920);assert.equal(bytes.readUInt32LE(22),1080);const i=54+((1079-y)*1920+x)*3;return [...bytes.subarray(i,i+3)].reverse();}
test('real C pixels, held-key suppression and idle redraw suppression',async t=>{
 const tv=await create(t);await until(()=>tv.frames===1);
 assert.deepEqual(pixel(tv.image,100,370),[66,168,224]);
 tv.key('right','press');await until(()=>tv.selected===1);
 assert.deepEqual(pixel(tv.image,100,370),[31,42,59]);
 assert.deepEqual(pixel(tv.image,700,370),[66,168,224]);
 const frames=tv.frames;tv.key('right','press');await new Promise(r=>setTimeout(r,100));assert.equal(tv.frames,frames);
 tv.key('right','release');tv.key('right');await until(()=>tv.selected===2);
 const idle=tv.frames;await new Promise(r=>setTimeout(r,100));assert.equal(tv.frames,idle);
});
test('two direct launcher/app/launcher cycles release resources and preserve generation',async t=>{
 const tv=await create(t);await until(()=>tv.frames===1);
 for(let cycle=1;cycle<=2;cycle++){
  tv.key('select');tv.key('right'); // Late input must not alter the admitted selection.
  await until(()=>tv.phase==='native');
  assert.equal(tv.owner,'42');assert.equal(tv.display,null);assert.ok(tv.app?.pid);
  const frameCount=tv.frames;await new Promise(r=>setTimeout(r,80));assert.equal(tv.frames,frameCount);
  tv.returnFromApp();await until(()=>tv.phase==='launcher'&&tv.generation===cycle+1&&tv.frames>frameCount);
  assert.equal(tv.selected,0);assert.equal(tv.app,null);assert.equal(tv.owner,'launcher');
 }
 assert.equal(tv.launches,2);assert.equal(tv.services.hisenseUI,false);
 assert.ok(tv.log.some(e=>e.controller==='native-cpp'&&e.phase==='native'));
 for(const launch of tv.log.filter(e=>e.event==='launch-request')){
  const before=tv.log.filter(e=>e.sequence<launch.sequence&&e.event);
  assert.equal(before.at(-1)?.event,'display-released');assert.equal(before.at(-1)?.clean,true);
 }
 assert.ok(!tv.log.some(e=>e.event==='home'||e.event==='reboot'));
});
for(const fault of ['parental','consent','resources','timeshift'])
 test(`${fault} refuses launch and keeps launcher`,async t=>{
  const tv=await create(t,{fault,launchTimeoutMs:200});
  await until(()=>tv.frames===1);tv.key('select');
  await until(()=>tv.phase==='launcher'&&tv.generation===2&&tv.log.some(e=>e.event==='admission-denied'));
  assert.equal(tv.launches,0);assert.equal(tv.app,null);assert.ok(tv.display!==null);
 });
for(const fault of ['admission-timeout','create','release','stock-owner'])
 test(`${fault} blocks launch`,async t=>{
  const tv=await create(t,{fault,launchTimeoutMs:200});
  if(!['create','stock-owner'].includes(fault)){await until(()=>tv.frames===1);tv.key('select');}
  await until(()=>tv.phase==='blocked');assert.equal(tv.launches,0);assert.equal(tv.app,null);assert.equal(tv.generation,fault==='stock-owner'?0:1);
 });
for(const fault of ['reject','activation-timeout','stale-state','wrong-app'])
 test(`${fault} never replays or redraws over an app`,async t=>{
  const tv=await create(t,{fault,launchTimeoutMs:100});await until(()=>tv.frames===1);tv.key('select');
  await until(()=>tv.phase==='blocked');assert.equal(tv.launches,1);assert.equal(tv.generation,1);assert.equal(tv.display,null);
 });
for(const fault of ['wrong-generation','wrong-return-app'])
 test(`${fault} cannot restore the launcher`,async t=>{
  const tv=await create(t,{fault});await until(()=>tv.frames===1);tv.key('select');await until(()=>tv.phase==='native');tv.returnFromApp();
  await until(()=>tv.phase==='blocked');assert.equal(tv.generation,1);assert.equal(tv.display,null);
 });
test('missing return event stays native until cancellation; no Home-state inference',async t=>{
 const tv=await create(t,{fault:'missing-return'});await until(()=>tv.frames===1);tv.key('select');await until(()=>tv.phase==='native');tv.returnFromApp();
 await until(()=>tv.app===null);await new Promise(r=>setTimeout(r,100));assert.equal(tv.phase,'native');assert.equal(tv.display,null);
 await tv.close();assert.equal(tv.phase,'stopped');assert.ok(!fs.existsSync(tv.directory));
});
test('loopback viewer serves real frame and rejects cross-origin and malformed input',async t=>{
 const tv=await create(t);const server=await serve(tv,0);t.after(()=>{server.closeAllConnections();return new Promise(resolve=>server.close(resolve));});
 const url=`http://127.0.0.1:${server.address().port}`;await until(()=>tv.frames===1);
 assert.equal((await fetch(url+'/')).status,200);
 const image=await fetch(url+'/frame.bmp');assert.equal(image.headers.get('content-type'),'image/bmp');assert.equal((await image.arrayBuffer()).byteLength,54+1920*1080*3);
 assert.equal((await fetch(url+'/input',{method:'POST',headers:{'Content-Type':'application/json',Origin:'http://evil.invalid'},body:'{"key":"select"}'})).status,403);
 assert.equal((await fetch(url+'/input',{method:'POST',headers:{'Content-Type':'application/json'},body:'{"key":"reboot"}'})).status,400);
 assert.equal((await fetch(url+'/input',{method:'POST',headers:{'Content-Type':'application/json'},body:'{"key":"right"}'})).status,200);
 await until(()=>tv.selected===1);
});
test('CLI starts without private firmware and shuts down its owned host renderer',async t=>{
 const child=spawn(process.execPath,[path.join(__dirname,'cli.cjs'),'--legacy','--port','0'],{stdio:['ignore','pipe','pipe']});
 let output='',errors='';child.stdout.on('data',data=>output+=data);child.stderr.on('data',data=>errors+=data);
 const closed=once(child,'close');t.after(()=>{if(child.exitCode===null)child.kill('SIGTERM');});
 await until(()=>/http:\/\/127\.0\.0\.1:\d+/.test(output));
 const url=output.match(/http:\/\/127\.0\.0\.1:\d+/)[0];
 let state;for(let i=0;i<100;i++){state=await (await fetch(url+'/state')).json();if(state.displayReady)break;await new Promise(r=>setTimeout(r,20));}
 assert.ok(state.displayReady);const rendererPid=state.displayPid;
 child.kill('SIGTERM');const [code,signal]=await closed;assert.equal(code,0,errors);assert.equal(signal,null);
 assert.throws(()=>process.kill(rendererPid,0),{code:'ESRCH'});
});
test('alvidaa emulator supports sideloaded native app launch, log viewer, and in-UI removal',async t=>{
 const tv=new TVEmulator({alvidaa:true});t.after(()=>tv.close());tv.start();
 // The first alvidaa frame is the slow one: the emulator prepares the
 // assets (rsvg-convert) and renders it before it reports in. The budget is
 // generous on purpose - the wait ends the moment the frame is there, so a
 // fast runner still finishes in seconds - and it has to be: on a loaded CI
 // runner the old 15 s was not enough, and even 60 s was not. The test
 // itself is upstream's and is not this PR's doing; the lane touches
 // nothing under backends/.
 //
 // Every wait below is a condition, not a delay: it ends the moment the
 // state is there. The budget is generous because a loaded runner renders a
 // frame slowly - the first one prepares the assets with rsvg-convert - and
 // a tight one turns a slow machine into a failed test.
 const WAIT=60000;
 await until(()=>tv.displayReady&&tv.nativeUIState?.page===0&&tv.nativeUIState?.apps===2,180000);
 const tap=async(k,check)=>{const before=tv.frames;tv.key(k);await until(()=>tv.frames>before&&(!check||check()),WAIT);};
 // Launch native_starter from Apps grid and return cleanly.
 await tap('down',()=>tv.nativeUIState?.page===1);
 await tap('select',()=>tv.nativeUIState?.page===2);
 await tap('right',()=>tv.nativeUIState?.index===1);
 tv.key('select');
 await until(()=>tv.phase==='native',WAIT);
 assert.equal(tv.owner,'native_starter');assert.equal(tv.display,null);assert.ok(tv.app?.pid);
 const beforeReturn=tv.frames;
 tv.returnFromApp();
 await until(()=>tv.phase==='launcher'&&tv.generation===2&&tv.displayReady&&tv.frames>beforeReturn,WAIT);
 // Open Home settings -> Sideloaded apps -> Native Starter -> View last log.
 await tap('home',()=>tv.nativeUIState?.page===0);
 await tap('down',()=>tv.nativeUIState?.page===1);
 await tap('right',()=>tv.nativeUIState?.shortcut===1);
 await tap('right',()=>tv.nativeUIState?.shortcut===2);
 await tap('select',()=>tv.nativeUIState?.page===3);
 for(let i=0;i<9;i++)await tap('down',()=>tv.nativeUIState?.index===i+1);
 await tap('select',()=>tv.nativeUIState?.page===14);
 await tap('select',()=>tv.nativeUIState?.page===16);
 await tap('select',()=>tv.nativeUIState?.page===17);
 await until(()=>tv.log.some(e=>e.event==='native-log'&&e.id==='starter'&&e.status==='ok'&&e.lines>=2),WAIT);
 const logPayload=JSON.parse(fs.readFileSync(path.join(tv.nativeState,'native-app-log.json'),'utf8'));
 assert.equal(logPayload.id,'starter');
 assert.ok(logPayload.lines.some(line=>line.includes('1920x1080')));
 // Back -> Remove Native Starter -> Confirm.
 await tap('back',()=>tv.nativeUIState?.page===16);
 await tap('down',()=>tv.nativeUIState?.index===1);
 await tap('select',()=>tv.nativeUIState?.page===15);
 await tap('down',()=>tv.nativeUIState?.index===1);
 tv.key('select');
 await until(()=>tv.nativeUIState?.page===3&&tv.nativeUIState?.apps===1&&tv.nativeUIState?.toast==='Removed starter',WAIT);
 const catalog=JSON.parse(fs.readFileSync(path.join(tv.nativeState,'catalog.json'),'utf8'));
 assert.deepEqual(catalog.apps.map(a=>a.id),['42']);
});

