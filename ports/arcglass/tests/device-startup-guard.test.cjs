'use strict';
const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const crypto = require('node:crypto');
const {EventEmitter} = require('node:events');

const script = new vm.Script(fs.readFileSync(path.join(__dirname, '../native/device-home-session.cjs'), 'utf8'));
const sha = bytes => crypto.createHash('sha256').update(bytes).digest('hex');

function guard() {
    const files = new Map();
    const helper = Buffer.from('test key helper');
    const self = Buffer.from('test guard');
    const config = Buffer.from(JSON.stringify({boot:'boot-a', files:{
        'home-key':sha(helper), 'device-home-session.cjs':sha(self)
    }}));
    files.set('session.json', config);
    files.set('home-key', helper);
    files.set('device-home-session.cjs', self);
    let now = 0, poll;
    const actions = [], messages = [];
    const child = Object.assign(new EventEmitter(), {
        connected:true, send(message) { messages.push(message); }, kill() {}
    });
    const timer = {unref() {}};
    const fakeFS = {
        constants:fs.constants, openSync:name=>name, closeSync() {},
        fstatSync:name=>({isFile:()=>true, uid:0, gid:0, nlink:1, size:files.get(name).length,
            mode:name==='session.json'?0o600:name==='home-key'?0o555:0o444}),
        readdirSync:()=>['event1'], existsSync:name=>files.has(name),
        readFileSync:name=>name==='/proc/sys/kernel/random/boot_id'?'boot-a':
            name.endsWith('/device/name')?'Hisense Consumer Control':files.get(name),
        writeFileSync:(name,bytes)=>files.set(name,bytes),
        renameSync:(from,to)=>{ files.set(to,files.get(from)); files.delete(from); }
    };
    const proc = Object.assign(new EventEmitter(), {argv:['node','guard.cjs','guard',sha(config),'use'],
        getuid:()=>0, hrtime:{bigint:()=>BigInt(now)*1000000n}});
    const cp = {spawn:()=>child, spawnSync:()=>({status:0,stdout:'{"homeCode":102,"sourceCode":79}'})};
    const context = vm.createContext({process:proc, Buffer, require:k=>k==='fs'?fakeFS:k==='child_process'?cp:require(k),
        setInterval:fn=>{poll=fn;return timer;}, clearInterval(){}, setTimeout:()=>timer});
    script.runInContext(context);
    // Replace only the terminal vendor key call. All decisions and receipts run in the real guard.
    context.key = code => actions.push(code);
    return {actions,messages, report:state=>child.emit('message',state), advance:ms=>{now+=ms;poll();},
        savedState:()=>JSON.parse(files.get('state.private.json')),
        async exit(){child.emit('exit',0);await new Promise(r=>setImmediate(r));return JSON.parse(files.get('result.private.json'));}
    };
}
const dock = {paired:true, opened:true, front:'arcglass', view:{document:1}, keyArmed:true};

test('a catalogue reorder is saved when the same dock tile keeps focus', async()=>{
    const g=guard();
    const view={document:1,slot:0,selection:'YouTube',apps:4,dockIds:['3','1'],appIds:['3','1','15','16']};
    g.report({...dock,view});
    const reordered={...view,dockIds:['3','15'],appIds:['3','15','16','1']};
    g.report({...dock,view:reordered});
    assert.deepEqual(g.savedState().view,reordered);
    await g.exit();
});

test('pairing, foreground, a confirmed dock and a working key helper are all needed at startup', async()=>{
    for (const incomplete of [{paired:false}, {front:'stock'}, {view:null}, {keyArmed:false}]) {
        const g=guard();g.report({...dock,...incomplete});
        g.advance(29999);assert.deepEqual(g.messages,[]);
        g.advance(1);g.advance(1000);assert.deepEqual(g.messages,['stop']);
        const result=await g.exit();
        assert.equal(result.reason,'startup timed out');
        assert.equal(result.startupReady,false);assert.equal(result.mappingRestored,true);
        assert.deepEqual(g.actions,['f005']);
    }
});
test('a failed startup before opening ArcGlass leaves the stock keys and screen alone',async()=>{
    const g=guard();g.report({paired:false,opened:false,front:null});g.advance(30000);
    const result=await g.exit();
    assert.equal(result.startupReady,false);assert.equal(result.mappingRestored,true);
    assert.deepEqual(g.actions,[]);
});
test('a user who chose an input or external app during incomplete startup keeps that foreground',async()=>{
    for(const front of ['other','youtube','app:55']){
        const g=guard();g.report({...dock,keyArmed:false});g.report({front});
        g.advance(30000);await g.exit();assert.deepEqual(g.actions,[]);
    }
});
test('a ready session can spend longer than the startup deadline in another app',async()=>{
    const g=guard();g.report(dock);g.report({front:'youtube',view:null,keyArmed:false});
    g.advance(120000);assert.deepEqual(g.messages,[]);
    const result=await g.exit();assert.equal(result.startupReady,true);
});
