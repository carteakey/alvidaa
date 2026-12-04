/* A finite test in the registered ArcGlass app. All navigation is scoped to
 * the focused view. The original C scene decides which artwork to display. */
(function () {
  'use strict';
  const token = new URL(document.baseURI).pathname.split('/')[2];
  const requested = new URL(location.href).searchParams.get('arcglassTrial');
  if (requested && requested!==token) return;
  const returnSlot = document.body.getAttribute('data-start-slot') === '1' ? 1 : 0;
  if (!token || !/^[0-9a-f]{24}$/.test(token) || location.hostname !== '127.0.0.1') return;
  const seed = new Uint32Array(4); crypto.getRandomValues(seed);
  const instance = Array.from(seed,x=>x.toString(16).padStart(8,'0')).join('');
  let view, host, player, scene, active=false, ready=false, accepted=0, serial=0, pending=null;
  const assetCount=()=>performance.getEntriesByType('resource').filter(e=>new URL(e.name).pathname.startsWith('/focus/'+token+'/')).length;
  function record(event, extra) {
    const row=Object.assign({kind:'focus',event,instance,serial:++serial,ms:performance.now(),
      slot:scene?scene.slot():-1,accepted,visible:!document.hidden,
      focused:!!view && document.activeElement===view.$el},extra);
    fetch('/report/'+token,{method:'POST',headers:{'Content-Type':'application/json'},
      body:JSON.stringify(row),keepalive:true}).catch(()=>{});
  }
  function failure(error) { ready=false;record('failure',{reason:String(error).slice(0,200)}); }
  function finishMotion() {
    if (!pending || !player || player.status!=='settled') return;
    const move=pending;pending=null;
    record('settled',{request:move.request,assetRequests:assetCount()-move.assets,
      afterKeyMs:performance.now()-move.at,backgroundPosition:getComputedStyle(move.layer).backgroundPosition});
  }
  async function start() {
    if(typeof WebAssembly!=='object'||Vue.version!=='2.7.14')throw Error('ArcGlass runtime unavailable');
    const [manifestResponse,wasmResponse]=await Promise.all([fetch('manifest.json'),fetch('scene.wasm')]);
    if(!manifestResponse.ok||!wasmResponse.ok) throw Error('Prepared dock assets unavailable');
    const pack=await manifestResponse.json(), compiled=await WebAssembly.compile(await wasmResponse.arrayBuffer());
    if(WebAssembly.Module.imports(compiled).length) throw Error('Scene module has host imports');
    scene=(await WebAssembly.instantiate(compiled,{})).exports;
    if(typeof scene._initialize==='function')scene._initialize();
    if(pack.transition!=='default-dock-0-to-1'||pack.wallpaper!=='wp12025892'||pack.times.length!==12||
       !Array.isArray(pack.revisionWords)||pack.revisionWords.length!==2||!scene.begin(...pack.revisionWords)||scene.slot()!==0)
      throw Error('Unexpected prepared scene');
    let shown,offered=false,request=0;
    const baseVisible=new Promise(resolve=>{shown=resolve;});
    const home=ArcGlassRenderedHome(function(offer) {
      return {
        present(visible) {
          active=visible;
          if(!visible&&player){player.settle();pending=null;}
          if(visible&&!offered){offered=true;offer({url:new URL('base.png',document.baseURI).href,release:function(){}},shown);}
          return true;
        },
        key(value) {
          if(!active||!ready||!player||!view||document.hidden||document.activeElement!==view.$el)return false;
          const before=scene.slot();
          if(!((before===0&&value===1)||(before===1&&value===0)))return false;
          const at=performance.now(), assets=assetCount(), id=++request;
          if(!scene.move(value,Math.floor(at))||scene.slot()!==1-before){failure('Native selection refused');return false;}
          accepted++;
          if(value===1){
            if(!player.play(pack.baseSHA256,pack.frameSHA256[pack.frameSHA256.length-1])){failure('Prepared focus refused the move');return false;}
            pending={request:id,assets,at,layer:view.$el.querySelector('.arcglass-focus-patch')};
          }else{pending=null;player.clear();}
          record('move',{request:id,direction:value===1?'right':'left',before});
          requestAnimationFrame(()=>{if(value===0||!pending||pending.request===id)record('draw-callback',{request:id,afterKeyMs:performance.now()-at});finishMotion();});
          return true;
        },
        close() {active=false;pending=null;}
      };
    });
    host=new Vue({render:h=>h(home,{props:{homeActive:true},on:{unavailable:failure}})}).$mount('#home');
    view=host.$children[0];
    player=ArcGlassPreparedFocus(view.$el,pack,new URL('focus.png',document.baseURI).href);
    const results=await Promise.all([baseVisible,player.ready]);
    if(!results[1]) throw Error('Prepared sheet did not decode');
    if (returnSlot === 1) {
      if (!scene.move(1,Math.floor(performance.now())) || scene.slot()!==1 ||
          !player.restore(pack.baseSHA256,pack.frameSHA256[pack.frameSHA256.length-1]))
        throw Error('Saved Nuvio focus could not be presented');
    }
    const layer=view.$el.querySelector('.arcglass-focus-patch');
    layer.addEventListener('animationstart',()=>record('animation-start',{request:pending&&pending.request}));
    layer.addEventListener('animationend',()=>requestAnimationFrame(finishMotion));
    view.$el.addEventListener('keydown',e=>{
      if(['ArrowLeft','ArrowRight','Home','Backspace','Escape'].includes(e.key))
        record('dom-key',{key:e.key,trusted:e.isTrusted,repeat:e.repeat});
    },true);
    document.addEventListener('visibilitychange',()=>record('visibility'));
    window.addEventListener('pageshow',e=>record('pageshow',{persisted:!!e.persisted}));
    window.addEventListener('pagehide',e=>record('pagehide',{persisted:!!e.persisted}));
    ready=true;view.focusHome();
    const firstFrame=document.getElementById('poster');
    firstFrame.remove();
    requestAnimationFrame(()=>requestAnimationFrame(()=>record('ready',{width:innerWidth,height:innerHeight,paintWidth:view.$el.clientWidth,paintHeight:view.$el.clientHeight,assets:assetCount()})));
  }
  start().catch(failure);
}());
