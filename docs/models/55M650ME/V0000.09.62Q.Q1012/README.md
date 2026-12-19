# 55M650ME — V0000.09.62Q.Q1012 (VIDAA U09.62) — the update, what it moved, and what still works

- **Model:** 55M650ME
- **Firmware:** V0000.09.62Q.Q1012 (VIDAA `U09.62`)
- **SoC:** MTK9602 (armv7l), kernel `4.19.79+ #1 SMP PREEMPT Mon Oct 12 16:26:44 CST 2026`
- **Region:** ?
- **Browser:** Chromium (cobalt) "odin" (armv7l) — not re-read on this build
- **Reported by:** gh:Ni8 · owner unit
- **Previous firmware on this unit:** [V0000.09.09C.P0930](../V0000.09.09C.P0930/README.md)

## What happened

The owner installed the vendor's update on 2026-12-17; the TV recorded it
itself in `/APPS/ota_history.ini`:

```
UPG_TIME=2026-12-17-08:24:30,SRC_VER=unknown,TGT_VER=V0000.09.62Q.Q1012
```

The TV rebooted with the new bundle (uptime 179 s at 12:26). Everything the
repo owns came back through the boot hook: the root daemon, the adblocker, the
hardening loop, the firewall rules and the resolver pin (verified 2026-12-17
12:26-12:53, see [EVIDENCE.md](./EVIDENCE.md)).

## What the update moved (verified 2026-12-17)

| Thing | 09.09C.P0930 | 09.62Q.Q1012 |
| --- | --- | --- |
| Launcher bundle | `/APPS/channelA/operation-ui/apps/launcher/js/app.js` | `/APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/launcher/js/app.js` |
| Stock bundle | 293 330 B, md5 `42ff3268…` | 323 599 B, md5 `b4d0f0b81f08790e26f6586a5ece5bce`, sha256 `a51d5632…`, owner `305:909`, mode `0640` |
| App list | `app-service.getCurrentShowApps("Launcher")` | `app-service.getAppList({sceneCode:"launcher"})` — the old key is gone |
| App record | `getAppInfoByAppId({appId,url,checkRange})` | `getAppInfo({appId,url,checkRange})` |
| App removal | `invoke("removeOneAppByLauncher",{appId,url})` | `invoke("removeApp",{appId,url,from:"launcher"})` |
| Home tile launch | `apc.start(… startMethod: CMDMETHOD.REMOTECONTROL …)` | `apc.start(… startMethod: CMDMETHOD.LAUNCHER_RECOMMEND ("52") …)` |
| Settings | `setting.open("settings",{vk:"T"})` | `setting.open("settings")` |

The app-service implementation is a JS app
(`/APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/app-service/js/app.js`, 257 562 B),
so the contract is read from the code, not guessed: its `getData` table has
`getAppList`, `getAppInfo`, `getAppInfoByAppId` and **no** `getCurrentShowApps`,
and its action table has `removeApp` and **no** `removeOneAppByLauncher`.
The home tile start method is `CMDMETHOD.LAUNCHER_RECOMMEND`; the apc service
ignores a start that carries the wrong one, which is why an app that is on
screen does not open.

Details: the rows under *What the update moved* in
[EVIDENCE.md](./EVIDENCE.md).

## What works on this firmware (verified)

| Lane | State | Evidence |
| --- | --- | --- |
| Root | working — `vidaa-su` daemon (shell 2323 + adb-shaped command lane 2324), root uid 0 | 2026-12-17 12:26 |
| Boot persistence | working — `/etc/rc.d/rc.local` runs `/var/local/otaTest.sh`; the hook survived the update | 2026-12-17 08:24 → 12:26 |
| Native Home (lane 3) | working — rebuilt against the new stock, installed, apps listed (17) and **apps launch** (owner-verified) | 2026-12-17 12:53-13:13 |
| DNS filter | working — `vidaa-adblocker` on 127.0.0.1:53, resolver pinned to AdGuard fallbacks | 2026-12-17 12:26 |
| Firewall | working — one ACCEPT per lane port: 2324 tcp and 2325 udp always, 2323 tcp only while the shell lane is awake (a sleeping lane closes its listener and takes its rule with it) | 2026-12-17 12:26, 14:20 |
| Firmware dump | done — 42 partitions, 3 875 669 504 B, image sha256 `e9e36e18…` | 2026-12-17 12:34-12:42 |
| Reboot | working — a controlled reboot brought every lane back by itself: the daemon, the adblocker, the hardening loop (exactly one), the firewall rules, the resolver pin and the Home. A second boot (the TV's own standby, woken with the remote) came back the same way | 2026-12-17 14:32, 15:49 |
| App video | working — YouTube and Hotstar play again. The app video injector is the `INJPLAY` service inside the vendor's media server (`/application/mi_daemon_sys.bin`), which our own cast switch used to kill with the Miracast sink. The cast switch no longer touches it and the hardening loop keeps it alive | 2026-12-18 18:20, 18:36 (after a reboot), owner-verified |
| Casting services | out, without touching the video — the AirPlay receiver and the bridge are killed on every pass (APM puts the bridge back, and it is inert); the Screen Sharing entry is out of the Home's input list. The Miracast sink is **not** killed any more: on this model it is the same binary as the media server, which is the app video path | 2026-12-18 18:29 |
| USB storage | working — the exFAT stick mounts on the TV, read-write. The kernel has no exFAT filesystem and **refuses to register one at runtime** (`register_filesystem()` → `-EBUSY`), so the driver runs in user space: FUSE exfat 1.4.0 on libfuse 2.9.9, cross-built static for armv7 | 2026-12-18 19:03-19:04 |
| USB in the Media app | working — the stock Media app shows no exFAT drive at all (the platform never registers the volume); the Media app's own bundle is patched in the writable operationui package (five exact-match edits), the listing comes from our own `tvfiles` on 127.0.0.1:8099, the tile is named after the partition (`FIREBIRD`) and the eject/insert handling uses the platform's own event and wording | 2026-12-19, owner-verified |
| Pairing (lanes 1/2) | still untested on this brand (no `CN=VidaaAppAndroidV01` certificate) | unchanged from 09.09 |

## The Home on this firmware

The candidate is built **against the new stock bundle** (the stock changed, so
the old candidate would have been built on a stale base):

```
stock   firmware/55m650me/operationui-new/apps/launcher/js/app.js
        323 599 B, sha256 a51d56327d8df64d66efaf487de7d50692e82998fb9c6dc28fbcf0735cfbb286
ours    firmware/55m650me/candidate-tvos-09o.js
        782 611 B, md5 5143901850acced5b2360a96d2e6e5b1,
        sha256 001b68fc911fca99613fedb91e956cc7e48623c2a47b80aec5046a61f7defd88
live    /APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/launcher/js/app.js
        owner 305:909, mode 0640 (the ownership the 09.62 stock ships with)
```

The adapter (`tools/launcher-host/native-platform.js`) asks the **older**
key first and falls back to the newer one, so one adapter serves both
generations and a TV that is downgraded keeps working. The key that answers
the app list names the generation, and the rest of the calls follow it.

Teardown: `MODE=rollback` in the switch script restores the stock bundle and
the JS cache. The stock backup on the TV holds the **09.62** stock, so a
rollback lands on the firmware that is actually running.

## Teardown

- `/bin/sh /var/local/alvidaa/native-home/switch-home.sh rollback` — the stock
  Home is back, the JS caches are cleared and the engine restarts.
- The hardening loop (v15) restores the Home by itself after an update: it
  resolves the launcher bundle path instead of assuming one, so it keeps
  working when the firmware moves it again.
- `sh /var/local/alvidaa/usb-exfat.sh unmount` — the exFAT stick is unmounted
  and the driver stops; delete `/var/local/alvidaa/mount.exfat-fuse` and
  `usb-exfat.sh` and nothing of ours is left on the TV.

## The "Network Error" in every app

After the update **every** Chromium-based app failed — YouTube, the TV
Browser — with *"Network Error — the network is not connected"*, while
Settings still said the network was up and the shell could still reach the
internet.

The cause was **not** the network and **not** our resolver pin: the vendor's
DHCP client creates `/var/local/etc/resolv.conf` mode 0640, owner `nwksrv`
(2901), group `UGhisTvm` (303), and none of the processes that need it —
`hisenseUI` (311), the TV Browser (313), the YouTube app (321) — is in
group 303 or in `nwksrv`'s group 2901. Chromium therefore read an **empty
DNS config** (no nameservers) and every lookup came back as
`ERR_NAME_RESOLUTION_FAILED`; the apps reported it as
`{"type":"AppStatus","status":"network error"}`.

The fix is one mode bit — `chmod 644` on the resolver — plus a reboot,
because Chromium reads the file at startup and caches it. Owner-verified
2026-12-18 13:47.

```sh
sh /var/local/fix-app-network.sh        # the repair, on the TV
```

The script also keeps the resolver and the DHCP client's saved state in step
with the DNS filter, drops a dead `nameserver 127.0.0.1` (the filter is
gone, the entry stayed), and hooks itself into the boot hook so the mode
survives the next boot. The supervisor loop carries the same fix (v18).

Details: the *Network Error* rows in [EVIDENCE.md](./EVIDENCE.md).

## The app video path: the media server

The apps play their video through the platform's **media server**,
`/application/mi_daemon_sys.bin`. It is the MI IPC server, and its own log
names the four services it hosts:

```
>> Start  MM service
>> Start  Photoplayer service
>> Start  INJPLAY service      <- the server side of the app video injector
>> Start  SUBTITLE service
```

The **INJPLAY** service is what `HUI_StreamInject*` (the call the apps make)
talks to, and the decoders run inside it too (the `VP9_*`, `ARENDER_*`,
`VO` and `VD` threads are threads of this process). With the server down,
**every app video dies**: the client waits exactly five seconds per call and
then gives up ("Timeout waiting for command (5) to be processed!").

The vendor starts it with the platform (measured after the 2026-12-18
reboot: pid 424, PPid 1, running as the user `mi`, its output on
`/dev/console`, the library path from `/config/profile` +
`/config/daemon_profile`). **Nothing brings a killed copy back** — it was
gone for forty minutes on 2026-12-18, and the app video was dead the whole
time.

That is how the fault looked like a firmware fault, and how it
was ours: the cast switch killed it, because on this model the Miracast sink
**is** this binary and the switch was written to stop the casting.

- The cast switch no longer kills it. "screencast off" is now the *entry*
  being out of the Home's input list plus the casting-only AirPlay
  receivers being down.
- The hardening loop (v19) keeps it alive and starts it before its first
  sleep, so it is there as early as the boot hook can manage.
- A replacement is **not** the same as the original: the platform's
  injector client binds to the media server once, so a copy that starts
  after the platform has bound leaves the app video broken until the TV is
  rebooted (measured 18:35). A copy that starts before the platform binds
  is fine (18:16). The MI device nodes are exclusive, so the vendor's
  instance wins the race after a boot.
- The price is honest: **33 MB of RAM** (against a 251 MB YouTube app) and
  CPU only while it is decoding.

Details: the media-server rows in [EVIDENCE.md](./EVIDENCE.md).

## The USB stick: exFAT

The 8 GB stick is a real exFAT volume — `blkid` says
`/dev/sda1: LABEL="FIREBIRD" UUID="6B23-85FB" TYPE="exfat"` — and the
platform cannot mount it: the 4.19.79+ kernel has no exFAT filesystem, and
**it refuses to learn one**: `register_filesystem()` returns `-EBUSY`, so a
kernel module cannot fix it either. (The module *builds*: a byte-identical
vermagic and all 144 imported symbols present in the unit's kernel — and is
then refused at the one call the platform made.) A module that only reads is
safe on this kernel; one that registers a filesystem is not — **that trap
cost us a reboot**.

The way that works is FUSE, which the kernel already has (`fuse`, `fuseblk`,
`/dev/fuse`). The driver runs in user space: `relan/exfat` (FUSE exfat 1.4.0)
on libfuse 2.9.9, cross-built for armv7 and linked statically.

```sh
# on the TV
sh /var/local/alvidaa/usb-exfat.sh mount     # -> /mnt/usb/sda, read-write
sh /var/local/alvidaa/usb-exfat.sh status
sh /var/local/alvidaa/usb-exfat.sh unmount   # teardown
```

The mount point is the **platform's own USB path** — the path the vendor's
`MountService` uses for USB media — so the TV's own USB menu sees the
volume; `/var/local/usb` is a symlink to it. `/mnt` points into `/tmp`,
which the repo's never-touch rules cover, so that path was used **with the
owner's go-ahead** (2026-12-18). The mount does not survive a reboot (the
driver lives in the tmpfs behind `/mnt`): re-run `usb-exfat.sh mount`. There
is only ever one mount of the stick — two FUSE instances on one block device
would be two writers.

Verified on the unit: the 6 032 942 283 B Matroska file reads with its exact
size and the EBML magic `1a 45 df a3`, md5 of the first and the last 4 MB
compute, and a directory, a 36 B file and a 5 MB random file were written and
read back — and the stick was left exactly as it was found.

The build recipe is `tools/alvidaa-tv/exfat-fuse/build-exfat-fuse.sh`.

## The three filesystem families

The USB path was tested with one partition per filesystem — each a loop
device over an image, mounted **read-write** and written to:

| Filesystem | Driver on this TV | Result |
| --- | --- | --- |
| FAT32 | the kernel's own `vfat` (`CONFIG_VFAT_FS=y`) | mounted rw, file written and read back |
| NTFS | the vendor's Tuxera `tntfs` module (`/usr/local/modules/tntfs.ko`, loaded at boot) | mounted rw, file written and read back; the in-kernel `ntfs` (read-only) mounts it too |
| exFAT | **no kernel driver** — our FUSE exfat 1.4.0 on libfuse 2.9.9 | mounted rw, file written and read back |

The platform's own `MountService` knows all of them — its strings carry
`ntfs`, `vfat`, `exfat`, `tntfs` and `ntfs3g` — and it mounts USB media at
`/mnt/usb/sda`. It mounts FAT and NTFS itself; **exFAT it cannot**, because
the kernel has no exFAT filesystem and refuses to register one.

### What the media app needs

`masman` — the vendor's **mass storage manager** — is the piece that carries
USB volumes to the TV's media library: it watches the USB bus, serves the
`fsal2` file-access layer on `127.0.0.1:2121` that the media library's
harvester (`mdharvester`) scans through, and it was **off**, because our own
daemon switch kept it off. It is **on** now (`daemon-switch.sh masman on`),
and the DLNA renderer stays off (`daemon-switch.sh dlna off`) — the switch
holds one state per daemon now.

With masman up it reports the stick (`Dev changed, action:add, devType:disk,
devname:sda`, and the same for `sda1`), and the volume sits at the platform's
own path. The media library's database (`/var/run/granary.db3`) is still
empty, though: the platform never registered the volume, because its own
mount of an exFAT partition cannot succeed. **For the TV's own media app, a
FAT32 (or NTFS) stick is the path that works natively**; the exFAT stick
needs our driver, which puts the files at the very same path.

The kernel route to a native exFAT mount is **closed**: this unit's
`struct file_system_type` is not upstream 4.19.79's (36 bytes, `next` at
+0x1c), which is why `register_filesystem()` answered -EBUSY; with the
vendor layout fixed the module registers and mounts, but every read then
fails with ENXIO, because the vendor's other structures have moved too. The
driver spun the kernel and froze the TV, and it is **not deployed** - a kernel
exFAT driver for this unit needs the vendor's own headers, which the unit does
not carry. The FUSE driver stays: it reads and writes the stick, costs **no
CPU while idle**, and puts the files at the platform's own path.

**The load average on this unit is not CPU usage.** `/proc/loadavg` reads
about 50 on a healthy box because 50 vendor driver threads sit in
uninterruptible sleep (D state), which counts towards the load but uses no
CPU. `tools/alvidaa-tv/tv-cpu.sh` prints the real breakdown.

Details: the USB rows in [EVIDENCE.md](./EVIDENCE.md).

## The exFAT stick in the Media app

The platform never registers the exFAT volume, so the **stock** Media app
shows no drive at all: its device list is the system-ui usb app's reading of
the fsal2 volume table, and that table only holds the volumes masman
mounted. The Media app's own bundle lives in the writable operationui
package, so it is patched there — five exact-match edits and one helper
file, everything else in the bundle stock.

The listing is served by our own `tvfiles` on `127.0.0.1:8099`, because the
platform file API cannot see the FUSE mount at all. The tile is named after
the partition (`blkid` → FIREBIRD), and the eject/insert handling uses the
platform's own event (`USB_STATE_REMOVED` = 2) and the platform's own
wording (`DMP0196` "[Device name] has been connected", `DMP0341` "No USB
device").

```sh
# on the TV
/bin/sh /var/local/alvidaa/media-exfat/media-patch.sh install   # or: rollback
/bin/sh /var/local/alvidaa/media-exfat/tvfiles-start.sh start    # or: stop | status
```

The mount is **followed**: a FUSE mount is bound to the device node the
stick had, and the kernel hands out a different node when the stick comes
back, so a mount that survived an eject still lists the files but every
read fails with EIO. The service notices, drops the stale mount and makes
it again on the node the kernel has now — and it mounts the stick by
itself, which is also how the lane comes back after a reboot (the boot
hook starts the service; the service waits for the USB to be enumerated).

After a reboot, by hand:

```sh
sh /var/local/alvidaa/usb-exfat.sh mount
/bin/sh /var/local/alvidaa/media-exfat/tvfiles-start.sh start
```

Details: [MODDING.md §8](MODDING.md#8-the-usb-stick-exfat-through-fuse).

## Next steps

- The pairing-based lanes (1 and 2) still need the vendor's own certificate.
- The `all-apps-changed` event name is unchanged, but the 09.62 contract also
  carries `str-suspending`; the adapter does not use it yet.
- The home screen carries **12** tiles where it carried 17 before the update:
  the vendor's first-run wizard rebuilt the launcher's scene after the reboot.
  The apps that are there work; the five that are gone have not been
  identified.
- The **uninstall** on 09.62 (`removeApp`) is still host-verified only — it
  has not been exercised on the TV.
- The adblocker's updater refresh is verified on this build: 236 879 hosts at
  13:23:41, the filter answers on 127.0.0.1:53, `ads.doubleclick.net` is
  answered with 0.0.0.0 and `www.youtube.com` resolves. The refresh at boot
  failed while the network was still down; the filter re-reads the file
  within ten seconds once it is there.
