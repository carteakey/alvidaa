#!/bin/sh
# alvidaa daemon switch - two vendor daemons kept off the TV.
#
#   masman        the mass storage manager (USB volumes, timeshift)
#   dlna_service  the DLNA renderer (content sharing)
#
# The vendor starts both at boot: masman by
# /usr/local/scripts/start-hisense.sh, dlna_service by systemserver.
# Neither has a switch we are allowed to use (that file is read-only and
# off-limits), so "off" means: they start, and the hardening loop kills
# them again until they are gone.
#
# usage: daemon-switch.sh status | off | on | enforce
#
#   status    print the state and what is running
#   off       keep both off from now on (kills them now)
#   on        let them run (starts them now)
#   enforce   the loop call: kills them while the state says off
#
# teardown: "daemon-switch.sh on" brings both back, no reboot needed.
#
# Measured 2026-12-11: neither daemon respawns after a kill, so one kill
# is enough.  The loop still repeats it - a late start or a respawn would
# otherwise leave them running.

BASE=/var/local
STATE=$BASE/alvidaa/daemon-switch.state
LOG=$BASE/alvidaa-root.log
MASMAN=/usr/local/bin/masman
MASMAN_ARGS="-d -p dvb -u 127.0.0.1:12321 -i -P 0x000003 -l 3000 -R usb3/3-1/3-1.4/3-1"
DLNA=/usr/local/bin/dlna_service
export PATH=$BASE/bin:$PATH
# the vendor library path from start-hisense.sh - dlna_service needs
# libdlnautil.so from there, and dies without it
export LD_LIBRARY_PATH=/usr/local/lib/:/opt/lib:/lib:/basic/lib:/vendor/lib/:/vendor/lib/playready:/vendor/lib/appipc:/vendor/lib/utopia:/vendor/lib/utopia/mi_ipc_client:/vendor/lib/directfb:/vendor/lib/WVCENC:/vendor/lib/marlin

pid_of() {
  for p in /proc/[0-9]*; do
    c=""; read c 2>/dev/null < $p/comm
    [ "$c" = "$1" ] && { echo ${p#/proc/}; break; }
  done
}

kill_one() {
  pid=$(pid_of $1)
  if [ -n "$pid" ]; then
    kill $pid 2>/dev/null
    echo "killed $1 (pid $pid)" >> $LOG
  fi
}

start_one() {
  if [ -z "$(pid_of $1)" ]; then
    case "$1" in
      masman) $MASMAN $MASMAN_ARGS >> $LOG 2>&1 & ;;
      dlna_service) $DLNA >> $LOG 2>&1 & ;;
    esac
    echo "started $1" >> $LOG
  fi
}

state() { [ -f $STATE ] && cat $STATE || echo unset; }

case "$1" in
  off)
    echo off > $STATE
    kill_one masman
    kill_one dlna_service
    echo "daemons off (state file: $STATE)"
    ;;
  on)
    echo on > $STATE
    # a pid file left by our own kill keeps masman from starting:
    # "failed creating pid file, File exists (17). exiting."  It goes
    # before the start, and only when no masman is running.
    if [ -z "$(pid_of masman)" ] && [ -f /var/run/masman.pid ]; then
      rm -f /var/run/masman.pid
      echo "removed the stale masman pid file" >> $LOG
    fi
    start_one masman
    start_one dlna_service
    echo "daemons on (state file: $STATE)"
    ;;
  enforce)
    # the loop calls this every pass.  A missing state file means the
    # owner never decided - the vendor daemons are then left alone.
    [ "$(state)" = "off" ] || exit 0
    kill_one masman
    kill_one dlna_service
    ;;
  status)
    echo "state: $(state)"
    for n in masman dlna_service; do
      p=$(pid_of $n)
      if [ -n "$p" ]; then echo "$n: running (pid $p)"; else echo "$n: not running"; fi
    done
    ;;
  *)
    echo "usage: daemon-switch.sh status|off|on|enforce"
    exit 1
    ;;
esac