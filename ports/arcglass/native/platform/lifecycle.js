// Pure state observation. No input injection, renderer command or automatic Home.
const {decodeKey}=require('./key-domains.js');
const LAST_SOURCE_EVIDENCE=Object.freeze({class:'exact-firmware-static',source:'apc-service lastsource dispatch',
  firmware:'V0000.09.61B.Q0721',sha256:'5042a341b4f611b2e3e7ca241f7839f7bab6821b130cdd0da899b62aa79ef413',
  sourceLabels:Object.freeze(['physical','virtualSource','ipChannel','launcher','vidaa-channels']),
  rawPayloadSchema:'unknown',numericCodes:'unknown',runtimeOrder:'unverified'});

function initialLifecycleState() {
  return {hostId:null,hostProvenance:null,hostConnected:null,sequence:0,observedMs:null,contextEpoch:0,validatedContextEpoch:null,power:'unknown',owner:'unknown',routeScope:'unknown',
    appId:null,launcherId:null,background:null,settingsActive:null,pendingTransition:'unknown',
    lastSource:null,lastExit:null,homeIntent:null,remoteObservation:null,localIntentMs:null,localTransition:null};
}
const result=(state,decision,reason)=>({state,decision,reason,commands:[]});
const mono=value=>Number.isFinite(value)&&value>=0;
const watermark=state=>Math.max(state.observedMs??0,state.homeIntent?.observedMs??0,state.localIntentMs??0);
function invalidateContext(state) {
  return {...state,contextEpoch:state.contextEpoch+1,validatedContextEpoch:null,owner:'unknown',routeScope:'unknown',
    appId:null,launcherId:null,background:null,settingsActive:null,pendingTransition:'unknown',lastSource:null,lastExit:null,homeIntent:null};
}

/**
 * Host observations must come from the same adapter instance that validated and
 * normalized them. Copying a RemoteNow payload/provenance cannot grant authority.
 * The explicit-home input branch records intent only: no ownership/focus grant.
 */
function reduceLifecycle(state,event,{adapter}={}) {
  if (!event||typeof event!=='object') return result(state,'reject','Event required');
  if(adapter?.acceptsInvalidation?.(event)) {
    if(state.hostProvenance!==null&&state.hostProvenance!==event.provenance)return result(state,'reject','Foreign adapter invalidation');
    return result({...invalidateContext(state),hostConnected:false,power:'unknown'},'hold','Host provider unavailable; fresh adapter/bootstrap required');
  }
  if (event.kind==='remotenow-observation') {
    if (!mono(event.observedMs) || typeof event.connected!=='boolean') return result(state,'reject','Invalid RemoteNow observation');
    if(state.remoteObservation!==null&&event.observedMs<state.remoteObservation.observedMs)return result(state,'reject','Stale RemoteNow observation');
    return result({...state,remoteObservation:{source:'remotenow',authoritative:false,observedMs:event.observedMs,connected:event.connected,
      state:typeof event.state==='string'?event.state:'unknown',appId:typeof event.appId==='string'?event.appId:null}},'hold','RemoteNow is observational; no typed destination or ownership inferred');
  }
  if (event.kind==='local-transition-intent') {
    if (!mono(event.observedMs) || event.observedMs<watermark(state) ||
        !['launch','source','settings','stock-home'].includes(event.transition))
      return result(state,'reject','Invalid or stale local transition intent');
    // Intent is a conservative invalidation barrier, never platform authority.
    // Invalidate before handing work to a control worker, not after its reply.
    // Even failed/uncertain dispatch needs fresh host context; never roll back
    // old exit eligibility or interpret a transport response as menu closure.
    return result({...invalidateContext(state),localIntentMs:event.observedMs,
      localTransition:{kind:event.transition,observedMs:event.observedMs}},
      'hold','Local transition invalidated old return eligibility; fresh host context required');
  }
  if (event.kind==='explicit-home') {
    if (!mono(event.observedMs)) return result(state,'reject','Monotonic input receipt required');
    if(event.observedMs<watermark(state))return result(state,'reject','Stale HOME intent');
    let key;try{key=decodeKey(event.key);}catch{return result(state,'reject','Explicit key domain required');}
    if (key.key!=='home'||key.phase!=='down') return result(state,'hold','BACK/repeat/non-Home input cannot force Home');
    return result({...state,homeIntent:{domain:key.domain,code:key.code,observedMs:event.observedMs,evidence:key.evidence}},'home-intent','Input intent only; platform foreground/input handoff remains unverified');
  }
  if (!adapter?.accepts(event)) return result(state,'reject','No validated embedded-host event provenance');
  const hostId=event.provenance.adapterId;
  if (state.hostProvenance!==null&&state.hostProvenance!==event.provenance) return result(state,'reject','Adapter instance changed; bootstrap a new unknown state');
  if(state.hostConnected===false)return result(state,'reject','Disconnected host epoch; validated adapter/bootstrap required');
  if (event.sequence<=state.sequence || event.observedMs<watermark(state)) return result(state,'reject','Stale or reordered host observation');
  if(state.localTransition!==null && event.kind==='context' &&
      event.observedMs<=state.localIntentMs)
    return result(state,'reject','Host event must be strictly after the local intent barrier');
  let next={...state,hostId,hostProvenance:event.provenance,hostConnected:true,sequence:event.sequence,observedMs:event.observedMs};
  if(event.kind==='disconnect') {
    next={...invalidateContext(next),hostConnected:false,power:'unknown'};
  } else if (event.kind==='power') {
    if(event.state!=='awake'||state.power!=='awake')next=invalidateContext(next);
    next.power=event.state;
  } else if (event.kind==='context') {
    if(state.power!=='awake')return result(next,'hold','Context cannot be revalidated before awake state');
    for(const name of ['appId','launcherId','background','settingsActive','owner','routeScope','pendingTransition'])next[name]=event[name];
    // A changed ownership context must not revive an old app-exit candidate.
    next.lastExit=null;next.homeIntent=null;next.localTransition=null;next.validatedContextEpoch=next.contextEpoch;
  } else if (event.kind==='app-status') {
    // Any intervening app-status invalidates the previous causal exit before
    // early returns. A contradictory foreground identity requires a snapshot.
    next.lastExit=null;
    if (event.appId!==state.appId || event.background!==false || state.background!==false) {
      if(event.appId===state.appId||event.background!==true)next=invalidateContext(next);
      return result(next,'hold','Background or non-current app event');
    }
    if(event.status==='stop'&&state.validatedContextEpoch===state.contextEpoch)
      next.lastExit={appId:event.appId,exitId:event.exitId,provenance:event.provenance,observedMs:event.observedMs,sequence:event.sequence};
    else if(event.status!=='stop')next=invalidateContext(next);
  } else if (event.kind==='last-source') {
    next.lastSource={...event.destination,evidence:LAST_SOURCE_EVIDENCE,provenance:event.provenance,observedMs:event.observedMs,sequence:event.sequence};
    const matching=state.lastExit?.appId===event.exitedAppId&&state.lastExit?.exitId===event.exitId&&state.appId===event.exitedAppId;
    const clear=state.validatedContextEpoch!==null&&state.validatedContextEpoch===state.contextEpoch&&state.power==='awake'&&state.background===false&&state.settingsActive===false&&state.routeScope==='app'&&state.owner==='app'&&state.pendingTransition==='none';
    next.lastExit=null; // A causal exit observation is single-use.
    if(!matching||!clear)return result(next,'hold','Exit identity/context incomplete or conflicting');
    if(event.destination.kind==='launcher'&&state.launcherId!==null&&event.destination.id===state.launcherId)
      return result(next,'launcher-destination-observed','Matching typed destination; real foreground/input handoff still unverified');
    return result(next,'media-or-unknown-destination-observed','Do not replace a physical/virtual/unknown destination with Home');
  }
  return result(next,'hold','Read-only lifecycle observation');
}

module.exports={initialLifecycleState,reduceLifecycle,LAST_SOURCE_EVIDENCE};
