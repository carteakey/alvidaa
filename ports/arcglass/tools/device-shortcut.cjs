'use strict';
// Q0721 owner-console equivalent of the prototype's shortcut tool.
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const file = '/APPS/websdk/Appinfo.json';
const id = 'arcglass-launcher';
const url = 'http://127.0.0.1:8088/';
const icon = url+'icons/arcglass.svg';
const entry = {Id:id, AppName:'ArcGlass', Title:'ArcGlass', URL:url, StartCommand:url,
  IconURL:icon, Icon_96:icon, Image:icon, Thumb:icon, StoreType:'hisense',
  mediaId:id, configUrl:'', configUrlDownload:0, PreInstall:false};

function edit(registry, action) {
  if (!Array.isArray(registry.AppInfo) || !['add','remove'].includes(action)) throw Error('Unexpected app catalogue or operation');
  const matches = registry.AppInfo.filter(row => row.Id === id);
  if (matches.length > 1 || (matches.length && matches[0].URL !== url)) throw Error('An existing entry needs owner review');
  if (action === 'add' && !matches.length) return {...registry, AppInfo:[...registry.AppInfo,entry]};
  if (action === 'remove' && matches.length) return {...registry, AppInfo:registry.AppInfo.filter(row => row.Id !== id)};
  return registry;
}

function main(action) {
  if (process.getuid() !== 0 || !['add','remove'].includes(action)) throw Error('Usage on the owner-administered TV: device-shortcut.cjs add|remove');
  const dir = path.dirname(file);
  if (fs.realpathSync(file) !== file) throw Error('Unexpected registry path');
  const lock = path.join(dir,'.arcglass-shortcut.lock');
  fs.mkdirSync(lock,{mode:0o700});
  const tmp = path.join(lock,'next.json');
  try {
    const before = fs.readFileSync(file);
    const stat = fs.statSync(file);
    const original = JSON.parse(before);
    const next = edit(original, action);
    if (next === original) return 'Already in the requested state';
    const backup = path.join(dir,'Appinfo.arcglass-'+crypto.randomBytes(8).toString('hex')+'.bak');
    fs.writeFileSync(backup,before,{flag:'wx',mode:0o600});
    const fd = fs.openSync(tmp,'wx',0o600);
    try {
      fs.writeFileSync(fd,JSON.stringify(next));
      fs.fchownSync(fd,stat.uid,stat.gid);
      fs.fchmodSync(fd,stat.mode & 0o777);
      fs.fsyncSync(fd);
    } finally { fs.closeSync(fd); }
    if (!before.equals(fs.readFileSync(file))) throw Error('The TV changed the app catalogue. Retry the edit.');
    fs.renameSync(tmp,file);
    const parent=fs.openSync(dir,'r');
    try {fs.fsyncSync(parent);} finally {fs.closeSync(parent);}
    if (JSON.stringify(JSON.parse(fs.readFileSync(file))) !== JSON.stringify(next)) throw Error('Catalogue verification failed');
    return 'ArcGlass shortcut '+(action === 'add' ? 'registered' : 'removed')+'. Backup: '+backup;
  } finally {
    if (fs.existsSync(tmp)) fs.unlinkSync(tmp);
    fs.rmdirSync(lock);
  }
}
module.exports={edit};
if(require.main===module) {
  try { console.log(main(process.argv[2])); } catch(error){ console.error(error.message); process.exitCode=1; }
}
