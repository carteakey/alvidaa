#!/usr/bin/env python3
"""Compile unchanged native C/GLES renderer/scene to a separate WASM demo.

No TV contact, native display trial, dependency download, or deletion.
"""
from datetime import datetime, timezone
import hashlib
import gzip
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

ROOT=Path(__file__).resolve().parents[1]
SOURCES=['tools/native-webgl-entry.c','tools/native-webgl-host.js','tools/native-webgl-stream.js',
         'native/home/renderer.c','native/home/scene.c','native/home/catalog.c',
         'native/home/renderer.h','native/home/scene.h','native/home/catalog.h',
         'native/home/preferences.h','native/home/quad.vert','native/home/quad.frag']


def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()


def without_dwarf(raw):
    if raw[:8]!=b'\0asm\1\0\0\0':raise ValueError('WASM header rejected')
    at=8;result=bytearray(raw[:8])
    def leb():
        nonlocal at
        value=0
        for shift in range(0,35,7):
            byte=raw[at];at+=1;value|=(byte&127)<<shift
            if not byte&128:return value
        raise ValueError('WASM section length rejected')
    while at<len(raw):
        begin=at;kind=raw[at];at+=1;size=leb();end=at+size
        if end>len(raw):raise ValueError('WASM section bound rejected')
        debug=False
        if kind==0:
            length=leb()
            if at+length>end:raise ValueError('WASM custom name rejected')
            debug=raw[at:at+length].startswith(b'.debug_')
        if not debug:result.extend(raw[begin:end])
        at=end
    return bytes(result)


def main():
    out=ROOT/'build/native-webgl-demo'/datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
    out.mkdir(parents=True,mode=0o700)
    generated=out/'generated';generated.mkdir()
    source=(ROOT/'native/home/renderer.c').read_text()
    functions=re.findall(r'X\(PFNGL[A-Z0-9]+PROC, (\w+)\)',source)
    if len(functions)!=41:raise ValueError('Review the current renderer GLES import set')
    header=(ROOT/'build/native-sdk/include/GLES2/gl2.h').read_text()
    declarations=[]
    for name in functions:
        match=re.search(r'GL_APICALL\s+(.+?)\s+GL_APIENTRY\s+gl'+re.escape(name)+r'\s*(\([^;]*\));',header)
        if not match:raise ValueError('Missing typed GLES declaration '+name)
        declarations.append('__attribute__((import_module("arcglass_gl"),import_name("'+name+'"))) '+match[1]+' ag_web_gl_'+name+match[2]+';')
    declarations.append('static const struct {const char *name;void *address;} web_procs[]={')
    declarations += ['{"gl'+name+'",(void *)ag_web_gl_'+name+'},' for name in functions]
    declarations.append('};')
    (generated/'native-webgl-procs.h').write_text('\n'.join(declarations)+'\n')
    shaders='\n'.join('static const char *ag_home_quad_'+label+'_source='+json.dumps((ROOT/'native/home'/file).read_text())+';'
        for label,file in [('vertex','quad.vert'),('fragment','quad.frag')])
    (generated/'native-home-shaders.h').write_text(shaders+'\n')
    before={name:sha(ROOT/name) for name in SOURCES}
    environment={**os.environ,'ZIG_GLOBAL_CACHE_DIR':os.environ.get('TMPDIR','/tmp')+'/arcglass-zig-cache',
                 'ZIG_LOCAL_CACHE_DIR':os.environ.get('TMPDIR','/tmp')+'/arcglass-zig-local'}
    result=subprocess.run(['zig','cc','-target','wasm32-wasi','-mexec-model=reactor',
        '-std=c11','-O2','-Wall','-Wextra','-Werror','-Ibuild/native-sdk/include',
        '-Inative/home','-I'+str(generated),'tools/native-webgl-entry.c',
        'native/home/renderer.c','native/home/scene.c','native/home/catalog.c',
        '-Wl,-z,stack-size=1048576','-Wl,--initial-memory=16777216',
        '-Wl,--max-memory=100663296','-o',str(out/'arcglass.unstripped.wasm')],
        cwd=ROOT,env=environment,capture_output=True,timeout=90)
    (out/'compiler.txt').write_bytes(result.stdout+result.stderr)
    if result.returncode:print(result.stderr.decode()[:5000])
    result.check_returncode()
    unstripped=(out/'arcglass.unstripped.wasm').read_bytes()
    (out/'arcglass.wasm').write_bytes(without_dwarf(unstripped))
    shutil.copyfile(ROOT/'tools/native-webgl-host.js',out/'host.js')
    shutil.copyfile(ROOT/'tools/native-webgl-stream.js',out/'stream.js')
    assets=ROOT/'build/native-wallpapers/wall-bg1';(out/'Home').mkdir()
    catalog=(assets/'catalog.txt').read_text();names=['catalog.txt','wallpaper.id']+[line.split()[1] for line in catalog.splitlines() if line.startswith('texture ')]
    if len(names)!=14 or len(set(names))!=14:raise ValueError('Approved single-wallpaper catalog bound')
    for name in names:
        if not re.fullmatch('[A-Za-z0-9_-]+\\.(txt|id|rgb|rgba)',name):raise ValueError('Asset path bound')
        shutil.copyfile(assets/name,out/'Home'/name)
    packed=b''.join((assets/name).read_bytes() for name in names[2:])
    if len(packed)>33554432:raise ValueError('Texture transport exceeds existing native budget')
    compressed=gzip.compress(packed,compresslevel=6,mtime=0)
    (out/'Home/textures.bin.gz').write_bytes(compressed)
    (out/'index.html').write_text('<!doctype html><html><head><meta charset="utf-8"><title>ArcGlass native browser demo</title><style>html,body{margin:0;width:100%;height:100%;background:#08090c;overflow:hidden}#arcglass-presentation{position:absolute;inset:0}#arcglass-presentation[hidden]{display:none}canvas{display:block;width:100%;height:100%;outline:0}#loading{position:absolute;top:40%;left:10%;right:10%;color:white;font:24px sans-serif;text-align:center}</style></head><body><main id="arcglass-presentation"><canvas width="1920" height="1080" tabindex="0"></canvas><div id="loading">Preparing the native ArcGlass scene…</div></main><script src="stream.js"></script><script src="host.js"></script></body></html>')
    if before!={name:sha(ROOT/name) for name in SOURCES}:raise ValueError('Sources changed during WASM build')
    manifest={'scope':'separate-native-C-GLES-browser-demo','tvContacted':False,
        'nativeSourcesUnchanged':True,'sourceSHA256':before,'glesImports':functions,
        'wasmSHA256':sha(out/'arcglass.wasm'),'wasmBytes':(out/'arcglass.wasm').stat().st_size,
        'wallpaper':'bg1','applicationLaunching':False,'maximumWasmMemoryBytes':100663296,
        'debugStripped':True,'debugStripMethod':'removed only DWARF custom sections; executable section bytes preserved',
        'unstrippedWasmSHA256':sha(out/'arcglass.unstripped.wasm'),'unstrippedWasmBytes':len(unstripped)}
    manifest['textureStream']={'rawBytes':len(packed),'rawSHA256':hashlib.sha256(packed).hexdigest(),
                               'gzipBytes':len(compressed),'gzipSHA256':sha(out/'Home/textures.bin.gz')}
    manifest['filesSHA256']={name:sha(out/name) for name in ['arcglass.wasm','host.js','stream.js','index.html','Home/textures.bin.gz']+['Home/'+name for name in names]}
    (out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print(json.dumps({'built':str(out),'wasmBytes':manifest['wasmBytes'],'glesImports':len(functions),'tvContacted':False},indent=2))


if __name__=='__main__':main()
