import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import vm from 'node:vm';
import crypto from 'node:crypto';
import {spawnSync} from 'node:child_process';
import {createRequire} from 'node:module';
const require=createRequire(import.meta.url),{owned,same,disable}=require('../native/recover.js');
const {openOncePerBoot,bootDecision,rearmForNextBoot}=require('../native/service.js');
const base='/APPS/arcglass-routing';
const p=(args,exe=args[0],comm='client')=>({pid:100,start:'42',args,exe,comm});

const secondBoot = 'bb112233-0000-1000-8000-001122334455';
const thirdBoot = 'cc112233-0000-1000-8000-001122334455';
const claimPath = options => path.join(options.base, 'boot-' + options.bootId + '.pending');

function startupFixture(t) {
 const base = fs.mkdtempSync(path.join(os.tmpdir(), 'arcglass-startup-test-'));
 t.after(() => fs.rmSync(base, {recursive:true, force:true}));
 return {base, bootId:'aa112233-0000-1000-8000-001122334455', enabled:()=>true,
  ready:async()=>true, open:async()=>{}, confirmReady:async()=>true, returnToStock:async()=>{}};
}

test('concurrent startups issue one request and commit readiness only after the focused dock', async t => {
 const options = startupFixture(t), history = path.join(options.base, 'boot.json');
 let opens = 0;
 options.open = async () => {
  assert.equal(JSON.parse(fs.readFileSync(claimPath(options))).state, 'pending');
  assert(!fs.existsSync(history) || JSON.parse(fs.readFileSync(history)).bootId !== options.bootId);
  opens++;
 };
 options.confirmReady = async () => {
  assert.equal(bootDecision(options.base, options.bootId), 'stock');
  return true;
 };
 const result = await Promise.all([openOncePerBoot(options), openOncePerBoot(options)]);
 assert.deepEqual(result.sort(), ['requested', 'stock']);
 assert.equal(await openOncePerBoot(options), 'already-attempted');
 assert.deepEqual(fs.readdirSync(options.base), ['boot.json']);
 assert.equal(JSON.parse(fs.readFileSync(history)).state, 'ready');
 options.bootId = secondBoot;
 assert.equal(await openOncePerBoot(options), 'requested');
 assert.equal(opens, 2);
});

test('unready bridge and late opt-out cannot open Home', async t => {
 const options = startupFixture(t);
 options.open = async () => assert.fail('unexpected launch');
 options.ready = async () => false;
 assert.equal(await openOncePerBoot(options), 'waiting');
 let enabled = true;
 options.enabled = () => enabled;
 options.ready = async () => { enabled = false; return true; };
 assert.equal(await openOncePerBoot(options), 'disabled');
 assert.deepEqual(fs.readdirSync(options.base), []);
});

test('legacy launch records and orphan claims keep stock until deliberate rearm on a later boot', async t => {
 const options = startupFixture(t), marker = path.join(options.base, 'boot.json'), config = path.join(options.base, 'config.json');
 const previous = options.bootId;
 options.open = async () => assert.fail('unexpected launch');
 for (const old of [{launchedAt:1}, {attemptedAt:1}, {state:'ready', readyAt:'invalid'}]) {
  fs.writeFileSync(marker, JSON.stringify({bootId:previous, ...old}));
  assert.equal(await openOncePerBoot(options), 'stock');
  assert.equal(await openOncePerBoot({...options, bootId:secondBoot}), 'stock');
 }
 fs.writeFileSync(claimPath(options), '');
 fs.writeFileSync(config, JSON.stringify({enabled:true, autostart:true}));
 assert.throws(() => rearmForNextBoot(options.base, secondBoot), /Disable routing/);
 fs.writeFileSync(config, JSON.stringify({enabled:false, autostart:false}));
 assert.throws(() => rearmForNextBoot(options.base, previous), /later stock boot/);
 const archive = rearmForNextBoot(options.base, secondBoot);
 assert.deepEqual(fs.readdirSync(archive).sort(), [path.basename(claimPath(options)), 'boot.json'].sort());
 assert.equal(rearmForNextBoot(options.base, secondBoot), null);
 assert.equal(bootDecision(options.base, secondBoot), 'eligible');
 assert.deepEqual(JSON.parse(fs.readFileSync(config)), {enabled:false, autostart:false});
});

test('malformed history fails closed and is preserved', async t => {
 const options = startupFixture(t), marker = path.join(options.base, 'boot.json');
 options.open = async () => assert.fail('unexpected launch');
 fs.writeFileSync(marker, 'partial');
 await assert.rejects(openOncePerBoot(options), SyntaxError);
 for (const malformed of [null, {}, {bootId:45}]) {
  fs.writeFileSync(marker, JSON.stringify(malformed));
  await assert.rejects(openOncePerBoot(options), /Invalid saved boot ID/);
  assert.equal(fs.readFileSync(marker,'utf8'), JSON.stringify(malformed));
 }
});

test('a rejected launch or an acknowledgement without a focused dock leaves the next boots on stock', async t => {
 for (const rejection of [false, true]) {
  const options = startupFixture(t);
  let opens = 0, fallback = 0;
  options.open = async () => { opens++; if (rejection) throw Error('no acknowledgement'); return {ok:true}; };
  options.confirmReady = async () => false;
  options.returnToStock = async () => { fallback++; };
  await assert.rejects(openOncePerBoot(options), rejection ? /no acknowledgement/ : /dock did not acquire focus/);
  assert.equal(await openOncePerBoot(options), 'stock');
  assert.equal(await openOncePerBoot({...options, bootId:secondBoot}), 'stock');
  assert.equal(await openOncePerBoot({...options, bootId:thirdBoot}), 'stock');
  assert.equal(opens, 1);
  assert.equal(fallback, 1);
 }
});

test('loss of the recovery callback or opt-out during the open cannot publish readiness', async t => {
 const options = startupFixture(t);
 await assert.rejects(openOncePerBoot({...options, returnToStock:undefined}), /callbacks/);
 assert.deepEqual(fs.readdirSync(options.base), []);
 let enabled = true;
 options.open = async () => { enabled = false; };
 options.enabled = () => enabled;
 options.confirmReady = async () => assert.fail('unexpected readiness check');
 assert.equal(await openOncePerBoot(options), 'disabled');
 assert.equal(bootDecision(options.base, secondBoot), 'stock');
});

test('a killed startup process leaves a durable veto before the open callback completes', async t => {
 const options = startupFixture(t);
 const script = `
  const {openOncePerBoot} = require(process.argv[1]);
  openOncePerBoot({base:process.argv[2], bootId:process.argv[3], enabled:()=>true, ready:async()=>true,
   open:()=>{process.kill(process.pid,'SIGKILL')}, confirmReady:async()=>true, returnToStock:async()=>{}});
 `;
 const killed = spawnSync(process.execPath, ['-e', script, require.resolve('../native/service.js'), options.base, options.bootId], {timeout:5000});
 assert.equal(killed.signal,'SIGKILL');
 assert.equal(JSON.parse(fs.readFileSync(claimPath(options))).state,'pending');
 options.ready = async () => assert.fail('stock should be selected before contacting the bridge');
 assert.equal(await openOncePerBoot({...options, bootId:secondBoot}), 'stock');
 assert.equal(await openOncePerBoot({...options, bootId:thirdBoot}), 'stock');
});

test('a failed guarded device start returns stock and a later boot skips the entire session', async t => {
  const {guardedStart}=require('../tools/device-session.cjs');
  const fixture=startupFixture(t), calls=[];
  const options={journal:fixture.base, bootId:fixture.bootId,
    start:async()=>{calls.push('open');return true;},
    status:async()=>{calls.push('status');return {result:{reason:'startup timed out'}};},
    stop:async()=>{calls.push('stock');}, now:()=>1, pause:async()=>{}};
  await assert.rejects(guardedStart(options), /focus/);
  assert.deepEqual(calls,['open','status','stock']);
  assert.equal(await guardedStart({...options,bootId:secondBoot}),'stock');
  assert.deepEqual(calls,['open','status','stock']);
});

test('a storage sync failure before showing the candidate never reaches the open callback', async t => {
 const source = fs.readFileSync(require.resolve('../native/service.js'),'utf8');
 for (const failure of [1, 2]) {
  const options = startupFixture(t);
  let syncs = 0;
  const io = {...fs, fsyncSync(fd) { if (++syncs === failure) throw Error('simulated flush error'); fs.fsyncSync(fd); }};
  const module = {exports:{}};
  vm.runInNewContext(source, {module, Buffer,require:name=>name==='fs'?io:require(name)});
  options.open = async () => assert.fail('open before flushing claim and directory');
  await assert.rejects(module.exports.openOncePerBoot(options), /flush error/);
  assert.equal(bootDecision(options.base, secondBoot), 'stock');
 }
});

test('recovery identifies exact ArcGlass processes and preserves vendor services/restorers',()=>{
 assert(owned(p([base+'/key-router','--run']),base));
 assert(owned(p(['/tmp/arcglass-control-test-abcd/control','-lease','35']),base));
 assert(owned(p(['/APPS/pkgs/runtime/phoenix',base+'/key-controller.js','--run']),base));
 for(const item of [p(['/opt/hisenseUI/bin/SystemUI',base+'/key-controller.js','--run']),p(['/bin/sh','/var/local/alvidaa-privacy-lite/supervise.sh'],'/bin/busybox','sh'),p(['/var/local/.a6q_recovery_20261107/dropbear_verified','-p','2222']),p([base+'/key-router','--run'],base+'/key-router','arc-key-restore'),p(['/tmp/arcglass-native-prototype-abcd/remote-lease','--lease','90'],'/tmp/arcglass-native-prototype-abcd/remote-lease','arc-nav-restore'),p(['/tmp/arcglass-control-test-abcd/control','-lease','35'],'/opt/hisenseUI/bin/SystemUI')])assert(!owned(item,base),JSON.stringify(item));
});
test('PID reuse or changed executable/arguments cannot authorize termination',()=>{
 const a=p([base+'/key-router','--run']);assert(same(a,{...a}));
 for(const patch of [{start:'43'},{exe:'/opt/hisenseUI/bin/SystemUI'},{args:['/bin/sh']},{pid:101}])assert(!same(a,{...a,...patch}));
});
test('recovery journals original config/marker, preserves metadata and refuses concurrent edits',()=>{
 const dir=fs.mkdtempSync(path.join(os.tmpdir(),'arcglass-recovery-test-'));
 const file=path.join(dir,'config.json'),marker=path.join(dir,'enabled');
 const before=JSON.stringify({enabled:true,autostart:true,returnOnExit:true,custom:'preserve'});
 fs.writeFileSync(file,before,{mode:0o640});fs.writeFileSync(marker,'1\n');
 fs.chmodSync(file,0o640);
 const journal={id:'first',files:[]};const saved=disable(dir,journal);
 assert.equal(fs.readFileSync(saved,'utf8'),JSON.stringify(journal,null,2)+'\n');
 assert.equal(Buffer.from(journal.files[0].before,'base64').toString(),before);
 assert.equal(fs.statSync(file).mode&0o777,0o640);
 assert.deepEqual(JSON.parse(fs.readFileSync(file)),{enabled:false,autostart:false,returnOnExit:false,custom:'preserve'});
 assert.equal(fs.readFileSync(journal.startupMarker.backup,'utf8'),'1\n');
 assert(!fs.existsSync(marker));
 fs.writeFileSync(file,before);let reads=0;
 const io={...fs,readFileSync(name,...args){if(name===file&&++reads===2)fs.writeFileSync(file,'{"enabled":true,"newWork":true}');return fs.readFileSync(name,...args);}};
 assert.throws(()=>disable(dir,{id:'second',files:[]},io),/concurrently/);
 assert.equal(JSON.parse(fs.readFileSync(file)).newWork,true);
});
test('complete recovery uses local operations, stops only owned processes and verifies keys',async()=>{
 const dir=fs.mkdtempSync(path.join(os.tmpdir(),'arcglass-recovery-flow-'));fs.writeFileSync(path.join(dir,'config.json'),'{}');
 const records=new Map([[101,p([dir+'/key-router','--lease','5'])],[102,p([dir+'/key-router','--lease','5'],dir+'/key-router','arc-key-restore')],[103,p(['/opt/hisenseUI/bin/SystemUI'])]]);
 const io={...fs,readdirSync(n){if(n==='/proc')return [...records.keys()].map(String);if(n==='/sys/class/input')return ['event1'];return fs.readdirSync(n);},readFileSync(n,encoding){const m=n.match(/^\/proc\/(\d+)\/(stat|cmdline)$/);if(m){const r=records.get(Number(m[1]));if(!r)throw Error('gone');if(m[2]==='cmdline')return r.args.join('\0')+'\0';const fields=Array(20).fill('0');fields[0]='S';fields[19]=r.start;return `${m[1]} (${r.comm}) ${fields.join(' ')}`;}if(n==='/sys/class/input/event1/device/name')return 'Hisense Consumer Control\n';return fs.readFileSync(n,encoding);},readlinkSync(n){const m=n.match(/^\/proc\/(\d+)\/exe$/);if(m){const r=records.get(Number(m[1]));if(!r)throw Error('gone');return r.exe;}return fs.readlinkSync(n);}};
 const calls=[];const mapping={homeCode:102,sourceCode:79,navigation:[['left',105],['right',106],['up',103],['down',108],['ok',28],['back',158]].map(([key,code])=>({key,code}))};
 const exports={};const context={require(n){if(n==='fs')return io;if(n==='path')return path;if(n==='crypto')return crypto;if(n==='child_process')return{spawnSync(file,args){calls.push([file,args]);return{status:0,stdout:JSON.stringify(mapping)}}};throw Error('Recovery imported an unexpected dependency: '+n);},module:{exports},exports,__dirname:dir,Buffer,setTimeout,process:{pid:999,env:{},hrtime:process.hrtime,kill(pid,sig){calls.push(['signal',pid,sig]);records.delete(pid);}}};
 vm.runInNewContext(fs.readFileSync(new URL('../native/recover.js',import.meta.url),'utf8'),context);
 const result=await context.module.exports.recover({base:dir});
 assert.equal(result.ok,true);assert.deepEqual(Array.from(result.stopped),[101]);assert(records.has(102));assert(records.has(103));
 assert(calls.some(c=>c[0]==='/usr/local/bin/inputkeyevent'&&c[1][0]==='f005'));
 assert.equal(result.stockHomeRequested,true);
});
