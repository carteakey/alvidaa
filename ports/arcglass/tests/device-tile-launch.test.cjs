'use strict';
const { readFileSync } = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const test = require('node:test');
const assert = require('node:assert/strict');

const source = readFileSync(path.join(__dirname,'../launcher/device-host.js'),'utf8');
const origin = 'http://127.0.0.1:8088';
const docId = '15'.repeat(16);
const ok = {type:'keyup',key:'Enter',isTrusted:true};
function page(fetch) {
    const listeners = {};
    function listen(name,fn){const old=listeners[name];listeners[name]=old?function(){old();fn();}:fn;}
    const window = { addEventListener:listen };
    const document = {
        querySelector:()=>({content:docId}),hidden:false,hasFocus:()=>true,
        addEventListener:listen
    };
    vm.runInNewContext(source,{location:{origin},window,document,fetch,AbortController,setTimeout,clearTimeout});
    return {launch:window.arcglassOpenTile,document,listeners};
}
test('trusted OK uses the registered page origin and its document, regardless of broker label', async()=>{
    const sent=[];
    const p=page(async(url,options)=>{
        sent.push([url,options.method,JSON.parse(options.body)]);
        return {json:async()=>({ok:true})};
    });
    await p.launch('YouTube',ok);
    assert.deepEqual(sent,[['/device/launch','POST',{document:docId,name:'YouTube'}]]);
    await p.launch('Shared label',ok,'named-42');
    assert.deepEqual(sent[1][2],{document:docId,appId:'named-42'});
    await assert.rejects(p.launch('YouTube',{...ok,isTrusted:false}),/press OK/);
    p.document.hidden=true;
    await assert.rejects(p.launch('YouTube',ok),/press OK/);
    assert.equal(sent.length,2);
});
test('leaving the launcher during handoff dismisses its in-flight request',async()=>{
    const p=page((url,options)=>new Promise((resolve,reject)=>{
        options.signal.addEventListener('abort',()=>reject(new DOMException('Aborted','AbortError')));
    }));
    const first=p.launch('Nuvio Linux',ok);
    await p.launch('Nuvio Linux',ok);
    p.listeners.pagehide();await first;
});
test('the launcher keeps a real app rejection distinct from a missing service',async()=>{
    const rejected=page(async()=>({json:async()=>({ok:false,error:'This launcher page is no longer active'})}));
    await assert.rejects(rejected.launch('YouTube',ok),/page is no longer active/);
    const disconnected=page(async()=>{throw new TypeError('fetch failed');});
    await assert.rejects(disconnected.launch('YouTube',ok),/on-TV launcher did not answer/);
});

test('residency diagnostics identify the original document and stop their timer on resume', async()=>{
    const docEvents=new EventTarget(), windowEvents=new EventTarget(), beacons=[];
    let nextTimer=null;
    const document=Object.assign(docEvents,{
        querySelector:selector=>({content:selector.includes('arcglass-residency')?'1':docId}),
        hidden:false,hasFocus:()=>true
    });
    vm.runInNewContext(source,{document,window:windowEvents,location:{origin},performance:{now:()=>73},
        Blob,AbortController,requestAnimationFrame:()=>{},setTimeout:fn=>{nextTimer=fn;return 1;},
        clearTimeout:()=>{nextTimer=null;},
        navigator:{sendBeacon:(url,body)=>{assert.equal(url,'/device/lifecycle');beacons.push(body);return true;}}
    });
    document.hidden=true;docEvents.dispatchEvent(new Event('visibilitychange'));
    assert.equal(typeof nextTimer,'function');nextTimer();
    windowEvents.dispatchEvent(Object.assign(new Event('pagehide'),{persisted:true}));
    windowEvents.dispatchEvent(Object.assign(new Event('pageshow'),{persisted:true}));
    document.hidden=false;docEvents.dispatchEvent(new Event('visibilitychange'));
    assert.equal(nextTimer,null);
    windowEvents.dispatchEvent(Object.assign(new Event('pagehide'),{persisted:false}));
    const events=await Promise.all(beacons.map(async b=>JSON.parse(await b.text())));
    assert.deepEqual(events.map(e=>e.phase),['hidden','hidden-timer','pagehide-cached','pageshow-restored','visible','pagehide-uncached']);
    assert.ok(events.every(e=>e.document===docId && e.pageMs===73));
});

test('a paint sample between a key and its focus report preserves the first arrow', () => {
    const reports = [], frames = [];
    const window = new EventTarget(), document = new EventTarget();
    const dock = {children: ['Stremio Lite', 'Nuvio Linux'].map(name => ({dataset: {launch: name}}))};
    let paintAvailable = false, onPaint;
    Object.assign(document, {
        hidden: false, activeElement: dock.children[1], hasFocus: () => true,
        querySelector: selector => selector.includes('arcglass-document') ? {content: docId} : null
    });
    window.PerformanceObserver = class {
        constructor(fn) { onPaint = fn; }
        observe() {}
    };
    const performance = {
        now: () => 75, getEntriesByName: () => paintAvailable ? [{startTime: 72}] : []
    };
    vm.runInNewContext(source, {window, document, location:{origin}, dock, grid:{children:[{}]},
        FAV:[], performance, PerformanceObserver:window.PerformanceObserver,
        requestAnimationFrame: fn => frames.push(fn),
        fetch: async (url, options) => { reports.push(JSON.parse(options.body)); }
    });
    const flush = () => { while (frames.length) frames.shift()(); };
    document.dispatchEvent(new Event('DOMContentLoaded')); flush();
    document.activeElement = dock.children[0];
    document.dispatchEvent(new Event('focusin'));
    paintAvailable = true; onPaint(); flush();
    assert.deepEqual(reports.map(r => [r.event, r.selection]), [
        ['ready','Nuvio'], ['paint','Stremio'], ['focus','Stremio']
    ]);
});


test('INPUT opens the chooser once and a reply after blur cannot reopen it',async()=>{
 const window=new EventTarget(),document=new EventTarget(),frames=[],timers=[],requests=[];
 const dock={children:[{dataset:{launch:'Nuvio Linux'}}]};let opened=0;
 Object.assign(document,{hidden:false,activeElement:dock.children[0],hasFocus:()=>!document.hidden,
  querySelector:selector=>selector.includes('arcglass-document')?{content:docId}:null});
 vm.runInNewContext(source,{window,document,location:{origin},dock,grid:{children:[{}]},FAV:[],
  performance:{now:()=>1,getEntriesByName:()=>[]},AbortController,
  requestAnimationFrame:fn=>frames.push(fn),setTimeout:fn=>{timers.push(fn);return timers.length;},clearTimeout(){},
  routeRemoteKey:action=>{assert.equal(action,"sources");opened++;},fetch:(url,options)=>{
   if(url==='/device/input')return new Promise(resolve=>requests.push({resolve,signal:options.signal}));
   return Promise.resolve({ok:true});
  }});
 const settle=()=>new Promise(resolve=>setImmediate(resolve));
 document.dispatchEvent(new Event('DOMContentLoaded'));while(frames.length)frames.shift()();await settle();
 assert.equal(requests.length,1);
 requests[0].resolve({ok:true,json:async()=>({action:'sources'})});await settle();assert.equal(opened,1);
 timers.shift()();assert.equal(requests.length,2);
 document.hidden=true;window.dispatchEvent(new Event('blur'));assert.ok(requests[1].signal.aborted);
 requests[1].resolve({ok:true,json:async()=>({action:'sources'})});await settle();assert.equal(opened,1);
});
