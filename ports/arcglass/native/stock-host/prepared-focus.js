/* Show pre-rendered native focus frames inside an ordinary retained Home view.
 * The owning app loads the pack's focus.css and passes IDs for the confirmed
 * displayed base and accepted target. A mismatched pair leaves the view alone. */
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports=factory;
  else root.ArcGlassPreparedFocus=factory;
}(this, function preparedFocus(container, pack, sheetUrl) {
  'use strict';
  var doc=container.ownerDocument, base=pack.baseSHA256, ids=pack.frameSHA256;
  if (!/^[0-9a-f]{64}$/.test(base) || !Array.isArray(ids) || !ids.length ||
      !/^[0-9a-f]{64}$/.test(ids[ids.length-1])) throw Error('Invalid focus frame identity');
  var target=ids[ids.length-1], layer=doc.createElement('div'), sheet=doc.createElement('img');
  var status='loading', finish;
  var ready=new Promise(function (resolve) { finish=resolve; });
  layer.className='arcglass-focus-patch';layer.setAttribute('aria-hidden','true');
  layer.style.backgroundImage='url('+JSON.stringify(sheetUrl)+')';
  container.appendChild(layer);
  function loaded(ok) {
    if (status!=='loading') return;
    sheet.onload=sheet.onerror=null;
    status=ok?'ready':'unavailable';
    finish(ok);
  }
  sheet.onload=function () { if(status==='loading')loaded(sheet.naturalWidth===pack.sheetWidth && sheet.naturalHeight===pack.sheetHeight); };
  sheet.onerror=function () { loaded(false); };
  sheet.src=sheetUrl;
  function settle() {
    if(status!=='playing')return;
    status='settled';layer.className='arcglass-focus-patch settled';
  }
  function ended(event) {
    if(event.target===layer && event.animationName==='arcglass-dock-right')settle();
  }
  layer.addEventListener('animationend',ended);
  layer.addEventListener('animationcancel',ended);
  return {
    ready:ready,
    get status() { return status; },
    play:function (currentFrame,targetFrame) {
      if(status!=='ready' || currentFrame!==base || targetFrame!==target)return false;
      status='playing';layer.className='arcglass-focus-patch play';
      if(doc.defaultView.getComputedStyle(layer).animationName!=='arcglass-dock-right')settle();
      return true;
    },
    restore:function (currentFrame,targetFrame) {
      if(status!=='ready' || currentFrame!==base || targetFrame!==target)return false;
      status='settled';
      layer.className='arcglass-focus-patch settled';
      return true;
    },
    settle:settle,
    clear:function () {
      if(status==='playing'||status==='settled') { status='ready';layer.className='arcglass-focus-patch'; }
    },
    close:function () {
      if(status==='closed')return;
      if(status==='loading')loaded(false);
      status='closed';sheet.onload=sheet.onerror=null;sheet=null;
      layer.removeEventListener('animationend',ended);layer.removeEventListener('animationcancel',ended);
      if(layer.parentNode)layer.parentNode.removeChild(layer);
    }
  };
}));
