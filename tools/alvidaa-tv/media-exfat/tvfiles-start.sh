#!/bin/sh
# tvfiles-start.sh - run (or stop) the loopback file service the patched
# Media app reads the exFAT stick through.
#
# The service serves the mount point of the FUSE exFAT driver
# (/mnt/usb/sda) over HTTP on 127.0.0.1:8099.  It is loopback only: nothing
# on the LAN can reach it, and it serves nothing outside the mount point.
#
#   tvfiles-start.sh start | stop | status
#
# The mount itself is not the service's business - it is mounted by
# /var/local/alvidaa/usb-exfat.sh and does not survive a reboot, so after a
# reboot the mount has to be redone first (usb-exfat.sh mount).
#
# The volume label (the name the Media app shows for the drive) is read by
# the service with blkid, the same tool the mount script uses to find the
# stick, so the tile follows the drive and needs no configuration file.

DIR=/var/local/alvidaa/media-exfat
ROOT=/mnt/usb/sda
ADDR=127.0.0.1:8099
PIDFILE=$DIR/tvfiles.pid
LOG=$DIR/tvfiles.log
MODE=status
[ -n "$1" ] && MODE=$1
[ -n "$TVFILES_ROOT" ] && ROOT=$TVFILES_ROOT
[ -n "$TVFILES_ADDR" ] && ADDR=$TVFILES_ADDR

PATH=/var/local/bin:/usr/local/bin:/usr/local/scripts:/bin:/usr/bin:/sbin:/usr/bin:/opt/bin
export PATH

running() {
  [ -f "$PIDFILE" ] || return 1
  p=$(/bin/cat "$PIDFILE" 2>/dev/null)
  [ -n "$p" ] || return 1
  [ -d "/proc/$p" ]
}

# The kernel moves the device node between /dev/sda1 and /dev/sdb1, so the
# stick is found by its type, not by the name the mount recorded.
device_of() {
  blkid -t TYPE=exfat -o device 2>/dev/null | /bin/head -1
}

label_of() {
  dev=$1
  [ -n "$dev" ] || return 0
  blkid -s LABEL -o value "$dev" 2>/dev/null
}

case "$MODE" in
  start)
    if running; then
      /bin/kill "$(/bin/cat "$PIDFILE")" 2>/dev/null
      /bin/sleep 1
    fi
    /bin/rm -f "$PIDFILE"
    /bin/mkdir -p "$DIR"
    nohup setsid "$DIR/tvfiles" -root "$ROOT" -addr "$ADDR" >> "$LOG" 2>&1 < /dev/null &
    echo $! > "$PIDFILE"
    /bin/sleep 1
    if running; then
      echo "tvfiles started (pid $(/bin/cat "$PIDFILE")) on $ADDR serving $ROOT"
    else
      echo "tvfiles failed to start; see $LOG" >&2
      exit 1
    fi
    ;;
  stop)
    if running; then
      p=$(/bin/cat "$PIDFILE")
      /bin/kill "$p" 2>/dev/null
      /bin/sleep 1
      [ -d "/proc/$p" ] && /bin/kill -9 "$p" 2>/dev/null
      echo "tvfiles stopped"
    else
      echo "tvfiles is not running"
    fi
    /bin/rm -f "$PIDFILE"
    ;;
  status)
    if running; then
      echo "tvfiles running (pid $(/bin/cat "$PIDFILE")) on $ADDR serving $ROOT"
    else
      echo "tvfiles is not running"
    fi
    DEV=$(device_of)
    echo "device $DEV"
    LABEL=$(label_of "$DEV")
    echo "label $LABEL"
    ;;
  *) echo "usage: tvfiles-start.sh start|stop|status" >&2; exit 2 ;;
esac
