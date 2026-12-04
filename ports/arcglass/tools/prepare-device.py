#!/usr/bin/env python3
"""Build the self-contained Q0721 current-boot release on the development host."""
import argparse
import base64
import hashlib
import json
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
WEB_FILES = ("index.html", "device-host.js", "source-picker.js", "wallpaper-picker.js")
CHECKOUT = ROOT.parents[1]


APP_ART = {
    "3":"banners/youtube-dark.svg", "sidee_nuvio_linux":"banners/nuvio-wordmark.png",
    "2568":"banners/stremio-wordmark.png", "351":"banners/appletv-pearl.svg",
    "1":"banners/netflix.png", "2256":"banners/spotify.png", "16":"store/browser.png",
    "284":"store/channels.png", "184":"store/ondemand.png", "2243":"store/art.png",
    "164":"store/store.png", "15":"store/weather.png", "2181":"store/kids.png", "166":"store/manual.png",
}


def custom_gallery(directory, web):
    from PIL import Image, ImageFilter, ImageOps
    files = sorted(p for p in directory.iterdir() if p.suffix.lower() in (".jpg",".jpeg",".png",".webp"))
    if not 1 <= len(files) <= 48:
        raise ValueError("Choose a gallery with 1–48 images")
    thumbs = web/"wallpapers/thumbs"
    thumbs.mkdir(exist_ok=True)
    catalogue, frost = [], {}
    for original in files:
        wall_id = original.stem
        if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,79}",wall_id) or (wall_id + ".jpg") in frost:
            raise ValueError("Use distinct wallpaper basenames with letters, numbers, underscores or hyphens")
        filename = wall_id + ".jpg"
        with Image.open(original) as source:
            wall = ImageOps.fit(ImageOps.exif_transpose(source).convert("RGB"),(1920,1080))
        target = web/"wallpapers"/filename
        wall.save(target,quality=83,optimize=True)
        preview = wall.resize((320,180),Image.Resampling.LANCZOS)
        preview.save(thumbs/filename,quality=80)
        encoded=io.BytesIO()
        preview.filter(ImageFilter.GaussianBlur(8)).save(encoded,format="JPEG",quality=85)
        frost[filename]={"sha256":hashlib.sha256(target.read_bytes()).hexdigest(),
                         "jpeg":base64.b64encode(encoded.getvalue()).decode("ascii")}
        catalogue.append({"id":wall_id,"name":wall_id.replace("-"," ").replace("_"," "),
                          "category":"My wallpapers","file":filename})
    js=web/"wallpaper-picker.js"
    text=js.read_text()
    start=text.index("var WALLPAPERS = ")
    end=text.index("var frostManifest",start)
    js.write_text(text[:start]+"var WALLPAPERS = "+json.dumps(catalogue)+";\n"+text[end:])
    (web/"wallpaper-frost.json").write_text(json.dumps(frost,separators=(",",":")))


def build(destination, wallpapers=None, artwork=None):
    destination = destination.resolve()
    if destination.exists():
        raise SystemExit(f"Choose a new output directory: {destination}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as stage:
        package = Path(stage) / "arcglass"
        package.mkdir()
        env = dict(os.environ, CGO_ENABLED="0", GOOS="linux", GOARCH="arm", GOARM="7",
                   GOWORK="off", GOPROXY="off", GOTOOLCHAIN="local")
        subprocess.run(["go", "build", "-trimpath", "-ldflags=-s -w",
                        "-o", str(package/"panel-control"), "."], cwd=ROOT/"control", env=env, check=True)
        subprocess.run(["zig", "cc", "-target", "arm-linux-musleabihf", "-static", "-Os",
                        "-Wall", "-Wextra", "-Werror", "native/key-router.c",
                        "-o", str(package/"home-key")], cwd=ROOT, check=True)
        for name in ("device-session.cjs", "launch-device-home.cjs", "device-shortcut.cjs"):
            shutil.copyfile(ROOT/"tools"/name, package/name)
        shutil.copyfile(ROOT/"native/device-home-session.cjs", package/"device-home-session.cjs")
        shutil.copyfile(ROOT/"native/service.js", package/"service.js")
        web = package/"web"
        (web/"wallpapers").mkdir(parents=True)
        (web/"icons").mkdir()
        for name in WEB_FILES:
            shutil.copyfile(ROOT/"launcher"/name, web/name)
        shutil.copyfile(ROOT/"launcher/icons/arcglass.svg", web/"icons/arcglass.svg")
        if wallpapers is None:
            for name in ("bg1.png", "bg2.png", "bg3.png"):
                shutil.copyfile(CHECKOUT/"launcher/bg"/name, web/"wallpapers"/name)
            shutil.copyfile(ROOT/"launcher/wallpaper-frost.json", web/"wallpaper-frost.json")
            shutil.copytree(ROOT/"launcher/wallpapers/thumbs", web/"wallpapers/thumbs")
        else:
            custom_gallery(wallpapers, web)
        if artwork is not None:
            available = {}
            for app_id, name in APP_ART.items():
                source = artwork/name
                if source.is_file():
                    target = web/"icons"/name
                    target.parent.mkdir(exist_ok=True)
                    shutil.copyfile(source,target)
                    available[app_id] = name
            page = web/"index.html"
            page.write_text(page.read_text().replace("var appArtwork = {};", "var appArtwork = "+json.dumps(available)+";"))
        assets = {}
        for path in sorted(web.rglob("*")):
            if path.is_file():
                data = path.read_bytes()
                assets[path.relative_to(web).as_posix()] = {
                    "sha": hashlib.sha256(data).hexdigest(), "bytes": len(data)}
        (package/"assets.json").write_text(json.dumps(assets, sort_keys=True, separators=(",", ":")))
        package.rename(destination)
    print(f"Built {destination}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--wallpapers",type=Path,help="Optional owner-supplied image directory (requires Pillow)")
    parser.add_argument("--artwork",type=Path,help="Optional owner-supplied ArcGlass icons directory")
    args = parser.parse_args()
    build(args.output, args.wallpapers, args.artwork)
