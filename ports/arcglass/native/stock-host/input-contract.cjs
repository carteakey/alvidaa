'use strict';
// Completion evidence for the finite navigation-only resident C profile and
// embedded Go transport. This never grants focus, launches anything or accepts
// physical presentation from software callbacks.
const MALI_BANNER='\n[Novatek][Mali-G52][libmali.so] r47p0-01eac0 Winsys: fbdev,wayland,gbm, Rev: git_293b8d41,2026-05-25, lowmem\n';
function check(value,message){if(!value)throw Error(message);}
function exact(value,fixed,variables=[]){
 return !!value&&typeof value==='object'&&!Array.isArray(value)&&Object.keys(value).length===Object.keys(fixed).length+variables.length&&
  Object.keys(value).every(key=>Object.hasOwn(fixed,key)||variables.includes(key))&&
  Object.keys(fixed).every(key=>Object.hasOwn(value,key)&&value[key]===fixed[key])&&variables.every(key=>Object.hasOwn(value,key));
}
function number(value,key,low,high){return Number.isSafeInteger(value[key])&&value[key]>=low&&value[key]<=high;}
function identity(value,exe){return !!value&&number(value,'pid',2,2147483647)&&typeof value.start==='string'&&/^[1-9][0-9]{0,19}$/.test(value.start)&&value.exe===exe;}
const HTTP_METHODS=['GET','HEAD','POST','OPTIONS','PUT','PATCH','DELETE','CONNECT','TRACE','OTHER'];
const CONTENT_TYPES=['application/json','application/json; charset=utf-8','text/plain','application/octet-stream','application/x-www-form-urlencoded','multipart/form-data','other'];
const CLIENT_REASONS=["idle","disabled","configuration-refused","stopped","clock-reversal","expired","local-revoked",
 "response-refused","bootstrap-refused","epoch-refused","http-refused","response-json","network-error","request-timeout",
 "request-aborted","request-failed","queue-budget","request-budget","grant-stale","system-key","duplicate-down","key-budget",
 "owner-changed","clock-invalid","lifecycle-unavailable","document-hidden","deactivated","route-hidden","route-unavailable",
 "pagehide","destroyed","suspended","app-departure","home-departure","stock-home-departure","stock-key","stock-focus",
 "resume-focus-refused","stock-route","stock-sidebar","stock-dialog","stock-number","stock-edit","stock-homeKeyHandler",
 "stock-inputKeyHandler","stock-changeHomeFocusArea","stock-delegate-error","style-contract-unavailable","stock-style-changed",
 "unexpected-return-epoch","explicit-stop","other","eligibility-inactive","eligibility-stock-latched","eligibility-shape",
 "eligibility-route","eligibility-native-input","eligibility-main-area","eligibility-sidebar","eligibility-dialog",
 "eligibility-number","eligibility-edit","eligibility-no-focus-vue","eligibility-focus-outside-main",
 "eligibility-no-focus-element","eligibility-detached-focus","eligibility-read-error"];
function validateClientDiagnostic(event){
 check(exact(event,{event:'web-host-client'},['phase','reason','status','readyState','responseType','responseSize','epoch','active','eligible','requests','queued','seq']),'Input client diagnostic shape refused');
 check(['bootstrap','event','lifecycle'].includes(event.phase)&&CLIENT_REASONS.includes(event.reason)&&
  Number.isSafeInteger(event.status)&&(event.status===-1||event.status===0||event.status>=100&&event.status<=599)&&
  number(event,'readyState',-1,4)&&number(event,'epoch',0,2)&&typeof event.active==='boolean'&&typeof event.eligible==='boolean'&&
  number(event,'requests',0,181)&&number(event,'queued',0,16)&&number(event,'seq',0,180),'Input client diagnostic category refused');
 check(event.responseType==='none'&&event.responseSize==='none'||event.responseType==='string'&&['empty','within-limit','over-limit'].includes(event.responseSize)||
  ['other','unreadable'].includes(event.responseType)&&event.responseSize==='unavailable','Input client response category refused');
 return true;
}
function validateTransport(event){
 check(exact(event,{event:'web-host-transport'},['method','originKind','contentType','requestedMethod','requestedHeaders','reason'])&&Object.values(event).every(value=>typeof value==='string'),'Input transport metadata shape refused');
 check(HTTP_METHODS.includes(event.method)&&['missing','null','file-canonical','file','other'].includes(event.originKind)&&CONTENT_TYPES.includes(event.contentType)&&[...HTTP_METHODS,'missing'].includes(event.requestedMethod)&&['request','origin-refused','method-refused','preflight-refused','content-type-refused'].includes(event.reason),'Input transport metadata category refused');
 const headers=event.requestedHeaders;
 if(headers!=='missing'&&headers!=='invalid'){
  const names=headers.split(',');
  check(headers.length>0&&headers.length<=128&&names.every(name=>/^[a-z0-9!#$%&'*+\-.^_`|~]+$/.test(name))&&new Set(names).size===names.length&&names.slice().sort().join(',')===headers,'Input transport header names refused');
 }
 return true;
}
function validateOwnerState(event){
 check(exact(event,{event:'web-host-owner-state'},['requests','diagnosticRequests','diagnosticEvents','diagnosticHTTP','bootstrapHTTP','sequence','documentReady','visible','revoked','ownerSuspended','epoch','documents']),'Input owner state shape refused');
 check(number(event,'requests',0,600)&&number(event,'diagnosticRequests',0,9)&&number(event,'diagnosticEvents',0,4)&&
  number(event,'sequence',0,600)&&number(event,'epoch',0,2)&&number(event,'documents',0,1)&&
  ['documentReady','visible','revoked','ownerSuspended'].every(key=>typeof event[key]==='boolean'),'Input owner state category refused');
 check(Array.isArray(event.diagnosticHTTP)&&event.diagnosticHTTP.length<=9,'Input diagnostic HTTP trace budget refused');
 let previous=-1;
 for(const row of event.diagnosticHTTP){
  check(exact(row,{},['method','status','receivedMs'])&&HTTP_METHODS.includes(row.method)&&
   number(row,'status',200,599)&&number(row,'receivedMs',0,59999)&&row.receivedMs>=previous,'Input diagnostic HTTP trace refused');
  previous=row.receivedMs;
 }
 check(Array.isArray(event.bootstrapHTTP)&&event.bootstrapHTTP.length<=4,'Input bootstrap HTTP trace budget refused');
 previous=-1;
 for(const row of event.bootstrapHTTP){
  check(exact(row,{},['method','status','receivedMs','handlerReturnedMs','writeFailed'])&&HTTP_METHODS.includes(row.method)&&
   number(row,'status',200,599)&&number(row,'receivedMs',0,59999)&&number(row,'handlerReturnedMs',row.receivedMs,59999)&&
   row.handlerReturnedMs>=previous&&typeof row.writeFailed==='boolean','Input bootstrap HTTP trace refused');
  previous=row.handlerReturnedMs;
 }
 return true;
}
// Metadata never substitutes for entry/listening/readiness or grants authority.
// Preserve every original lifecycle row; filter only a strict diagnostic row.
function hostLifecycle(events){
 check(Array.isArray(events)&&events.length<=16,'Input host event budget refused');const rows=[];let count=0,clients=0,ownerStates=0,prepared=null;
 for(const event of events){
  if(event&&event.event==='web-host-transport'){
   validateTransport(event);check(++count<=4&&rows.length>=2&&rows[rows.length-1].event!=='web-host-ended','Input transport metadata scope or count refused');
  }else if(event&&event.event==='web-host-client'){
   validateClientDiagnostic(event);check(++clients<=4&&rows.length>=2&&rows[rows.length-1].event!=='web-host-ended','Input client diagnostic scope or count refused');
  }else if(event&&event.event==='web-host-owner-state'){
   validateOwnerState(event);check(++ownerStates<=1&&exact(rows[0],{event:'web-host-entry-verified',policy:'nobody-zero-cap-v1',noNewPrivs:1})&&
    exact(rows[1],{event:'web-host-listening',port:18772})&&rows[rows.length-1].event!=='web-host-ended','Input owner state scope or count refused');
  }else if(event&&event.event==='web-host-document-ready'){
   check(prepared===null&&rows.length===2&&exact(event,{event:'web-host-document-ready'},['document'])&&typeof event.document==='string'&&/^[a-f0-9]{32}$/.test(event.document),'Input document preparation scope or shape refused');prepared=event.document;
  }else{if(prepared&&event?.event==='web-host-event')check(event.document===prepared,'Input ready document differs from preparation');rows.push(event);}
 }
 return rows;
}
function validateNative(report,d){
 check(d&&Array.isArray(d.argv)&&typeof d.argv[0]==='string'&&d.textureCount===13&&number(d,'textureBytes',1,32*1024*1024),'Native descriptor validation identity');
 check(report&&report.code===0&&report.signal===null&&report.timedOut===false&&report.error===null&&report.allGone===true,'Native process completion failed');
 check(report.stderr===''||report.stderr===MALI_BANNER,'Unexpected native diagnostics');
 check(identity(report.worker,d.argv[0])&&identity(report.supervisor,d.argv[0])&&report.worker.pid!==report.supervisor.pid&&report.workerObservedUnprivileged===true,'Native live worker/supervisor identity missing');
 const rows=report.events;
 check(Array.isArray(rows)&&rows.length>=9&&rows.length<=309,'Native event count refused');
 const [entry,loaded,egl,ready]=rows,tail=rows.slice(-5),keys=rows.slice(4,-5);
 const [ended,unmapped,presentation,clean,usage]=tail,profile='home-visual-preview';
 check(exact(entry,{event:'home-process-entry-verified',policy:'nobody-zero-cap-v1',result:'accepted'}),'Native unprivileged entry malformed');
 check(exact(loaded,{event:'home-assets-loaded',uid:65534,gid:65534,noNewPrivs:1,textureCount:d.textureCount,textureBytes:d.textureBytes}),'Native assets differ');
 check(exact(egl,{event:'egl-ready',uid:65534,contextGeneration:1,clock:'CLOCK_MONOTONIC'},['major','minor','workerPid','readyAtMs'])&&
  number(egl,'major',1,9)&&number(egl,'minor',0,9)&&number(egl,'readyAtMs',0,Number.MAX_SAFE_INTEGER)&&egl.workerPid===report.worker.pid,'Native EGL evidence malformed');
 check(exact(ready,{event:'home-web-input-ready',renderer:'C-GLES2',inputAdapter:'temporary-web-sdk',nativeAppRegistration:false,width:1920,height:1080}),'Native navigation profile changed');
 check(exact(ended,{event:'home-web-input-ended',appActionsExecuted:false},['keys','frames','durationMs'])&&
  number(ended,'keys',0,300)&&number(ended,'frames',1,10000)&&number(ended,'durationMs',0,45600)&&ended.keys===keys.length,'Native navigation completion malformed');
 for(let i=0;i<keys.length;i++){
  const e=keys[i];
  check(e&&number(e,'sequence',i+1,i+1)&&[37,39,38,40,13,8].includes(e.sdk)&&number(e,'phase',1,3),'Native key sequence malformed');
  if(e.event==='home-web-input-stop-key')check(i===keys.length-1&&exact(e,{event:'home-web-input-stop-key',sdk:8,phase:1,sequence:i+1}),'Native stop key malformed');
  else check(exact(e,{event:'home-web-input-key'},['sdk','phase','area','index','intent','sequence'])&&
   number(e,'area',0,2)&&number(e,'index',0,[1,5,10][e.area])&&number(e,'intent',0,6),'Native navigation event malformed');
 }
 check(exact(unmapped,{event:'home-visual-unmapped',profile,syncAcknowledged:true,transparentPresented:true,fullscreenReleased:true,bufferReleaseObserved:false,physicalRestorationMeasured:false},['durationMs'])&&number(unmapped,'durationMs',0,1300),'Native retirement/unmap not acknowledged');
 const fields=['clockId','requested','presented','discarded','pending','flagsAll','flagsAny','refreshMinNs','refreshMaxNs','firstPresentedMs','lastPresentedMs'];
 check(exact(presentation,{event:'home-visual-presentation',profile,valid:true,physicalObservationRequired:true},fields),'Native presentation evidence malformed');
 for(const [key,lo,hi] of [['clockId',0,4294967295],['requested',1,ended.frames],['presented',0,ended.frames],['discarded',0,ended.frames],['pending',0,1],['flagsAll',0,15],['flagsAny',0,15],['refreshMinNs',0,4294967295],['refreshMaxNs',0,4294967295],['firstPresentedMs',0,Number.MAX_SAFE_INTEGER],['lastPresentedMs',0,Number.MAX_SAFE_INTEGER]])check(number(presentation,key,lo,hi),'Native presentation field refused: '+key);
 check(presentation.requested===presentation.presented+presentation.discarded+presentation.pending&&
  (presentation.flagsAll&~presentation.flagsAny)===0&&presentation.refreshMinNs<=presentation.refreshMaxNs&&presentation.firstPresentedMs<=presentation.lastPresentedMs,'Native presentation counters inconsistent');
 if(!presentation.presented)check(['flagsAll','flagsAny','refreshMinNs','refreshMaxNs','firstPresentedMs','lastPresentedMs'].every(k=>presentation[k]===0),'Unpresented frames claim metadata');
 check(exact(clean,{event:'clean-exit'}),'Native clean exit missing');
 check(exact(usage,{event:'supervisor-exit',workerPid:report.worker.pid,expiredOrLimited:false,exitCode:0,workerSignal:0},['peakRssKiB','cpuUsageMs'])&&
  number(usage,'peakRssKiB',1,98304)&&number(usage,'cpuUsageMs',0,5000),'Native supervisor resource limit failed');
 return true;
}
function validateHost(report){
 check(report&&report.error===null&&report.stderr===''&&report.allGone===true&&report.observedUnprivileged===true&&report.initialEpochOnly===true&&
  number(report,'peakRssKiB',1,32768)&&report.identity&&identity(report.identity,report.identity.exe)&&/^\/(?:tmp|var\/local)\/arcglass-native-home-[a-f0-9]{16}\/input-host$/.test(report.identity.exe),'Input host completion/security evidence failed');
 check(report.code===0&&report.signal===null||report.code===null&&report.signal==='SIGTERM','Input host process exit failed');
 const rows=hostLifecycle(report.events);
 check(Array.isArray(rows)&&rows.length>=4&&rows.length<=16,'Input host event count refused');
 check(exact(rows[0],{event:'web-host-entry-verified',policy:'nobody-zero-cap-v1',noNewPrivs:1})&&exact(rows[1],{event:'web-host-listening',port:18772}),'Input host entry/listening missing');
 const ready=rows[2],ended=rows[rows.length-1];
 check(exact(ready,{event:'web-host-event',kind:'ready',retained:true,epoch:1},['document'])&&typeof ready.document==='string'&&/^[a-f0-9]{32}$/.test(ready.document),'Input host initial owner readiness missing');
 for(const e of rows.slice(3,-1))check(exact(e,{event:'web-host-suspended',retained:true,epoch:1,document:ready.document},['reason'])&&['owner','hidden','pagehide','yield'].includes(e.reason),'Input host suspension mismatch');
 check(exact(ended,{event:'web-host-ended',retained:true,epoch:1,documents:1},['reason','keys'])&&
  ['owner-stop','expired','owner-pipe-closed'].includes(ended.reason)&&number(ended,'keys',0,300),'Input host clean owner ending missing');
 return true;
}
module.exports={MALI_BANNER,HTTP_METHODS,CONTENT_TYPES,CLIENT_REASONS,validateTransport,validateClientDiagnostic,validateOwnerState,hostLifecycle,validateNative,validateHost};
