'use strict';
// Exact retained wire scope shared by the B runtime. Kept byte-for-byte with
// the physically exercised prototype scope; cross-contract tests pin parity.
function retainedInputScope(sendCommand,activate,writeInput){
 let epoch=0,suspended=false,blocked=false,readyEpoch=0,buffer=Buffer.alloc(0),bytes=0,pending=[],initialDocument=null,currentDocument=null;
 const packet=(opcode,e)=>{const b=Buffer.alloc(12);b.write('AGI1');b[4]=opcode;b.writeUInt32BE(e,8);if(!sendCommand(b))throw Error('Retained SDK command backpressure');};
 return {
  grant(next){if(!(next===1&&epoch===0||next===2&&epoch===1&&suspended))throw Error('Retained SDK grant order');epoch=next;suspended=false;blocked=false;pending=[];packet(1,epoch);},
  suspend(){if(epoch!==1||suspended||readyEpoch!==1)throw Error('Retained SDK suspend order');suspended=true;pending=[];packet(2,epoch);},
  ready(e){
   if(Number.isInteger(e.epoch)&&e.epoch<epoch||e.epoch===epoch&&(suspended||blocked))return false;
   if(e.epoch!==epoch||epoch===0||readyEpoch===epoch||typeof e.document!=='string'||!/^[a-f0-9]{32}$/.test(e.document))throw Error('Retained SDK readiness scope');
   readyEpoch=epoch;currentDocument=e.document;if(epoch===1)initialDocument=e.document;
   activate(epoch);for(const b of pending)if(!writeInput(b))throw Error('Retained SDK input backpressure');pending=[];return true;
  },
  suspension(e){
   if(!Number.isInteger(e.epoch)||e.epoch<0||e.epoch>2||!['owner','hidden','pagehide','yield'].includes(e.reason)||typeof e.document!=='string'||!(/^[a-f0-9]{32}$/.test(e.document)||e.epoch===0&&e.document===''))throw Error('Retained SDK suspension identity');
   if(e.epoch<epoch||e.epoch===0)return false;
   // A replacement may initialize while the old epoch is owner-suspended.
   // No document has input authority there, including the replacement.
   if(e.epoch===epoch&&suspended)return false;
   if(e.epoch!==epoch||currentDocument&&e.document!==currentDocument||e.reason==='owner'&&!suspended)throw Error('Retained SDK suspension scope');
   blocked=true;pending=[];return true;
  },
  input(chunk){
   bytes+=chunk.length;if(bytes>3612)throw Error('Retained SDK input budget');buffer=Buffer.concat([buffer,chunk]);
   while(buffer.length>=12){
    const b=buffer.subarray(0,12);buffer=buffer.subarray(12);
    const e=b.readUInt32BE(4),key=b.readUInt16LE(8),phase=b[10];
    if(b.subarray(0,4).toString()!=='AGW2'||b[11]!==0||e>epoch||!(key===0&&phase===0||[37,39,38,40,13,8].includes(key)&&phase>=1&&phase<=3))throw Error('Retained SDK input framing');
    if(e<epoch||suspended||blocked)continue;
    if(key===0)throw Error('Retained SDK input ended');
    const out=Buffer.alloc(8);out.write('AGW1');out.writeUInt16LE(key,4);out[6]=phase;
    if(readyEpoch!==epoch){if(pending.length>=24)throw Error('Retained SDK early input budget');pending.push(out);}
    else if(!writeInput(out))throw Error('Retained SDK input backpressure');
   }
  },
  state(){return {epoch,suspended,blocked,readyEpoch,initialDocument,currentDocument,documentRetained:readyEpoch===2?initialDocument===currentDocument:null};}
 };
}
module.exports={retainedInputScope};
