#!/bin/sh
# alvidaa cast switch: AirPlay and screen sharing, on or off.
#
# The Home ships with the casting entries out of its input list, and this
# script puts either one back.
#
#   cast-switch.sh status
#   cast-switch.sh airplay on|off
#   cast-switch.sh screencast on|off
#   cast-switch.sh all on|off
#   cast-switch.sh enforce        (the hardening loop calls this one)
#
# What the vendor does (measured on the 55M650ME, 2026-12-11):
#   - /var/local/disable_airplay is the vendor's own AirPlay switch.  The
#     AirPlay bridge reads it when it starts: with the marker present the
#     bridge does not register the AirPlay input and the receiver
#     (airplaydemo) never starts.
#   - The AirPlay input is a virtual source the bridge registers under the
#     name "AirPlayBridge", so the marker has to be gone AND the bridge
#     restarted before the entry comes back.  Measured: with the marker
#     removed the entry was back within seconds of the bridge restart.
#   - Screen sharing has no receiver binary on this model - the "Screen
#     Sharing" entry is injected by the vendor's input service and stays
#     there - so that switch is the flag file alone.
#
# The flag file is what the Home reads: /var/local/alvidaa_cast.flags,
# through the engine's own file API (root 8 is /var, so the name the Home
# asks for is local/alvidaa_cast.flags).  Its lines are "airplay=0|1" and
# "screencast=0|1".  The Home reads it every five seconds - no bundle
# swap, no reboot.
#
# It needs root: the markers live in /var/local and the daemons are the
# vendor's.

BASE=/var/local
FLAGS=$BASE/alvidaa_cast.flags
AIRPLAY_MARKER=$BASE/disable_airplay
STATE=$BASE/alvidaa_cast.state
LOG=$BASE/alvidaa-root.log

# The paths and the library path are the vendor's own (am_config).
AIRPLAY_DAEMON=/3rd/airplay/airplaydemo
AIRPLAY_LD=/3rd/airplay/lib/:/3rd/lib/:/basic:/basic/lib:/vendor/lib/:/vendor/lib/utopia/:/vendor/lib/fairplay:/vendor/lib/utopia/mi_ipc_client:/vendor/lib/directfb:/usr/local/lib:/opt/airplay/lib
BRIDGE_BIN=/opt/airplay/bin/airplay_bridge
BRIDGE_LD=/opt/airplay/lib:/3rd/ULI/lib:/vendor/lib/fairplay:/usr/local/lib:/basic:/opt/libs:/vendor/lib/utopia:/vendor/lib/utopia/mi_ipc_client:/vendor/lib/utopia:/vendor/lib/appipc:/basic/lib:/vendor/lib:/vendor/lib/WVCENC

log() { echo "cast-switch: $*" >> $LOG 2>/dev/null; }

# The value of one key in the flag file. Anything that is not "1" is off.
flag() {
  v=0
  while IFS= read -r line; do
    case "$line" in $1=*) v=${line#*=} ;; esac
  done < $FLAGS 2>/dev/null
  [ "$v" = "1" ] && echo 1 || echo 0
}

write_flags() {
  {
    echo "# alvidaa cast switch - written by cast-switch.sh, read by the Home."
    echo "airplay=$1"
    echo "screencast=$2"
  } > $FLAGS
  chmod 644 $FLAGS 2>/dev/null
}

# The processes whose comm matches the pattern, one line each.
running() {
  for p in /proc/[0-9]*; do
    c=""; read c 2>/dev/null < $p/comm
    case "$c" in $1) echo "$c pid=${p#/proc/}" ;; esac
  done
}

kill_matching() {
  for p in /proc/[0-9]*; do
    c=""; read c 2>/dev/null < $p/comm
    case "$c" in $1)
      kill ${p#/proc/} 2>/dev/null && echo "stopped $c (${p#/proc/})"
      ;;
    esac
  done
}

# The AirPlay receiver, started the way am_config starts it.
receiver_start() {
  running "airplaydemo" >/dev/null && return 0
  [ -x $AIRPLAY_DAEMON ] || return 1
  cd /3rd/airplay 2>/dev/null || return 1
  LD_LIBRARY_PATH=$AIRPLAY_LD setsid $AIRPLAY_DAEMON >$BASE/airplaydemo.log 2>&1 </dev/null &
  sleep 2
  running "airplaydemo" >/dev/null
}

# The bridge is what registers the AirPlay input, and it reads the marker
# when it starts - so it has to be restarted for the switch to take.
# APM puts it back (isKeepAlive = true, restore_time_when_crash = 10); if
# it does not, it is started here the way am_config starts it.
bridge_restart() {
  kill_matching "airplay_bridge" >/dev/null
  i=0
  while [ $i -lt 15 ]; do
    sleep 1
    running "airplay_bridge" >/dev/null && return 0
    i=$((i + 1))
  done
  cd /opt/airplay/bin 2>/dev/null || return 1
  LD_LIBRARY_PATH=$BRIDGE_LD setsid $BRIDGE_BIN >$BASE/airplay_bridge.log 2>&1 </dev/null &
  sleep 3
  running "airplay_bridge" >/dev/null
}

airplay_off() {
  : > $AIRPLAY_MARKER 2>/dev/null
  chmod 644 $AIRPLAY_MARKER 2>/dev/null
  kill_matching "airplaydemo" >/dev/null
  kill_matching "AirPlayApp" >/dev/null
  bridge_restart >/dev/null && echo "airplay bridge restarted"
  echo 0 > $STATE
  log "airplay off"
}

airplay_on() {
  rm -f $AIRPLAY_MARKER
  receiver_start >/dev/null && echo "airplay receiver started"
  bridge_restart >/dev/null && echo "airplay bridge restarted"
  echo 1 > $STATE
  log "airplay on"
}

# The screen sharing receiver. This model has none; the patterns are here
# so the switch is right on a model that has one.
screencast_off() {
  kill_matching "miracast*" >/dev/null
  kill_matching "anyview*" >/dev/null
  kill_matching "p2p*" >/dev/null
  log "screencast off"
}

screencast_on() {
  log "screencast on"
}

# Make the TV match the flag file. The hardening loop calls this, so the
# state survives a reboot and a daemon that comes back on its own.
# The bridge is restarted only when the state changes - it is not cheap,
# and the loop runs every thirty seconds.
enforce() {
  a=$(flag airplay)
  s=$(flag screencast)
  last=$(cat $STATE 2>/dev/null)
  if [ "$a" = "1" ]; then
    if [ -f $AIRPLAY_MARKER ]; then
      rm -f $AIRPLAY_MARKER
      echo "airplay marker removed"
    fi
    if [ "$last" != "1" ]; then
      receiver_start >/dev/null && echo "airplay receiver started"
      bridge_restart >/dev/null && echo "airplay bridge restarted"
      echo 1 > $STATE
    fi
  else
    if [ ! -f $AIRPLAY_MARKER ]; then
      : > $AIRPLAY_MARKER 2>/dev/null
      chmod 644 $AIRPLAY_MARKER 2>/dev/null
      echo "airplay marker restored"
    fi
    running "airplaydemo" >/dev/null && kill_matching "airplaydemo" >/dev/null
    running "AirPlayApp" >/dev/null && kill_matching "AirPlayApp" >/dev/null
    if [ "$last" != "0" ]; then
      bridge_restart >/dev/null && echo "airplay bridge restarted"
      echo 0 > $STATE
    fi
  fi
  if [ "$s" = "0" ]; then
    running "miracast*" >/dev/null && kill_matching "miracast*" >/dev/null
    running "anyview*" >/dev/null && kill_matching "anyview*" >/dev/null
  fi
  return 0
}

status() {
  echo "airplay:     $(flag airplay)$([ -f $AIRPLAY_MARKER ] && echo " (vendor marker: present)")"
  echo "screencast:  $(flag screencast)"
  echo "flags file:  $FLAGS"
  echo "last applied: $(cat $STATE 2>/dev/null || echo unknown)"
  running "airplay*" | sed "s/^/running:     /"
  running "AirPlay*" | sed "s/^/running:     /"
  running "miracast*" | sed "s/^/running:     /"
  running "anyview*" | sed "s/^/running:     /"
}

case "$1" in
  status) status ;;
  enforce) enforce ;;
  airplay)
    if [ "$2" = "on" ]; then
      write_flags 1 $(flag screencast)
      airplay_on
    elif [ "$2" = "off" ]; then
      write_flags 0 $(flag screencast)
      airplay_off
    else
      echo "usage: cast-switch.sh airplay on|off"
      exit 1
    fi
    ;;
  screencast)
    if [ "$2" = "on" ]; then
      write_flags $(flag airplay) 1
      screencast_on
    elif [ "$2" = "off" ]; then
      write_flags $(flag airplay) 0
      screencast_off
    else
      echo "usage: cast-switch.sh screencast on|off"
      exit 1
    fi
    ;;
  all)
    if [ "$2" = "on" ]; then
      write_flags 1 1
      airplay_on
      screencast_on
    elif [ "$2" = "off" ]; then
      write_flags 0 0
      airplay_off
      screencast_off
    else
      echo "usage: cast-switch.sh all on|off"
      exit 1
    fi
    ;;
  *)
    echo "usage: cast-switch.sh status|enforce|airplay on|off|screencast on|off|all on|off"
    exit 1
    ;;
esac
