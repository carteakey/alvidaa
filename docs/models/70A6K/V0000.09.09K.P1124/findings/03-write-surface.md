# 03 — Write surface open (2026-12-22, first writes)

Page: session scratch `launcher/recon-70a6k-w.html` (paced ~1.5 s beats).
First writes on this unit: four benign dot-markers, all under `/APPS`
(rw, p41). No read-only partition touched, no `/OAD` write, no vendor
file replaced. OTA frozen beforehand (owner: menu off + router DNS block
of `ota-tv.vidaahub.com`).

## Measured

| Step | Result |
| --- | --- |
| `basic/fetcher` start over `wss://localhost:9888` (`phoenix://service/basic/fetcher`, method `start`) | sent, service came up |
| `HiUtils_createRequest("fileWrite", {path:".recon_write_marker", mode:6, writedata:…})` | `ret:true, msg:"success"` |
| readback `/APPS/.recon_write_marker` | exact content |
| `vowOS.service.syncExecute("basic/fetcher", {api:"fetchFile", args:{url, directory:"/APPS/.recon_fetcher_marker", permission:420}})` | `ret:true, msg:"download finished"` |
| readback `/APPS/.recon_fetcher_marker` | exact content of the served `marker.txt` |
| `fetchFile` → `/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/.recon_fetcher_marker` | `ret:true` — **fetchFile writes into the package CHA dir** |
| `fileWrite` → `CHA/functions/fetch/.recon_write_marker` | `ret:true` — shim target dir writable |
| readback of both package-dir markers | exact content |

Fetch URL was **absolute** to the installer server
(`http://192.168.1.210:9000/pub/marker.txt`), served by
`tools/u7q/web/server.py` — sidesteps the 55A7KAU same-origin trap (a
failed fetch from a wrong-origin BASE deletes the target).

## Readings

- **No identity gate on this build**: browser-context `fileWrite` is
  ungated (unlike the 09.60V EU_A `appid/md5/permissions` gate). Both
  write primitives (hiutils `fileWrite`, fetcher `fetchFile`) work as
  uid 314 into `/APPS` and the jsservice.basic package dirs.
- The `sw2.js` shim can be placed by **either** primitive — the
  50C350LS "must be placed through the file bridge" delta reduces here
  to "the shim is absent; the dir exists; both writes work".
- With `fileWrite` open, the **`rc.d/rc.local → /var/local/otaTest.sh`
  hook is armable through the bridge** (the `/var/local` write the
  09.01O chain used). Not armed in this phase — superwatch first for
  session root, persistence decision after.

## Markers on the TV (teardown list)

```
/APPS/.recon_write_marker
/APPS/.recon_fetcher_marker
/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/.recon_fetcher_marker
/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/functions/fetch/.recon_write_marker
```

Remove over root SSH once it exists (or in the installer teardown).