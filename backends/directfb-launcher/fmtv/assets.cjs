'use strict';
const fs=require('node:fs'),path=require('node:path'),os=require('node:os'),crypto=require('node:crypto');
const {execFileSync}=require('node:child_process');
const upstream=path.resolve(__dirname,'../../../tools/launcher-host/third-party/free-my-tv/upstream');
const digest=b=>crypto.createHash('sha256').update(b).digest('hex');
function prepareAssets(directory,{cjkDirectory=process.env.FMTV_CJK_FONT_DIR||path.join(os.homedir(),'.cache/alvidaa/fmtv-fonts')}={}){
 fs.mkdirSync(directory,{mode:0o700,recursive:true});
 let manifest;
 try{manifest=JSON.parse(fs.readFileSync(path.join(upstream,'MANIFEST.json'),'utf8'));}
 catch(error){throw new Error('Cannot read the pinned source manifest',{cause:error});}
 if(manifest.revision!=='f2d984c51edca1544e39f2d44cdf86b75b0b6703')throw new Error('wrong Free My TV source revision');
 function source(name){const bytes=fs.readFileSync(path.join(upstream,name));if(digest(bytes)!==manifest.files[name])throw new Error('source asset pin mismatch: '+name);return bytes;}
 const copy=(name,bytes)=>fs.writeFileSync(path.join(directory,name),bytes,{mode:0o600});
 copy('Inter.ttf',source('fonts/InterVariable.ttf'));copy('OFL-Inter.txt',source('fonts/OFL.txt'));
 const fonts=['Inter.ttf'];
 const notoDirs=['/usr/share/fonts/noto','/usr/share/fonts/truetype/noto','/usr/share/fonts/google-noto','/usr/local/share/fonts'];
 const findFirst=paths=>paths.find(p=>fs.existsSync(p));
 let addedNoto=false;
 for(const name of ['NotoSansDevanagari-Regular.ttf','NotoSansThai-Regular.ttf']){
  const found=findFirst(notoDirs.map(d=>path.join(d,name)));
  if(found){copy(name,fs.readFileSync(found));fonts.push(name);addedNoto=true;}
 }
 if(addedNoto){
  const lic=findFirst(['/usr/share/licenses/noto-fonts/LICENSE','/usr/share/doc/fonts-noto-core/copyright','/usr/share/licenses/google-noto-sans-fonts/OFL.txt']);
  if(lic)copy('OFL-Noto.txt',fs.readFileSync(lic));
 }
 const cjkExplicit=Boolean(process.env.FMTV_CJK_FONT_DIR);
 const cjkPins=[['NotoSansCJKsc-Regular.otf','2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b'],['OFL-CJK.txt','6a73f9541c2de74158c0e7cf6b0a58ef774f5a780bf191f2d7ec9cc53efe2bf2']];
 if(cjkExplicit||cjkPins.every(([name])=>fs.existsSync(path.join(cjkDirectory,name)))){
  for(const [name,pin] of cjkPins){
   const bytes=fs.readFileSync(path.join(cjkDirectory,name));if(digest(bytes)!==pin)throw new Error('fallback font pin mismatch');copy(name,bytes);
  }
  fonts.push('NotoSansCJKsc-Regular.otf');
 }
 copy('fonts.list',fonts.join('\n')+'\n');
 const converter=path.join(directory,'image-asset');
 execFileSync('go',['build','-trimpath','-o',converter,path.join(__dirname,'image/main.go')],{timeout:60000,stdio:'pipe'});
 for(const name of Object.keys(manifest.files).filter(n=>/^(symbols|icons)\/.+\.(png|svg)$/.test(n))){
  const bytes=source(name),stem=path.basename(name,path.extname(name));
  const key=(name.startsWith('symbols/')?'symbol_':'icon_')+stem;
  if(!/^[\w-]+$/.test(key))throw new Error('unsafe asset name');
  const input=path.join(directory,'.input.png');
  try{
   if(name.endsWith('.svg'))copy('.input.png',execFileSync('rsvg-convert',['--keep-aspect-ratio','-w','256','-h','256'],{input:bytes,maxBuffer:4*1024*1024,timeout:5000}));
   else copy('.input.png',bytes);
   execFileSync(converter,['--compress',input,path.join(directory,key+'.rgba'),'256','256'],{timeout:5000,stdio:'pipe'});
  }finally{fs.rmSync(input,{force:true});}
 }
 const {buildLocales}=require('../../../tools/launcher-host/native-web-locale.cjs');
 copy('locales.json',JSON.stringify(buildLocales({'strings.js':source('strings.js').toString('utf8'),'i18n.js':source('i18n.js').toString('utf8')})));
 copy('LICENSE-material-symbols.txt',source('symbols/LICENSE-material-symbols.txt'));
 copy('LICENSE-Free-My-TV.txt',fs.readFileSync(path.join(upstream,'../LICENSE')));
 const files={};for(const name of fs.readdirSync(directory).filter(name=>name!=='assets.json').sort()){const bytes=fs.readFileSync(path.join(directory,name));files[name]={bytes:bytes.length,sha256:digest(bytes)};}
 copy('assets.json',JSON.stringify({version:1,revision:manifest.revision,files},null,2)+'\n');
 return directory;
}
module.exports={prepareAssets};
