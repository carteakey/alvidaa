#!/usr/bin/env python3
"""Bake the launcher's 320x180 frosted wallpaper layers in an isolated local Chromium."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import tempfile
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import unquote


PAGE = '''<!doctype html><script>
(async () => {
  for (const file of FILES) {
    const image = new Image(); image.src = '/image/' + encodeURIComponent(file);
    await image.decode();
    const c = document.createElement('canvas'); c.width = 320; c.height = 180;
    const ctx = c.getContext('2d'); ctx.filter = 'blur(8px) saturate(1.1)';
    ctx.drawImage(image, -32, -18, 384, 216);
    const jpeg = await new Promise(resolve => c.toBlob(resolve, 'image/jpeg', .85));
    if (!jpeg || !(await fetch('/output/' + encodeURIComponent(file), {method:'POST', body:jpeg})).ok) throw Error('encode');
  }
})().catch(() => fetch('/error', {method:'POST'}));
</script>'''


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--launcher', required=True, type=Path)
    ap.add_argument('--chrome', type=Path, required=True)
    ap.add_argument('--output', type=Path, required=True)
    args = ap.parse_args()
    catalog = (args.launcher/'wallpaper-picker.js').read_text().split('];', 1)[0]
    names = re.findall(r'\bfile:\s*"([a-zA-Z0-9_.-]+\.(?:jpg|png))"', catalog)
    if not names or len(set(names)) != len(names):
        raise ValueError('Missing or duplicate wallpaper filename')
    originals = {}
    for name in names:
        source = args.launcher/'wallpapers'/name
        if not source.is_file():
            source = args.launcher.resolve().parents[2]/'launcher/bg'/name
        originals[name] = source.read_bytes()
    entries = {}
    errors = []

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def respond(self, status, content=b'', kind='text/plain'):
            self.send_response(status); self.send_header('Content-Type', kind)
            self.send_header('Content-Length', str(len(content))); self.end_headers()
            self.wfile.write(content)

        def do_GET(self):
            if self.path == '/':
                self.respond(200, PAGE.replace('FILES', json.dumps(names)).encode(), 'text/html')
                return
            name = unquote(self.path.removeprefix('/image/'))
            if self.path.startswith('/image/') and name in originals:
                self.respond(200, originals[name], 'image/png' if name.endswith('.png') else 'image/jpeg')
            else:
                self.respond(404)

        def do_POST(self):
            name = unquote(self.path.removeprefix('/output/'))
            if self.path == '/error':
                errors.append('Chromium failed to generate a wallpaper'); self.respond(204); return
            if not self.path.startswith('/output/') or name not in originals or name in entries:
                self.respond(404); return
            size = int(self.headers.get('Content-Length', '0'))
            if not 0 < size <= 65536:
                self.respond(400); return
            jpeg = self.rfile.read(size)
            if not jpeg.startswith(b'\xff\xd8') or not jpeg.endswith(b'\xff\xd9'):
                self.respond(400); return
            entries[name] = {'sha256': hashlib.sha256(originals[name]).hexdigest(),
                             'jpeg': base64.b64encode(jpeg).decode('ascii')}
            self.respond(204)

    with HTTPServer(('127.0.0.1', 0), Handler) as server, tempfile.TemporaryDirectory() as profile:
        port = server.server_address[1]; server.timeout = .5
        process = subprocess.Popen([str(args.chrome), '--headless', '--no-first-run', '--disable-background-networking',
            '--disable-component-update', '--disable-sync', '--proxy-server=http://127.0.0.1:9',
            '--proxy-bypass-list=127.0.0.1;localhost', '--user-data-dir='+profile, f'http://127.0.0.1:{port}/'],
            start_new_session=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            deadline = time.monotonic() + 90
            while len(entries) < len(names) and not errors and time.monotonic() < deadline and process.poll() is None:
                server.handle_request()
        finally:
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGTERM)
                try:
                    process.wait(timeout=4)
                except subprocess.TimeoutExpired:
                    os.killpg(process.pid, signal.SIGKILL); process.wait()
    if len(entries) != len(names) or errors:
        raise RuntimeError(f'Baked {len(entries)} of {len(names)} wallpapers. {" ".join(errors)}')
    data = json.dumps(entries, sort_keys=True, separators=(',', ':')) + '\n'
    with tempfile.NamedTemporaryFile('w', dir=args.output.parent, delete=False) as tmp:
        tmp.write(data)
    os.replace(tmp.name, args.output)
    print(f'{len(entries)} wallpapers, {len(data)} packed bytes')


if __name__ == '__main__':
    main()
