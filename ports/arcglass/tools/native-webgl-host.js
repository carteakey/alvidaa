/* Browser adapter only. Scene/layout/shaders stay in the unchanged native C. */
'use strict';
(async function () {
  const canvas = document.querySelector('canvas');
  const message = document.querySelector('#loading');
  const presentation = canvas.closest ? canvas.closest('#arcglass-presentation') : null;
  const hidden = () => document.hidden || Boolean(presentation && presentation.hidden);
  let frameOwner = null;
  function ownsInput() {
    if (frameOwner) return false;
    const focus = document.activeElement;
    return !hidden() && (!presentation || !focus || focus === document.body ||
      focus === document.documentElement || presentation.contains(focus));
  }
  const parameters = new URLSearchParams(location.search);
  const clockParameter = parameters.get('clock');
  const fixedClock = clockParameter && /^\d\d:\d\d$/.test(clockParameter) ? clockParameter.split(':').map(Number) : null;
  const factoryMode=/^\/h[a-f0-9]{8}\/demo\/$/.test(location.pathname)&&
    new URL(document.currentScript.src).searchParams.get('tvTrial')==='1';
  const reportBase=location.pathname.replace(/\/demo\/$/,'');
  const state = {ready:false, failed:false, contextGeneration:0, textureUploads:0,
    bufferUploads:0, warmUploads:0, contextLost:false, tourComplete:false, appLaunching:false};
  let module, gl, retiredMemory, origin=0, lastInput=0, stopped=false, prepared=false;
  let raf=null, clockTimer=null, wasHidden=hidden(), warmResume=null, presentationEpoch=0;
  let presentationObserver;
  let pendingNavigationDraw=false;
  let heartbeat=0, lease=0, lastDOMDirection=-Infinity;
  const loadingAbort=new AbortController();
  const decoder=new TextDecoder(), encoder=new TextEncoder(), objects=[null];
  const memory=()=>module.exports.memory.buffer;
  const bytes=()=>new Uint8Array(memory());
  const integers=()=>new Int32Array(memory());
  const object=id=>id===0||id===-1?null:objects[id];
  const handle=(value,missing=0)=>value===null?missing:(objects.push(value)-1);
  function string(pointer, length) {
    const data=bytes();
    const end=length===undefined?data.indexOf(0,pointer):pointer+length;
    if(!Number.isInteger(pointer)||pointer<0||end<pointer||end>data.length||end-pointer>65536)
      throw Error('Native string boundary rejected');
    return decoder.decode(data.subarray(pointer,end));
  }
  function logText(text, capacity, written, destination) {
    const data=encoder.encode(text||'').subarray(0,Math.max(0,capacity-1));
    bytes().set(data,destination);if(capacity)bytes()[destination+data.length]=0;
    if(written)integers()[written/4]=data.length;
  }
  function upload(kind) {
    if(prepared){state.warmUploads++;throw Error('Unexpected warm GPU upload');}
    state[kind]++;
  }
  const imports={
    GetError:()=>gl.getError(),
    GetIntegerv:(name,pointer)=>{const value=gl.getParameter(name);if(typeof value!=='number')throw Error('Unexpected GLES integer query');integers()[pointer/4]=value;},
    CreateShader:type=>handle(gl.createShader(type)),
    ShaderSource:(shader,count,pointers,lengths)=>{
      let source='';for(let i=0;i<count;i++){
        const pointer=integers()[pointers/4+i],length=lengths?integers()[lengths/4+i]:-1;
        source+=string(pointer,length<0?undefined:length);
      }gl.shaderSource(object(shader),source);
    },
    CompileShader:id=>gl.compileShader(object(id)),
    GetShaderiv:(id,name,pointer)=>{integers()[pointer/4]=Number(gl.getShaderParameter(object(id),name));},
    GetShaderInfoLog:(id,capacity,written,destination)=>logText(gl.getShaderInfoLog(object(id)),capacity,written,destination),
    DeleteShader:id=>{gl.deleteShader(object(id));objects[id]=null;},
    CreateProgram:()=>handle(gl.createProgram()),
    AttachShader:(program,shader)=>gl.attachShader(object(program),object(shader)),
    BindAttribLocation:(program,index,name)=>gl.bindAttribLocation(object(program),index,string(name)),
    LinkProgram:id=>gl.linkProgram(object(id)),
    GetProgramiv:(id,name,pointer)=>{integers()[pointer/4]=Number(gl.getProgramParameter(object(id),name));},
    GetProgramInfoLog:(id,capacity,written,destination)=>logText(gl.getProgramInfoLog(object(id)),capacity,written,destination),
    DeleteProgram:id=>{gl.deleteProgram(object(id));objects[id]=null;},
    GetUniformLocation:(program,name)=>handle(gl.getUniformLocation(object(program),string(name)),-1),
    GenBuffers:(count,pointer)=>{for(let i=0;i<count;i++)integers()[pointer/4+i]=handle(gl.createBuffer());},
    BindBuffer:(target,id)=>gl.bindBuffer(target,object(id)),
    BufferData:(target,length,pointer,usage)=>{upload('bufferUploads');gl.bufferData(target,pointer?bytes().subarray(pointer,pointer+length):length,usage);},
    DeleteBuffers:(count,pointer)=>{for(let i=0;i<count;i++){const id=integers()[pointer/4+i];gl.deleteBuffer(object(id));objects[id]=null;}},
    GenTextures:(count,pointer)=>{for(let i=0;i<count;i++)integers()[pointer/4+i]=handle(gl.createTexture());},
    BindTexture:(target,id)=>gl.bindTexture(target,object(id)),
    TexParameteri:(target,name,value)=>gl.texParameteri(target,name,value),
    PixelStorei:(name,value)=>gl.pixelStorei(name,value),
    TexImage2D:(target,level,internal,width,height,border,format,type,pointer)=>{
      upload('textureUploads');
      const length=width*height*(format===0x1907?3:4);
      if(length>33554432||type!==0x1401)throw Error('Native texture transfer bound');
      gl.texImage2D(target,level,internal,width,height,border,format,type,pointer?bytes().subarray(pointer,pointer+length):null);
    },
    DeleteTextures:(count,pointer)=>{for(let i=0;i<count;i++){const id=integers()[pointer/4+i];gl.deleteTexture(object(id));objects[id]=null;}},
    Viewport:(x,y,width,height)=>gl.viewport(x,y,width,height),
    Disable:name=>gl.disable(name), Enable:name=>gl.enable(name),
    BlendFunc:(source,destination)=>gl.blendFunc(source,destination),
    ClearColor:(r,g,b,a)=>gl.clearColor(r,g,b,a), Clear:mask=>gl.clear(mask),
    UseProgram:id=>gl.useProgram(object(id)),
    VertexAttribPointer:(index,size,type,normalized,stride,offset)=>gl.vertexAttribPointer(index,size,type,!!normalized,stride,offset),
    EnableVertexAttribArray:index=>gl.enableVertexAttribArray(index),
    ActiveTexture:unit=>gl.activeTexture(unit),
    Uniform1i:(id,x)=>gl.uniform1i(object(id),x), Uniform1f:(id,x)=>gl.uniform1f(object(id),x),
    Uniform2f:(id,x,y)=>gl.uniform2f(object(id),x,y),
    Uniform4f:(id,x,y,z,w)=>gl.uniform4f(object(id),x,y,z,w),
    DrawArrays:(mode,first,count)=>gl.drawArrays(mode,first,count),
  };
  function snapshot() {
    const resume = warmResume ? {warmResume: {...warmResume}} : {};
    if(!module)return {...state, ...resume};
    const metric=module.exports.metric, packed=metric(8);
    return {...state, ...resume, prepares:metric(0), frames:metric(1), keys:metric(2),
      area:metric(3), index:metric(4), editing:!!metric(5),
      intentKind:metric(6), intentIndex:metric(7),
      dockOrder:Array.from({length:6},(_,i)=>(packed>>(i*3))&7),
      wasmMemoryBytes:memory().byteLength, visibility:document.visibilityState,
      rendererAlive:!!metric(9),
      elapsedMs:state.ready?performance.now()-origin:0};
  }
  function report(event,extra={}) {
    if(!factoryMode)return Promise.resolve();
    return fetch(reportBase+'/report',{method:'POST',keepalive:true,
      headers:{'Content-Type':'application/json'},
      body:JSON.stringify({phase:'demo',event,...extra,snapshot:snapshot()})}).catch(()=>{});
  }
  async function retire(reason='lease') {
    if(state.stopped)return;
    stopped=true;state.stopped=true;cancelDrawing();
    const owner=frameOwner;frameOwner=null;
    if(owner)notifyFrameFailure(owner,new Error('Renderer retired'));
    clearInterval(heartbeat);clearTimeout(lease);loadingAbort.abort();
    if(presentationObserver)presentationObserver.disconnect();
    try{state.ownGpuResourcesReleased=!module||!!module.exports.shutdown();}
    catch(error){state.shutdownError=String(error);}
    try{const extension=gl&&gl.getExtension('WEBGL_lose_context');if(extension){extension.loseContext();state.ownContextLost=true;}}
    catch(error){state.contextReleaseError=String(error);}
    // Explicit retirement ends this instance. Keep numeric evidence while
    // releasing the host references that otherwise retain its linear memory.
    if(module&&typeof WeakRef==='function')retiredMemory=new WeakRef(module.exports.memory);
    Object.assign(state,snapshot());module=null;gl=null;objects.fill(null);
    state.nativeMemoryReferenceReleased=true;
    await Promise.race([report('retired',{reason}),new Promise(resolve=>setTimeout(resolve,500))]);
    if(factoryMode)location.replace(reportBase+'/cap/');
  }
  function fail(error) {
    if(state.stopped)return;
    stopped=true;state.failed=true;state.error=String(error);cancelDrawing();
    message.hidden=false;message.textContent='ArcGlass demo: '+state.error;
    document.title='ArcGlass demo failed';
    if(frameOwner)notifyFrameFailure(frameOwner,error);
    report('failed');if(factoryMode)retire('failure');
  }
  function accepted(result) {if(!result)throw Error(string(module.exports.error()));}
  function key(value) {
    return ownsInput() && applyKey(value);
  }
  function applyKey(value) {
    if(stopped||!state.ready||hidden())return false;
    const at=performance.now()-origin;
    accepted(value==='edit'?module.exports.edit(at):module.exports.key(value,at));
    // Several inputs may land before a refresh. Only attribute a draw to the
    // first trusted focus move if another input has not superseded it.
    pendingNavigationDraw=false;
    lastInput=at;requestDraw();report('input',{source:'DOM-or-demo',value});return true;
  }
  function setPresented(visible) {
    if(stopped||!presentation||typeof visible!=='boolean')return false;
    presentation.hidden=!visible;
    syncPresentation();
    return true;
  }
  // A retained view can consume actual completed frames while its own element
  // has focus. No DOM key, mouse or factory-trial path owns that view's input.
  function notifyFrameFailure(owner, error) {
    try { owner.onFailure(error); } catch (_) { /* Client callbacks cannot interrupt GPU cleanup. */ }
  }
  function connectFrames(onDraw, onFailure) {
    if (factoryMode || stopped || frameOwner || !presentation ||
        typeof onDraw !== 'function' || typeof onFailure !== 'function') return null;
    const wasPresented = !presentation.hidden;
    const owner = {onDraw, onFailure, active:false};
    frameOwner = owner;
    setPresented(false);
    return {
      present(visible) {
        if (frameOwner !== owner || typeof visible !== 'boolean') return false;
        owner.active = visible;
        return setPresented(visible);
      },
      redraw() {
        if (frameOwner === owner && owner.active) requestDraw();
      },
      key(value) {
        return frameOwner === owner && owner.active && Number.isInteger(value) &&
          value >= 0 && value <= 5 && applyKey(value);
      },
      close() {
        if (frameOwner !== owner) return;
        owner.active = false;
        // Restore visibility before returning keyboard ownership to the normal
        // host so closing the view cannot move focus out of a settings dialog.
        setPresented(wasPresented);
        frameOwner = null;
      }
    };
  }
  window.ArcGlassDemo={snapshot, key, ownsInput, setPresented, connectFrames, get presentationEpoch(){return presentationEpoch;},
    stop:retire,retiredMemoryAlive:()=>retiredMemory?!!retiredMemory.deref():null};
  const mappings={ArrowLeft:0,ArrowRight:1,ArrowUp:2,ArrowDown:3,Enter:4,Escape:5,Backspace:5,Home:6};
  document.addEventListener('keydown',event=>{
    if(stopped||!state.ready||!ownsInput())return;
    let value=mappings[event.key];
    if(event.code==='Space'&&!module.exports.metric(5)&&module.exports.metric(3)===1)value='edit';
    if(value===undefined)return;
    const direction=typeof value==='number'&&value<4;
    if(direction)lastDOMDirection=performance.now();
    event.preventDefault();
    try {
      const measure=direction&&event.isTrusted&&!event.repeat&&warmResume&&warmResume.firstNavigationAtMs===null;
      const area=measure&&module.exports.metric(3), index=measure&&module.exports.metric(4);
      if(key(value)&&measure&&(area!==module.exports.metric(3)||index!==module.exports.metric(4))) {
        warmResume.firstNavigationAtMs=performance.now()-origin;
        pendingNavigationDraw=true;
      }
    } catch(error) { fail(error); }
  });
  canvas.addEventListener('webglcontextlost',event=>{event.preventDefault();if(!state.stopped){state.contextLost=true;fail('Browser graphics context lost');}});
  if(factoryMode){
    document.documentElement.style.cursor='none';document.body.style.cursor='none';canvas.style.cursor='none';
    document.addEventListener('mousemove',event=>{
      const dx=event.movementX,dy=event.movementY;
      if(!event.isTrusted||!Number.isFinite(dx)||!Number.isFinite(dy)||
         Math.max(Math.abs(dx),Math.abs(dy))>64||(!dx&&!dy)||performance.now()-lastDOMDirection<100)return;
      const value=Math.abs(dx)>=Math.abs(dy)?(dx<0?0:1):(dy<0?2:3);
      try{if(key(value))report('factory-pointer-key',{value,dx,dy});}catch(error){fail(error);}
    });
    document.addEventListener('click',event=>{
      if(event.isTrusted&&event.button===0&&ownsInput()){event.preventDefault();try{if(key(4))report('factory-pointer-ok');}catch(error){fail(error);}}
    });
    lease=setTimeout(()=>retire('30-second-lease'),30000);
  }
  function cancelDrawing() {
    if(raf!==null){cancelAnimationFrame(raf);raf=null;}
    if(clockTimer!==null){clearTimeout(clockTimer);clockTimer=null;}
  }
  function requestDraw() {
    if(stopped||!state.ready||hidden()||raf!==null)return;
    if(clockTimer!==null){clearTimeout(clockTimer);clockTimer=null;}
    const id=requestAnimationFrame(()=>{
      if(raf!==id)return;
      raf=null;draw();
    });
    raf=id;
  }
  function wakeAtNextMinute() {
    if(fixedClock)return;
    const id=setTimeout(()=>{
      if(clockTimer!==id)return;
      clockTimer=null;requestDraw();
    },60000-Date.now()%60000);
    clockTimer=id;
  }
  function syncPresentation() {
    if(stopped||wasHidden===hidden())return;
    wasHidden=hidden();
    presentationEpoch++;
    pendingNavigationDraw=false;
    if(wasHidden){cancelDrawing();return;}
    if(!state.ready)return;
    if(presentation&&ownsInput())canvas.focus();
    if(module.exports.metric(1)>0){
      warmResume={sequence:warmResume?warmResume.sequence+1:1,visibleAtMs:performance.now()-origin,
        firstDrawAtMs:null,firstNavigationAtMs:null,firstNavigationDrawAtMs:null};
    }
    requestDraw();
  }
  document.addEventListener('visibilitychange',()=>{
    if(factoryMode&&document.hidden){retire('hidden');return;}
    syncPresentation();
  });
  if(presentation&&typeof MutationObserver==='function'){
    presentationObserver=new MutationObserver(syncPresentation);
    presentationObserver.observe(presentation,{attributes:true,attributeFilter:['hidden']});
  }
  function draw() {
    if(stopped||hidden())return;
    try{
      const at=performance.now()-origin, now=new Date();
      const clock=fixedClock||[now.getHours(),now.getMinutes()];
      accepted(module.exports.draw(1920,1080,clock[0],clock[1],at));
      // WebGL may discard its default framebuffer after this callback returns.
      // An interested consumer must start copying the frame synchronously.
      if(frameOwner && frameOwner.active){
        try { frameOwner.onDraw(canvas); }
        catch(error){ const owner=frameOwner;owner.active=false;notifyFrameFailure(owner,error); }
      }
      if(warmResume&&(warmResume.firstDrawAtMs===null||pendingNavigationDraw)){
        const drawnAt=performance.now()-origin;
        if(warmResume.firstDrawAtMs===null)warmResume.firstDrawAtMs=drawnAt;
        if(pendingNavigationDraw)warmResume.firstNavigationDrawAtMs=drawnAt;
        pendingNavigationDraw=false;
      }
      if(at-lastInput<600)requestDraw();
      else wakeAtNextMinute();
    }catch(error){fail(error);}
  }
  try {
    const response=await fetch('arcglass.wasm',{signal:loadingAbort.signal});if(!response.ok)throw Error('Native module unavailable');
    const compiled=await WebAssembly.compile(await response.arrayBuffer());
    if(stopped)return;
    for(const item of WebAssembly.Module.imports(compiled))
      if(item.module!=='arcglass_gl'||typeof imports[item.name]!=='function')throw Error('Unexpected native import '+item.module+'.'+item.name);
    let instantiated=await WebAssembly.instantiate(compiled,{arcglass_gl:imports});
    if(stopped)return;module=instantiated;instantiated=null;
    if(module.exports._initialize)module.exports._initialize();
    const catalogResponse=await fetch('Home/catalog.txt',{signal:loadingAbort.signal});if(!catalogResponse.ok)throw Error('Native catalog unavailable');
    const catalog=new Uint8Array(await catalogResponse.arrayBuffer());
    if(stopped)return;
    let pointer=module.exports.alloc(catalog.length);if(!pointer)throw Error('Native catalog allocation failed');
    bytes().set(catalog,pointer);
    const count=module.exports.catalog_load(pointer,catalog.length);module.exports.release(pointer);accepted(count);
    const textureStart=performance.now();
    const textureResponse=await fetch('Home/textures.bin',{signal:loadingAbort.signal});
    const loaded=await window.ArcGlassTextureStream.load(textureResponse,module.exports,count);
    state.texturePayloadBytes=loaded.bytes;state.textureLoadMs=performance.now()-textureStart;
    if(stopped)throw Error('Demo retired while loading');
    gl=canvas.getContext('webgl',{alpha:false,depth:false,stencil:false,antialias:false,preserveDrawingBuffer:false});
    if(!gl)throw Error('A WebGL1 graphics context is unavailable');
    state.contextGeneration=1;
    accepted(module.exports.prepare());prepared=true;state.ready=true;message.hidden=true;
    origin=performance.now();document.title='ArcGlass C/OpenGL demo';if(ownsInput())canvas.focus();
    report('ready');if(factoryMode)heartbeat=setInterval(()=>report('heartbeat'),1000);
    requestDraw();
    if(parameters.get('tour')==='1'){
      const tour=[[900,1],[1700,0],[2000,3],[3100,3],[3450,1],[4500,2],[4800,2],[5100,0],[6000,'edit'],[6350,1],[6700,4]];
      for(const [at,value] of tour)setTimeout(()=>{try{key(value);}catch(error){fail(error);}},at);
      setTimeout(()=>{
        const result=snapshot();
        if(result.keys!==11||result.area!==1||result.editing||result.dockOrder[0]!==1||result.dockOrder[1]!==0||result.warmUploads!==0)
          fail('Native browser tour did not complete');
        else state.tourComplete=true;
      },8100);
    }
  }catch(error){fail(error);}
})();
