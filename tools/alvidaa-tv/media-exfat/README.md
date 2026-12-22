# The exFAT stick in the TV's own Media app

The FUSE driver in `../exfat-fuse` puts the stick at the platform's own USB
path (`/mnt/usb/sda`) - and the platform still does not show it, because it
never registers the volume: the Media app's device list is the system-ui
usb app's reading of the fsal2 volume table, and that table only holds the
volumes masman mounted. masman cannot mount exFAT.

The system-ui usb app lives under `/opt`, which is never-touch. The Media
app's own bundle does not:

```
/APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/hi-media/js/app.js
```

So the patch goes there, and it is a **thin seam patch**: five exact-match
edits in the 196 417 B stock bundle plus one helper file appended to it.
Everything else in the bundle is stock.

| File | What it is |
| --- | --- |
| `patch-media-app.py` | the patcher: exact-match, one anchor per seam, `node --check` before it writes |
| `helper.js` | the helper that goes into the bundle |
| `tvfiles.go` | the loopback file service (listing + bytes + status) |
| `media-patch.sh` | install / status / rollback on the TV |
| `tvfiles-start.sh` | start / stop / status of the service on the TV |

## Why a service of our own

The platform file API cannot see the FUSE mount: `getFilelist` and
`getFolderlist` return nothing for every root and path combination. The
listing therefore comes from `tvfiles`, a static armv7 Go service on the TV
that serves the mount point over loopback HTTP (`127.0.0.1:8099`) - the LAN
cannot reach it and it serves nothing outside the mount point.

Two runtime traps are built in: the JSON is served as `text/plain` (Cobalt's
XHR wraps an `application/json` body in a JSON array), and the app finishes
the request in `onload` only (`onreadystatechange` can fire before the
status is known).

## Build (on the host)

```sh
cd tools/alvidaa-tv/media-exfat
python3 patch-media-app.py ~/alvidaa-recovery/build/hi-media/js/app.js \
    ~/alvidaa-recovery/build/app.js.exfat
CGO_ENABLED=0 GOOS=linux GOARCH=arm GOARM=7 go build -ldflags="-s -w" \
    -o ~/alvidaa-recovery/build/tvfiles-armv7 tvfiles.go
md5sum ~/alvidaa-recovery/build/app.js.exfat | cut -d' ' -f1 \
    > ~/alvidaa-recovery/build/app.js.exfat.md5
```

## Put it on the TV

```sh
S="vidaa-su --host <tv-ip> --cmd-port 2324"
$S push ~/alvidaa-recovery/build/tvfiles-armv7 /var/local/alvidaa/media-exfat/tvfiles 0755
$S push ~/alvidaa-recovery/build/app.js.exfat /var/local/alvidaa/media-exfat/app.js.exfat 0644
$S push ~/alvidaa-recovery/build/app.js.exfat.md5 /var/local/alvidaa/media-exfat/app.js.exfat.md5 0644
$S push tools/alvidaa-tv/media-exfat/tvfiles-start.sh /var/local/alvidaa/media-exfat/tvfiles-start.sh 0755
```

## Install and run

```sh
/bin/sh /var/local/alvidaa/media-exfat/media-patch.sh install   # swaps the bundle, restarts the engine
/bin/sh /var/local/alvidaa/media-exfat/tvfiles-start.sh start    # the file service
```

The install stops the UI engine, swaps the bundle as `305:909 0640`,
clears the Cobalt JS cache (otherwise the engine keeps running the bundle
it compiled before) and starts the engine again.

## Teardown

```sh
/bin/sh /var/local/alvidaa/media-exfat/media-patch.sh rollback  # the stock bundle back
/bin/sh /var/local/alvidaa/media-exfat/tvfiles-start.sh stop
```

## The mount follows the stick

A FUSE mount is bound to the **block device node** it was made from, and
the kernel hands out a different node when the same stick comes back. A
mount that survived an eject is therefore stale: the directory still lists
(the FUSE daemon has the metadata cached, so the app shows the files), but
every read of the data fails with **EIO** - the player spins on it and says
"video not supported".

`tvfiles` follows the stick every five seconds: it compares the exFAT
device it finds with `blkid` against the device the mount is bound to, and
reads one byte out of the mount.

- the stick is gone -> the stale mount is dropped,
- the mount is stale -> it is dropped and made again on the node the kernel
  has now,
- there is no mount and the lane is wanted -> the stick is mounted.

The lane is wanted while the marker `/var/local/alvidaa/usb-exfat.want`
exists. The mount helper writes it when it mounts and takes it away when it
unmounts, so `usb-exfat.sh unmount` stays an unmount and the service does
not mount behind your back.

## After a reboot

Neither the mount nor the service survives a reboot. The **boot hook** now
starts the service, and the service mounts the stick itself when the USB is
enumerated (a few seconds after `rc.local` runs):

```sh
# in the boot hook (the owner's own copy - this repo publishes none)
if [ -f $BASE/alvidaa/media-exfat/tvfiles-start.sh ]; then
  sh $BASE/alvidaa/media-exfat/tvfiles-start.sh start >> $LOG 2>&1
  echo "usb lane: tvfiles started" >> $LOG
fi
```

By hand:

```sh
sh /var/local/alvidaa/usb-exfat.sh mount
/bin/sh /var/local/alvidaa/media-exfat/tvfiles-start.sh start
```

## What the app shows

- the tile is named after the partition - `blkid` gives the label (FIREBIRD),
  and the kernel moves the device node between `/dev/sda1` and `/dev/sdb1`,
  so the stick is always found by its type;
- when the drive is pulled, the tile goes away, the app closes the file
  browser it opened on the drive, and a toast says "No USB device" - the
  platform's own `DMP0341` string, on the platform's own `USB_STATE_REMOVED`
  event;
- when the drive cannot be read (the service is down, the mount is gone),
  the folder would be empty with no explanation - so the same `DMP0341`
  toast is shown instead;
- when it comes back, the tile returns and the toast says "FIREBIRD has been
  connected" (`DMP0196`).

The app's own log is at
`/APPS/hisenseUI_applications/UI/HiMedia/alvidaa-exfat.log`, the service's at
`/var/local/alvidaa/media-exfat/tvfiles.log`.
