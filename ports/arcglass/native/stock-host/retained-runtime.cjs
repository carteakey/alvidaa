'use strict';
// Live pipe/process boundary for the retained coordinator. Kernel identity and
// unprivileged observations are checked again for EVERY semantic receipt.
// The outer stock transaction owns spawning, teardown and verified rollback.
const {create:createOwner}=require('./retained-owner.cjs');
const {create:createChannel}=require('./retained-channel.cjs');
const {retainedInputScope}=require('./retained-scope.cjs');
const contract=require('./input-contract.cjs');
function check(condition,message){if(!condition) throw Error(message);}
function unprivilegedValid(info,parent,binary){
 check(info&&info.exe===binary&&info.pid!==parent.pid,'Unprivileged executable scope refused');
 const rows=Object.fromEntries(info.status.filter(row=>/^(Uid|Gid|Groups|CapEff|CapPrm|CapInh|CapAmb|NoNewPrivs|PPid):/.test(row)).map(row=>{const at=row.indexOf(':');return[row.slice(0,at),row.slice(at+1).trim()];}));
 check(Number(rows.PPid)===parent.pid,'Unprivileged parent scope refused');
 const uid=rows.Uid?.split(/\s+/),gid=rows.Gid?.split(/\s+/);check(uid?.length===4&&gid?.length===4&&uid.every(v=>v==='65534')&&gid.every(v=>v==='65534')&&rows.Groups==='','Unprivileged IDs/groups refused');
 check(['CapEff','CapPrm','CapInh','CapAmb'].every(key=>/^0+$/.test(rows[key]||''))&&rows.NoNewPrivs==='1','Unprivileged capabilities/NNP refused');return true;
}
const exact=(v,n)=>!!v&&typeof v==='object'&&!Array.isArray(v)&&Object.keys(v).length===n.length&&n.every(k=>Object.hasOwn(v,k));
const same=(a,b)=>a&&b&&a.pid===b.pid&&a.start===b.start&&a.exe===b.exe;
function create(config,io){
 if(!io||!['now','inspect','verifyUI','sendInputCommand','writeRenderer','onCleanup'].every(n=>typeof io[n]==='function'))throw Error('Complete owned runtime I/O required');
 if(!config||config.enabled!==true)throw Error('Explicit retained runtime required');
 config={...config,...Object.fromEntries(['renderer','ui','control','host'].map(n=>[n,{...config[n]}])),allowedApps:Array.isArray(config.allowedApps)?config.allowedApps.slice():[]};
 const receipts=new WeakMap(),collectors=new Map();
 let owner,channel,hostEntry=false,listening=false,rendererEntry=false,egl=false,prepared=false,closed=false,started=false,metadata=0,clients=0,ownerStates=0,error=null,lastProcessCheck=-Infinity,documentReady=null;
 function live(kind){
  const expected=config[kind],current=io.inspect(expected.pid);
  if(!same(current,expected))throw Error('Owned process identity changed');
  if(kind==='ui'){if(io.verifyUI(current)!==true)throw Error('Original SystemUI verification failed');}
  else unprivilegedValid(current,{pid:io.parentPid===undefined?process.pid:io.parentPid},expected.exe);
  if(kind!=='ui'){
   const rss=current.status.map(row=>/^VmRSS:\s+(\d+) kB$/.exec(row)).find(Boolean);
   if(!rss||Number(rss[1])>(kind==='renderer'?98304:32768))throw Error('Owned process memory limit exceeded');
  }
  return current;
 }
 function allLive(){for(const n of['renderer','control','host','ui'])live(n);}
 function receipt(kind){allLive();const r=Object.freeze({});receipts.set(r,kind);return r;}
 function verify(kind){return r=>{allLive();return receipts.get(r)===kind;};}
 function failure(reason){error=error||reason;if(owner)owner.runtimeFailed();return false;}
 channel=createChannel(config,{now:io.now,sendOwnerPacket:io.sendInputCommand,verifyHostReceipt:verify('host'),getOwner:()=>owner});
 owner=createOwner(config,{now:io.now,scopeFactory:retainedInputScope,sendInputCommand:io.sendInputCommand,writeRenderer:io.writeRenderer,
  entrySuspendForApp:b=>channel.suspend(b),entryResumeHint:b=>channel.resume(b),verifyEntryDeparture:channel.verifyDeparture,
  verifyAppObserved:channel.verifyApp,verifyLauncherReturn:channel.verifyReturn,
  verifyInitial:verify('initial'),verifyRendererReceipt:verify('renderer'),verifyHostReceipt:verify('host'),verifyCommandResult:verify('renderer'),
  onCleanup(plan){channel.stop();io.onCleanup(plan);}});
 if(!owner.snapshot().armed||!channel.snapshot().armed)throw Error('Retained runtime refused');
 function hostEvent(e){
  if(!e||typeof e.event!=='string')throw Error('Host event shape refused');
  if(!hostEntry){if(!exact(e,['event','policy','noNewPrivs'])||e.event!=='web-host-entry-verified'||e.policy!=='nobody-zero-cap-v1'||e.noNewPrivs!==1)throw Error('Host credential entry missing');live('host');hostEntry=true;return true;}
  if(!listening){if(!exact(e,['event','port'])||e.event!=='web-host-listening'||e.port!==18772)throw Error('Host listener missing');listening=true;return true;}
  if(e.event==='web-host-document-ready'){
   if(documentReady||!exact(e,['event','document'])||typeof e.document!=='string'||!/^[a-f0-9]{32}$/.test(e.document))throw Error('Document preparation receipt refused');documentReady=e.document;return true;
  }
  if(e.event.startsWith('web-entry-'))return channel.accept(e,receipt('host'));
  if(e.event==='web-host-transport'){contract.validateTransport(e);if(++metadata>4)throw Error('Transport metadata budget');return true;}
  if(e.event==='web-host-client'){contract.validateClientDiagnostic(e);if(++clients>4)throw Error('Client metadata budget');return true;}
  if(e.event==='web-host-owner-state'){contract.validateOwnerState(e);if(++ownerStates>1)throw Error('Owner query replay');return true;}
  if(e.event==='web-host-event'){if(!documentReady||e.document!==documentReady)throw Error('Input document differs from prepared document');return owner.inputReady(e,receipt('host'));}
  if(e.event==='web-host-suspended')return owner.inputSuspended(e,receipt('host'));
  if(e.event==='web-host-ended'){if(!owner.snapshot().ending)throw Error('Input host ended before owner cleanup');return true;}
  throw Error('Unknown host event');
 }
 function rendererEvent(e){
  if(!e||typeof e.event!=='string')throw Error('Renderer event shape refused');
  if(!rendererEntry){if(!exact(e,['event','pid','uid','gid','noNewPrivs'])||e.event!=='shell-process-entry-verified'||e.pid!==config.renderer.pid||e.uid!==65534||e.gid!==65534||e.noNewPrivs!==1)throw Error('Renderer credential entry missing');live('renderer');rendererEntry=true;return true;}
  if(!egl){if(!exact(e,['event','major','minor','uid','workerPid','contextGeneration','readyAtMs','clock'])||e.event!=='egl-ready'||e.uid!==65534||e.workerPid!==config.renderer.pid||e.contextGeneration!==1||e.clock!=='CLOCK_MONOTONIC'||!Number.isSafeInteger(e.major)||e.major<1||e.major>9||!Number.isSafeInteger(e.minor)||e.minor<0||e.minor>9||!Number.isSafeInteger(e.readyAtMs)||e.readyAtMs<0)throw Error('Renderer GL entry missing');egl=true;return true;}
  if(e.event==='shell-prepared'){if(prepared)throw Error('Renderer prepared twice');prepared=true;return owner.prepared(e,receipt('renderer'));}
  if(e.event==='home-visual-unmapped'){
   if(!exact(e,['event','profile','syncAcknowledged','bufferReleaseObserved','physicalRestorationMeasured','durationMs'])||e.profile!=='home-visual-preview'||e.syncAcknowledged!==true||e.bufferReleaseObserved!==false||e.physicalRestorationMeasured!==false||!Number.isSafeInteger(e.durationMs)||e.durationMs<0||e.durationMs>600)throw Error('Renderer unmap evidence refused');return true;
  }
  if(e.event==='home-visual-presentation'){
   // Accounted by the terminal report; this never resumes or grants input.
   const fields=['clockId','requested','presented','discarded','pending','flagsAll','flagsAny','refreshMinNs','refreshMaxNs','firstPresentedMs','lastPresentedMs'];
   if(!exact(e,['event','profile','valid','physicalObservationRequired',...fields])||e.profile!=='home-visual-preview'||e.valid!==true||e.physicalObservationRequired!==true||
    fields.some(k=>!Number.isSafeInteger(e[k])||e[k]<0)||e.pending>1||e.requested>10000||e.requested!==e.presented+e.discarded+e.pending||e.flagsAny>15||(e.flagsAll&~e.flagsAny)!==0||e.refreshMinNs>e.refreshMaxNs||e.firstPresentedMs>e.lastPresentedMs)throw Error('Renderer presentation evidence refused');return true;
  }
  if(!prepared)throw Error('Renderer semantic event before preparation');
  return owner.rendererEvent(e,receipt('renderer'));
 }
 function event(kind,e){
  if(closed||owner.snapshot().ending)return false;
  try{allLive();return kind==='host'?hostEvent(e):kind==='renderer'?rendererEvent(e):failure('unknown-stream');}catch(_){return failure('runtime-receipt-refused');}
 }
 function bytes(kind,raw){
  if(closed||owner.snapshot().ending)return false;
  try{
   if(!['host','renderer'].includes(kind)||!Buffer.isBuffer(raw))throw Error();
   if(!collectors.has(kind))collectors.set(kind,{bytes:0,events:0,partial:''});const c=collectors.get(kind);c.bytes+=raw.length;
   if(c.bytes>(kind==='host'?32768:65536)||!raw.every(b=>b===9||b===10||b===13||b>=32&&b<=126))throw Error();c.partial+=raw.toString('ascii');
   for(;;){const i=c.partial.indexOf('\n');if(i<0)break;if(i===0||i>8192||++c.events>(kind==='host'?32:309))throw Error();const line=c.partial.slice(0,i);c.partial=c.partial.slice(i+1);if(!event(kind,JSON.parse(line)))return false;}
   if(c.partial.length>8192)throw Error();return true;
  }catch(_){return failure('runtime-protocol-refused');}
 }
 return {event,bytes,
  input(raw){if(closed||owner.snapshot().ending)return false;try{return owner.input(raw,receipt('host'));}catch(_){return failure('runtime-input-refused');}},
  start(){if(started||!prepared||!listening||!documentReady)return false;try{started=true;return owner.start(receipt('initial'));}catch(_){return failure('runtime-start-refused');}},
  tick(){if(closed||owner.snapshot().ending)return false;try{const at=io.now();if(at-lastProcessCheck>=100){allLive();lastProcessCheck=at;}return owner.check();}catch(_){return failure('runtime-process-lost');}},
  stop(){owner.stop();channel.stop();},
  close(){closed=true;channel.stop();for(const c of collectors.values())if(c.partial)failure('runtime-truncated-protocol');if(!owner.snapshot().ending)failure('runtime-closed-before-completion');},
  snapshot(){return{...owner.snapshot(),runtimeError:error,hostEntry,listening,rendererEntry,egl,prepared,documentPrepared:!!documentReady,started,channel:channel.snapshot()};}
 };
}
module.exports={create};
