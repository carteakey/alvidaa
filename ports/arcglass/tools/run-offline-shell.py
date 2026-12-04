#!/usr/bin/env python3
"""Local-only native shell integration: private mock Unix/HTTP peers, no SSH."""
from pathlib import Path
import argparse
import datetime
import http.server
import json
import os
import runpy
import struct
import subprocess
import tempfile
import threading

ROOT=Path(__file__).resolve().parents[1]
ANGLE=Path('/Applications/Visual Studio Code.app/Contents/Frameworks/Electron Framework.framework/Versions/A/Libraries')

def source_wire(revision):
    ids=['HDMI3','TV','HDMI1','AV','AirPlay','AnyviewCast','HDMI2','MusicSharing']
    names=['Xbox Series X','TV Channels','MacBook Pro','AV','AirPlay','Screen Sharing','HDMI 2','Music Sharing']
    data=bytearray(b'AGS1'+bytes(4)+struct.pack('>QI',revision,len(ids))+bytes(4))
    for i,(sid,name) in enumerate(zip(ids,names)):
        data.extend(sid.encode().ljust(96,b'\0')+name.encode().ljust(128,b'\0'))
        data.extend(bytes([5 if sid=='TV' else 1 if sid.startswith('HDMI') else 0,27 if i==2 else 3 if i==0 else 1,0,0]))
    return bytes(data)

def run(output, *, gpu=False, scenario='normal', binary=None):
    if scenario not in ('normal','refresh-fail','denied','expiry','context-loss','held-source','channels-shortcut'):raise ValueError('Unknown offline scenario')
    UnixPeer=runpy.run_path(str(ROOT/'tests/test_control_client.py'))['UnixPeer']
    requests=[];source_seen=threading.Event();source_release=threading.Event()
    class Sources(http.server.BaseHTTPRequestHandler):
        protocol_version='HTTP/1.1'
        def log_message(self,*args):pass
        def do_GET(self):
            requests.append(self.path)
            if self.path!='/api/native-sources?revision=2':
                self.send_error(400);return
            body=source_wire(1 if scenario=='refresh-fail' else 2)
            source_seen.set()
            if scenario=='held-source' and not source_release.wait(3):return
            self.send_response(200);self.send_header('Content-Type','application/octet-stream');self.send_header('Content-Length',str(len(body)));self.send_header('Connection','close');self.end_headers();self.wfile.write(body)
    def unsupported(reply):
        if reply[4] in (3,4):reply[5]=reply[6]=1
        return reply
    with tempfile.TemporaryDirectory(prefix='ag-shell-',dir='/tmp') as tmp:
        directory=Path(tmp).resolve();directory.chmod(0o700)
        prepare=runpy.run_path(str(ROOT/'tools/prepare-native-bindings.py'))['prepare']
        binding=directory/'bindings.txt';binding.write_text(prepare([{'appId':'fixture.stremio'}],{'favorites':{'0':'fixture.stremio'}},1));binding.chmod(0o400)
        peer=UnixPeer(directory,mutate=unsupported)
        server=http.server.HTTPServer(('127.0.0.1',0),Sources)
        thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
        try:
            command=[str(binary or ROOT/'build/native-shell/prove-native-shell'),str(ANGLE) if gpu else 'none',str(ROOT/'build/native-wallpapers'),str(output),str(directory),str(os.getuid()),str(os.getpid()),str(server.server_port),scenario]
            if scenario=='held-source':
                process=subprocess.Popen(command,cwd=ROOT,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
                try:
                    prefix=''
                    for line in process.stdout:
                        prefix+=line
                        if line.strip()=='await-source':
                            if not source_seen.wait(2):raise AssertionError('Source worker never reached mock peer')
                            process.stdin.write('x');process.stdin.flush()
                        if line.strip()=='owner500':source_release.set();break
                    stdout,stderr=process.communicate(timeout=25)
                    result=subprocess.CompletedProcess(command,process.returncode,prefix+stdout,stderr)
                finally:
                    if process.poll() is None:process.kill();process.wait(timeout=3)
            else:result=subprocess.run(command,cwd=ROOT,capture_output=True,text=True,timeout=25)
            if result.returncode:raise RuntimeError(f'Native shell failed ({result.returncode}): {result.stderr}')
            (Path(output)/'stdout.private.log').write_text(result.stdout)
            (Path(output)/'stderr.private.log').write_text(result.stderr)
            lines=[line for line in result.stdout.splitlines() if line.startswith('{')]
            if len(lines)!=1:raise RuntimeError('Expected one native proof result')
            report=json.loads(lines[0])
        finally:
            source_release.set();server.shutdown();server.server_close();thread.join(3);peer.close()
        expected=[] if scenario in ('denied','expiry','context-loss','channels-shortcut') else [(2,b'HDMI3'),(4,b''),(3,b''),(1,b'fixture.stremio')]
        actual=[(p[4],p[32:].split(b'\0')[0]) for p in peer.requests]
        if actual!=expected or peer.errors:raise AssertionError((actual,peer.errors))
        if requests!=([] if scenario in ('denied','expiry','context-loss','channels-shortcut') else ['/api/native-sources?revision=2']):raise AssertionError(requests)
        report.update({'commandsObserved':[{'opcode':k,'target':v.decode()} for k,v in actual],
                       'sourceRequests':requests,'scenario':scenario,'joined':True,'sourceRefreshAccepted':scenario=='normal'})
    output=Path(output)
    if gpu:
        convert=ROOT/'build/native-home/prepare-assets'
        for raw in output.glob('*.rgba'):
            subprocess.run([str(convert),'--png',str(raw),'1920','1080',str(raw.with_suffix('.png'))],check=True,cwd=ROOT,capture_output=True,timeout=10)
        if scenario in ('normal','refresh-fail','held-source'):
            if (output/'before-return.rgba').read_bytes()!=(output/'after-return.rgba').read_bytes():raise AssertionError('Warm return changed pixels')
            report['warmReturnPixelsEqual']=True
    (output/'result.private.json').write_text(json.dumps(report,indent=2)+'\n')
    return report

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--gpu',action='store_true');parser.add_argument('--scenario',choices=['normal','refresh-fail','denied','expiry','context-loss','held-source','channels-shortcut'],default='normal');parser.add_argument('--output',type=Path)
    args=parser.parse_args();out=args.output or ROOT/'build'/('offline-native-shell-'+datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ'))
    print(json.dumps({'output':str(out),**run(out,gpu=args.gpu,scenario=args.scenario)},indent=2))
