// Pure offline decoder. This module never opens or writes to a transport.
// Exact-firmware evidence: build/platform-research/wire-static-20261108/.
const LIMITS = Object.freeze({framePayloadBytes:65536, bufferedBytes:65548,
  totalBytes:1048576, frames:64});
const PROFILE = Object.freeze({id:'50A6Q-Q0721-kmq-r2tcp-framing-v1',
  transport:'kmq-r2tcp', authority:'native-transport-framing-only',
  embeddedHostAuthority:false, focusOwnership:false, causalExit:false,
  runtimeValidated:false});
const PREFIX = [0x4c,0x10,0,0,0,0,0,0];
const u16 = (b,p) => b[p]*256+b[p+1];
const u32 = (b,p) => b[p]*16777216+b[p+1]*65536+b[p+2]*256+b[p+3];
const freeze = value => {
  if(value && typeof value==='object') {
    for(const child of Object.values(value)) freeze(child);
    Object.freeze(value);
  }
  return value;
};
function bounded(value,fallback,min,max,name) {
  if(value===undefined) return fallback;
  if(!Number.isSafeInteger(value)||value<min||value>max) throw new RangeError('Invalid '+name);
  return value;
}
function transmission(b,p) {
  const service=u16(b,p+8);
  return {originPeer:[u16(b,p),u16(b,p+2)],targetPeer:[u16(b,p+4),u16(b,p+6)],
    serviceId:service>=32768?service-65536:service,messageType:b[p+10],
    reservedByte:b[p+11],originUniqueId:u32(b,p+12),targetUniqueId:u32(b,p+16)};
}
function legacyHeader(b,p,length) {
  // Only the reviewed serialized KMQ header variants are recognized. Unknown
  // bodies remain opaque; this is not an arbitrary RPC payload decoder.
  if(length<28 || ![0,2,3].includes(b[p])) return null;
  const headerBytes=b[p+1]*4;
  if(headerBytes<28 || headerBytes>length) return null;
  if(u32(b,p+12)!==length-headerBytes || u32(b,p+16)!==length-headerBytes) return null;
  return {headerBytes,protocolTypeRaw:b[p],word4Raw:u32(b,p+4),
    rpcMessageIdRaw:u32(b,p+8),word12Raw:u32(b,p+12),word16Raw:u32(b,p+16),
    word20Raw:u32(b,p+20),word24Raw:u32(b,p+24),opaqueBodyBytes:length-headerBytes};
}
function envelope(b,payloadLength) {
  // R2 event0x41, operation16 is the exact reviewed message-delivery path.
  // Other event forms have no established nested schema here.
  const start=12;
  if(payloadLength<14 || b[start]!==0x41 || u16(b,start+3)!==16) return {event:null};
  const mask=u16(b,start+5), declaredBodyBytes=u16(b,start+12);
  if(declaredBodyBytes!==payloadLength-14) return {error:'INVALID_EVENT_LENGTH'};
  if((mask&4)===0) return {error:'MISSING_TRANSMISSION_ID'};
  const event={typeRaw:b[start],declaredPartCount:u16(b,start+1),operationRaw:16,
    featureMaskRaw:mask,sequenceRaw:u32(b,start+7),headerBytesRaw:b[start+11],
    declaredBodyBytes,features:[],transmission:null};
  let position=start+14;
  const end=start+payloadLength;
  for(let bit=0;bit<16;bit++) {
    const flag=2**bit;
    if((mask&flag)===0) continue;
    if(position+2>end) return {error:'TRUNCATED_FEATURE'};
    const length=u16(b,position);
    position+=2;
    if(length>end-position) return {error:'TRUNCATED_FEATURE'};
    const feature={bit,byteLength:length,body:'opaque'};
    if(flag===4) {
      if(length!==20) return {error:'INVALID_TRANSMISSION_ID'};
      event.transmission=transmission(b,position);
    }
    if(flag===0x8000) feature.kmqHeader=legacyHeader(b,position,length);
    event.features.push(feature);
    position+=length;
  }
  if(position!==end) return {error:'UNEXPECTED_FEATURE_BYTES'};
  return {event};
}

/**
 * Decode an already captured, ordered, reassembled byte stream that starts at a
 * known frame boundary. Never scan for magic or infer TCP order from packets.
 * Records contain numeric transport metadata and lengths, never body bytes or
 * strings. They establish no registration, focus, input or exit authority.
 */
function createKmqFrameDecoder({boundary,maxFrames,maxTotalBytes,maxBufferedBytes}={}) {
  if(boundary!=='frame-start') throw new TypeError('Explicit known frame-start boundary required');
  const frameBudget=bounded(maxFrames,16,1,LIMITS.frames,'frame budget');
  const byteBudget=bounded(maxTotalBytes,LIMITS.totalBytes,12,LIMITS.totalBytes,'total byte budget');
  const bufferBudget=bounded(maxBufferedBytes,LIMITS.bufferedBytes,12,LIMITS.bufferedBytes,'buffer budget');
  let buffer=new Uint8Array(12),used=0,target=12,headerRead=false;
  let received=0,streamOffset=0,frameCount=0,failure=null,closed=false;
  const empty=Object.freeze([]);
  const closedResult=freeze({ok:true,status:'closed',profile:PROFILE.id,frames:[]});
  function fail(code) {
    if(!failure) {
      failure=freeze({ok:false,status:'failed',profile:PROFILE.id,
        error:{code,message:'Offline KMQ stream unavailable or invalid'},frames:[]});
      // Drop partial captured data when validation fails.
      buffer=new Uint8Array(0);used=0;
    }
    return failure;
  }
  return Object.freeze({profile:PROFILE,
    push(chunk) {
      if(failure) return failure;
      if(closed) return fail('CLOSED');
      if(!(chunk instanceof Uint8Array)) return fail('INVALID_CHUNK');
      if(chunk.byteLength>byteBudget-received) return fail('TOTAL_BYTE_BUDGET_EXCEEDED');
      received+=chunk.byteLength;
      let offset=0;
      const frames=[];
      while(offset<chunk.byteLength) {
        if(used===0 && frameCount>=frameBudget) return fail('FRAME_BUDGET_EXCEEDED');
        const count=Math.min(target-used,chunk.byteLength-offset);
        buffer.set(chunk.subarray(offset,offset+count),used);
        used+=count;offset+=count;
        if(!headerRead && used===12) {
          // The encoder writes all eight canonical prefix bytes. Its decoder
          // checks only the first two; this narrow profile deliberately rejects
          // unknown reserved-byte variants instead of interpreting them.
          if(!PREFIX.every((value,index)=>buffer[index]===value)) return fail('INVALID_PREFIX');
          const payloadLength=u32(buffer,8);
          if(payloadLength>LIMITS.framePayloadBytes) return fail('FRAME_TOO_LARGE');
          target=12+payloadLength;
          if(target>bufferBudget) return fail('BUFFER_BUDGET_EXCEEDED');
          if(buffer.byteLength<target) {
            const next=new Uint8Array(target);
            next.set(buffer.subarray(0,used));buffer=next;
          }
          headerRead=true;
        }
        if(headerRead && used===target) {
          const nested=envelope(buffer,target-12);
          if(nested.error) return fail(nested.error);
          frames.push(freeze({index:frameCount,streamOffset,profile:PROFILE.id,
            transport:PROFILE.transport,authority:PROFILE.authority,
            embeddedHostAuthority:false,focusOwnership:false,causalExit:false,
            payloadLength:target-12,body:{status:'opaque',byteLength:target-12},event:nested.event}));
          frameCount++;streamOffset+=target;used=0;target=12;headerRead=false;
        }
      }
      return freeze({ok:true,status:'open',profile:PROFILE.id,frames});
    },
    finish() {
      if(failure) return failure;
      if(closed) return closedResult;
      if(used!==0) return fail('TRUNCATED_EOF');
      closed=true;buffer=new Uint8Array(0);
      return closedResult;
    },
    get state() {
      return freeze({status:failure?'failed':closed?'closed':'open',receivedBytes:received,
        completedFrames:frameCount,pendingBytes:used,streamOffset,
        framesRemaining:Math.max(0,frameBudget-frameCount),frames:empty});
    },
  });
}

module.exports=Object.freeze({LIMITS,PROFILE,createKmqFrameDecoder});
