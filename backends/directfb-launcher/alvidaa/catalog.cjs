'use strict';
// Data-only adapter. It never loads the stock SDK, launches apps, or fetches URLs.
const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto');
const {execFileSync}=require('node:child_process');
const assert=require('node:assert/strict');
function text(value,max,label){
 assert.equal(typeof value,'string',label);
 assert.ok(value.length&&Buffer.byteLength(value)<=max&&!/[\x00-\x1f\x7f]/.test(value)&&Buffer.from(value).toString()===value,label);
 return value;
}
function id(value){if(Number.isSafeInteger(value)&&value>=0)value=String(value);return text(value,80,'invalid catalog id');}
function signal(row){for(const key of ['connected','hasSignal','has_signal','is_signal']){if(row[key]===true||row[key]===1||row[key]==='1')return true;if(row[key]===false||row[key]===0||row[key]==='0')return false;}return null;}
function normalizeCatalog(value){
 assert.ok(value&&typeof value==='object'&&!Array.isArray(value),'catalog object required');
 const lists=[value.apps,value.inputs??value.sources],out={version:1,snapshot:true,apps:[],inputs:[]};
 for(let kind=0;kind<2;kind++){
  const list=lists[kind],seen=new Set();assert.ok(Array.isArray(list)&&list.length<=128,'catalog list limit');
  for(const row of list){
   assert.ok(row&&typeof row==='object'&&!Array.isArray(row),'catalog row');
   const key=id(row.id??row[kind?'sourceId':'appId']);assert.ok(!seen.has(key),'duplicate catalog id');seen.add(key);
   if(kind?['vidaahome','vidaa-home'].includes(key):['206','vidaa-home'].includes(key))continue;
   const name=text(row.name??row.title??(kind?(row.displayname2||row.rename||row.deviceName||key):(row.appName||key)),240,'invalid catalog name');
   const item={id:key,name,locked:row.locked===true||row.sourceLocked===true};
   if(kind){item.connected=signal(row);if(row.deviceName)item.deviceName=text(row.deviceName,240,'invalid device name');}
   if(row.iconKey){assert.match(row.iconKey,/^[A-Za-z0-9_-]{1,80}$/);item.iconKey=row.iconKey;}
   if(row.iconName){assert.match(row.iconName,/^[A-Za-z0-9_-]{1,100}(?:\.[A-Za-z0-9]{1,8})?$/);item.iconName=row.iconName;}
   out[kind?'inputs':'apps'].push(item);
  }
 }
 assert.ok(Buffer.byteLength(JSON.stringify(out))<=131072,'catalog byte limit');return out;
}
function readOwned(file,limit){
 const fd=fs.openSync(file,fs.constants.O_RDONLY|fs.constants.O_NOFOLLOW|fs.constants.O_NONBLOCK);
 try{
  const before=fs.fstatSync(fd);assert.ok(before.isFile()&&before.nlink===1&&[0,process.getuid()].includes(before.uid)&&!(before.mode&0o022)&&before.size>0&&before.size<=limit,'unsafe catalog/art file');
  const bytes=fs.readFileSync(fd),after=fs.fstatSync(fd);
  for(const k of ['dev','ino','size','mtimeMs','ctimeMs'])assert.equal(after[k],before[k],'catalog/art changed during read');
  assert.equal(bytes.length,before.size);return bytes;
 }finally{fs.closeSync(fd);}
}
function readCatalog(file){
 const bytes=readOwned(file,131072);assert.ok(Buffer.from(bytes.toString()).equals(bytes),'catalog UTF8');
 let value;try{value=JSON.parse(bytes.toString());}catch{throw Error('Malformed catalog JSON');}
 return normalizeCatalog(value);
}
function prepareCatalog(file,directory,{artRoot,decoder=path.join(directory,'image-asset')}={}){
 const catalog=readCatalog(file),warnings=[],created=new Set();let total=0;
 if(artRoot){const s=fs.lstatSync(artRoot);assert.ok(s.isDirectory()&&!s.isSymbolicLink()&&[0,process.getuid()].includes(s.uid)&&!(s.mode&0o022),'unsafe artwork root');}
 for(const item of [...catalog.apps,...catalog.inputs]){
  const name=item.iconName;delete item.iconName;if(!name||!artRoot)continue;
  const temporary=path.join(directory,'.catalog-image');let ownTemporary=false;
  try{
   const bytes=readOwned(path.join(artRoot,name),1048576);
   assert.ok(bytes.subarray(0,8).equals(Buffer.from([137,80,78,71,13,10,26,10]))||(bytes[0]===255&&bytes[1]===216),'only PNG/JPEG artwork is accepted');
   const key='icon_import_'+crypto.createHash('sha256').update(bytes).digest('hex'),target=path.join(directory,key+'.rgba');
   if(!created.has(key)){
    assert.ok(total+12+512*512*4<=16*1024*1024,'artwork budget');
    assert.ok(!fs.existsSync(target),'unknown artwork collision');
    fs.writeFileSync(temporary,bytes,{flag:'wx',mode:0o600});ownTemporary=true;
    execFileSync(decoder,['--compress',temporary,target,'512','512'],{stdio:'pipe',timeout:5000});
    const size=fs.statSync(target).size;assert.ok(size<=12+512*512*4,'decoded image limit');total+=size;created.add(key);
   }
   item.iconKey=key;
  }catch(error){warnings.push({id:item.id,reason:error.code==='ENOENT'?'missing artwork':'artwork rejected'});}
  finally{if(ownTemporary)fs.rmSync(temporary,{force:true});}
 }
 return {catalog,warnings,artworkBytes:total};
}
module.exports={normalizeCatalog,readCatalog,prepareCatalog};
