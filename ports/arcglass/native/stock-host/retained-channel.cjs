'use strict';
// The supervisor calls accept() only with a receipt authenticated to its owned
// Go worker. Opaque receipt objects stay in this closure; copied JSON cannot
// satisfy the retained owner's departure/native-proof validators.
const crypto=require('node:crypto');
const exact=(v,n)=>!!v&&typeof v==='object'&&!Array.isArray(v)&&Object.keys(v).length===n.length&&n.every(k=>Object.hasOwn(v,k));
const same=(a,b)=>a&&b&&a.pid===b.pid&&a.start===b.start&&a.exe===b.exe;
const nonce=v=>typeof v==='string'&&/^[a-f0-9]{32}$/.test(v);
const apps=['2568','sidee_nuvio_linux','3','351','1','2256'];
function encode(command){
 const raw=Buffer.from(JSON.stringify(command));if(raw.length>512)throw Error('Entry command size refused');
 const header=Buffer.alloc(12);header.write('AGE1');header.writeUInt32BE(raw.length,4);header.writeUInt32BE(command.sequence,8);return Buffer.concat([header,raw]);
}
function create(config,io){
 const identity=v=>v&&Number.isSafeInteger(v.pid)&&v.pid>1&&typeof v.start==='string'&&/^[1-9][0-9]{0,19}$/.test(v.start)&&typeof v.exe==='string'&&v.exe.startsWith('/')&&v.exe.length<=256;
 const armed=config&&config.enabled===true&&typeof config.trialId==='string'&&/^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/.test(config.trialId)&&
  ['renderer','ui','control','host'].every(n=>identity(config[n]))&&new Set(['renderer','ui','control','host'].map(n=>config[n].pid)).size===4&&
  Array.isArray(config.allowedApps)&&config.allowedApps.length>0&&config.allowedApps.every(n=>apps.includes(n))&&
  io&&['now','sendOwnerPacket','verifyHostReceipt','getOwner'].every(n=>typeof io[n]==='function');
 if(armed)config={...config,allowedApps:config.allowedApps.slice(),...Object.fromEntries(['renderer','ui','control','host'].map(n=>[n,{...config[n]}]))};
 let stopped=!armed,sequence=0,departure=null,departureAck=false,proofs=0,nativeDeparture=0,document=null;
 const receipts=new WeakMap();
 function owner(){return io.getOwner();}
 function fail(){if(stopped)return false;stopped=true;const o=owner();if(o&&typeof o.entryFailed==='function')o.entryFailed();return false;}
 function validBinding(b){return b&&b.trialId===config.trialId&&b.excursionId===config.trialId+':1'&&nonce(b.document)&&config.allowedApps.includes(b.appId)&&
  ['renderer','ui','control','host'].every(n=>same(b[n],config[n]))&&(!document||b.document===document)&&Number.isSafeInteger(b.deadlineMonoMs)&&io.now()<b.deadlineMonoMs;}
 function queue(kind,b){
  if(stopped||!validBinding(b)||sequence!==(kind==='suspend'?0:1)||kind==='resume'&&(!departureAck||proofs!==2))return false;
  const command={sequence:++sequence,kind,trialId:b.trialId,document:b.document,excursionId:b.excursionId,appId:b.appId,nonce:crypto.randomBytes(16).toString('hex')};
  document=b.document;if(kind==='suspend')departure=command;
  try{if(io.sendOwnerPacket(encode(command))!==true)return fail();}catch(_){return fail();}return true;
 }
 function trusted(receipt){try{return io.verifyHostReceipt(receipt)===true;}catch(_){return false;}}
 function authenticated(event,kind,b){
  if(stopped||!b||!departure||!validBinding(b))return false;
  const p=receipts.get(event.receipt||event);return !!p&&p.kind===kind&&p.document===b.document&&p.appId===b.appId&&p.excursionId===b.excursionId&&p.trialId===b.trialId;
 }
 function accept(e,hostReceipt){
  if(stopped||!trusted(hostReceipt)||!e||typeof e.event!=='string')return fail();
  if(e.event==='web-entry-stopped')return fail();
  if(e.event==='web-entry-ready'){
   if(!exact(e,['event','document'])||!nonce(e.document)||document&&document!==e.document)return fail();document=e.document;return true;
  }
  const o=owner();if(!o||!departure)return fail();const b=o.challenge();if(!validBinding(b))return fail();
  if(e.event==='web-entry-departed'){
   if(!exact(e,['event','document','commandSequence','nonce','appId','trialId','excursionId'])||departureAck||e.commandSequence!==1||e.nonce!==departure.nonce||
    ['document','appId','trialId','excursionId'].some(k=>e[k]!==departure[k]))return fail();
   departureAck=true;const receipt=Object.freeze({});receipts.set(receipt,{...e,kind:'departure'});return o.entryDeparted(receipt);
  }
  if(e.event!=='web-entry-proof'||!exact(e,['event','nonce','proof'])||e.nonce!==departure.nonce||!departureAck)return fail();
  const p=e.proof;
  if(!exact(p,['schema','kind','trialId','document','excursionId','appId','sequence','elapsedMs','nativeSequence','nativeChannel','nativeType','nativeStatus','departureSequence','homeIntentSequence','sourceType','sourceId','focusArea'])||
   p.schema!==1||p.sequence!==proofs+1||!Number.isSafeInteger(p.elapsedMs)||p.elapsedMs<0||p.elapsedMs>=60000||
   ['trialId','document','excursionId','appId'].some(k=>p[k]!==departure[k])||
   !Number.isSafeInteger(p.nativeSequence)||p.nativeSequence<1||p.nativeSequence>128||!Number.isSafeInteger(p.departureSequence)||p.departureSequence<1||p.departureSequence>128)return fail();
  if(proofs===0){
   if(p.kind!=='app-observed'||!['apm','browser','nativeAPP'].includes(p.nativeChannel)||p.nativeType!=='AppStatus'||!['started','resumed'].includes(p.nativeStatus)||
    p.nativeSequence!==p.departureSequence||p.homeIntentSequence!==0||p.sourceType!==''||p.sourceId!==''||p.focusArea!=='')return fail();nativeDeparture=p.departureSequence;
  }else if(proofs!==1||p.kind!=='launcher-return'||p.nativeChannel!=='apm'||p.nativeType!=='lastsource'||p.nativeStatus!=='launcher'||
   p.nativeSequence!==p.homeIntentSequence||!Number.isSafeInteger(p.homeIntentSequence)||p.homeIntentSequence<=p.departureSequence||p.departureSequence!==nativeDeparture||p.sourceType!=='launcher'||p.sourceId!=='206'||p.focusArea!=='MAIN_CONTENT')return fail();
  proofs++;const receipt=Object.freeze({});receipts.set(receipt,Object.freeze({...p}));
  const envelope={kind:p.kind,trialId:b.trialId,excursionId:b.excursionId,appId:b.appId,document:b.document,renderer:{...b.renderer},ui:{...b.ui},sequence:p.sequence,observedAtMonoMs:io.now(),receipt};
  return p.kind==='app-observed'?o.appObserved(envelope):o.launcherReturned(envelope);
 }
 return {suspend:b=>queue('suspend',b),resume:b=>queue('resume',b),accept,
  verifyDeparture:(receipt,b)=>authenticated(receipt,'departure',b),verifyApp:(envelope,b)=>authenticated(envelope,'app-observed',b),verifyReturn:(envelope,b)=>authenticated(envelope,'launcher-return',b),
  stop(){stopped=true;},snapshot:()=>({armed:!!armed,stopped,commands:sequence,departureAcknowledged:departureAck,proofs})};
}
module.exports={create,encode};
