'use strict';
/* The parent owns stock recovery. The child coordinates the registered app and
 * the one-key helper. Both inherit the pinned release as their working directory. */
const fs = require('fs');
const cp = require('child_process');
const crypto = require('crypto');
const readline = require('readline');
const { O_RDONLY, O_NOFOLLOW, O_NONBLOCK } = fs.constants;
const mono = () => Number(process.hrtime.bigint() / 1000000n);
const system = {PATH:'/usr/local/bin:/bin',LD_LIBRARY_PATH:'/mnt/tvroot/usrlocal/lib:/mnt/tvroot/lib'};
const [role, digest, mode] = process.argv.slice(2);
const appReturns=mode==='use'||mode==='tiles';
function external(front){return front==='youtube'||(appReturns && typeof front==='string'&&front.startsWith('app:'));}
if (!['guard','session'].includes(role) || !['rehearse','soak','handset','compare-handset','handset-four','handset-twenty','tiles','use','resident-baseline','resident-cache'].includes(mode) ||
    !/^[0-9a-f]{64}$/.test(digest) || process.getuid() !== 0) throw Error('Invalid ArcGlass session');
function checked(file, sum, perms) {
    const fd = fs.openSync(file,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    try {
        const s = fs.fstatSync(fd);
        if (!s.isFile() || s.uid !== 0 || s.gid !== 0 || s.nlink !== 1 ||
            (s.mode & 511) !== perms || s.size > 16*1024*1024) throw Error('Unexpected release file');
        const b = fs.readFileSync(fd);
        if (crypto.createHash('sha256').update(b).digest('hex') !== sum) throw Error('Release file changed');
        return {fd,bytes:b};
    } catch (error) { fs.closeSync(fd); throw error; }
}
function privateConfig() {
    const f = checked('session.json',digest,0o600);
    try { return JSON.parse(f.bytes); } finally { fs.closeSync(f.fd); }
}
const resident=mode==='resident-baseline'||mode==='resident-cache';
const seriesSize=mode==='handset-four'?4:mode==='handset-twenty'?20:0;
const handset=mode==='handset'||mode==='compare-handset'||seriesSize>0;
const rehearsal=mode==='rehearse'||mode==='soak';
const timing=resident||rehearsal||handset||mode==='tiles';
const cfg=privateConfig();
if (cfg.boot !== fs.readFileSync('/proc/sys/kernel/random/boot_id','utf8').trim()) throw Error('Different boot');
function save(name, value) {
    const tmp = name+'.'+crypto.randomBytes(5).toString('hex');
    fs.writeFileSync(tmp,JSON.stringify(value)+'\n',{flag:'wx',mode:0o600});
    fs.renameSync(tmp,name);
}
const oem = '/mnt/tvroot/usrlocal/bin/inputkeyevent';
function key(code) {
    if (!['f000','f001','f005','f00b','f012','f082'].includes(code)) throw Error('Unknown navigation action');
    const f = checked(oem,'806c7e1d4690b56d7e43119fa6c128131d356e8fdf2d98b4299332034fabdcc6',0o555);
    try {
        const result=cp.spawnSync('/proc/self/fd/3',[code],{env:system,timeout:2000,stdio:['ignore','ignore','ignore',f.fd]});
        if(result.error || result.status!==0)throw Error('Stock navigation '+code+' failed '+(result.error?.code||result.signal||result.status));
    } finally { fs.closeSync(f.fd); }
}
function remote() {
    const nodes=fs.readdirSync('/sys/class/input').filter(n=>/^event\d+$/.test(n) &&
        fs.readFileSync('/sys/class/input/'+n+'/device/name','utf8').trim()==='Hisense Consumer Control');
    if(nodes.length!==1)throw Error('Paired media remote unavailable');
    return '/dev/input/'+nodes[0];
}
function stockMapping() {
    const f=checked('home-key',cfg.files['home-key'],0o555);
    try {
        const r=cp.spawnSync('/proc/self/fd/3',['--describe',remote()],{env:system,encoding:'utf8',timeout:1700,stdio:['ignore','pipe','ignore',f.fd]});
        if(r.error || r.status!==0)return false;
        const v=JSON.parse(r.stdout);
        return v.homeCode===102 && v.sourceCode===79;
    } finally {fs.closeSync(f.fd);}
}
// Read just the app order for the paired controller. VIDAA may replace the
// preference file during a move, so open it afresh for every request.
function readSavedAppOrder() {
    const fd=fs.openSync('/APPS/hisenseUI_shared_data/launcher/appsSeqInfo.json',O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    try {
        const stat=fs.fstatSync(fd);
        if(!stat.isFile() || stat.size<2 || stat.size>4*1024*1024) return null;
        const raw=Buffer.alloc(stat.size);
        let offset=0;
        while(offset<raw.length) {
            const count=fs.readSync(fd,raw,offset,raw.length-offset,offset);
            if(!count)return null;
            offset+=count;
        }
        const rows=JSON.parse(raw.toString('utf8'));
        if(!Array.isArray(rows) || !rows.length || rows.length>8192) return null;
        const valid=rows.every(row=>row && typeof row.appId==='string' && row.appId.length>0 &&
            row.appId.length<=128 && typeof row.url==='string' && typeof row.isFav==='boolean' &&
            Object.keys(row).every(k=>k==='appId' || k==='url' || k==='isFav'));
        return valid ? rows.map(({appId,url,isFav})=>({appId,url,isFav})) : null;
    } finally { fs.closeSync(fd); }
}
function serveAppOrder(stream) {
    stream.on('error',()=>{});
    stream.on('data',request=>{
        if(request.length!==1 || request[0]!==1){stream.destroy();return;}
        stream.pause();
        let rows=null;
        try { rows=readSavedAppOrder(); } catch {}
        const body=rows ? Buffer.from(JSON.stringify(rows)) : Buffer.alloc(0);
        const size=Buffer.alloc(4);size.writeUInt32BE(body.length);
        stream.write(Buffer.concat([size,body]),()=>{if(!stream.destroyed)stream.resume();});
    });
}
function delay(ms){return new Promise(resolve=>setTimeout(resolve,ms));}
async function guardian(){
    if (!stockMapping()) throw Error('Default HOME/SOURCE mapping required');
    let last={front:null,opened:false}, why='session ended', ended=false;
    // Allow the paired controller, focused dock and remote helper to start together.
    // Once ready, leaving the dock for an app or stock must not restart this timer.
    const startupLimitMs = 30000;
    let startupReady = false;
    const began=mono(), f=checked('device-home-session.cjs',cfg.files['device-home-session.cjs'],0o444);
    const child=cp.spawn(process.execPath,['/proc/self/fd/4','session',digest,mode],
        {env:system,stdio:['ignore','ignore','ignore','ipc',f.fd]});
    fs.closeSync(f.fd);
    const done=new Promise(resolve=>{child.once('exit',resolve);child.once('error',()=>resolve(1));});
    let marker='';
    child.on('message',v=>{
        last={...last,...v};
        if (mode === 'use') {
            if (!ended && last.paired && last.front === 'arcglass' && last.keyArmed &&
                Number.isSafeInteger(last.view?.document) && last.view.document > 0) {
                startupReady = true;
            }
            last.startupReady = startupReady;
        }
        const view=last.view;
        const next=JSON.stringify([last.paired,last.opened,last.front,last.keyArmed,
            view?.document,view?.slot,view?.selection,view?.dockIds,view?.apps,view?.appIds,last.lastReturn,last.standby,last.error]);
        if(mode!=='use'||marker!==next)save('state.private.json',last);
        marker=next;
    });
    function stop(reason) {
        if(ended)return;
        ended=true;why=reason;
        if(child.connected)child.send('stop',()=>{});
        const timer=setTimeout(()=>child.kill('SIGTERM'),1100);timer.unref();
        const kill=setTimeout(()=>child.kill('SIGKILL'),3200);kill.unref();
    }
    process.on('SIGTERM',()=>stop('stopped'));
    process.on('SIGINT',()=>stop('stopped'));
    const poll=setInterval(()=>{
        if(fs.existsSync('STOP'))stop('stopped');
        else if (mode === 'use' && !startupReady && mono() - began >= startupLimitMs) {
            stop('startup timed out');
        }
        else if(mode!=='use' && mono()-began>(seriesSize?90000+seriesSize*25000:handset?150000:mode==='soak'?230000:mode==='tiles'?150000:65000))stop('trial expired');
    },mode==='use'?1000:200);
    const code=await done;clearInterval(poll);ended=true;
    let keys=false;
    for(let i=0;i<16;i++){try{keys=stockMapping();}catch{}if(keys)break;await delay(170);}
    let fallback='already stock or other app';
    const startupIncomplete = mode === 'use' && !startupReady;
    // An accepted open can precede its foreground report. Recover this case too.
    const awaitingForeground = startupIncomplete && (last.front === null || last.front === 'stock');
    if(last.opened && (last.front==='arcglass'||awaitingForeground||(!startupIncomplete && external(last.front))||(mode==='tiles' && last.front!=='stock'))){
        try {key('f005');fallback='stock HOME requested';}catch{fallback='stock HOME request failed';}
    }
    save('result.private.json',{mode,boot:cfg.boot,reason:last.error||why,childCode:code,
        trial:last.trial||null,mappingRestored:keys,fallback,lastFront:last.front,
        ...(mode === 'use' ? {startupReady} : {})});
}
async function session(){
    const state={mode,front:null,opened:false,paired:false,view:null,keyArmed:false,trial:null,error:null};
    const trial=mode==='use'?null:{home:null,foregroundMs:null,focusMs:null,returned:null,firstArrow:null};
    state.trial=trial;
    let stockObserver=null;
    let controller,mapper,heartbeat=null,lease=null,closing=false,lastDoc=0,originDoc=0,armedForVisit=false;
    let wanted=null;
    let qaPhase='select',desired=null,stageChanged=mono(),pending=false,askedStock=false;
    const started=mono();
    if(trial)trial.timeline=[];
    if(timing){trial.lifecycle=[];trial.profiles=[];}
    if(seriesSize)trial.rounds=[];
    const targets=['YouTube','Stremio','Netflix','Apple TV','Spotify','Nuvio'];
    let targetIndex=0, tileStep='select', lastDirection=null, lastPage=0, homeAt=0;
    if(mode==='tiles') trial.apps=[];
    function note(name){if(trial && trial.timeline.length<70)trial.timeline.push([mono()-started,name]);}
    const emit=()=>{if(process.connected)process.send(state,()=>{});};
    function done(message) {
        if(closing)return;
        closing=true;state.error=message||null;emit();release();
        if(stockObserver && !stockObserver.killed)stockObserver.kill('SIGTERM');
        if(controller){controller.stdin.end('close\n');const timer=setTimeout(()=>controller.kill('SIGTERM'),900);timer.unref();}
    }
    function release(){
        clearInterval(heartbeat);heartbeat=null;state.keyArmed=false;
        if(mapper && !mapper.killed)mapper.kill('SIGTERM');
    }
    function child(name,args,user,receive,onExit){
        const f=checked(name,cfg.files[name],0o555);
        let p;
        const shareOrder=name==='panel-control' && appReturns;
        const stdio=['pipe','pipe','pipe',f.fd];
        if(shareOrder)stdio.push('pipe');
        const env=shareOrder ? {...system,ARCGLASS_ORDER_CHANNEL:'1'} : system;
        try{p=cp.spawn('/proc/self/fd/3',args,{env,...user,stdio});}
        finally{fs.closeSync(f.fd);}
        if(shareOrder)serveAppOrder(p.stdio[4]);
        p.stdin.on('error',()=>{});
        const lines=readline.createInterface({input:p.stdout});
        lines.on('line',s=>{try{if(s.length>4096)throw Error('Unexpected report');receive(JSON.parse(s));}catch(e){done(e.message);}});
        let diagnostic='';
        p.stderr.on('data',chunk=>{
            const s=chunk.toString().toLowerCase();
            for(const label of ['credential','paired','manifest','asset','permission','address already in use','remote mapping','operation not permitted','lock','unexpected directory','process identity','capabilit','no-new-privileges'])if(s.includes(label))diagnostic=label;
        });
        p.once('error',()=>done(name+' unavailable'));
        p.once('close',(code)=>onExit(code,diagnostic));return p;
    }
    function beginReturn(kind,from,at,kernelUs){
        pending=true;armedForVisit=false;originDoc=lastDoc;homeAt=at;
        lease={started:at,foreground:false,view:false,kind,from,visit:wanted?.visit};
        if(trial){trial.home=kind;trial.initialDocument=originDoc;
            if(timing)trial.clock={originMonoMs:at,kernelUs:Number.isSafeInteger(kernelUs)?kernelUs:null,handlerMonoMs:mono()};
        }
    }
    function home(kind,at,kernelUs){
        if(!wanted||!external(state.front)||!armedForVisit||pending)return;
        beginReturn(kind,state.front,at,kernelUs);
        controller.stdin.write(appReturns?'return '+wanted.visit+'\n':'return\n');emit();
    }
    function recordRound(){
        const n=trial.rounds.length+1, v=trial.returned;
        if(!v || !trial.clock?.kernelUs || trial.home!=='physical HOME')throw Error('Handset round lacks a physical return');
        const profiles=trial.profiles.filter(p=>p.document===v.document);
        save('round-'+String(n).padStart(2,'0')+'.private.json',{...trial,rounds:undefined,number:n});
        trial.rounds.push({number:n,kernelUs:trial.clock.kernelUs,handlerMs:trial.clock.handlerMonoMs,
            startMs:trial.clock.originMonoMs,publishMs:trial.requestMs,foregroundMs:trial.foregroundMs,
            focusMs:trial.focusMs,selection:v.selection,sameDocument:v.sameDocument,
            paint:profiles.some(p=>p.page.contentPaint>0),firstArrow:trial.firstArrow});
        emit();
        return n;
    }
    function finishRound(){
        const n=recordRound();
        if(n===seriesSize){qaPhase='fallback';stageChanged=mono();key('f005');return;}
        trial.timeline=[];trial.lifecycle=[];trial.profiles=[];trial.home=null;trial.returned=null;
        trial.firstArrow=null;trial.foregroundMs=null;trial.focusMs=null;trial.paint=null;trial.clock=null;
        qaPhase='select';stageChanged=mono();desired=null;
    }
    function stockReference(){
        if(!stockMapping())throw Error('Stock HOME required for reference');
        qaPhase='stock-reference';
        trial.stockReference={method:'physical HOME',youtubeMonoMs:null,stockMonoMs:null,kernelUs:null,seenMonoMs:null};
        stockObserver=child('home-key',['--observe-stock-home',remote()],{},v=>{
            if(v.event==='ready'){
                note('stock reference YouTube shortcut');key('f082');
            }else if(v.event==='stock-home'){
                trial.stockReference.kernelUs=v.kernelUs;trial.stockReference.seenMonoMs=v.monoMs;
                note('observed unmodified stock HOME');emit();
            }
        },code=>{stockObserver=null;if(!closing && code!==0)done('Stock HOME observer ended '+code);});
    }
    function arm(){
        if(!wanted || wanted.front!==state.front || !state.opened || !lastDoc || mapper || closing || pending)return;
        const visit=wanted;
        const dev=remote();
        if(!stockMapping())throw Error('Stock key mapping changed');
        armedForVisit=true;
        const watch=visit.front==='arcglass'?'--arcglass-source-watch':appReturns && visit.front==='youtube'?'--youtube-home-back-watch':appReturns?'--app-home-watch':'--youtube-home-watch';
        mapper=child('home-key',[watch,dev],{},v=>{
            if(v.event==='action'&&v.action==='back'&&watch==='--youtube-home-back-watch'&&Number.isSafeInteger(v.monoMs)&&mono()-v.monoMs<1000){
                controller.stdin.write('back '+visit.visit+'\n');
            }
            if(wanted!==visit||closing)return;
            if(v.event==='ready'){state.keyArmed=true;stageChanged=mono();emit();}
            if(v.event==='action'&&v.action==='sources'&&visit.front==='arcglass')controller.stdin.write('sources\n');
            if(v.event==='action'&&v.action==='home'&&Number.isSafeInteger(v.monoMs))home('physical HOME',v.monoMs,v.kernelUs);
        },(code,diagnostic)=>{
            mapper=null;clearInterval(heartbeat);heartbeat=null;state.keyArmed=false;emit();
            if(!closing && wanted===visit && armedForVisit)done('HOME helper exited '+(diagnostic||code));
            else if(wanted!==visit)arm();
        });
        mapper.stdin.write('H');heartbeat=setInterval(()=>{if(mapper)mapper.stdin.write('H');},900);
    }
    function handle(v){
        if(closing)return;
        if(v.event==='pair-renewal'){
            state.pairRenewal=v.value;
            if(trial)trial.pairRenewal=v.value;
        }
        if(v.event==='paired')state.paired=true;
        if(mode==='use' && (v.event==='tv-state' || (v.event==='requested' && v.value==='standby-wake') || v.event==='standby-unavailable')){
            if(!state.standby)state.standby={requests:0,recent:[]};
            const label=v.event==='tv-state'?v.value:v.event==='requested'?'open-arcglass':'open-failed';
            if(v.event==='requested')state.standby.requests++;
            state.standby.recent.push({state:label,ms:mono()-started});
            if(state.standby.recent.length>12)state.standby.recent.shift();
        }
        if(appReturns && v.event==='input-ready' && state.front==='arcglass' && v.value===lastDoc){
            if(!wanted)wanted={front:'arcglass',visit:lastDoc};
            arm();return;
        }
        if(v.event==='input-closed' && wanted?.front==='arcglass' && wanted.visit===v.value){
            wanted=null;armedForVisit=false;release();
        }
        if(v.event==='sources' && v.value==='unavailable') {done('Sources document unavailable');return;}
        if(timing && v.event==='profile'){
            if(trial.profiles.length<8)trial.profiles.push({...v.value,receivedMonoMs:mono()});
            emit();return;
        }
        if(timing && v.event==='document-served')note('HTML document '+v.value);
        if(timing && v.event==='lifecycle' && trial.lifecycle.length<40){
            trial.lifecycle.push({...v.value,receivedMs:mono()-started,front:state.front});
            emit();
        }
        if(v.event==='foreground'||v.event==='requested'||v.event==='arm')note(v.event+' '+v.value);
        if(v.event==='view')note(v.value.event+' '+v.value.selection);
        if(mode==='tiles' && (v.event==='tile-request'||v.event==='tile-foreground')){
            note(v.event+' '+v.value);
            const test=trial.apps[targetIndex];
            if(test && test.name===v.value){
                if(v.event==='tile-request')test.requested=true;
                else test.confirmed=true;
            }
        }
        if(v.event==='foreground'){
            wanted=null;armedForVisit=false;release();
            state.front=v.value;
            if(seriesSize && state.front==='stock' && state.opened && qaPhase!=='fallback'){
                if(trial.returned && trial.clock?.kernelUs && !trial.rounds.some(r=>r.kernelUs===trial.clock.kernelUs))recordRound();
                done('Stock Home selected during handset series');return;
            }
            if(qaPhase==='stock-reference'){
                if(v.value==='youtube')trial.stockReference.youtubeMonoMs=mono();
                if(v.value==='stock' && trial.stockReference.youtubeMonoMs)trial.stockReference.stockMonoMs=mono();
            }
            if(lease && external(state.front) && state.front!==lease.from){lease=null;pending=false;}
            if(state.front==='stock'&&!state.opened && !pending){pending=true;controller.stdin.write('open\n');}
            if(state.front==='arcglass'){
                state.opened=true;pending=false;
                if(lease && !lease.foreground){lease.foreground=true;if(trial)trial.foregroundMs=mono()-lease.started;}
            }
        }
        if(v.event==='requested' && v.value==='open')state.opened=true;
        if(v.event==='requested' && v.value==='exit-back'){
            beginReturn('BACK exit','youtube',mono());
        }
        if(v.event==='stale' && lease && v.value==='return '+lease.visit){
            lease=null;pending=false;arm();
        }
        if(v.event==='requested' && v.value==='return' && lease && trial)trial.requestMs=mono()-lease.started;
        if(v.event==='view' && v.value.event==='paint'){
            if(trial && homeAt && v.value.document!==originDoc && !trial.paint){
                trial.paint={document:v.value.document,navigationToPaintMs:Math.round(v.value.paintMs),reportAfterHomeMs:mono()-homeAt};
                emit();
            }
            return;
        }
        if(v.event==='view'){
            state.view=v.value;lastDoc=v.value.document;
            if(lease && !lease.view && v.value.event==='ready' &&
                (state.front==='arcglass' || lastDoc!==originDoc || (resident && trial.lifecycle.some(
                    e=>e.document===originDoc && (e.phase==='visible'||e.phase==='pageshow-restored') && e.receivedMs>=homeAt-started)))){
                lease.view=true;
                state.lastReturn={from:lease.from,action:lease.kind,selection:v.value.selection,document:lastDoc};
                if(trial){trial.focusMs=mono()-lease.started;trial.returned={...v.value,sameDocument:originDoc===lastDoc};}
            }
        }
        if(v.event==='arm'){
            const next=appReturns?v.value:{front:'youtube',visit:0};
            if(next?.front===state.front && Number.isSafeInteger(next.visit) && (!wanted||wanted.visit!==next.visit)){
                wanted=next;arm();
            }
        }
        if(v.event==='view' && wanted && !mapper && !pending)arm();
        if(v.event==='settings' && v.value==='menu' && state.front==='arcglass')key('f012');
        emit();
    }
    // Use the same dock and OK path as the owner. A foreground report must
    // match the installed app ID published by this specific document.
    function exerciseTile(view) {
        const name=targets[targetIndex], test=trial.apps[targetIndex];
        if(tileStep==='select'){
            if(state.front!=='arcglass'||view.document<=lastPage)return;
            const slot=view.dock?.indexOf(name);
            if(!Number.isInteger(slot)||slot<0)throw Error(name+' is missing from the dock');
            if(view.slot!==slot){
                if(lastDirection!==view.slot){
                    lastDirection=view.slot;stageChanged=mono();key(view.slot<slot?'f001':'f000');
                }else if(mono()-stageChanged>5000)throw Error('Remote did not reach '+name);
                return;
            }
            if(view.selection!==name)throw Error('Unexpected selected tile');
            trial.apps.push({name,slot,requested:false,confirmed:false});
            tileStep='open';lastPage=view.document;stageChanged=mono();note('OK '+name);key('f00b');
        }else if(tileStep==='open'){
            if(test.requested && test.confirmed && mono()-stageChanged>1700){
                if(!state.keyArmed){if(mono()-stageChanged>6500)throw Error(name+' HOME handler did not arm');return;}
                test.front=state.front;test.armed=true;trial.returned=null;trial.paint=null;
                home('software request',mono());tileStep='return';
                stageChanged=mono();
            }else if(mono()-stageChanged>13000)throw Error(name+' tile did not open');
        }else if(tileStep==='return' && trial.returned && state.front==='arcglass'){
            if(view.selection!==name || view.document===lastPage)throw Error(name+' tile focus was not restored');
            if(!trial.paint && mono()-homeAt<4500)return;
            test.returned=view.selection;test.document=view.document;
            if(++targetIndex===targets.length){key('f005');tileStep='stock';stageChanged=mono();}
            else{tileStep='select';lastDirection=null;}
        }else if(tileStep==='stock'){
            if(state.front==='stock'){
                trial.stockConfirmed=true;trial.passed=true;emit();done();return;
            }else if(mono()-stageChanged>8000)throw Error('Stock HOME did not return');
        }
    }
    controller=child('panel-control',['--device-home',cfg.keys,cfg.pairDigest,cfg.manifest,...(appReturns?['app-returns']:resident?[mode]:timing?['trace']:[])],{uid:65534,gid:65534},handle,
        (code,diagnostic)=>{if(!closing)done('App controller exited '+(diagnostic||code));});
    process.once('disconnect',()=>done('Supervisor disconnected'));
    process.on('message',value=>{if(value==='stop')done();});
    process.on('SIGTERM',()=>done());emit();
    try{
        while(!closing){
            await delay(mode==='use'?800:70);
            // Q0721 reports transitions and may ignore gettvstate on a stationary screen.
            if(state.paired && !state.opened && !pending && !state.front && mono()-started>1700){
                if(mode!=='use'&&!askedStock){askedStock=true;key('f005');}
                else if(mode==='use'||mono()-started>3200){pending=true;controller.stdin.write('open\n');}
            }
            if(!state.opened && mono()-started>12000 && mode!=='use'){done('Stock Home was unavailable for the trial');break;}
            if(lease && !lease.view && mono()-lease.started>9500){done('ArcGlass did not confirm a focused return');break;}
            if(lease && lease.foreground && lease.view)lease=null;
            if(!trial || !state.view)continue;
            const view=state.view;
            if(mode==='tiles'){exerciseTile(view);continue;}
            if(qaPhase==='stock-reference'){
                const r=trial.stockReference;
                if(r.stockMonoMs && r.kernelUs){
                    if(r.kernelUs/1000<r.youtubeMonoMs || r.kernelUs/1000>r.stockMonoMs)throw Error('Stock HOME could not be correlated');
                    r.foregroundMs=r.stockMonoMs-r.kernelUs/1000;
                    trial.passed=true;emit();done();
                }
                continue;
            }
            if(qaPhase==='select' && state.front==='arcglass'){
                if(view.nuvio<0)throw Error('Nuvio is missing from the dock');
                if(view.slot!==view.nuvio){
                    if(desired===null || desired!==view.slot){
                        desired=view.slot;note('select Nuvio');key(view.slot<view.nuvio?'f001':'f000');stageChanged=mono();
                    }else if(mono()-stageChanged>3500)throw Error('Dock did not move to Nuvio');
                    continue;
                }
                if(view.selection!=='Nuvio')throw Error('Unexpected dock selection');
                trial.initial={...view};note('YouTube shortcut from document '+view.document);qaPhase='youtube';stageChanged=mono();key('f082');
            }else if(qaPhase==='youtube'&&state.keyArmed){
                if(resident && mono()-stageChanged>4000){
                    trial.youTubeObserved=state.front==='youtube';
                    const left=trial.lifecycle.some(e=>e.document===trial.initial.document && e.phase==='pagehide-uncached');
                    if(left){
                        // A registered reopen would measure a new page. Directly
                        // request stock so the test cannot select an underlying input.
                        trial.outcome='original page left without browser cache';
                        qaPhase='fallback';stageChanged=mono();key('f005');
                    }else{
                        // Preserve the real HOME handler's existing, direct app target.
                        // Even a suspended browser timer does not prove eviction.
                        home('software request',mono());
                    }
                }else if(rehearsal && mono()-stageChanged>(mode==='soak'?180000:2400)){
                    trial.youtubeDwellMs=mono()-stageChanged;home('software request',mono());
                }
                if(trial.home)qaPhase='return';
            }else if(trial.home && qaPhase==='youtube')qaPhase='return';
            if(qaPhase==='return' && trial.returned && state.front==='arcglass'){
                if(trial.returned.selection!=='Nuvio')throw Error('Nuvio focus was lost');
                if(resident)trial.outcome=trial.returned.sameDocument?'original page resumed':'replacement page';
                if(rehearsal || resident){
                    if(mono()-stageChanged<3300)continue;
                    qaPhase='arrow';key(view.slot?'f000':'f001');stageChanged=mono();
                }else{qaPhase='seen';stageChanged=mono();}
            }else if(qaPhase==='arrow' && view.slot!==view.nuvio){
                trial.firstArrow={from:view.nuvio,to:view.slot};qaPhase='restore';key(view.slot<view.nuvio?'f001':'f000');
            }else if(qaPhase==='restore' && view.selection==='Nuvio'){qaPhase='seen';stageChanged=mono();}
            else if(qaPhase==='seen' && seriesSize){
                const last=trial.rounds.length+1===seriesSize;
                if(last && view.selection==='Stremio' && view.slot===view.nuvio-1 && !trial.firstArrow){
                    trial.firstArrow={from:view.nuvio,to:view.slot,source:'handset during ArcGlass'};
                    key('f001');stageChanged=mono();continue;
                }
                const elapsed=mono()-stageChanged;
                const paint=trial.profiles.some(p=>p.document===trial.returned.document && p.page.contentPaint>0);
                const nextReady=last ? elapsed>(trial.firstArrow?900:9000) : (elapsed>600 && paint)||elapsed>2200;
                if(view.selection==='Nuvio' && nextReady)finishRound();
            }else if(qaPhase==='seen' && mono()-stageChanged>(handset?7500:1500)){
                qaPhase='fallback';stageChanged=mono();key('f005');
            }else if(qaPhase==='fallback'){
                if(state.front==='stock'){
                    trial.stockConfirmed=true;
                    if(mode==='compare-handset'){stockReference();continue;}
                    if(resident)trial.observationComplete=true;
                    else trial.passed=true;
                    emit();done();
                }
                else if(mono()-stageChanged>7500)done('Stock HOME was requested but not confirmed');
            }
        }
    }catch(error){done(error.message);}finally{
        done();await delay(1200);
        if(process.connected)process.disconnect();
    }
}
(role==='guard'?guardian():session()).catch(error=>{
    if(role==='guard')save('result.private.json',{mode,error:error.message});
    else if(process.connected)process.send({mode,error:error.message},()=>process.disconnect());
    process.exitCode=1;
});
