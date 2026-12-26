# The USB stick: a FUSE exFAT driver for this TV

The 09.62 firmware on the 55M650ME **cannot mount an exFAT stick**:

- the kernel has no exFAT filesystem (`/proc/filesystems` lists ext2/3/4,
  squashfs, vfat, msdos, ntfs, romfs, fuseblk, tntfs - no exfat),
- `blkid` still identifies the partition correctly
  (`/dev/sda1: LABEL="FIREBIRD" UUID="6B23-85FB" TYPE="exfat"`),
- the platform's own `MountService` mounts USB media under `/mnt/usb/sda`,
  but only for the filesystem types the kernel knows.

And a kernel module cannot fix it either: **this kernel refuses to register
a new filesystem at runtime** - `register_filesystem()` returns `-EBUSY`.

So the exFAT driver has to run in **user space**, on the TV's own kernel
FUSE support:

```
tools/alvidaa-tv/exfat-fuse/build-exfat-fuse.sh   # cross-build (host)
tools/alvidaa-tv/exfat-fuse/usb-exfat.sh          # mount/status/unmount (TV)
```

## Build (on the host)

```sh
sh tools/alvidaa-tv/exfat-fuse/build-exfat-fuse.sh
# -> ~/alvidaa-recovery/build/exfat-master/fuse/mount.exfat-fuse.static
```

It fetches the musl.cc arm-linux-musleabihf cross toolchain, libfuse 2.9.9
and relan/exfat (FUSE exfat 1.4.0), and links the driver **fully static** -
the TV needs no extra shared library, and its own glibc is not involved.

## Put it on the TV

```sh
vidaa-su push mount.exfat-fuse.static /var/local/alvidaa/mount.exfat-fuse 0755
vidaa-su push tools/alvidaa-tv/exfat-fuse/usb-exfat.sh /var/local/alvidaa/usb-exfat.sh 0755
```

## Use it

```sh
sh /var/local/alvidaa/usb-exfat.sh mount     # read-write
sh /var/local/alvidaa/usb-exfat.sh status
sh /var/local/alvidaa/usb-exfat.sh unmount   # teardown
```

The mount point is the **platform's own USB path**, `/mnt/usb/sda` - the
path the vendor's `MountService` uses for USB media, so the TV's own USB
menu sees the volume. `/mnt` is a symlink into `/tmp`, which the repo's
never-touch rules cover, so this path was put there **with the owner's
go-ahead** (2026-12-18). `/var/local/usb` is a symlink to the mount point,
so the old path keeps working - and there is only ever **one** mount of the
stick, because two FUSE instances on one block device would be two writers.

The mount does **not** survive a reboot (the driver lives in the tmpfs that
backs `/mnt`): re-run `usb-exfat.sh mount` after a reboot. That is the
owner's choice - no boot hook, nothing added to the hardening loop.

Teardown is one `umount` plus deleting the two files; nothing else on the TV
is touched (no kernel module, no firewall rule, no platform service).

## Notes

- The kernel records the **resolved** mount point: `/mnt` points into
  `/tmp`, so the mount line reads `/dev/shm/shm_tmp/mnt/usb/sda`. The
  helper resolves the path before it looks for the mount.
- The driver mounts as `fuseblk`, so the platform's storage service does not
  see it as a USB volume; that is expected and harmless.
- `relan/exfat` also builds `mkexfatfs`, `fsck.exfat`, `dump.exfat` and
  `exfatlabel` for the same target - useful to make a FAT32 stick instead.
