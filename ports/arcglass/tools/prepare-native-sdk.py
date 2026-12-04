#!/usr/bin/env python3
"""Prepare checksum-pinned headers/tools locally; TV access is read-only.

Requires a host C compiler and Expat development headers (Xcode provides
these on macOS). This never installs packages or writes to the TV.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
SDK = ROOT / "build/native-sdk"
CHECKSUMS = json.loads((ROOT / "native/prototype/sdk-checksums.json").read_text())
URLS = {
    "wayland-1.20.0.tar.xz": "https://wayland.freedesktop.org/releases/wayland-1.20.0.tar.xz",
    "wayland-protocols-1.25.tar.xz": "https://wayland.freedesktop.org/releases/wayland-protocols-1.25.tar.xz",
    "include/EGL/egl.h": "https://raw.githubusercontent.com/KhronosGroup/EGL-Registry/main/api/EGL/egl.h",
    "include/EGL/eglplatform.h": "https://raw.githubusercontent.com/KhronosGroup/EGL-Registry/main/api/EGL/eglplatform.h",
    "include/KHR/khrplatform.h": "https://raw.githubusercontent.com/KhronosGroup/EGL-Registry/main/api/KHR/khrplatform.h",
    "include/GLES2/gl2.h": "https://raw.githubusercontent.com/KhronosGroup/OpenGL-Registry/main/api/GLES2/gl2.h",
    "include/GLES2/gl2platform.h": "https://raw.githubusercontent.com/KhronosGroup/OpenGL-Registry/main/api/GLES2/gl2platform.h",
}
TV_LIBS = {
    "lib/libwayland-client.so": "/mtd_apexe/board/lib/libwayland-client.so.0.20.0",
    "lib/libwayland-egl.so": "/mtd_apexe/board/lib/libwayland-egl.so.1.20.0",
}

def verified(name, data):
    digest = hashlib.sha256(data).hexdigest()
    if digest != CHECKSUMS[name]:
        raise SystemExit(f"Checksum mismatch for {name}; refusing changed SDK/firmware input")
    return data

def publish(name, data):
    target = SDK / name
    target.parent.mkdir(parents=True, exist_ok=True)
    staging = target.with_name(target.name + ".next")
    staging.write_bytes(verified(name, data))
    staging.replace(target)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fetch-tv-libs", action="store_true", help="Read the two reference libraries over existing root SSH")
    parser.add_argument("--tv", help="Owner SSH host for an optional local SDK import")
    parser.add_argument("--headers-only", action="store_true", help="Prepare the public graphics headers for host builds")
    args = parser.parse_args()
    if args.fetch_tv_libs and not args.tv:
        parser.error("--fetch-tv-libs requires --tv")
    # Numeric IP only; all remote command paths are fixed constants.
    import ipaddress
    if args.tv:
        ipaddress.ip_address(args.tv)
    SDK.mkdir(parents=True, exist_ok=True)
    for name, url in URLS.items():
        if args.headers_only and not name.startswith("include/"):
            continue
        target = SDK / name
        if target.exists():
            verified(name, target.read_bytes())
            continue
        with urllib.request.urlopen(url, timeout=30) as response:
            data = response.read(4 * 1024 * 1024 + 1)
        if len(data) > 4 * 1024 * 1024:
            raise SystemExit("SDK download exceeded size limit")
        publish(name, data)
    if args.headers_only:
        return
    for name, remote in TV_LIBS.items():
        target = SDK / name
        if target.exists():
            verified(name, target.read_bytes())
        elif args.fetch_tv_libs:
            data = subprocess.run(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=8", "-p", "2222", f"root@{args.tv}", f"cat {remote}"], check=True, capture_output=True, timeout=20).stdout
            publish(name, data)
        else:
            raise SystemExit("Missing reference library; pass --fetch-tv-libs for read-only retrieval")
    for name in ("wayland-1.20.0.tar.xz", "wayland-protocols-1.25.tar.xz"):
        with tarfile.open(SDK / name) as archive:
            archive.extractall(SDK, filter="data")
    source = SDK / "wayland-1.20.0/src"
    version = (source / "wayland-version.h.in").read_text()
    for key, value in {"WAYLAND_VERSION_MAJOR": "1", "WAYLAND_VERSION_MINOR": "20", "WAYLAND_VERSION_MICRO": "0", "WAYLAND_VERSION": "1.20.0"}.items():
        version = version.replace("@" + key + "@", value)
    (source / "wayland-version.h").write_text(version)
    scanner = SDK / "wayland-scanner"
    subprocess.run([os.environ.get("CC", "cc"), "-DHAVE_LIBXML=0", "-DHAVE_STRNDUP=1", "-I" + str(source), str(source / "scanner.c"), str(source / "wayland-util.c"), "-lexpat", "-o", str(scanner)], check=True)
    include = SDK / "include"
    for name in ("wayland-client.h", "wayland-client-core.h", "wayland-util.h", "wayland-version.h"):
        shutil.copyfile(source / name, include / name)
    shutil.copyfile(SDK / "wayland-1.20.0/egl/wayland-egl-core.h", include / "wayland-egl-core.h")
    core = SDK / "wayland-1.20.0/protocol/wayland.xml"
    xdg = SDK / "wayland-protocols-1.25/stable/xdg-shell/xdg-shell.xml"
    for mode, source_file, output in [
        ("client-header", core, include / "wayland-client-protocol.h"),
        ("client-header", xdg, include / "xdg-shell-client-protocol.h"),
        ("private-code", xdg, SDK / "xdg-shell-protocol.c"),
    ]:
        subprocess.run([str(scanner), "-c", mode, str(source_file), str(output)], check=True)
    print("Prepared verified native SDK locally. No TV files changed.")

if __name__ == "__main__":
    main()
