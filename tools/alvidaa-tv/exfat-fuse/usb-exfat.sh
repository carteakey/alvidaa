#!/bin/sh
# Mount / unmount the USB stick on the 55M650ME through the FUSE exFAT
# driver (the TV's kernel cannot mount exFAT itself).
#
#   sh usb-exfat.sh mount     # mount the stick read-write
#   sh usb-exfat.sh status    # what is mounted, and what the stick holds
#   sh usb-exfat.sh unmount   # teardown
#
# The mount point is the platform's own USB path (/mnt/usb/sda - the path
# the vendor's MountService uses for USB media), so the TV's own USB menu
# sees the volume.  /mnt is a symlink into /tmp, which the repo's
# never-touch rules cover, so this path was put there with the owner's
# go-ahead (2026-12-18).
#
# The kernel records the RESOLVED mount point: /mnt points into /tmp, so
# the mount line says /dev/shm/shm_tmp/mnt/usb/sda and not /mnt/usb/sda.
# Every lookup below goes through the resolved path.
#
# /var/local/usb is a symlink to the mount point, so the old path keeps
# working.  There is only ever ONE mount of the stick: two FUSE instances
# on one block device would be two writers.
#
# The driver binary is expected at /var/local/alvidaa/mount.exfat-fuse
# (push it with the vidaa-su client; see README.md next to this script).

DRIVER=${DRIVER:-/var/local/alvidaa/mount.exfat-fuse}
MNT=${MNT:-/mnt/usb/sda}
LINK=${LINK:-/var/local/usb}
# The marker says the lane is wanted: the file service mounts the stick
# by itself when the marker is there, and an explicit unmount takes it
# away again (so the teardown stays a teardown).
WANT=${WANT:-/var/local/alvidaa/usb-exfat.want}

resolved() {
	readlink -f "$1" 2>/dev/null || echo "$1"
}

mounted_here() {
	mount | grep -q " $(resolved "$MNT") "
}

find_dev() {
	if command -v blkid >/dev/null 2>&1; then
		blkid -t TYPE=exfat -o device 2>/dev/null | head -1
	fi
}

do_mount() {
	dev=$(find_dev)
	[ -n "$dev" ] || { echo "no exFAT partition found"; exit 1; }
	if mounted_here; then
		echo "already mounted: $MNT"
	else
		[ -x "$DRIVER" ] || { echo "missing driver: $DRIVER"; exit 1; }
		mkdir -p "$MNT"
		# the driver is retried: once the exec failed with ENOEXEC while
		# the previous instance was still shutting down
		i=1
		while [ $i -le 3 ]; do
			"$DRIVER" "$dev" "$MNT" >/dev/null 2>&1
			sleep 1
			mounted_here && break
			i=$((i+1))
		done
		mounted_here || { echo "mount failed after 3 tries"; exit 1; }
	fi
	# the old path keeps working: one mount, two names
	if [ ! -e "$LINK" ]; then
		ln -s "$MNT" "$LINK" 2>/dev/null && echo "linked $LINK -> $MNT"
	fi
	# the lane is wanted: the file service may mount the stick by itself
	touch "$WANT" 2>/dev/null
	mount | grep " $(resolved "$MNT") "
}

do_unmount() {
	# the lane is off: the file service must not mount the stick again
	rm -f "$WANT" 2>/dev/null
	if mounted_here; then
		umount "$MNT" && echo "unmounted $MNT"
	else
		echo "$MNT is not mounted"
	fi
}

do_status() {
	dev=$(find_dev)
	echo "device: ${dev:-none}"
	if [ -e "$WANT" ]; then
		echo "lane: wanted (the file service mounts the stick by itself)"
	else
		echo "lane: off (usb-exfat.sh mount turns it back on)"
	fi
	mount | grep " $(resolved "$MNT") " || echo "not mounted at $MNT"
	[ -e "$LINK" ] && echo "link: $LINK -> $(readlink $LINK 2>/dev/null)"
	[ -d "$MNT" ] && ls -l "$MNT" | head -20
}

case "${1:-status}" in
	mount) do_mount ;;
	unmount|umount) do_unmount ;;
	status) do_status ;;
	*) echo "usage: $0 [mount|status|unmount]"; exit 1 ;;
esac
