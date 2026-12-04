#!/usr/bin/env python3
"""Run the real ArcGlass page against an installed-app and input fixture in local Chrome."""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import subprocess
import tempfile
import threading
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[1]
CHECKOUT = ROOT.parents[1]
ACTIONS = """
(async function () {
  const assert=(ok,msg)=>{if(!ok) throw Error(msg);};
  const pause=ms=>new Promise(resolve=>setTimeout(resolve,ms));
  const wait=async(predicate,label)=>{for(let i=0;i<150;i++){if(predicate())return;await pause(20);}throw Error(label);};
  const send=(key,type)=>document.dispatchEvent(new KeyboardEvent(type,{key,bubbles:true,cancelable:true}));
  const tap=key=>{send(key,'keydown');send(key,'keyup');};
  async function moveOne(direction) {
    send('Enter','keydown');await wait(()=>!!document.querySelector('.card.moving'),'hold OK');
    send('Enter','keyup');tap(direction);tap('Enter');await wait(()=>!document.querySelector('.card.moving'),'save');
  }
  const ids=box=>Array.from(box.children).filter(e=>e.dataset.appId).map(e=>e.dataset.appId);
  try {
    await wait(()=>dock.children.length===6,'dock');
    assert(ids(dock).join()==='1,2,3,4,5,6','stock row');
    assert(ids(grid).join()==='7,8,9,10' && grid.children[1]===appSources,'unique grid and Sources');
    await moveOne('ArrowRight');
    await wait(()=>FAV[0].id==='2','dock saved');
    setFocus(focusables.indexOf(grid.children[0]),true);
    await moveOne('ArrowRight');
    await wait(()=>ALL[0].id==='8','grid saved');
    assert(grid.children[1]===appSources,'fixed Sources slot');
    setFocus(focusables.indexOf(appSources),true);tap('Enter');
    await wait(()=>sourceControls.length===2,'source choices');
    tap('Escape');
    assert(document.activeElement===appSources && !sourcesOpen,'restore same tile');
    tap('Enter');await wait(()=>sourceControls.length===2,'second open');
    tap('Enter');assert(sourceTitle.textContent.includes('channels?'),'explicit TV confirmation');
    tap('Escape');tap('Escape');
    assert(document.activeElement===appSources,'confirmation cancelled');
    if (document.body.dataset.mode==='device') {
      await fetch('/test-stock-reorder',{method:'POST'});
      await refreshCatalogue();
      await wait(()=>FAV[0].id==='4','external VIDAA reorder');
    }
    document.body.dataset.test='passed';
  } catch(error) { document.body.dataset.test='failed';document.body.dataset.failure=error.message; }
})();
"""


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def content(self, data, kind):
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def reply(self, obj):
        self.content(json.dumps(obj).encode(), "application/json")

    def do_GET(self):
        path = urlsplit(self.path).path
        if path == "/":
            html = (self.server.page/"index.html").read_text()
            html = html.replace("<body>", f'<body data-mode="{self.server.mode}">')
            self.content(html.replace("</body>", "<script>"+ACTIONS+"</script></body>").encode(), "text/html")
        elif path == "/api/apps":
            self.reply({"ok":True, "apps":self.server.apps})
        elif path == "/api/sources":
            self.reply({"ok":True,"sources":[{"id":"TV","name":"TV Channels"},{"id":"HDMI1","name":"HDMI 1"}]})
        elif path in ("/api/source","/api/launch"):
            self.server.selections.append(path)
            self.reply({"ok":True})
        elif path in ("/source-picker.js","/wallpaper-picker.js"):
            self.content((self.server.page/path[1:]).read_bytes(), "application/javascript")
        elif path.rsplit("/",1)[-1] in ("bg1.png","bg2.png","bg3.png"):
            self.content((CHECKOUT/"launcher/bg"/path.rsplit("/",1)[-1]).read_bytes(),"image/png")
        else:
            self.send_error(404)

    def do_POST(self):
        if self.path == "/api/app-order":
            edit = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            by_id = {a["appId"]:a for a in self.server.apps}
            ids = list(by_id)
            if edit["base"] != ids:
                return self.reply({"ok":False,"error":"Stock order changed"})
            section = slice(0,6) if edit["section"] == "dock" else slice(6,None)
            if set(ids[section]) != set(edit["order"]):
                return self.reply({"ok":False,"error":"Unexpected move"})
            ids[section] = edit["order"]
            self.server.apps = [by_id[app_id] for app_id in ids]
            self.server.moves.append(edit["section"])
            self.reply({"ok":True,"apps":self.server.apps})
        elif self.path == "/test-stock-reorder":
            apps = self.server.apps
            apps.insert(0,apps.pop(next(i for i,a in enumerate(apps) if a["appId"]=="4")))
            self.reply({"ok":True})
        else:
            self.send_error(404)


def check(chrome, mode, width, height):
    with ThreadingHTTPServer(("127.0.0.1",0),Fixture) as server, tempfile.TemporaryDirectory() as profile:
        server.mode = mode
        server.page = ROOT/"launcher" if mode=="device" else CHECKOUT/"launcher/arcglass"
        server.apps = [{"appId":str(i), "name":f"Installed {i}"} for i in range(1,11)]
        server.moves, server.selections = [], []
        worker = threading.Thread(target=server.serve_forever,daemon=True)
        worker.start()
        try:
            args = [chrome, "--headless=new","--no-first-run","--disable-background-networking",
                    "--disable-extensions","--disable-sync","--proxy-server=http://127.0.0.1:9",
                    f"--user-data-dir={profile}",f"--window-size={width},{height}","--dump-dom",
                    "--virtual-time-budget=15000",f"http://127.0.0.1:{server.server_port}/"]
            result = subprocess.run(args,capture_output=True,text=True,timeout=50,check=True)
            assert 'data-test="passed"' in result.stdout, next(
                (line[:350] for line in result.stdout.splitlines() if '<body' in line), 'Missing document')
            assert server.moves == (["dock","grid"] if mode=="device" else [])
            assert not server.selections, server.selections
        finally:
            server.shutdown()
            worker.join()
    print(f"{mode} {width}x{height}: dock, grid, hold OK, fixed Sources and BACK passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--chrome", required=True)
    chrome = parser.parse_args().chrome
    for mode in ("device","portable"):
        for width,height in ((1280,720),(1920,1080)):
            check(chrome, mode, width, height)
