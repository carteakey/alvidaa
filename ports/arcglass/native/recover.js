// TV-local recovery. No HTTP, MQTT, browser, helper, firewall or boot-hook calls.
// Keep accepted web assets available; never terminate independent restorers.
const fs=require('fs'),path=require('path'),cp=require('child_process'),crypto=require('crypto');
const wait=ms=>new Promise(r=>setTimeout(r,ms));
const mono=()=>Number(process.hrtime.bigint()/1000000n);
function identity(pid,io=fs){
 try{
  const dir='/proc/'+pid,stat=io.readFileSync(dir+'/stat','utf8'),end=stat.lastIndexOf(')');
  return {pid:Number(pid),comm:stat.slice(stat.indexOf('(')+1,end),start:stat.slice(end+2).split(' ')[19],
   exe:io.readlinkSync(dir+'/exe'),args:io.readFileSync(dir+'/cmdline','utf8').split('\0').filter(Boolean)};
 }catch{return null;}
}
function owned(p,base,routerBinary=path.join(base,'key-router')){
 if(!p||['arc-key-restore','arc-nav-restore'].includes(p.comm))return false;
 const a=p.args;
 const js=['phoenix','node'].includes(path.basename(p.exe||''));
 if(js&&a[1]===path.join(base,'key-controller.js')&&['--run','--lease'].includes(a[2]))return true;
 if(a[1]===path.join(base,'start.sh')&&['sh','ash','busybox'].includes(path.basename(a[0]||''))&&['busybox','sh'].includes(path.basename(p.exe||'')))return true;
 if([path.join(base,'key-router'),routerBinary].includes(a[0])&&p.exe===a[0]&&['--run','--lease'].includes(a[1]))return true;
 const temp='/tmp/arcglass-native-prototype-[a-zA-Z0-9-]+';
 if(p.exe===a[0]&&new RegExp('^'+temp+'/client$').test(a[0]||'')&&['--interactive','--window','--offscreen','--test-expiry'].includes(a[1]))return true;
 if(p.exe===a[0]&&new RegExp('^'+temp+'/remote-lease$').test(a[0]||'')&&a[1]==='--lease')return true;
 if(p.exe===a[0]&&/^\/tmp\/arcglass-control-test-[a-f0-9]+\/control$/.test(a[0]||'')&&a.includes('-lease'))return true;
 if(js&&/^\/tmp\/arcglass-control-test-[a-f0-9]+\/guard\.js$/.test(a[1]||''))return true;
 if(js&&new RegExp('^'+temp+'/(?:session-run|guard-run)\\.js$').test(a[1]||''))return true;
 return false;
}
function same(a,b){return !!a&&!!b&&a.pid===b.pid&&a.start===b.start&&a.exe===b.exe&&JSON.stringify(a.args)===JSON.stringify(b.args);}
function scan(base,io=fs,routerBinary){return io.readdirSync('/proc').filter(n=>/^\d+$/.test(n)).map(n=>identity(n,io)).filter(p=>p&&p.pid!==process.pid&&owned(p,base,routerBinary));}
function disable(base,journal,io=fs){
 const target=path.join(base,'config.json');let bytes=null,config={};
 try{bytes=io.readFileSync(target);config=JSON.parse(bytes);}catch(e){if(e.code!=='ENOENT')throw e;}
 if(bytes){const st=io.statSync(target);journal.files.push({path:target,before:bytes.toString('base64'),sha256:crypto.createHash('sha256').update(bytes).digest('hex'),mode:st.mode&0o777,uid:st.uid,gid:st.gid});}
 config.enabled=false;config.autostart=false;config.returnOnExit=false;
 const after=JSON.stringify(config,null,2)+'\n';journal.afterSha256=crypto.createHash('sha256').update(after).digest('hex');
 const enabled=path.join(base,'enabled');let marker;
 try{const st=io.lstatSync(enabled);if(!st.isFile()||st.isSymbolicLink())throw Error('Unexpected startup marker type');marker={path:enabled,backup:path.join(base,'enabled.before-recovery-'+journal.id),sha256:crypto.createHash('sha256').update(io.readFileSync(enabled)).digest('hex'),mode:st.mode&0o777,uid:st.uid,gid:st.gid};journal.startupMarker=marker;}catch(e){if(e.code!=='ENOENT')throw e;}
 const journalPath=path.join(base,'recovery-'+journal.id+'.json');
 io.writeFileSync(journalPath,JSON.stringify(journal,null,2)+'\n',{flag:'wx',mode:0o600});
 const current=(()=>{try{return io.readFileSync(target);}catch(e){if(e.code==='ENOENT')return null;throw e;}})();
 if(bytes?!current||!bytes.equals(current):current!==null)throw Error('Routing configuration changed concurrently; refusing stale overwrite');
 const next=path.join(base,'config.recovery-next.json');io.writeFileSync(next,after,{flag:'wx',mode:0o600});
 if(journal.files[0]){const st=journal.files[0];io.chmodSync(next,st.mode);io.chownSync(next,st.uid,st.gid);}io.renameSync(next,target);
 if(marker){if(crypto.createHash('sha256').update(io.readFileSync(enabled)).digest('hex')!==marker.sha256)throw Error('Startup marker changed concurrently');io.renameSync(enabled,marker.backup);}
 return journalPath;
}
async function recover(options={}){
 const base=options.base||process.env.ARCGLASS_ROUTING_HOME||__dirname;
 const bundled=path.join(__dirname,'recovery-key-router');
 const routerBinary=options.routerBinary||(fs.existsSync(bundled)?bundled:path.join(base,'key-router'));
 const dry=options.audit===true,showStock=options.showStock!==false;
 const report={ok:false,audit:dry,base,stopped:[],failures:[],mappings:[],stockHomeRequested:false};
 const candidates=scan(base,fs,routerBinary);report.candidates=candidates.map(p=>({pid:p.pid,start:p.start,exe:p.exe}));
 if(dry){report.ok=true;return report;}
 const journal={id:Date.now()+'-'+crypto.randomBytes(5).toString('hex'),files:[],processes:report.candidates};
 try{report.journal=disable(base,journal);}catch(e){report.failures.push(e.message);}
 for(const p of candidates){if(same(p,identity(p.pid)))try{process.kill(p.pid,'SIGTERM');report.stopped.push(p.pid);}catch(e){if(e.code!=='ESRCH')report.failures.push('TERM '+p.pid+': '+e.code);}}
 const end=mono()+2500;
 while(mono()<end&&candidates.some(p=>same(p,identity(p.pid))))await wait(25);
 for(const p of candidates)if(same(p,identity(p.pid)))try{process.kill(p.pid,'SIGKILL');}catch(e){if(e.code!=='ESRCH')report.failures.push('KILL '+p.pid+': '+e.code);}
 const killedUntil=mono()+500;while(mono()<killedUntil&&candidates.some(p=>same(p,identity(p.pid))))await wait(25);
 for(const p of candidates)if(same(p,identity(p.pid)))report.failures.push('Identified process did not exit: '+p.pid);
 for(const name of fs.readdirSync('/sys/class/input')){
  try{
   if(!/^event\d+$/.test(name)||fs.readFileSync('/sys/class/input/'+name+'/device/name','utf8').trim()!=='Hisense Consumer Control')continue;
   const r=cp.spawnSync(routerBinary,['--restore','/dev/input/'+name],{timeout:2000,encoding:'utf8'});
   if(r.status!==0)report.failures.push('Key restoration failed: '+String(r.stderr||r.error?.message||r.status).slice(0,200));
   else {const m=JSON.parse(r.stdout.trim());report.mappings.push({...m,device:'/dev/input/'+name});if(m.homeCode!==102||m.sourceCode!==79)report.failures.push('HOME/INPUT mappings did not restore');if(m.navigation){const defaults={left:[105],right:[106],up:[103],down:[108],ok:[28,96,352],back:[158]};if(m.navigation.length!==6||!m.navigation.every(k=>defaults[k.key]?.includes(k.code)))report.failures.push('Navigation mappings not restored; independent restorer must complete');}else report.failures.push('Navigation restoration could not be verified with this helper version');}
  }catch(e){report.failures.push(e.message);}
 }
 if(!report.mappings.length)report.failures.push('No verified remote restoration');
 if(showStock&&!report.failures.length){
  const r=cp.spawnSync('/usr/local/bin/inputkeyevent',['f005'],{timeout:2000,encoding:'utf8',env:{...process.env,LD_LIBRARY_PATH:'/mnt/tvroot/usrlocal/lib:/mnt/tvroot/lib'}});
  report.stockHomeRequested=r.status===0;report.homeMethod='vendor utility';
  if(!report.stockHomeRequested&&r.error?.code==='ENOENT'){
   try{const fd=fs.openSync(report.mappings[0].device,'w');try{for(const v of [[1,102,1],[0,0,0],[1,102,0],[0,0,0]]){const b=Buffer.alloc(16);b.writeUInt16LE(v[0],8);b.writeUInt16LE(v[1],10);b.writeInt32LE(v[2],12);fs.writeSync(fd,b);}}finally{fs.closeSync(fd)}report.stockHomeRequested=true;report.homeMethod='native evdev';}catch(e){report.failures.push(e.message)}
  }
  if(!report.stockHomeRequested)report.failures.push('Native Home request failed; restored keys do not confirm visible Home');
 }
 report.ok=!report.failures.length;return report;
}
module.exports={identity,owned,same,scan,disable,recover};
if(require.main===module){const args=process.argv.slice(2);if(args.some(a=>!['--audit','--restore-keys-only'].includes(a)))throw Error('Usage: recover.js [--audit | --restore-keys-only]');recover({audit:args.includes('--audit'),showStock:!args.includes('--restore-keys-only')}).then(r=>{console.log(JSON.stringify(r,null,2));if(!r.ok)process.exitCode=1;}).catch(e=>{console.error(e.message);process.exitCode=1;});}
