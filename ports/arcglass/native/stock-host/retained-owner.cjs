'use strict';
/* Production coordinator for ONE bounded stock-SDK / retained-GLES excursion.
 * No process, HTTP, native registration, foreground, device or boot operations.
 * Every platform fact enters through an explicit trusted receipt validator.
 * The caller supplies the existing retainedInputScope factory and owns all I/O.
 */
const LIMIT_MS=45000;
const REQUIRED=['now','scopeFactory','sendInputCommand','writeRenderer','entrySuspendForApp','entryResumeHint',
 'verifyInitial','verifyEntryDeparture','verifyRendererReceipt','verifyHostReceipt','verifyCommandResult','verifyAppObserved','verifyLauncherReturn','onCleanup'];
class Refusal extends Error{constructor(code){super(code);this.code=code;}}
const insist=(value,code)=>{if(!value)throw new Refusal(code);};
const integer=(value,min,max)=>Number.isSafeInteger(value)&&value>=min&&value<=max;
const identity=value=>!!value&&integer(value.pid,2,2147483647)&&typeof value.start==='string'&&/^[1-9][0-9]{0,19}$/.test(value.start)&&typeof value.exe==='string'&&value.exe[0]==='/'&&value.exe.length<=256;
const sameIdentity=(a,b)=>identity(a)&&identity(b)&&a.pid===b.pid&&a.start===b.start&&a.exe===b.exe;
const copyIdentity=value=>({pid:value.pid,start:value.start,exe:value.exe});
function exact(value,fixed,variables=[]){return !!value&&typeof value==='object'&&!Array.isArray(value)&&Object.keys(value).length===Object.keys(fixed).length+variables.length&&Object.keys(value).every(key=>Object.hasOwn(fixed,key)||variables.includes(key))&&Object.keys(fixed).every(key=>value[key]===fixed[key])&&variables.every(key=>Object.hasOwn(value,key));}
function configuration(value){
 if(!value||value.enabled!==true)return{enabled:false};
 insist(typeof value.trialId==='string'&&/^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/.test(value.trialId),'config-trial');
 insist(integer(value.startedMonoMs,0,Number.MAX_SAFE_INTEGER)&&integer(value.deadlineMonoMs,value.startedMonoMs+1,Number.MAX_SAFE_INTEGER)&&value.deadlineMonoMs-value.startedMonoMs<=LIMIT_MS,'config-lease');
 for(const name of['renderer','ui','control','host'])insist(identity(value[name]),'config-'+name);
 insist(new Set(['renderer','ui','control','host'].map(name=>value[name].pid)).size===4,'config-process-alias');
 insist(Array.isArray(value.allowedApps)&&value.allowedApps.length>=1&&value.allowedApps.length<=6&&value.allowedApps.every(id=>typeof id==='string'&&/^[A-Za-z0-9_.:-]{1,95}$/.test(id))&&new Set(value.allowedApps).size===value.allowedApps.length,'config-apps');
 return{enabled:true,trialId:value.trialId,startedMonoMs:value.startedMonoMs,deadlineMonoMs:value.deadlineMonoMs,
  renderer:copyIdentity(value.renderer),ui:copyIdentity(value.ui),control:copyIdentity(value.control),host:copyIdentity(value.host),allowedApps:value.allowedApps.slice()};
}
function create(value,io){
 const config=configuration(value);io=io||{};
 const armed=config.enabled&&REQUIRED.every(name=>typeof io[name]==='function');
 let phase=armed?'waiting-prepared':'unarmed',reason=armed?null:'unarmed',failed=false,ending=false,completed=false,cleanupSent=false,cleanupDeliveryFailed=false;
 let lastNow=config.startedMonoMs||0,phaseDeadline=config.deadlineMonoMs||0,document=null,appId=null,excursionId=null,intentAt=null,proofSequence=0,proofAt=null,commandAccepted=false,appSeen=false,hidden=null;
 let forwarded=0,pending=[],scope=null,events=[],eventSequence=0;
 function record(event){events.push({sequence:++eventSequence,atMonoMs:lastNow,phase,event});if(events.length>64)events.shift();}
 function binding(){return{trialId:config.trialId,excursionId,appId,document,
  renderer:config.renderer&&copyIdentity(config.renderer),ui:config.ui&&copyIdentity(config.ui),control:config.control&&copyIdentity(config.control),host:config.host&&copyIdentity(config.host),
  deadlineMonoMs:config.deadlineMonoMs,nextSequence:proofSequence+1,notBeforeMonoMs:proofAt===null?intentAt:proofAt};}
 function finish(code,isFailure){
  if(ending)return false;ending=true;phase='ending';reason=code;failed=!!isFailure;pending=[];record(code);
  if(!cleanupSent){cleanupSent=true;try{io.onCleanup({reason:code,failed,completedExcursion:completed,stopInput:true,stopRenderer:true,drainControl:true,restoreStockOnlyAfterOwnedChildrenGone:true,binding:binding()});}catch(_){cleanupDeliveryFailed=true;}}
  return false;
 }
 function clock(){
  const current=io.now();insist(integer(current,0,Number.MAX_SAFE_INTEGER)&&current>=lastNow,'clock-invalid');lastNow=current;
  if(current>=config.deadlineMonoMs){finish('expired',!completed);return false;}
  if(current>=phaseDeadline){finish('phase-timeout',true);return false;}return true;
 }
 function move(next,budget){phase=next;phaseDeadline=budget==null?config.deadlineMonoMs:Math.min(config.deadlineMonoMs,lastNow+budget);record(next);}
 function verified(name,receipt){let okay=false;try{okay=io[name](receipt,binding())===true;}catch(_){throw new Refusal(name+'-exception');}insist(okay,name+'-refused');}
 function effect(name,fn){let okay=false;try{okay=fn()===true;}catch(_){throw new Refusal(name+'-exception');}insist(okay,name+'-uncertain');record(name);}
 function guarded(fn){if(!armed||ending)return false;try{if(!clock())return false;const result=fn();return !ending&&result!==false;}catch(error){return finish(error instanceof Refusal?error.code:'owner-exception',true);}}
 function rendererWrite(packet,name){effect(name,()=>io.writeRenderer(packet));}
 function writeKey(packet){
  insist(Buffer.isBuffer(packet)&&packet.length===8&&packet.subarray(0,4).toString()==='AGW1','input-frame');
  if(phase==='awaiting-entry-departure')return true; // Locally revoked; Go suspension follows the real entry ACK.
  insist(['active1','awaiting-renderer1','awaiting-renderer2','active2'].includes(phase),'input-before-owner');
  if(phase==='awaiting-renderer1'||phase==='awaiting-renderer2'){insist(pending.length<24,'native-early-input-budget');pending.push(Buffer.from(packet));return true;}
  insist(++forwarded<=300,'native-input-budget');return io.writeRenderer(packet)===true;
 }
 function flushKeys(){const waiting=pending;pending=[];for(const packet of waiting)insist(writeKey(packet),'native-input-backpressure');}
 function activated(epoch){
  if(epoch===1){insist(phase==='awaiting-input1','initial-activation-order');move('awaiting-renderer1',10000);rendererWrite(Buffer.from('A'),'activate-initial');}
  else{insist(epoch===2&&phase==='awaiting-input2'&&proofSequence===2,'return-activation-order');move('awaiting-renderer2',2000);const packet=Buffer.alloc(8);packet.write('AGV1');packet.writeUInt32BE(2,4);rendererWrite(packet,'resume-retained');}
 }
 if(armed){try{scope=io.scopeFactory(packet=>{effect('input-owner-command',()=>io.sendInputCommand(packet));return true;},activated,writeKey);insist(scope&&['grant','suspend','ready','suspension','input','state'].every(name=>typeof scope[name]==='function'),'scope-interface');}catch(_){phase='unarmed';reason='unarmed-scope';}}
 const available=()=>armed&&!!scope&&phase!=='unarmed';
 function invoke(fn){return available()?guarded(fn):false;}
 function rendererReceipt(receipt){verified('verifyRendererReceipt',receipt);}
 function hostReceipt(receipt){verified('verifyHostReceipt',receipt);}
 function proof(envelope,kind,verifier){
  insist(exact(envelope,{kind,trialId:config.trialId,excursionId,appId,document},['renderer','ui','sequence','observedAtMonoMs','receipt']),'proof-shape');
  insist(sameIdentity(envelope.renderer,config.renderer)&&sameIdentity(envelope.ui,config.ui),'proof-process-binding');
  insist(envelope.sequence===proofSequence+1&&integer(envelope.observedAtMonoMs,0,lastNow)&&envelope.observedAtMonoMs>=intentAt&&envelope.observedAtMonoMs<config.deadlineMonoMs&&(proofAt===null||envelope.observedAtMonoMs>=proofAt),'proof-freshness');
  verified(verifier,envelope);proofSequence=envelope.sequence;proofAt=envelope.observedAtMonoMs;
 }
 const owner={
  prepared(event,receipt){return invoke(()=>{insist(phase==='waiting-prepared','prepared-order');rendererReceipt(receipt);
   insist(exact(event,{event:'shell-prepared',pid:config.renderer.pid,uid:65534,servicePid:config.control.pid,nativeAppRegistration:false,ownerDispatchFence:true}),'prepared-event');move('prepared',15000);});},
  start(receipt){return invoke(()=>{insist(phase==='prepared','start-order');verified('verifyInitial',receipt);move('awaiting-input1',15000);scope.grant(1);});},
  inputReady(event,receipt){return invoke(()=>{hostReceipt(receipt);insist(exact(event,{event:'web-host-event',kind:'ready',retained:true},['epoch','document'])&&typeof event.document==='string'&&/^[a-f0-9]{32}$/.test(event.document),'input-ready-shape');
   insist(phase==='awaiting-input1'&&event.epoch===1||phase==='awaiting-input2'&&event.epoch===2&&event.document===document,'input-ready-order');
   if(event.epoch===1)document=event.document;insist(scope.ready(event)===true,'input-ready-scope');});},
  inputSuspended(event,receipt){return invoke(()=>{hostReceipt(receipt);insist(exact(event,{event:'web-host-suspended',retained:true},['epoch','document','reason'])&&integer(event.epoch,1,2)&&typeof event.document==='string'&&/^[a-f0-9]{32}$/.test(event.document)&&['owner','hidden','yield','pagehide'].includes(event.reason),'input-suspension-shape');
   const currentEpoch=scope.state().epoch,changed=scope.suspension(event);
   if(changed===false&&event.epoch<currentEpoch){record('stale-input-suspension');return;}
   insist(event.epoch===1&&event.document===document&&(phase==='awaiting-entry-departure'&&event.reason==='hidden'||['departing','awaiting-hidden','hidden','app-visible'].includes(phase)&&['owner','hidden'].includes(event.reason)),'input-unexpected-revocation');record('input-suspended');});},
  input(packet,receipt){return invoke(()=>{hostReceipt(receipt);scope.input(packet);});},
  rendererEvent(event,receipt){return invoke(()=>{
   rendererReceipt(receipt);insist(event&&typeof event.event==='string','renderer-event-shape');
   if(event.event==='shell-ready'){
    insist(phase==='awaiting-renderer1'&&exact(event,{event:'shell-ready',width:1920,height:1080,inputAdapter:'temporary-web-sdk',appActionsEnabled:true}),'renderer-ready-order');move('active1');flushKeys();return;
   }
   if(event.event==='shell-transition-intent'){
    insist(phase==='active1'&&exact(event,{event:'shell-transition-intent',transition:1,epoch:1,nativeFocusGranted:false,ownerDispatchFence:true},['target','atMs'])&&config.allowedApps.includes(event.target)&&integer(event.atMs,0,LIMIT_MS),'app-intent-order');
    appId=event.target;excursionId=config.trialId+':1';intentAt=lastNow;pending=[];move('awaiting-entry-departure',1000);effect('entry-suspend-queued',()=>io.entrySuspendForApp(binding()));return;
   }
   if(event.event==='shell-command-result'){
    insist(phase==='departing'&&!commandAccepted&&exact(event,{event:'shell-command-result',kind:1},['status','reason'])&&integer(event.status,0,4)&&integer(event.reason,0,4),'app-result-order');
    verified('verifyCommandResult',receipt);insist(event.status===0&&event.reason===0,event.status===4?'app-command-uncertain':'app-command-not-requested');commandAccepted=true;move('awaiting-hidden',2000);return;
   }
   if(event.event==='shell-hidden'){
    insist(phase==='awaiting-hidden'&&commandAccepted&&exact(event,{event:'shell-hidden',pid:config.renderer.pid,contextGeneration:1},['textureUploads','selection'])&&integer(event.textureUploads,1,4096)&&integer(event.selection,0,10),'native-hide-order');
    hidden={textureUploads:event.textureUploads,selection:event.selection};if(appSeen)move('app-visible');else move('hidden',8000);return;
   }
   if(event.event==='shell-returned'){
    insist(phase==='awaiting-renderer2'&&hidden&&exact(event,{event:'shell-returned',pid:config.renderer.pid,contextGeneration:1,rendererPrepareCount:1,textureUploads:hidden.textureUploads,selection:hidden.selection,hiddenFrames:0},['hiddenSteps','firstFrameAfterSdkMs'])&&integer(event.hiddenSteps,0,100000)&&integer(event.firstFrameAfterSdkMs,0,2000),'native-return-retention');
    completed=true;move('active2');flushKeys();return;
   }
   if(event.event==='shell-ended'){
    insist(completed&&phase==='active2'&&hidden&&exact(event,{event:'shell-ended',ok:true,commandResults:1,retainedReturns:1,textureUploads:hidden.textureUploads},['keys','frames','durationMs','cpuUsageMs','peakRssKiB'])&&integer(event.keys,0,forwarded)&&integer(event.frames,1,10000)&&integer(event.durationMs,0,config.deadlineMonoMs-config.startedMonoMs+600)&&integer(event.cpuUsageMs,0,5000)&&integer(event.peakRssKiB,1,98304),'renderer-ended-evidence');return finish('native-ended',false);
   }
   throw new Refusal('renderer-event-unsupported');
  });},
  entryDeparted(receipt){return invoke(()=>{
   insist(phase==='awaiting-entry-departure','entry-departure-order');verified('verifyEntryDeparture',receipt);
   // The real entry has already revoked its producer and armed its native
   // observer. Only now suspend Go and release the C worker's dispatch fence.
   move('departing',2500);scope.suspend();const packet=Buffer.alloc(8);packet.write('AGD1');packet.writeUInt32BE(1,4);rendererWrite(packet,'dispatch-authorized');
  });},
  appObserved(envelope){return invoke(()=>{insist(!appSeen&&['departing','awaiting-hidden','hidden'].includes(phase),'app-observation-order');proof(envelope,'app-observed','verifyAppObserved');appSeen=true;if(phase==='hidden')move('app-visible');else record('app-observation-buffered');});},
  launcherReturned(envelope){return invoke(()=>{insist(phase==='app-visible','launcher-return-order');proof(envelope,'launcher-return','verifyLauncherReturn');move('awaiting-input2',15000);scope.grant(2);effect('entry-resume-hint',()=>io.entryResumeHint(binding()));});},
  entryFailed(){return available()&&!ending?finish('entry-transport-failed',true):false;},
  runtimeFailed(){return available()&&!ending?finish('runtime-failed',true):false;},
  check(){return available()&&!ending?guarded(()=>true):false;},
  stop(){return available()&&!ending?finish('owner-stop',false):false;},
  challenge(){return binding();},
  snapshot(){return{armed:available(),phase,reason,failed,ending,completedExcursion:completed,cleanupRequested:cleanupSent,cleanupDeliveryFailed,
   document,appId,excursionId,proofSequence,appObserved:appSeen,forwardedKeys:forwarded,pendingKeys:pending.length,deadlineMonoMs:config.deadlineMonoMs,phaseDeadlineMonoMs:phaseDeadline,
   hidden:hidden&&{...hidden},events:events.map(event=>({...event}))};}
 };
 return owner;
}
module.exports={LIMIT_MS,create};
