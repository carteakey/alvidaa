(function () {
  "use strict";
  if (location.origin !== "http://127.0.0.1:8088") return;
  var tag = document.querySelector('meta[name="arcglass-document"]');
  if (!tag || !/^[0-9a-f]{32}$/.test(tag.content)) return;
  window.arcglassDeviceHome = true;
  // Enabled only by the finite residency experiment. A suspended page may
  // deliver the beacon later or skip the diagnostic timer entirely.
  var residency = document.querySelector('meta[name="arcglass-residency"]');
  var trace = residency && residency.content === "1";
  var scriptStart = trace ? performance.now() : 0, visibleAt = 0, frameAt = 0;
  if (trace) {
    var hiddenTimer;
    function lifecycle(phase) {
      var body = JSON.stringify({ document: tag.content, phase: phase, pageMs: performance.now() });
      var queued = navigator.sendBeacon && navigator.sendBeacon("/device/lifecycle",
        new Blob([body], {type: "application/json"}));
      if (!queued) fetch("/device/lifecycle", {method: "POST", keepalive: true,
        headers: {"Content-Type": "application/json"}, body: body}).catch(function(){});
    }
    document.addEventListener("visibilitychange", function() {
      clearTimeout(hiddenTimer);
      if (!document.hidden) visibleAt = performance.now();
      lifecycle(document.hidden ? "hidden" : "visible");
      if (document.hidden) hiddenTimer = setTimeout(function() {
        if (document.hidden) lifecycle("hidden-timer");
      }, 1000);
    });
    window.addEventListener("pagehide", function(e) { lifecycle(e.persisted ? "pagehide-cached" : "pagehide-uncached"); });
    window.addEventListener("pageshow", function(e) { lifecycle(e.persisted ? "pageshow-restored" : "pageshow"); });
  }
  var pending = null;
  function cancelLaunch() {
    if (pending) { pending.leftPage = true; pending.abort(); }
  }
  window.addEventListener("pagehide", cancelLaunch);
  window.addEventListener("blur", cancelLaunch);
  document.addEventListener("visibilitychange", function(){ if (document.hidden) cancelLaunch(); });
  window.arcglassOpenTile = function(name, event, appId) {
    if (!event || !event.isTrusted || document.hidden || !document.hasFocus() ||
        !(event.type === "click" || (event.type === "keyup" && (event.key === "Enter" || event.key === " ")))) {
      return Promise.reject(new Error("Select the app on the TV and press OK"));
    }
    if (pending) return Promise.resolve();
    var request = new AbortController(); pending = request;
    var timeout = setTimeout(function(){ request.abort(); }, 10000);
    return fetch("/device/launch", {method:"POST", headers:{"Content-Type":"application/json"},
      body:JSON.stringify(appId ? {document:tag.content, appId:appId} : {document:tag.content, name:name}), signal:request.signal})
      .then(function(response){ return response.json(); })
      .then(function(result){ if (!result.ok) throw new Error(result.error || "Could not open the selected app"); })
      .catch(function(error){
        if (request.leftPage && request.signal.aborted) return;
        if (error.name === "AbortError" || error.name === "TypeError") throw new Error("The on-TV launcher did not answer");
        throw error;
      })
      .finally(function(){ clearTimeout(timeout); if(pending===request) pending=null; });
  };
  // One bounded long poll while this document has focus. The native helper
  // suppresses VIDAA INPUT; opening this chooser never selects a source.
  var inputRequest = null, inputTimer = null, inputFailures = 0, inputEpoch = 0;
  function stopInput() {
    inputEpoch++; if (inputTimer !== null) clearTimeout(inputTimer); inputTimer = null;
    if (inputRequest) inputRequest.abort();
    inputRequest = null;
  }
  function pollInput() {
    if (inputRequest || document.hidden || !document.hasFocus() || !started || inputFailures >= 3) return;
    var request = new AbortController(), epoch = inputEpoch;
    inputRequest = request;
    fetch("/device/input", {method:"POST", headers:{"Content-Type":"application/json"},
      body:JSON.stringify({document:tag.content}), signal:request.signal})
      .then(function(response) {
        if (response.status === 204) return null;
        if (!response.ok) throw new Error("Input route unavailable");
        return response.json();
      }).then(function(action) {
        if (epoch !== inputEpoch) return;
        inputFailures = 0;
        if (action && action.action === "sources" && !document.hidden && document.hasFocus() &&
            typeof routeRemoteKey === "function") routeRemoteKey("sources");
      }).catch(function(error) {
        if (epoch === inputEpoch && error.name !== "AbortError") inputFailures++;
      }).finally(function() {
        if (inputRequest === request) inputRequest = null;
        if (epoch === inputEpoch && inputFailures < 3 && !document.hidden && document.hasFocus())
          inputTimer = setTimeout(pollInput, inputFailures ? 1000 : 0);
      });
  }
  function resumeInput() { inputFailures = 0; pollInput(); }
  window.addEventListener("pagehide", stopInput);
  window.addEventListener("blur", stopInput);
  window.addEventListener("focus", resumeInput);
  document.addEventListener("visibilitychange", function(){if(document.hidden)stopInput();else resumeInput();});
  var started = false, previous = -1, paintSent = false;
  var appliedWallpaper=null;
  if(trace)window.arcglassWallpaperMeasured=function(name,width,height){
    appliedWallpaper={name:name,width:width,height:height,at:performance.now(),nextFrame:0};
    var sample=appliedWallpaper;
    requestAnimationFrame(function(){requestAnimationFrame(function(){
      if(sample===appliedWallpaper){sample.nextFrame=performance.now();if(started)report("profile");}
    });});
  };
  function frameProfile(items, paint) {
    var nav = performance.getEntriesByType("navigation")[0];
    if (!nav) return null;
    var clock = (nav.serverTiming || []).find(function(t){return t.name === "arc";});
    var focus = performance.getEntriesByName("arcglass-dock-focus")[0];
    var imgs = items.map(function(t){return t.querySelector("img");}).filter(Boolean);
    var values = {responseClockUs:clock ? Number(clock.description) || 0 : 0,
      requestStart:nav.requestStart, responseStart:nav.responseStart, responseEnd:nav.responseEnd,
      domInteractive:nav.domInteractive, domReady:nav.domContentLoadedEventEnd,
      scriptStart:scriptStart, dockFocus:focus ? focus.startTime : 0, visible:visibleAt,
      focusedFrame:frameAt, contentPaint:paint ? paint.startTime : 0,
      bannerCount:imgs.length, bannersReady:imgs.filter(function(i){return i.complete && i.naturalWidth > 0;}).length,
      bannersEnd:0,gridEnd:0,previewEnd:0,wallpaperEnd:0};
    performance.getEntriesByType("resource").forEach(function(r){
      var p = r.name.slice(location.origin.length), group;
      if(r.name.indexOf(location.origin + "/") !== 0) return;
      if(p.indexOf("/icons/banners/")===0)group="bannersEnd";
      else if(p.indexOf("/icons/store/")===0)group="gridEnd";
      else if(p.indexOf("/wallpapers/thumbs/")===0)group="previewEnd";
      else if(p.indexOf("/wallpapers/")===0)group="wallpaperEnd";
      if(group)values[group]=Math.max(values[group],r.responseEnd);
    });
    values.wall=appliedWallpaper;
    values.viewportWidth=innerWidth;values.viewportHeight=innerHeight;values.pixelRatio=devicePixelRatio;
    return values;
  }
  function report(event) {
    if (document.hidden || !document.hasFocus() || typeof FAV === "undefined") return;
    if (window.reorder || window.savingOrder) return;
    var el = document.activeElement, items = Array.from(dock.children), slot = items.indexOf(el);
    if (slot < 0 && event === "ready" && window.catalogueKnown) {
      // A quick move to All Apps or Sources can precede the first readiness report.
      slot = items.length ? Math.min(lastDock,items.length-1) : -1;
    } else if (slot < 0) return;
    if (event === "focus" && previous === slot) return;
    if (event === "ready" && !frameAt) frameAt = performance.now();
    if (event === "ready" || event === "focus") previous = slot;
    var name = slot >= 0 ? items[slot].dataset.launch : "";
    var paint = performance.getEntriesByName("first-contentful-paint")[0];
    if(event==="paint"){
      if(!started || paintSent || !paint) return;
      paintSent=true;
    }
    var names={"Nuvio Linux":"Nuvio","Stremio Lite":"Stremio","YouTube":"YouTube","Apple TV":"Apple TV","Netflix":"Netflix","Spotify : Music & Podcasts":"Spotify"};
    var apps = items.concat(Array.from(grid.children)).filter(function(item){return item.dataset && item.dataset.appId;});
    var body = {document:tag.content, event:event, selection:names[name]||"other",
      dock:items.map(function(item){return names[item.dataset.launch]||"other";}),
      slot:slot, nuvio:items.findIndex(function(item){return item.dataset.launch==="Nuvio Linux";}),
      youtube:items.findIndex(function(item){return item.dataset.launch==="YouTube";}),
      stremio:items.findIndex(function(item){return item.dataset.launch==="Stremio Lite";}),
      tiles:items.length, apps:apps.length, pageMs:performance.now(), paintMs:paint?paint.startTime:0};
    if (items.every(function(item){return !!item.dataset.appId;})) {
      body.dockIds=items.map(function(item){return item.dataset.appId;});
      if (event==="ready") {
        var appIds=apps.map(function(item){return item.dataset.appId;});
        if (appIds.join("").length+appIds.length*4<=750) body.appIds=appIds;
      }
    }
    if (event==="profile") {
      body.profile=frameProfile(items,paint);
      if(!body.profile)return;
    }
    fetch("/device/focus",{method:"POST",headers:{"Content-Type":"application/json"},body:JSON.stringify(body)}).then(function(response){
      if(event === "ready" && response.ok) resumeInput();
    }).catch(function(){});
  }
  var firstProfile=false,paintProfile=false;
  function sampleProfile(){
    if(!trace || !started || document.hidden || !document.hasFocus())return;
    var hasPaint=performance.getEntriesByName("first-contentful-paint").length>0;
    if(firstProfile && (!hasPaint || paintProfile))return;
    firstProfile=true;paintProfile=hasPaint;report("profile");
  }
  function ready(){
    requestAnimationFrame(function(){requestAnimationFrame(function(){started=true;report("ready");report("paint");sampleProfile();});});
  }
  if (window.PerformanceObserver) {
    try {
      var paints = new PerformanceObserver(function(){ report("paint");sampleProfile(); });
      paints.observe({entryTypes:["paint"]});
    } catch(e) { /* Focus reporting also works on browsers without paint entries. */ }
  }
  window.addEventListener("arcglass-home-mounted",ready,{once:true});
  window.addEventListener("arcglass-apps-rendered",ready);
  document.addEventListener("DOMContentLoaded",ready,{once:true});
  document.addEventListener("visibilitychange",function(){if(!document.hidden)ready();});
  window.addEventListener("focus",function(){if(started)ready();});
  document.addEventListener("focusin",function(){
    if(started)requestAnimationFrame(function(){report("focus");});
  });
}());
