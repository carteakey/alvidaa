#!/usr/bin/env python3
"""Patch the VIDAA Media app (hi-media) so it can list the exFAT stick.

The stock Media app only shows the volumes the platform mounted (masman
knows vfat/ntfs/ext*, not exfat), and it lists them through the platform
fsal2 iterator.  The exFAT stick on this TV is mounted by our own FUSE
driver at the platform USB path (/mnt/usb/sda), so the app needs three
changes and nothing else:

  1. the device list gets our exFAT volume added (module LLry),
  2. the uuid -> mount point map gets our volume (module LLry),
  3. the file read for that device is answered by our own lister
     (module 1cAF, the file read and the folder counter),

plus a probe that logs what the native file API can do, so the TV log
answers the open questions on its own.

Usage:
    patch-media-app.py <stock app.js> <out app.js> [helper.js]

The patch is exact-match: every replacement must hit exactly once, and the
result is syntax checked with node before it is written.
"""
import hashlib
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))

GET_USB_LIST_OLD = (
    'getUSBList:function(){var e,t;return(null==(e=a.me.req("usb"))'
    '||null==(t=e.getData("getDiskList"))?void 0:t.result)??[]}'
)
GET_USB_LIST_NEW = (
    'getUSBList:function(){var e,t;var r=(null==(e=a.me.req("usb"))'
    '||null==(t=e.getData("getDiskList"))?void 0:t.result)??[];'
    'return window.__alvidaaExfat?window.__alvidaaExfat.withDevice(r):r}'
)

GET_ID_PATH_OLD = (
    'getDeviceIdPath:function(){var e,t;return(null==(e=a.me.req("usb"))'
    '||null==(t=e.getData("getDeviceIdPath"))?void 0:t.result)??new Map}'
)
GET_ID_PATH_NEW = (
    'getDeviceIdPath:function(){var e,t;var r=(null==(e=a.me.req("usb"))'
    '||null==(t=e.getData("getDeviceIdPath"))?void 0:t.result)??new Map;'
    'return window.__alvidaaExfat?window.__alvidaaExfat.withPathMap(r):r}'
)

READ_OLD = (
    'function D(e,t,i,a,s=0){S=p.PF.readUsbContent({usbPath:e,subPath:t,type:i,'
)
READ_NEW = (
    'function D(e,t,i,a,s=0){'
    'if(window.__alvidaaExfat&&window.__alvidaaExfat.owns(e))'
    '{S=window.__alvidaaExfat.reader(e,t,a,s);return}'
    'S=p.PF.readUsbContent({usbPath:e,subPath:t,type:i,'
)

COUNT_OLD = (
    'T=p.PF.readUsbContent({usbPath:i.deviceId,subPath:i.filePath,type:a,'
)
COUNT_NEW = (
    'T=(window.__alvidaaExfat&&window.__alvidaaExfat.owns(i.deviceId))'
    '?window.__alvidaaExfat.reader(i.deviceId,i.filePath,"",0)'
    ':p.PF.readUsbContent({usbPath:i.deviceId,subPath:i.filePath,type:a,'
)

# The device list is written to the store here; this is where the patched
# code learns about the store, the toast API and the refresh function, so
# it can follow the stick when it is ejected or plugged back in.
LIST_OLD = (
    'c.cM.always("refreshDeviceList setDeviceBrowserList: ",t),'
    'a.C.setDeviceBrowserList(t),'
)
LIST_NEW = (
    'c.cM.always("refreshDeviceList setDeviceBrowserList: ",t),'
    'a.C.setDeviceBrowserList(t),'
    'window.__alvidaaExfat&&window.__alvidaaExfat.onList(c,g),'
)

REPLACEMENTS = [
    (GET_USB_LIST_OLD, GET_USB_LIST_NEW, "LLry.getUSBList - device list"),
    (GET_ID_PATH_OLD, GET_ID_PATH_NEW, "LLry.getDeviceIdPath - uuid map"),
    (READ_OLD, READ_NEW, "1cAF.D - file read"),
    (COUNT_OLD, COUNT_NEW, "1cAF.F - folder counter"),
    (LIST_OLD, LIST_NEW, "hbgg.refreshDeviceList - eject / insert"),
]


def fail(msg):
    sys.stderr.write("patch-media-app: %s\n" % msg)
    sys.exit(1)


def main():
    if len(sys.argv) < 3:
        fail("usage: patch-media-app.py <stock app.js> <out app.js> [helper.js]")
    stock_path, out_path = sys.argv[1], sys.argv[2]
    helper_path = sys.argv[3] if len(sys.argv) > 3 else os.path.join(HERE, "helper.js")
    with open(stock_path, encoding="utf-8") as fh:
        src = fh.read()
    with open(helper_path, encoding="utf-8") as fh:
        helper = fh.read()
    if "__alvidaaExfat" in src:
        fail("the input bundle is already patched")
    for old, new, what in REPLACEMENTS:
        n = src.count(old)
        if n != 1:
            fail("%s: expected exactly one match, found %d" % (what, n))
        src = src.replace(old, new, 1)
    tail = (
        "\n;try{window.__alvidaaExfat&&window.__alvidaaExfat.probe()}"
        "\ncatch(e){console.log(\"[ALVIDAA-EXFAT] probe failed \"+(e&&e.message))}\n"
    )
    out = src + helper + tail
    tmp = out_path + ".tmp.js"
    with open(tmp, "w", encoding="utf-8") as fh:
        fh.write(out)
    try:
        subprocess.run(
            ["node", "--check", tmp],
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
    except FileNotFoundError:
        os.remove(tmp)
        fail("node is needed for the syntax check")
    except subprocess.CalledProcessError as exc:
        detail = exc.stdout.decode("utf-8", "replace") if exc.stdout else ""
        os.remove(tmp)
        fail("the patched bundle does not parse:\n%s" % detail)
    os.replace(tmp, out_path)
    data = out.encode("utf-8")
    print("patched %s -> %s" % (stock_path, out_path))
    print("sha256 %s" % hashlib.sha256(data).hexdigest())
    print("bytes  %d" % len(data))


if __name__ == "__main__":
    main()
