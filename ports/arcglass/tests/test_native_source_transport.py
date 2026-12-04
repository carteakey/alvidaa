"""Bounded source snapshot codec/HTTP reader; loopback fixture only."""
from pathlib import Path
import runpy
import socketserver
import subprocess
import tempfile
import threading
import unittest

ROOT=Path(__file__).resolve().parents[1]
wire=runpy.run_path(str(ROOT/'tools/run-offline-shell.py'))['source_wire']

class NativeSourceTransportTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory();cls.addClassCleanup(cls.temp.cleanup)
        src=Path(cls.temp.name)/'read.c';cls.binary=Path(cls.temp.name)/'read'
        src.write_text(r'''
#include "source-fetch.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static bool stop(void *p){return *(bool *)p;}
int main(int argc,char **argv){assert(argc==3);ag_home_source_catalog out={.revision=99},before=out;bool ok=false;
 if(!strcmp(argv[1],"decode")){unsigned char data[AG_HOME_SOURCE_WIRE_MAX+1];size_t n=fread(data,1,sizeof(data),stdin);ok=ag_home_source_catalog_decode(data,n,&out);
  if(ok){unsigned char encoded[AG_HOME_SOURCE_WIRE_MAX];size_t bytes=0;assert(ag_home_source_catalog_encode(&out,encoded,sizeof(encoded),&bytes)&&bytes==n&&!memcmp(data,encoded,n));}}
 else{bool cancelled=!strcmp(argv[1],"cancel");ok=ag_home_source_fetch((unsigned)strtoul(argv[2],0,10),2,100,stop,&cancelled,-1,&out);}
 if(!ok)assert(!memcmp(&out,&before,sizeof(out)));
 else assert(out.count==8&&out.revision==2&&!strcmp(out.items[0].id,"HDMI3")&&!out.items[0].signal&&out.items[2].active);
 puts(ok?"accepted":"refused");return 0;
}
''')
        sources=['native/home/'+n+'.c' for n in ('source-fetch','source-catalog','source-picker','actions')]
        sources+=['native/platform/control-message.c','native/platform/native-key-symbols.c']
        r=subprocess.run(['cc','-std=c11','-O1','-Wall','-Wextra','-Werror','-Inative/home','-Inative/platform',str(src),*sources,'-o',str(cls.binary)],cwd=ROOT,capture_output=True,text=True,timeout=20)
        if r.returncode:raise RuntimeError(r.stderr)
    def check_decode(self,data,expected):
        r=subprocess.run([str(self.binary),'decode','0'],input=data,capture_output=True,timeout=3)
        self.assertEqual(r.returncode,0,r.stderr);self.assertEqual(r.stdout.strip(),expected)
    def test_codec_round_trip_preserves_exact_identity_and_unknown_signal_state(self):self.check_decode(wire(2),b'accepted')
    def test_malformed_snapshots_are_atomic(self):
        original=wire(2)
        for offset,value in [(0,0),(4,1),(8,0),(16,1),(20,1),(24,0),(24+95,1),(24+96,10),(24+224,99),(24+225,128),(24+226,1)]:
            data=bytearray(original)
            if offset==8:data[8:16]=bytes(8)
            else:data[offset]=value
            with self.subTest(offset=offset):self.check_decode(data,b'refused')
        self.check_decode(original[:-1],b'refused');self.check_decode(original+b'\0',b'refused')
        duplicate=bytearray(original);duplicate[24+228:24+228+96]=duplicate[24:24+96];self.check_decode(duplicate,b'refused')
    def http(self,mode):
        requests=[];release=threading.Event();body=wire(1 if mode=='revision' else 2)
        class Peer(socketserver.BaseRequestHandler):
            def handle(self):
                self.request.settimeout(1);data=b''
                while b'\r\n\r\n' not in data:data+=self.request.recv(512)
                requests.append(data)
                if mode=='timeout':release.wait(.5);return
                status='302 Found' if mode=='redirect' else '200 OK'
                headers=f'HTTP/1.1 {status}\r\nContent-Type: application/octet-stream\r\nContent-Length: {len(body)}\r\n'
                if mode=='duplicate':headers+=f'content-length: {len(body)}\r\n'
                if mode=='chunked':headers+='Transfer-Encoding: chunked\r\n'
                payload=headers.encode()+b'\r\n'+body+(b'x' if mode=='extra' else b'')
                try:self.request.sendall(payload)
                except (BrokenPipeError,ConnectionResetError):pass
        server=socketserver.TCPServer(('127.0.0.1',0),Peer);thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
        try:
            r=subprocess.run([str(self.binary),'cancel' if mode=='cancel' else 'fetch',str(server.server_address[1])],capture_output=True,text=True,timeout=3)
            self.assertEqual(r.returncode,0,r.stderr);self.assertEqual(r.stdout.strip(),'accepted' if mode=='normal' else 'refused')
        finally:release.set();server.shutdown();server.server_close();thread.join(2)
        if mode=='cancel':self.assertEqual(requests,[])
        else:
            self.assertEqual(len(requests),1)
            self.assertTrue(requests[0].startswith(b'GET /api/native-sources?revision=2 HTTP/1.1\r\n'))
    def test_http_reads_one_fixed_loopback_path(self):self.http('normal')
    def test_http_rejects_redirect_chunked_duplicate_extra_and_wrong_revision(self):
        for mode in ('redirect','chunked','duplicate','extra','revision'):
            with self.subTest(mode=mode):self.http(mode)
    def test_source_read_deadline_does_not_retry(self):self.http('timeout')
    def test_cancellation_before_connect_does_not_send(self):self.http('cancel')
