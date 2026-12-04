/* Bounded texture transport only. Native C owns published texture allocations. */
'use strict';
(function(root){
  async function load(response,native,count,maximum=33554432){
    if(!response.ok||!response.body||typeof response.body.getReader!=='function')throw Error('Native texture stream unavailable');
    if(!Number.isInteger(count)||count<1||count>12)throw Error('Native texture count rejected');
    const sizes=Array.from({length:count},(_,i)=>native.texture_bytes(i));
    const total=sizes.reduce((a,b)=>a+b,0);
    if(sizes.some(n=>!Number.isSafeInteger(n)||n<1||n>maximum)||!Number.isSafeInteger(total)||total>maximum)
      throw Error('Native texture stream size rejected');
    const reader=response.body.getReader();let chunk=new Uint8Array(),offset=0,pointer=0,received=0;
    try{
      for(let index=0;index<count;index++){
        const length=sizes[index];pointer=native.alloc(length);
        if(!Number.isSafeInteger(pointer)||pointer<=0)throw Error('Native texture allocation failed');
        let written=0;
        while(written<length){
          if(offset===chunk.length){
            const result=await reader.read();
            if(result.done)throw Error('Native texture stream truncated');
            chunk=result.value;offset=0;
            if(!(chunk instanceof Uint8Array)||!chunk.length)throw Error('Native texture chunk rejected');
            received+=chunk.length;if(received>total)throw Error('Native texture stream exceeds catalog');
          }
          const take=Math.min(length-written,chunk.length-offset);
          new Uint8Array(native.memory.buffer).set(chunk.subarray(offset,offset+take),pointer+written);
          offset+=take;written+=take;
        }
        if(!native.texture_put(index,pointer,length))throw Error('Native texture publication rejected');
        pointer=0;
      }
      if(offset!==chunk.length||!(await reader.read()).done)throw Error('Native texture stream has trailing bytes');
      return {count,bytes:total};
    }catch(error){
      if(pointer)native.release(pointer);
      try{await reader.cancel();}catch(ignored){}
      throw error;
    }finally{reader.releaseLock();}
  }
  root.ArcGlassTextureStream={load};
  if(typeof module==='object'&&module.exports)module.exports={load};
})(globalThis);
