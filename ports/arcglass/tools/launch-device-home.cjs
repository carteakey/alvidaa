'use strict';
// Invoked once through the owner's administrative session. The running app and
// its stock recovery guard use only TV resources after this command exits.
const fs=require('fs'), cp=require('child_process'), crypto=require('crypto'), zlib=require('zlib');
const {O_NOFOLLOW,O_DIRECTORY,O_RDONLY}=fs.constants;
const hash=b=>crypto.createHash('sha256').update(b).digest('hex');
const [operation,stage,identity,mode]=process.argv.slice(1);
if(!/^\/var\/local\/arcglass-device-home-[0-9a-f]{24}$/.test(stage))throw Error('Invalid release path');
function pin(){
    const fd=fs.openSync(stage,O_RDONLY|O_DIRECTORY|O_NOFOLLOW),s=fs.fstatSync(fd);
    if(s.uid!==0||s.gid!==0||(s.mode&511)!==0o755)throw Error('Unexpected app directory');
    process.chdir('/proc/self/fd/'+fd);
    return [s.dev,s.ino].join('-');
}
function result(name){
    if(!fs.existsSync(name))return null;
    const fd=fs.openSync(name,O_RDONLY|O_NOFOLLOW);
    try{
        const s=fs.fstatSync(fd);
        if(!s.isFile()||s.uid!==0||(s.mode&511)!==0o600||s.size>16384)throw Error('Unexpected receipt');
        return JSON.parse(fs.readFileSync(fd,'utf8'));
    }finally{fs.closeSync(fd);}
}
if(operation==='rounds'){
    if(pin()!==identity || !['handset-four','handset-twenty'].includes(mode))throw Error('Different series');
    const final=result('result.private.json');
    if(!final || !Array.isArray(final.trial?.rounds) || final.trial.rounds.length>(mode==='handset-four'?4:20))throw Error('Incomplete series');
    console.log(JSON.stringify(final.trial.rounds.map((v,i)=>{
        const num=i+1,r=result('round-'+String(num).padStart(2,'0')+'.private.json');
        if(!r || r.number!==num || v.number!==num || r.clock?.kernelUs!==v.kernelUs)throw Error('Different handset round');
        return r;
    })));
}else if(operation==='status'||operation==='stop'){
    if(pin()!==identity)throw Error('Different app directory');
    const session = result('session.json');
    if (!session || typeof session.boot !== 'string') throw Error('Missing session boot identity');
    const finished = result('result.private.json');
    const boot = fs.readFileSync('/proc/sys/kernel/random/boot_id', 'utf8').trim();
    if (session.boot !== boot) {
        const expired = {mode, boot:session.boot, reason:'session ended at an earlier boot',
            childCode:null, trial:null, mappingRestored:null, fallback:null, lastFront:null};
        console.log(JSON.stringify({previousBoot:true, state:null, result:finished || expired}));
    } else {
        if (operation === 'stop' && !fs.existsSync('STOP')) {
            fs.writeFileSync('STOP', 'stop\n', {flag:'wx', mode:0o600});
        }
        console.log(JSON.stringify({state:result('state.private.json'), result:finished}));
    }
}else{
    if(operation!=='start'||!['use','handset','compare-handset','handset-four','handset-twenty','rehearse','soak','tiles','resident-baseline','resident-cache'].includes(mode)||!/^[a-f0-9]{64}$/.test(identity))
        throw Error('Invalid release request');
    const input=fs.readFileSync(0);if(input.length>20<<20||hash(input)!==identity)throw Error('Release transfer differs');
    const data=JSON.parse(zlib.gunzipSync(input,{maxOutputLength:23<<20})),manifest=data.assets;
    const legacyPath='/APPS/arcglass-routing/config.json';
    const legacy=fs.existsSync(legacyPath) ? JSON.parse(fs.readFileSync(legacyPath)) : {enabled:false,returnOnExit:false,autostart:false};
    if([legacy.enabled,legacy.returnOnExit,legacy.autostart].some(k=>k!==false)||fs.existsSync('/APPS/arcglass-routing/enabled'))throw Error('Another HOME handler is active');
    const ports=['1F98','4952']; // 8088 and 18770
    for(const net of ['tcp','tcp6'])for(const row of fs.readFileSync('/proc/net/'+net,'utf8').split('\n')){
        const f=row.trim().split(/\s+/);if(f[3]==='0A'&&ports.includes(f[1].split(':')[1]))throw Error('ArcGlass ports occupied');
    }
    const registry=JSON.parse(fs.readFileSync('/APPS/websdk/Appinfo.json')).AppInfo.filter(a=>a.Id==='arcglass-launcher');
    if(registry.length!==1||registry[0].URL!=='http://127.0.0.1:8088/')throw Error('Registered launcher URL differs');
    const df=fs.statfsSync('/var/local');
    if(df.bsize*df.bavail<180*1024*1024+input.length*3)throw Error('Insufficient app storage');
    if(!/^\/var\/local\/arcglass-auth-[a-f0-9]{16}$/.test(data.keys)||!/^[a-f0-9]{64}$/.test(data.pairDigest))
        throw Error('Existing TV pairing required');
    const expected=['panel-control','home-key','device-home-session.cjs','web/index.html','web/device-host.js','web/source-picker.js','web/wallpaper-picker.js'];
    if(Object.hasOwn(data.files,'web/wallpaper-frost.json'))expected.push('web/wallpaper-frost.json');
    const rawAssets=Buffer.from(manifest,'base64'),art=JSON.parse(rawAssets);
    if(Object.keys(art).length>512) throw Error('Too many assets');
    for(const [n,a] of Object.entries(art)){
        if(!n.includes('/'))continue;
        if(!/^(icons|wallpapers)\/(?:[A-Za-z0-9_-]+\/)*[A-Za-z0-9_-][A-Za-z0-9_.-]*\.(png|jpe?g|webp|svg)$/.test(n) ||
            n.includes('..') || !a || !Number.isSafeInteger(a.bytes) || a.bytes<1 || a.bytes>(8<<20))throw Error('Invalid asset');
        expected.push('web/'+n);
    }
    if(Object.keys(data.files).sort().join()!==expected.sort().join())throw Error('Unexpected package contents');
    fs.mkdirSync(stage,{mode:0o755});const id=pin();fs.mkdirSync('web',{mode:0o755});
    const boot=fs.readFileSync('/proc/sys/kernel/random/boot_id','utf8').trim();
    const cfg={boot,keys:data.keys,pairDigest:data.pairDigest,files:{},manifest:hash(rawAssets)};
    for(const n of expected){
        const b=Buffer.from(data.files[n],'base64');
        if(n.startsWith('web/') && (art[n.slice(4)]?.sha!==hash(b)||art[n.slice(4)].bytes!==b.length))throw Error('Page manifest differs');
        const perms=['home-key','panel-control'].includes(n)?0o555:0o444;
        if(n.startsWith('web/') && n.slice(4).includes('/'))fs.mkdirSync(require('path').dirname(n),{mode:0o755,recursive:true});
        fs.writeFileSync(n,b,{flag:'wx',mode:perms});fs.chmodSync(n,perms);cfg.files[n]=hash(b);
    }
    fs.writeFileSync('assets.json',rawAssets,{flag:'wx',mode:0o444});
    const config=Buffer.from(JSON.stringify(cfg));fs.writeFileSync('session.json',config,{flag:'wx',mode:0o600});
    const fd=fs.openSync('device-home-session.cjs',O_RDONLY|O_NOFOLLOW);
    try{
        if(hash(fs.readFileSync(fd))!==cfg.files['device-home-session.cjs'])throw Error('Guardian verification failed');
        const guard=cp.spawn(process.execPath,['/proc/self/fd/3','guard',hash(config),mode],{detached:true,
            env:{PATH:'/usr/local/bin:/bin',LD_LIBRARY_PATH:'/mnt/tvroot/usrlocal/lib:/mnt/tvroot/lib'},
            stdio:['ignore','ignore','ignore',fd]});
        guard.unref();
    }finally{fs.closeSync(fd);}
    console.log(JSON.stringify({identity:id,boot}));
}
