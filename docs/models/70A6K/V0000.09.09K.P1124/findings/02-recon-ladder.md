# 02 — Recon ladder (2026-12-22, read-only)

Pages: `launcher/recon-55.html` (v1–v4 baseline), session scratch
`recon-70a6k.html` / `recon-70a6k-b.html` (paced constants ladders, one
fileRead per ~1.3 s beat; text files only — the 55A7KAU bridge traps).
Launched over MQTT via `tools/common/scripts/launch_tile.py` (sidee
session). Captures: POST `/api/recon` to the host recon server. Nothing
was written to the TV in this phase.

## v1–v2 — bridge and sandbox

- UA: `Mozilla/5.0 (X11; Linux armv7l) … Chrome/111.0.5563.146
  Odin/111.5563.5.1 … Model/VIDAA-MT9602
  VIDAA/9.0(Hisense;SmartTV;70A51HSV;MTK9602/V0000.09.09K.P1124;UHD;70A5HS;)`
  — the precise Odin patch level is **111.5563.5.1** (the fingerprint UA
  alone showed 111.0.0.0).
- **75 `Hisense_*` bridge functions** + `HiUtils_createRequest`; `ret` is
  boolean `true`/`false` (A7K shape, not the 09.01 truthy-string shape).
- Wire: every bridge call is `POST http://localhost:9009/service/hiutils`
  with `{"api":"fileRead","args":{"path":"…","mode":6}}`.
- Failed reads leak the **full resolved path** in a Node errno object:
  `{"errno":-2,"code":"ENOENT","syscall":"open","path":"/APPS/…"}` →
  sandbox base `/APPS/`.
- **`../` traversal open**: a single `../` reads `/etc/passwd`; extra
  levels clamp at `/`. Absolute paths join under `/APPS/` and fail.
  Directory reads return `EISDIR` — usable as an existence oracle.

## v3 — mounts, boot chain, identity

- `/proc/mounts`: root squashfs **ro**; dm-mapped **ro** `/3rd`,
  `/vendor/lib`, `/application`, **`/usr/local` (dm-4)**, **`/opt`
  (dm-5)**, `/vendor/lib/utopia`; `/config` ro. **RW**: `/certificate`
  (p17), `/var/run`, `/var/log`, `/var/crash`, **`/OAD` (p42)**,
  **`/APPS` (p41)**, `/cache` (p28), **`/var/local` (p39)**, `/data`
  (p27), `/var/tvservice` (p35). Same partition map shape as the 50A51HUV
  reference.
- **SELinux is permissive**: `/sys/fs/selinux/enforce` = `0`.
- `/etc/passwd`: root shell `/usr/local/scripts/rootlogin.sh` (the
  factory-gate pattern; the script itself reads EACCES as uid 314), `cli`
  user with `/etc/cli_login.sh`.
- Kernel: `Linux 4.19.79+ … #1 SMP PREEMPT Mon Nov 24 09:57:43 CST 2025`
  (gcc 4.9.3 Linaro). Opkg packages all carry `1.0.0-d20251124k` /
  `r20251124k`, `CodeBranch: all_U901_MT9602_OTA_20250407`,
  `Installed-Time: 1767617985` (2026-01-05). **Build date evidence:
  2025-11-24** (kernel compile date + package version suffix).
- `/etc/inittab`: busybox init, runlevel 3, UART getty, sysinit
  `/etc/init.d/rcS`.

## The rc.local hook IS present (delta vs the P1124 sister report)

`/etc/init.d/rcS` ends with `[ -x /etc/rc.d/rc.local ] && /etc/rc.d/rc.local`.
**`/etc/rc.d/rc.local` exists on this unit** (4189 b) and contains the
09.01O-style blind-exec door:

```sh
#Add the interface for OTA auto test.
if [ -e /var/local/otaTest.sh ]; then
    chmod +x /var/local/otaTest.sh
    /var/local/otaTest.sh &
fi
```

- `/var/local/otaTest.sh` itself is **absent** (ENOENT) — the door is
  unarmed, exactly the 50A51HUV pre-hook state. `/var/local` is rw (p39).
- The earlier "no rc.local" readings on the sister builds checked
  **`/etc/rc.local`** (ENOENT here too) — not the `/etc/rc.d/rc.local`
  path rcS actually invokes. Whether the 50C350LS (09.09M.P1124) and
  55A7KAU (09.09O.P1015) units carry the same `rc.d` file is an **open
  question**; their reports' "hook absent" claims may be path artifacts.
  This unit's file is measured, full text captured.
- rc.local also sources `/usr/local/bin/openssh/startsshd.sh` +
  `starttelnetd.sh` **if `/usr/local/bin/openssh` exists** — `/usr/local`
  is dm-4 ro, so that vendor door cannot be armed from the bridge.
- rc.local launches `/basic/autorun.sh` (or dtvap), mtk_launcher services,
  boot animation, zram setup. `HI_UI_HOME` selects `/APPS/channelA` (or
  channelB per `appRunTimeInfoFile.json` runFlag).

## v4 — phoenix identity

- `/proc/self/cmdline`: `/opt/pkgs/tv.vidaa.app.phoenix//bin/phoenix
  --jitless … /APPS/pkgs/tv.vidaa.jsservice.basic/CHA//phoenix.server.js`
  — the **jsservice.basic** package (75UR9S/A7K chain package).
- `/proc/self/status`: **uid 314, gid 314, groups
  `211 233 312 616 702 711 713 902 1018`** — group **616** is the
  superwatch-socket group. CapEff 0 (the browser context itself is
  unprivileged; the root lane is the socket, not the page).

## Constants ladder (P1124 specifics)

- **`CHA/services/serviceList.json` exists**, 4 stock entries:
  `ipchandler`, `tvinfo`, `hiutils` (autoStart+keepAlive), `fetcher`
  (`autoStart:false, isKeepAlive:false`). → the `re_sshd` serviceList
  persistence lane is structurally available.
- **Fetcher is a service** (`CHA/services/fetcher/index.js`, 7085 b;
  `package.json` `permission: {}`, `selfStart:false`). `fetchFile`
  delegates to `baasCallFunction('basic','fetch','fetchfile', …)`;
  `checkRequestCondition` requires `netStatus == 1` and wakeup reason
  ≠ epgupdate. Same service shape as the 50C350LS P1124 report.
- **`CHA/functions/fetch/` directory EXISTS** (EISDIR) but `sw2.js` is
  absent (ENOENT) — the shim can be placed without any mkdir.
- **`/usr/local/scripts/ipk_install.sh` exists** (`#!/bin/bash` — bash is
  present on this build): `opkg ${options} --force-reinstall install
  <ipk>` then `ipk-update -n <pkg>`; result file
  `/tmp/ipk_install_result` created empty (`rm -f; touch; chmod 640;
  chown 314:314` — readable by the app uid here), written **only on
  failure**: `{"code":414,…}` opkg failed, `{"code":408,…}` ipk-update
  failed. Matches the A7K semantics and the 50C350LS "408 after successful
  postinst" note.
- **opkg status db** `/APPS/pkgs/opkgmeta/status`: `Architecture:
  mtk9602` (vendor packages `mtk9602`/`all`) — the IPK must use
  `mtk9602`. `tv.vidaa.jsservice.system` **is registered** in the status
  db (delta vs the 50C350LS "jsservice.system absent" note — registered
  there ≠ absent here; its `CHA/CHB pkgmgr` paths are ENOENT on this
  unit, so the registered package's file layout differs or lives
  elsewhere).
- `PackageInstall.js` not found at `basic/CHA/pkgmgr`,
  `basic/CHA/services/pkgmgr`, `system/CHA/pkgmgr`, `system/CHB/pkgmgr`
  (all ENOENT). The superwatch **command id will be determined
  empirically** (sister P1124 measured install `53`; `82` answers `604`
  on 09.09 builds).
- **`/OAD/AppUpgradeSwitch.json`: EACCES** as uid 314 (both mode 7 and
  `../OAD/…`). The file exists but is not bridge-readable — `upgradeFlag`
  cannot be verified pre-root on this unit. OTA freeze for this session
  rests on the owner's menu disable + router DNS block of
  `ota-tv.vidaahub.com`; re-verify over root SSH later.
- `opkg.conf` not at `/opt/apps/opt-pkgs/` nor `/usr/local/etc/`
  (ENOENT); location unresolved, not blocking (arch confirmed via the
  status db).

## Lane assessment after recon

1. **Superwatch FaaS chain** (primary, session root without reboot):
   fetcher `fetchFile` places `sw2.js` + `installer.ipk` → POST
   `https://localhost:9888/function/basic/fetch/sw2` with `53/54` →
   `ipk_install.sh` → postinst uid 0 → dropbear 8008. All preconditions
   measured green (group 616, fetcher service, functions dir, installer
   script, arch).
2. **`rc.d/rc.local → /var/local/otaTest.sh` hook** (boot persistence,
   native to this build): armable via bridge `fileWrite` if the write
   gate is open — being measured by the write test. Simpler than the
   `re_sshd` serviceList lane and survives reboot by design.
3. Hook lane for *session* root would need a reboot; superwatch gives
   root first, then the hook (or re_sshd) can be installed over SSH with
   full verification.