#!/bin/sh
# the vendor storage daemons: masman (the mass storage manager) and
# dlna_service (the DLNA renderer).
#
#   masman        the mass storage manager - it watches the USB bus and
#                 serves the fsal2 file-access layer (127.0.0.1:2121) that
#                 the media library's harvester (mdharvester) scans
#                 through.  WITHOUT IT no USB volume can reach the TV's
#                 media app - the platform's MountService mounts at
#                 /mnt/usb/sda, but nothing publishes the volume to the
#                 media library.
#   dlna_service  the DLNA renderer (this TV serving its media to other
#                 devices) - nothing to do with USB.
#
# The vendor starts both at boot: masman by /usr/local/scripts/start-hisense.sh,
# dlna_service by systemserver.  Neither has a switch we are allowed to use
# (that file is read-only and off-limits), so "off" means: they start, and
# the hardening loop kills them again until they are gone.
#
# usage: daemon-switch.sh status | off | on | enforce
#        daemon-switch.sh masman on|off      (one daemon at a time)
#        daemon-switch.sh dlna on|off
#
#   status    print the state and what is running
#   off       keep both off from now on (kills them now)
#   on        let both run (starts them now)
#   enforce   the loop call: kills what is off, starts what is on
#
# The state file holds one line per daemon ("masman on", "dlna off").  A
# file with a single word ("on" or "off") is the older global state and
# still reads as both daemons.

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
    # a pid file left by our own kill keeps masman from starting:
    # "failed creating pid file, File exists (17). exiting."  It goes
    # before the start, and only when no masman is running.
    if [ "$1" = "masman" ] && [ -f /var/run/masman.pid ]; then
      rm -f /var/run/masman.pid
      echo "removed the stale masman pid file" >> $LOG
    fi
    case "$1" in
      masman) $MASMAN $MASMAN_ARGS >> $LOG 2>&1 & ;;
      dlna_service) $DLNA >> $LOG 2>&1 & ;;
    esac
    echo "started $1" >> $LOG
  fi
}

# the state of one daemon: on | off | unset
state_of() {
  if [ -f $STATE ]; then
    v=$(awk -v n="$1" '$1==n{print $2}' $STATE 2>/dev/null | head -1)
    if [ -n "$v" ]; then echo "$v"; return; fi
    w=$(head -1 $STATE 2>/dev/null | awk '{print $1}')
    case "$w" in
      on|off) echo "$w"; return ;;
    esac
  fi
  echo unset
}

write_state() {
  tmp=$STATE.new
  {
    echo "masman $(state_of masman)"
    echo "dlna $(state_of dlna)"
  } > $tmp 2>/dev/null && mv $tmp $STATE 2>/dev/null
}


case "$1" in
  off)
    echo "masman off" > $STATE
    echo "dlna off" >> $STATE
    kill_one masman
    kill_one dlna_service
    echo "daemons off (state file: $STATE)"
    ;;
  on)
    echo "masman on" > $STATE
    echo "dlna on" >> $STATE
    start_one masman
    start_one dlna_service
    echo "daemons on (state file: $STATE)"
    ;;
  masman|dlna)
    d=$1; v=$2
    case "$v" in
      on|off) ;;
      *) echo "usage: daemon-switch.sh $d on|off"; exit 1 ;;
    esac
    dstate=$(state_of $d)
    other=$([ "$d" = "masman" ] && echo dlna || echo masman)
    ostate=$(state_of $other)
    {
      echo "$d $v"
      echo "$other $ostate"
    } > $STATE
    if [ "$v" = "off" ]; then
      kill_one $d
    else
      start_one $d
    fi
    echo "$d $v (state file: $STATE)"
    ;;
  enforce)
    # the loop calls this every pass.  A missing state file means the
    # owner never decided - the vendor daemons are then left alone.
    for d in masman dlna_service; do
      case "$d" in
        masman) name=masman ;;
        dlna_service) name=dlna ;;
      esac
      v=$(state_of $name)
      case "$v" in
        off) kill_one $d ;;
        on) start_one $d ;;
      esac
    done
    ;;
  status)
    echo "state: masman=$(state_of masman) dlna=$(state_of dlna)"
    for n in masman dlna_service; do
      p=$(pid_of $n)
      if [ -n "$p" ]; then echo "$n: running (pid $p)"; else echo "$n: not running"; fi
    done
    ;;
  *)
    echo "usage: daemon-switch.sh status|off|on|enforce|masman on|off|dlna on|off"
    exit 1
    ;;
esac
