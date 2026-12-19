# 55M650ME V0000.09.62Q.Q1012 (55M650ME) — modding notes

The lanes themselves did not change with the firmware: the root chain, the
su daemon, the adblocker and the boot hook all survived the update and were
re-verified on 2026-12-17. What changed is **where the launcher's bundle
lives** and **what the app service is called**. Both are documented in
[README.md](./README.md); this file is the operating procedure.

## 1. The root lane (unchanged)

```sh
# the client speaks the command lane 2324 (the shell lane 2323 needs the JS client)
S="$HOME/vidaa-su/target/release/vidaa-su --host 192.168.31.107 --cmd-port 2324"
$S exec 'uname -a'
$S pull /remote /local
$S push local /remote 0755      # the third argument is the BARE octal mode
```

This unit has no OpenSSH and no dropbear, so the daemon's command lane is the
way in. The boot hook (`/var/local/otaTest.sh`, run by `/etc/rc.d/rc.local`)
starts the daemon itself; the hardening loop heals it if it dies.

## 2. The native Home on 09.62

The launcher bundle is a file under the app package:

```
/APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/launcher/js/app.js
  owner 305:909, mode 0640   (the ownership the 09.62 stock ships with)
```

Install:

```sh
# 1. build against the stock bundle of THIS firmware (the sha256 is required)
node tools/launcher-host/build-native-tvos.cjs \
     firmware/55m650me/operationui-new/apps/launcher/js/app.js \
     firmware/55m650me/candidate-tvos-09o.js \
     a51d56327d8df64d66efaf487de7d50692e82998fb9c6dc28fbcf0735cfbb286

# 2. push the candidate and its md5, then swap it in through the switch script
#    (the engine is stopped, the bundle is swapped atomically, the JS cache
#    is cleared and the engine is started again)
```

The switch script on the TV (`/var/local/alvidaa/native-home/switch-home.sh`)
knows the path of this firmware and the stock md5 of it; `MODE=switch`
replaces one candidate with another and keeps the stock backup, `MODE=rollback`
restores the stock bundle and the JS cache.

**The stock backup must be the stock of the firmware that is running.** After
the update the backup was replaced with the 09.62 stock (323 599 B, md5
`b4d0f0b8…`), so a rollback lands on the bundle that belongs to the running
firmware.

### The adapter has to follow the generation

The 09.62 app service answers `getAppList({sceneCode:"launcher"})` and knows
nothing about `getCurrentShowApps`. The adapter asks the **older** key first
and falls back to the newer one:

- the key that answers the app list names the generation (`appKey`),
- the record read, the removal call, the launch method and the settings call
  follow it.

That way the same adapter serves the 09.09 units and the 09.62 ones, and a
downgraded TV keeps working.

## 3. The firmware dump (done on this unit)

The dump goes over the **reverse** root channel: the TV dials the host
(`bash /dev/tcp`), one partition per connection, streamed into a sparse
image at its true offset. Afterwards every partition is re-read out of the
finished image and compared hash by hash — the verification is part of the
tool, not a promise.

```sh
python3 dump-firmware.py <out-dir> <basename> <parttable.json>
```

Result: 42 partitions, 3 875 669 504 B, image sha256
`e9e36e18cdbafabd0a3934c40261c5ed7cb84c3a4df8ed4f70c076d66c537578`,
623 s. The map is in [firmware-map.json](./firmware-map.json); the images stay
in the git-ignored `firmware/` tree.

**The dump has no partition table.** The first 4096 sectors (2 MiB, the
MBR/GPT) are not in any partition image, so a restored image must never be
written over them.

## 4. The hardening loop after an update (v15)

The loop restores the Home when an OTA puts the factory bundle back. It must
not assume where the bundle lives — the 09.62 firmware moved it — so it
resolves the path: the launcher's own switch script names the bundle it was
built for, and the app-package path is the fallback for a firmware that
moves it again.

```sh
# on the TV
HOME_APP=$(home_app)     # -> /APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/launcher/js/app.js
```

The expected md5 is read from `$HOME_DIR/candidate.md5`, so a new candidate
is picked up without touching the loop.

## 5. The casting services (AirPlay and screen casting)

The owner does not want them on the TV at all, so the cast switch removes the
services instead of only hiding their entries. The policy is still one file
(`/var/local/alvidaa_cast.flags`, read by the Home every five seconds), and
the switch is still the way back:

```sh
sh /var/local/alvidaa/cast-switch.sh status
sh /var/local/alvidaa/cast-switch.sh all off     # the casting is out
sh /var/local/alvidaa/cast-switch.sh all on      # and back again
```

What "off" does now:

- the **AirPlay receiver and the bridge** are killed on every pass of the
  loop. The bridge is APM's own (`isKeepAlive = true`,
  `restore_time_when_crash = 10`) and its config is read-only under
  `/usr/local`, so APM puts it back within seconds — with the vendor's marker
  present it registers nothing and opens no socket, so what comes back is an
  idle process of about 6 MB;
- the **Screen Sharing entry** is out of the Home's input list (the flag
  file).

What "off" does **not** do any more, and why:

- the **screen casting sink** is **not** killed. On this model the sink IS
  `/application/mi_daemon_sys.bin` — the MI IPC server that hosts the
  `INJPLAY` service, which is the server side of the app video injector
  (`HUI_StreamInject*`), and the process the decoders run in. Killing it
  took YouTube and Hotstar with it (2026-12-18). The cast
  switch never kills it, and the hardening loop (v19) starts it if it is
  not there.

The price is 33 MB of RAM (the process) and the decode work it does while a
stream plays; idle it is close to zero CPU. A missing flag file means
"off" — so a policy file that cannot be read is a policy that is applied.

Starting the media server by hand needs the vendor's library path plus
`/vendor/lib/utopia/mi_ipc_server` and `/vendor/lib/openssl/1.0.2s` —
without them it dies with "cannot open shared object file".

## 6. After a reboot

Everything the repo owns comes back by itself: the daemon, the adblocker,
the hardening loop, the firewall rules and the resolver pin (verified
2026-12-17 14:32, and again after a second boot at 15:49).

The TV also goes into **standby** on its own after a while - it stopped
dialling the host at 14:50:14 and vanished from the LAN - and waking it with
the remote is a **reboot** on this build (uptime 60 s when it answered). So
"the TV is unreachable" can mean "it is asleep", and a remote key press
brings the whole lane back. The vendor's first-run wizard covers the Home after the
boot; `inputkeyevent f005` (HOME) dismisses it:

```sh
export LD_LIBRARY_PATH=/mslib:/vendor/lib/directfb:/usr/local/lib:/usr/lib:/lib
/usr/local/bin/inputkeyevent f005
```

## 7. What is still missing

- The pairing-based lanes (1 and 2) need the vendor's own certificate
  (`CN=VidaaAppAndroidV01`); it is not in `server/keys/`, so the file-bridge
  and the native lanes are what this unit has.
- The engine's DevTools port is not open on this build (the process carries
  `--remote_debugging_port=9666` but nothing listens), so the JS runtime
  cannot be inspected from outside the TV.

## 8. The USB stick (exFAT through FUSE)

This kernel has no exFAT filesystem and will not register one:
`register_filesystem()` returns `-EBUSY`. So the driver is a
user-space one - FUSE exfat 1.4.0 (`relan/exfat`) on libfuse 2.9.9, both
cross-built for armv7 and linked statically.

```sh
# 1. build it on the host (fetches the cross toolchain, libfuse and
#    relan/exfat, and links a static armv7 binary)
sh tools/alvidaa-tv/exfat-fuse/build-exfat-fuse.sh

# 2. put it on the TV
vidaa-su push ~/alvidaa-recovery/build/exfat-master/fuse/mount.exfat-fuse.static \
    /var/local/alvidaa/mount.exfat-fuse 0755
vidaa-su push tools/alvidaa-tv/exfat-fuse/usb-exfat.sh \
    /var/local/alvidaa/usb-exfat.sh 0755

# 3. mount
sh /var/local/alvidaa/usb-exfat.sh mount
```

The mount point is the **platform's own USB path**, `/mnt/usb/sda` - the
path the vendor's `MountService` uses for USB media, so the TV's own USB
menu sees the volume. `/mnt` points into `/tmp`, which the never-touch rules
cover, so this path was used **with the owner's go-ahead** (2026-12-18).
`/var/local/usb` is a symlink to the mount point, and there is only ever
one mount of the stick (two FUSE instances on one block device would be two
writers). The driver mounts as `fuseblk`, so the platform's storage service
does not see it as a USB volume; that is expected.

The mount does not survive a reboot - the driver lives in the tmpfs behind
`/mnt` - so `usb-exfat.sh mount` is run again after a boot. That is the
owner's choice; nothing was added to the boot hook.

Teardown:

```sh
sh /var/local/alvidaa/usb-exfat.sh unmount
```

## 9. The three filesystem families, and the media app

Each filesystem family was tested on the TV with one partition each (loop
devices over an image, so the owner's stick was never touched):

```sh
# FAT32 - the kernel's own vfat
losetup /dev/loop0 /var/local/test-fat.img
mkdir -p /var/local/mnt-fat && mount -t vfat /dev/loop0 /var/local/mnt-fat

# NTFS - the vendor's Tuxera module (tntfs.ko is loaded at boot)
losetup /dev/loop1 /var/local/test-ntfs.img
mkdir -p /var/local/mnt-ntfs && mount -t tntfs /dev/loop1 /var/local/mnt-ntfs

# exFAT - our own FUSE driver (the kernel has no exFAT filesystem)
losetup /dev/loop2 /var/local/test-exfat.img
mkdir -p /var/local/mnt-exfat
/var/local/alvidaa/mount.exfat-fuse /dev/loop2 /var/local/mnt-exfat
```

All three mount **read-write**, and a file written on each was read back.
The in-kernel `ntfs` (read-only) mounts the same NTFS volume and reads what
the Tuxera driver wrote.

The images are built on the host (`mkfs.vfat`, `mkfs.exfat`, `mkntfs`) and
pushed over the command lane; the pushes stay under the 64 MB limit.

### The media app

`masman` is the vendor's mass storage manager. It watches the USB bus and
serves the `fsal2` file-access layer (`127.0.0.1:2121`) that the media
library's harvester (`mdharvester`) scans through - **without masman, no USB
volume can reach the TV's media app**. Our daemon switch used to keep it
off to save RAM; the switch now holds one state per daemon:

```sh
sh /var/local/alvidaa/daemon-switch.sh masman on    # USB volumes for the media app
sh /var/local/alvidaa/daemon-switch.sh dlna off     # the DLNA renderer stays off
sh /var/local/alvidaa/daemon-switch.sh status
```

The cost is small: masman 4.3 MB, the DLNA renderer 1.6 MB (it stays off),
the harvester 1.5 MB (it was already running).

The platform's own `MountService` mounts USB media at `/mnt/usb/sda` and
knows `ntfs`, `vfat`, `exfat`, `tntfs` and `ntfs3g` - but it can only mount
what the kernel knows, so **an exFAT stick is only ever mounted by our
driver**. The files are at the same path either way.

### The kernel route, and why it is closed

A kernel exFAT module was built for this unit (upstream 4.19.79, the unit's
own config, the unit's exact vermagic) and the platform refused it. The
reason is in `register_filesystem()`:

```c
if (fs->next)
	return -EBUSY;
```

**This unit's `struct file_system_type` is 36 bytes and is not upstream's**:
`name` +0, `fs_flags` +4, `mount` +8, two vendor words, `kill_sb` +0x14,
`owner` +0x18, `next` **+0x1c**, `fs_supers` +0x20 (upstream: `kill_sb`
+0x0c, `owner` +0x10, `next` +0x14). A module built against upstream headers
therefore has its `next` word read from the wrong offset, and the kernel
answers -EBUSY.

The layout can be read straight out of the vendor's own module -
`/usr/local/modules/tntfs.ko` is built against the vendor's headers:

```sh
readelf -sW tntfs.ko | grep ntfs_fs_type      # 36 bytes
readelf -rW tntfs.ko | sed -n '/rel.data/,$p'   # name +0, mount +8, kill_sb +0x14, owner +0x18
```

Build the module with that layout and it registers (`exfat` appears in
`/proc/filesystems`) - and then the wall: every read of the root directory
fails with **ENXIO**, on the owner's stick and on a clean `mkfs.exfat` image
alike, because the vendor's `super_block`, `inode` and `file_operations`
have moved too. **A kernel exFAT driver for this unit needs the vendor's own
headers; do not rebuild it from upstream headers.** While it was mounted it
spun the kernel (load average 50+, `umount` hanging inside the driver) and
froze the TV; the unit was recovered with an immediate reboot
(`echo b > /proc/sysrq-trigger`) and the module was deleted from the unit.

### What the Media app needs, exactly

The Media app's device list is fsal2's (`deviceId` = `"FSL2://<vid>-<pid>"`),
fsal2's volumes are masman's (registered after masman mounts the device
itself), and masman picks its mount method from a **blkid** probe of the
volume with a table of **vfat, ntfs, ntfs3g, tntfs, ext2** - no exfat. The
kernel has no exFAT either. So an exFAT stick is refused twice over and the
Media app cannot list it, whatever is mounted at `/mnt/usb/sda` by hand.

```sh
# what the platform would do with an NTFS or FAT32 stick (masman's own types)
blkid /dev/sda1                      # TYPE="ntfs" or TYPE="vfat"
mount -t tntfs /dev/sda1 /mnt/usb/sda   # the vendor's Tuxera module, read-write
```

Both types are then registered with fsal2, indexed by mdharvester into
`/var/run/granary.db3`, and the Media app lists them.

### Reading the CPU numbers

`/proc/loadavg` reads about 50 on this unit even when it is healthy: **50
vendor driver threads sit in uninterruptible sleep** (D state), which counts
towards the load average and uses no CPU. Measure the busy time instead:

```sh
sh /var/local/alvidaa/tv-cpu.sh      # per-process and per-thread CPU, plus the D-state count
```

Our own pieces are a rounding error in it: the FUSE exFAT driver uses **0
jiffies** while idle (it wakes only on a request), the adblocker ~1.5 % of a
core, the hardening loop ~1 %, the root daemon ~1 %. The hogs are the
vendor's own apps - the Store app's renderer on the Hotstar page, `mi_daemon_sys.bin`,
the AI service.

## 10. The exFAT stick in the Media app

The platform cannot mount exFAT, so it never registers the volume and the
stock Media app shows no device at all. Its device list comes from the
system-ui `usb` app, which reads the platform's fsal2 volume table - and
that table only holds the volumes masman mounted. The system-ui package
lives under `/opt`, which is never-touch, so the device entry cannot be
added there.

The writable place is the Media app's own bundle, in the operationui
package:

```
/APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/hi-media/js/app.js
```

The patch is a **thin seam patch**: five exact-match edits in a 196 417 B
stock bundle plus one helper file appended to it. Everything else in the
bundle is stock.

| Where | What it does |
| --- | --- |
| `LLry.getUSBList` | adds our volume to the device list (the tile) |
| `LLry.getDeviceIdPath` | adds our uuid to the uuid -> mount point map |
| `1cAF.D` | answers the file read for our device |
| `1cAF.F` | answers the folder counter for our device |
| `hbgg.refreshDeviceList` | hands the helper the app module and the refresh function |

The helper is `tools/alvidaa-tv/media-exfat/helper.js`; the patcher
(`patch-media-app.py`) refuses to write a bundle that does not parse
(`node --check`) or that does not match every one of the five anchors
exactly once.

### The listing comes from our own file service

The platform file API provably cannot see the FUSE mount: `getFilelist`
and `getFolderlist` return nothing for every root and path combination.
So the listing is served by `tvfiles`, a small static armv7 Go service on
the TV that serves the mount point over loopback HTTP:

```
GET /list?path=/            -> the directory listing (JSON)
GET /file?path=/movie.mkv   -> the bytes, with Range support
GET /status                 -> {"mounted":true,"label":"FIREBIRD"}
```

Two runtime traps are built into it: the JSON is served as `text/plain`,
because Cobalt's XHR wraps an `application/json` body in a JSON array; and
the app finishes the request in `onload` only, because in this runtime
`onreadystatechange` (readyState 4) can arrive before the status is known.

The rows the helper hands back carry the platform's own shape
(`fileType`, `tempPath`, `tempName`, `tempTime`, `tempSize`) with
`DIRECTORY.FIELD_TYPE_*` values (folder 64, video 4, audio 8, photo 16,
text 256), and `tempPath` is a `file://` URL into the FUSE mount, which the
native player reads.

### Eject and insert

The platform's own constants are used, measured in the bundle's
`MODELJS_DEFINE`: `USB_STATE_ADDED` 1, `USB_STATE_REMOVED` 2. The helper
watches the drive through `/status` and hands the app's own
`refreshDeviceList` the event it expects, so the app drops the tile and
closes the file browser it opened on the drive - the platform's own
`_dealDeviceRemove` path does the work.

The wording is the platform's too, from the language pack the app already
loads: `DMP0196` ("[Device name] has been connected", with the name
substituted the way the system-ui usb app does it) and `DMP0341` ("No USB
device"). Nothing was added to the language pack.

The volume label comes from `blkid` - the same tool the mount script uses
to find the stick - so the tile is named after the partition (FIREBIRD)
and follows the drive when another one is plugged in. The kernel moves the
device node between `/dev/sda1` and `/dev/sdb1`, so the stick is always
found by its type (`blkid -t TYPE=exfat -o device`), never by the name the
mount recorded.

Verified on the unit: the app log carries `usb ejected (FIREBIRD)` and then
`usb inserted (FIREBIRD)` when the owner pulled the stick and plugged it
back in, and the owner confirmed the tile, the eject and the playback
("ejection and re-connected now works flawless").

### The mount follows the stick

A FUSE mount is bound to the **block device node** it was made from, and
the kernel hands out a different node when the same stick comes back. So a
mount that survived an eject is stale: the directory still lists (the FUSE
daemon has the metadata cached, which is why the app shows the files), but
every read of the data fails with **EIO** - the player spins on it forever
and the app says "video not supported".

`tvfiles` therefore follows the stick. Every five seconds it compares the
exFAT device it finds with `blkid` against the device the mount is bound to
and reads one byte out of the mount:

- the stick is gone -> the mount is dropped (it is stale anyway),
- the mount is stale -> it is dropped and made again on the node the
  kernel has now,
- there is no mount and the lane is wanted -> the stick is mounted.

The lane is wanted while the marker `/var/local/alvidaa/usb-exfat.want`
exists: the mount helper writes it when it mounts and takes it away when it
unmounts, so an explicit `usb-exfat.sh unmount` stays an unmount and the
service does not mount behind the owner's back.

**The mount that still reads is the truth, not blkid.** `blkid` exits 2 both
for "nothing matched" and for a device it could not read, so its exit code
cannot be read as an answer: doing that dropped a **live** mount every five
seconds, and the platform's own usb app then announced "External USB drive
removed" and "[Device name] has been connected" over and over. The service
now asks the mount itself - it reads a byte well past the head of the first
file, so the page cache cannot answer for a device that is gone - and blkid
only says which node to mount and what the volume is called.

### The lane comes back after a reboot

Neither the mount nor the service survives a reboot, and the Media app is
useless without both. The boot hook now starts the service
(`/var/local/alvidaa/media-exfat/tvfiles-start.sh start`), and the service
mounts the stick itself when the USB is enumerated - which is a few
seconds after `rc.local` runs, so the service has to wait for it rather
than the hook.

```sh
# in the boot hook (the owner's own copy - this repo publishes none)
if [ -f $BASE/alvidaa/media-exfat/tvfiles-start.sh ]; then
  sh $BASE/alvidaa/media-exfat/tvfiles-start.sh start >> $LOG 2>&1
  echo "usb lane: tvfiles started" >> $LOG
fi
```

Verified: after a controlled reboot the hook logged `usb lane: tvfiles
started`, the service (pid 937) mounted the stick by itself, and the owner
confirmed that the drive is there and plays.

### Install, status, rollback

```sh
# build on the host
python3 tools/alvidaa-tv/media-exfat/patch-media-app.py <stock app.js> <out>
CGO_ENABLED=0 GOOS=linux GOARCH=arm GOARM=7 go build -o tvfiles-armv7 \
    tools/alvidaa-tv/media-exfat/tvfiles.go

# on the TV
/bin/sh /var/local/alvidaa/media-exfat/media-patch.sh install   # or: rollback
/bin/sh /var/local/alvidaa/media-exfat/tvfiles-start.sh start    # or: stop | status
```

The install stops the UI engine, swaps the bundle as `305:909 0640`,
clears the Cobalt JS cache (`compiled_js` and `uncompiled_js` under
`/var/local/hisenseUI/cobalt_home/.cache/cobalt` - without that the engine
keeps running the bundle it compiled before) and starts the engine again.
The stock bundle is kept at
`/var/local/alvidaa/media-exfat/backup/app.js.stock`; `rollback` puts it
back. Nothing outside the writable operationui package and `/var/local` is
touched.

After a reboot the boot hook brings both back (see above); by hand it is:

```sh
sh /var/local/alvidaa/usb-exfat.sh mount
/bin/sh /var/local/alvidaa/media-exfat/tvfiles-start.sh start
```
