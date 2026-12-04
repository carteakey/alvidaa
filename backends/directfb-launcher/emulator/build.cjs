'use strict';
const path = require('node:path');
const {execFileSync} = require('node:child_process');
function build(directory, {alvidaa=false}={}) {
  const source = path.resolve(__dirname, '..');
  const binary = path.join(directory, 'display');
  if(alvidaa){
    const includes=['-I'+path.join(__dirname,'include'),'-I'+source];
    const cflags=execFileSync('pkg-config',['--cflags','freetype2','harfbuzz'],{encoding:'utf8'}).trim().split(/\s+/).filter(Boolean);
    const libs=execFileSync('pkg-config',['--libs','freetype2','harfbuzz'],{encoding:'utf8'}).trim().split(/\s+/).filter(Boolean);
    const names=['emulator/display.c','model.c','draw.c','window.c','fmtv/raster.c','fmtv/gl_raster.c','fmtv/present.c','alvidaa/shell.cpp','alvidaa/presentation.cpp','alvidaa/c_api.cpp'];
    const objects=names.map(name=>{
      const cpp=name.endsWith('.cpp'),object=path.join(directory,name.replaceAll('/','-')+'.o');
      execFileSync(cpp?(process.env.CXX||'c++'):(process.env.CC||'cc'),['-D_POSIX_C_SOURCE=200809L','-DFMTV','-DALVIDAA_NATIVE_UI','-DFMTV_HOST_PBUFFER',cpp?'-std=c++11':'-std=c11','-O2','-Wall','-Wextra','-Werror',...includes,...cflags,'-c',path.join(source,name),'-o',object],{stdio:'pipe',timeout:30000});
      return object;
    });
    execFileSync(process.env.CXX||'c++',[...objects,...libs,'-lz','-lm','-ldl','-lpthread','-o',binary],{stdio:'pipe',timeout:30000});
  }else execFileSync(process.env.CC || 'cc', ['-D_POSIX_C_SOURCE=200809L', '-std=c11', '-O1',
    '-Wall', '-Wextra', '-Werror', '-I'+path.join(__dirname,'include'), '-I'+source,
    ...['emulator/display.c','model.c','draw.c','window.c'].map(name=>path.join(source,name)),
    '-o', binary], {stdio:'pipe', timeout:30000});
  execFileSync(process.env.CXX || 'c++', ['-std=c++11','-O1','-Wall','-Wextra','-Werror',
    path.join(__dirname,'session.cpp'),'-o',path.join(directory,'session')], {stdio:'pipe',timeout:30000});
  return binary;
}
module.exports = {build};
