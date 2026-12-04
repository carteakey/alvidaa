'use strict';
const {test} = require('node:test');
const assert = require('node:assert/strict');
const {EventEmitter} = require('node:events');
const {PassThrough, Writable} = require('node:stream');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const program = new vm.Script(fs.readFileSync(path.join(__dirname,'../native/device-home-session.cjs'),'utf8'));
const hash = b => crypto.createHash('sha256').update(b).digest('hex');
const tick = () => new Promise(resolve => setImmediate(resolve));

// Exercise the shipped session against scripted child-process pipes. All input
// descriptors, key maps, foreground notifications and clocks belong to this test.
function session() {
    const files = {'home-key': Buffer.from('test helper'), 'panel-control': Buffer.from('test controller')};
    files['session.json'] = Buffer.from(JSON.stringify({boot:'test-boot', files:{
        'home-key':hash(files['home-key']), 'panel-control':hash(files['panel-control'])
    }}));
    const mockFs = {
        constants:fs.constants, openSync:file=>file, closeSync(){},
        fstatSync:file=>({isFile:()=>true, uid:0, gid:0, nlink:1, mode:file==='session.json'?0o600:0o555, size:files[file].length}),
        readFileSync:file=>file==='/proc/sys/kernel/random/boot_id'?'test-boot':file.endsWith('/device/name')?'Hisense Consumer Control':files[file],
        readSync:(file,buf,offset,length,position)=>files[file].copy(buf,offset,position,position+length),
        readdirSync:()=>['event1']
    };
    const children=[];
    function spawn(exe,args) {
        const p=Object.assign(new EventEmitter(),{args,lines:[],stdout:new PassThrough(),stderr:new PassThrough()});
        p.stdin=new Writable({write(chunk,enc,done){p.lines.push(chunk.toString());done();}});
        const orderStream=Object.assign(new EventEmitter(),{replies:[],pause(){},resume(){},
            write(data,done){this.replies.push(data);done();},destroy(){this.destroyed=true;}});
        p.stdio=[p.stdin,p.stdout,p.stderr,null,orderStream];
        p.kill=()=>{p.killed=true;return true;};
        p.report=(event,value)=>p.stdout.write(JSON.stringify({event,value})+'\n');
        p.action=action=>p.stdout.write(JSON.stringify({event:'action',action,monoMs:Number(process.hrtime.bigint()/1000000n)})+'\n');
        p.close=()=>{p.stdout.end();p.stderr.end();p.emit('close',0);};
        children.push(p);
        return p;
    }
    const cp={spawn,spawnSync:()=>({status:0,stdout:'{"homeCode":102,"sourceCode":79}'})};
    const states=[];
    const proc=Object.assign(new EventEmitter(),{
        argv:['node','session.js','session',hash(files['session.json']),'use'],
        getuid:()=>0,hrtime:process.hrtime,connected:true,
        send:v=>states.push(JSON.parse(JSON.stringify(v)))
    });
    const timer=()=>({unref(){}});
    program.runInNewContext({require:k=>k==='fs'?mockFs:k==='child_process'?cp:require(k),process:proc,
        setInterval:timer,clearInterval(){},setTimeout:timer,clearTimeout(){},Buffer});
    const controller=children[0];
    const foreground=front=>controller.report('foreground',front);
    function arm(front,visit){foreground(front);controller.report('arm',{front,visit});}
    const view=(document,selection)=>controller.report('view',{event:'ready',document,selection});
    return {children,controller,states,arm,foreground,view,files};
}

test('the order reader serves current app positions over the controller pipe',()=>{
    const s=session(), stream=s.controller.stdio[4];
    const path='/APPS/hisenseUI_shared_data/launcher/appsSeqInfo.json';
    for (const id of ['one','two']) {
        const rows=[{appId:id,url:id,isFav:false}];
        s.files[path]=Buffer.from(JSON.stringify(rows));
        stream.emit('data',Buffer.from([1]));
        const reply=stream.replies.at(-1);
        assert.equal(reply.readUInt32BE(),reply.length-4);
        assert.deepEqual(JSON.parse(reply.subarray(4).toString()),rows);
    }
    s.files[path]=Buffer.from('[{"unrelated":true}]');
    stream.emit('data',Buffer.from([1]));
    assert.deepEqual(stream.replies.at(-1),Buffer.alloc(4));
    stream.emit('data',Buffer.from('another path'));
    assert.equal(stream.destroyed,true);
});

test('daily HOME uses the active installed-app visit and releases the key for stock',async()=>{
    const s=session();
    assert.ok(s.controller.args.includes('app-returns'));
    s.foreground('arcglass');s.view(1,'Nuvio');
    let visit=2;
    const apps=['app:sidee_nuvio_linux','app:2568','app:1','app:351','app:2256','app:future','youtube'];
    for(const front of apps){
        s.arm(front,visit);await tick();
        const watcher=s.children.at(-1);
        assert.equal(watcher.args[0],front==='youtube'?'--youtube-home-back-watch':'--app-home-watch');
        watcher.report('ready');watcher.action('home');watcher.action('home');await tick();
        assert.equal(s.controller.lines.filter(x=>x==='return '+visit+'\n').length,1);
        s.controller.report('requested','return');s.foreground('arcglass');s.view(visit+1,'Nuvio');
        assert.ok(watcher.killed);watcher.close();await tick();
        assert.equal(s.states.at(-1).lastReturn.from,front);
        assert.equal(s.states.at(-1).lastReturn.selection,'Nuvio');
        visit+=2;
    }
    const messages=s.controller.lines.slice(), count=s.children.length;
    s.foreground('stock');s.foreground('other');await tick();
    assert.deepEqual(s.controller.lines,messages);
    assert.equal(s.children.length,count);
    assert.equal(s.states.at(-1).keyArmed,false);
});

test('a pass-through BACK waits for a confirmed exit and a retiring watcher cannot claim the next app',async()=>{
    const s=session();
    s.foreground('arcglass');s.view(1,'Nuvio');
    s.arm('youtube',2);await tick();
    const youtube=s.children.at(-1);youtube.report('ready');youtube.action('back');await tick();
    assert.deepEqual(s.controller.lines,['back 2\n']);
    assert.equal(s.states.at(-1).front,'youtube');
    s.foreground('stock');s.controller.report('requested','exit-back');
    s.foreground('arcglass');s.view(2,'Nuvio');
    assert.deepEqual(s.states.at(-1).lastReturn,{from:'youtube',action:'BACK exit',selection:'Nuvio',document:2});
    s.arm('app:1',5);
    assert.equal(s.children.at(-1),youtube);
    youtube.action('home');youtube.close();await tick();
    const netflix=s.children.at(-1);assert.notEqual(netflix,youtube);
    netflix.report('ready');
    s.arm('app:351',6);netflix.action('home');netflix.close();await tick();
    const apple=s.children.at(-1);apple.report('ready');apple.action('home');await tick();
    assert.deepEqual(s.controller.lines,['back 2\n','return 6\n']);
});


test('INPUT is armed only for a waiting ArcGlass document and never claims HOME',async()=>{
 const s=session();s.foreground('arcglass');s.view(1,'Nuvio');
 s.controller.report('input-ready',0);await tick();assert.equal(s.children.length,1);
 s.controller.report('input-ready',1);await tick();
 const source=s.children.at(-1);assert.equal(source.args[0],'--arcglass-source-watch');
 source.report('ready');source.action('sources');await tick();
 assert.equal(s.controller.lines.at(-1),'sources\n');
 source.action('home');await tick();assert.ok(!s.controller.lines.some(x=>x.startsWith('return')));
 s.foreground('stock');assert.ok(source.killed);
 source.action('sources');await tick();assert.equal(s.controller.lines.filter(x=>x==='sources\n').length,1);
 source.close();await tick();
 s.controller.report('input-ready',1);await tick();assert.equal(s.children.length,2);
});
