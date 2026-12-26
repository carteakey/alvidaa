#!/bin/sh
# alvidaa hardening loop v10 - Toshiba 55M650ME / V0000.09.09C.P0930.
#
# Everything here is RAM-only or owned by another daemon, so it is re-applied
# on a loop instead of once:
#   - iptables ACCEPT for the su lanes: the firewall chain is rebuilt at boot,
#     and the chain ends in DROP, so an unopened port is silently unreachable
#   - iptables REJECT for Google's DoH endpoints (RAM-only rules, and only
#     while the DNS filter is installed - without it they cut the apps' own
#     DoH resolution, which the apps report as "the network is not connected")
#   - /var/local/etc/resolv.conf (the DHCP client rewrites it) - the content
#     AND the mode: Chromium has to be able to READ it (v18)
#   - the DNS filter on 127.0.0.1:53 (restart it if it died)
#   - the su daemon on 2323/2324 (restart it if it died)
#   - the debloated files (the cloud re-pushes the domain map and the log
#     policy, so the patched copies are restored whenever they drift)
#
# v2 fixes:
#   - opens BOTH su ports (2323 shell, 2324 command). v1 opened only 2323,
#     so the command lane was dropped by the vendor chain's final DROP and
#     the host saw a timeout, not a refusal.
#   - derives the allowed subnet from the TV's LIVE address instead of a
#     hardcoded 192.168.0.0/24, so a DHCP change does not lock the host
#     out. This is what "connect once the device is on the network" needs:
#     the rule follows the network the TV actually joined.
#   - the liveness checks are identity-aware: a pid that is alive but is
#     some other process (a recycled pid from the previous boot) does not
#     count as the daemon running.
#   - the loop is immortal instead of 240 x 30s. A two-hour budget meant
#     that a TV left on overnight lost the lanes the next morning. The
#     kill switch is re-checked every iteration, so it still disarms
#     without editing this file.
#
# v4 (2026-12-10):
#   - the DNS filter is vidaa-adblocker now: the binary, the directory and
#     the pidfile all carry the new name.
#   - the de-ad lane is GONE.  It pointed the YouTube app at the
#     workstation's MITM server, and the app's whole video path died with
#     it the moment that server stopped (a reboot of the workstation was
#     enough - nothing kept it up).  The lane took the video down and
#     nothing brought it back; it is not worth its weight here.
#   - the de-ad user script is gone with it: it was the same experiment
#     seen from the browser's side.
#   - the video path is the DNS filter's job now, and it is a clean one:
#     the ad hosts are blocked, the playback hosts are not.

# v5 (2026-12-10):
#   - the su daemon's pidfile is not deleted before the launch: vidaa-su
#     reads it itself, refuses to start when a live daemon holds it, and
#     takes over a stale one.  Deleting it first threw that guard away and
#     left the health check without a pid.
#
# v8 (2026-12-10): the clock and the timezone.
#   - the timezone is detected from the TV's own public IP, not hardcoded:
#     this set ships the Myanmar-market zone (BURT +06:30), so the wall
#     clock was an hour ahead of the workstation's.  tv-timezone.sh asks
#     ipapi.is for the zone of the TV's own address and puts the TV's own
#     zoneinfo file in place.  The API is rationed: the script counts its
#     lookups and stops at 25 a day, under the anonymous tier's 30.
#   - the clock is kept honest with NTP: busybox has an ntpd applet, and
#     one sync an hour from time.google.com is enough.
#
# v7 (2026-12-10): the timezone.
#   - the factory timezone file is the Myanmar-market one (BURT, +06:30),
#     so the TV's clock was an hour ahead of the workstation's.  The file
#     is replaced with the TV's own Asia/Kolkata and re-applied when it
#     drifts.  The factory copy is kept next to it as
#     /var/local/etc/localtime.factory-bak.
#
# v6 (2026-12-10): the two services are started by their own service files
# (vidaa-su-service.sh, vidaa-adblocker-service.sh) - the same files the boot
# hook calls.  One launcher per service, so the boot path and the
# supervision cannot drift apart.  The files live in the two projects'
# own repositories (scripts/tv-service.sh) and are shipped here as well.
#
# v9 (2026-12-11): the cast switch.
#   - AirPlay and screen sharing are out of the Home's input list, and
#     this loop keeps them out: the AirPlay marker the vendor's own
#     daemon reads, and the receivers that come back on their own.
#   - the DLNA renderer (content sharing) stays off: its marker is
#     restored when it drifts.
#   - cast-switch.sh is the policy and the way back: "airplay on" and
#     "screencast on" put the entries back in the Home.
#

# v11 (2026-12-11): the two vendor daemons.
#   - masman (the mass storage manager) and dlna_service (the DLNA
#     renderer) are kept off by daemon-switch.sh.  The vendor starts both
#     at boot and neither has a switch we may use, so the loop kills them
#     while the switch says off.  "daemon-switch.sh on" brings them back.

# v12 (2026-12-15): the sleeping lane.
#   - vidaa-su closes both lanes after 15 idle minutes and writes what it
#     did to the state file ("awake <secs>" / "asleep <secs>").  This
#     loop follows it: while the lane sleeps the two TCP ports lose their
#     ACCEPT rule, so they are not even reachable - the listener is gone
#     AND the firewall says no.
#   - the UDP wake port (2325) stays open whatever the lane is doing, or
#     the knock could not reach the daemon.  The daemon puts the rule in
#     itself as well, so a client that knocks and connects right away is
#     not locked out by the gap until this loop's next pass.
#
# v13 (2026-12-16): the lanes sleep on their own.
#   - the daemon writes one line per lane ("shell awake <secs>" and
#     "command awake <secs>"), and this loop follows each of them: the
#     shell lane going idle must not take the command lane's rule away
#     while it is busy.  One flag for both lanes was the bug.
#   - the wake knock is a challenge and an answer now, and the answer
#     carries no timestamp: the TV's clock is not the host's clock, and
#     a knock that carried a stamp was refused for ever on a TV whose
#     clock had not been set yet.
#
# v14 (2026-12-16): the native Home survives an update.
#   - an OTA replaces the launcher's bundle with the factory copy, and the
#     Home the owner chose goes with it.  The launcher keeps its own state
#     ("phase" says which bundle is live), so when the live bundle is no
#     longer ours and the state still says ours, ours goes back - through
#     the launcher's own switch script, which does the swap the way it was
#     designed to: the engine down, the bundle swapped, the JS cache
#     cleared, the engine back.  It only runs when the bundle really
#     drifted, and a rollback by the owner is left alone.
#
# v15 (2026-12-17): the launcher bundle is found, not assumed.
#   - the 09.62 firmware moved the launchers bundle out of
#     /APPS/channelA/operation-ui into the app package
#     (/APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/launcher/js/app.js), so
#     the fixed path was a path to nothing and the Home was never restored
#     after an update.  The path is resolved now: the launchers own switch
#     script names the bundle it was built for, and the package path is the
#     fallback for a firmware that moved it again.
#
# v16 (2026-12-17): one rule per port, and the resolver's own variables.
#   - the daemon puts its rule back when it binds a lane and this loop
#     puts one back when it finds none, so a rebuild of the vendor's
#     chain leaves two identical rules.  A duplicate is harmless - the
#     first one matches - but the copies pile up, so the extras go.  Only
#     OUR copies are counted: counting a rule left for another subnet
#     would make this delete our own rule instead, and the lane would
#     be unreachable from this subnet until the next pass.
#   - the bundle resolver used the variable p, which is the port the
#     firewall section works with: a plain shell function shares the
#     script's variables.  It has its own name now (hp).
#
# v17 (2026-12-18): the DoH block follows the DNS filter.
#   - the block only makes sense while the filter is installed - the filter
#     is the resolver, the block stops the TV from resolving vidaahub.com
#     through Google's DoH behind the filter's back.  With the filter gone
#     the block had no purpose and it cut the chromium apps' own DoH
#     resolution.
#
# v18 (2026-12-18): the resolver's MODE was breaking every app.
#   - the vendor's DHCP client creates /var/local/etc/resolv.conf mode 0640,
#     owner nwksrv (2901), group UGhisTvm (303).  The Chromium processes
#     that need it run as UhisUI (311, the platform UI), UhisBrowser (313,
#     the TV Browser) and UhisYoutube (321, the YouTube app) - none of them
#     is in group 303 or in nwksrv's group 2901.  Chromium read an EMPTY
#     DNS config (no nameservers) and every lookup came back as
#     ERR_NAME_RESOLUTION_FAILED; the apps then said "Network Error - the
#     network is not connected" while the shell could still reach the
#     internet.  The file must be world readable (0644) - that is the fix.
#     See the model's guide: docs/models/55M650ME/V0000.09.62Q.Q1012/README.md
#   - the content follows the filter too: a dead "nameserver 127.0.0.1"
#     (the filter is gone, the entry stayed) times every lookup out, and
#     the DHCP client's saved state puts it back at every boot.
#   - the file is no longer append-only: that attribute made the DHCP
#     client append instead of replace, so the file grew duplicate
#     "search lan / nameserver ..." pairs.
#
# v19 (2026-12-18): the media server, and the app video path.
#   - mi_daemon_sys.bin is the MI IPC server.  It hosts the MM, the
#     Photoplayer, the SUBTITLE and the INJPLAY services, and the
#     INJPLAY service is the server side of the app video injector
#     (HUI_StreamInject*): the app asks it for a stream and the platform
#     injects it into the video pipeline.  It is also where the decoders
#     live (the VP9/ARENDER/VO threads run inside it).
#   - With that server down EVERY app video dies: the client waits
#     exactly five seconds per call and then gives up ("Timeout waiting
#     for command (5) to be processed!"), so YouTube and Hotstar play
#     nothing.  Measured on the owner unit 2026-12-18: the daemon was
#     not running, the injector timed out on every call, and the video
#     came back the moment the daemon was started by hand (owner-
#     verified).  It is NOT a codec, a certificate or an app problem.
#   - The vendor DOES start it at boot: it comes up with the platform
#     (measured 2026-12-18 after the reboot: pid 424, PPid 1, running
#     as the user mi with its output on /dev/console, and the library
#     path from /config/profile + /config/daemon_profile).  But nothing
#     brings it back after a kill: on 2026-12-18 it was gone for forty
#     minutes after our own cast switch had killed it, and the app
#     video was dead the whole time.
#   - So the loop keeps it alive, and nothing in this project may kill
#     it.  The old cast switch did exactly that (it took the Miracast
#     sink down with it - on this model they are the same binary), and
#     that is what broke the video on 2026-12-18.
#   - A REPLACEMENT is not the same as the original.  The platform's
#     injector client binds to the media server once; a copy started
#     after the platform has already bound does not get the client
#     back, and the app video stays broken until the TV is rebooted
#     (measured 2026-12-18 18:35: the server was replaced, the app
#     was restarted, and every inject call still failed with
#     "Appending data failed").  A copy started BEFORE the platform
#     binds is fine (measured 18:16: the app, which was retrying,
#     bound to it and the video played).
#   - The device nodes are exclusive: /dev/mik/sys, /dev/mik/disp,
#     /dev/mik/video, /dev/mik/imgdec, /dev/miomap and /dev/cmapool
#     belong to one instance.  A second copy cannot take them, which is
#     why the vendor's instance (which the platform starts) is the one
#     that is alive after a boot.
#
# v10 (2026-12-11): the log reporter.
#   - hi_logreport_se (the vendor's telemetry reporter) is killed on every
#     pass.  systemserver starts it again the moment it dies, so killing
#     it once is not enough.
#   - the other resident daemons are left alone on purpose (dialserver,
#     vidaa_ai_service, mdnsd, QDA): they carry features the owner uses
#     and they cost under 0.2% of a core between them.  Measured while
#     idle: the whole TV uses ~8% of the machine, so the process count
#     is not the reason the Home feels slow.
# Started by /var/local/otaTest.sh at boot, and by hand during a session.
umask 022
BASE=/var/local
LOG=$BASE/alvidaa-root.log
IPT=/usr/local/bin/iptables
RESOLV=$BASE/etc/resolv.conf
SU_PORT=2323
SU_CMD_PORT=2324
SU_WAKE_PORT=2325
SU_STATE=$BASE/vidaa-su.state
SU_LAN_FALLBACK=192.168.0.0/24
DNS_DIR=$BASE/vidaa-adblocker
MAP=/APPS/domain/domain_list.json
MAP_PATCH=$DNS_DIR/domain_list.patched.json
POLICY=/APPS/varlocal/logservice/xml/report_policy_xml_file.xml
POLICY_PATCH=$DNS_DIR/report_policy.patched.xml
POLICY2=/APPS/varlocal/logservice/xml/report_obtained_policy_xml_file.xml
POLICY2_PATCH=$DNS_DIR/report_obtained_policy.patched.xml
# the launcher's own bundle, and the state that says which one is live
HOME_DIR=$BASE/alvidaa/native-home

# The media server: the MI IPC server that hosts the INJPLAY service, the
# server side of the app video injector.  The library path is the
# vendor's own (/config/daemon_profile) plus the two directories the
# binary needs that are not in it: the mi server and the OpenSSL 1.0 it
# was built against.  am_config names /vendor/lib/openssl/1.0.2g, which
# does not exist on this SKU; 1.0.2s does.
MEDIA_BIN=/application/mi_daemon_sys.bin
MEDIA_LD=/vendor/lib/openssl/1.0.2s:/vendor/lib/utopia/mi_ipc_server:/usr/local/lib/:/opt/lib:/lib:/basic/lib:/vendor/lib/:/vendor/lib/playready:/vendor/lib/appipc:/vendor/lib/utopia:/vendor/lib/utopia/mi_ipc_client:/vendor/lib/directfb:/vendor/lib/WVCENC:/vendor/lib/marlin

# Where the launcher keeps its bundle. 09.09 shipped it under
# /APPS/channelA/operation-ui, 09.62 under the app package
# (/APPS/pkgs/tv.vidaa.app.operationui/CHA/...), and a later firmware may
# move it again - so the path is resolved, never assumed.  The switch
# script names the bundle of the firmware it was built for; the package
# path is the fallback.
home_app() {
  # hp, not p: this is a plain shell function, so its variables are the
  # script's variables - and p is the port the firewall section uses.
  if [ -f "$HOME_DIR/switch-home.sh" ]; then
    hp=$(sed -n 's/^APP=//p' "$HOME_DIR/switch-home.sh" 2>/dev/null | head -1)
    if [ -n "$hp" ] && [ -f "$hp" ]; then echo "$hp"; return 0; fi
  fi
  for hp in /APPS/pkgs/tv.vidaa.app.operationui/*/apps/launcher/js/app.js \
            /APPS/channelA/operation-ui/apps/launcher/js/app.js; do
    if [ -f "$hp" ]; then echo "$hp"; return 0; fi
  done
  return 1
}

# One rule per port.  The daemon puts its own rule back when it binds a
# lane and this loop puts one back when it finds none, so a rebuild of the
# vendor's chain (which drops both) leaves two identical rules.  A
# duplicate is harmless - the first one matches - but it piles up, so the
# extra copies go.
#
# Only OUR copies are counted and deleted.  A rule left for another
# subnet (a DHCP change) is not ours to touch, and counting it would make
# this delete our own rule instead - the lane would then be unreachable
# from this subnet until the next pass.
dedupe_port() {
  n=$($IPT -S FIREWALL_IN_EULAON 2>/dev/null | grep -F -- "-s $LAN" | grep -c -- "--dport $2 -j ACCEPT")
  while [ "$n" -gt 1 ]; do
    $IPT -D FIREWALL_IN_EULAON -p $1 -s $LAN --dport $2 -j ACCEPT 2>/dev/null || break
    n=$((n - 1))
  done
}

export PATH=$BASE/bin:$PATH

# The TV's own IPv4 on the wired/wireless LAN, or empty when the network is
# not up yet. ifconfig is the only tool that reports it here.
tv_lan() {
  ip=$(ifconfig 2>/dev/null | sed -n 's/.*inet addr:\([0-9][0-9.]*\).*/\1/p' | sed -n '/^127\./!p' | sed -n '1p')
  [ -n "$ip" ] && echo "$ip"
}

# The /24 the TV is on, derived from its address. The host that drives this
# TV sits on the same /24, so this is the scope the lanes need.
lan_net() {
  ip=$(tv_lan)
  [ -n "$ip" ] || return 1
  echo "$ip" | awk -F. '{print $1"."$2"."$3".0/24"}'
}


# Is the media server up?  The comm name is the binary's own, so a
# shell that merely mentions it is not counted.
media_running() {
  for p in /proc/[0-9]*; do
    c=""; read c 2>/dev/null < $p/comm
    case "$c" in mi_daemon*) return 0 ;; esac
  done
  return 1
}

# Start it the way it starts cleanly (measured 2026-12-18): detached, from
# /application, with the library path above.  It stays up on its own.
media_start() {
  media_running && return 0
  [ -x $MEDIA_BIN ] || return 1
  (
    cd /application 2>/dev/null || exit 1
    LD_LIBRARY_PATH=$MEDIA_LD setsid $MEDIA_BIN >$BASE/mi_daemon.log 2>&1 </dev/null &
  )
  sleep 2
  media_running
}

i=0
while [ 1 = 1 ]; do
  # the kill switch, re-checked every iteration so an immortal loop still
  # disarms without this file being edited
  if [ -s $BASE/hook.off ]; then
    echo "kill switch - hardening loop exit" >> $LOG
    break
  fi

  # --- the media server: the app video path --------------------------
  # It has to be up before an app asks for a stream, and this firmware
  # never starts it, so it is started here - before the first sleep, so
  # it is there as early as the boot hook can manage.  Every later pass
  # checks it again: nothing else on the box brings it back.
  if ! media_running; then
    if media_start; then
      echo "the media server (mi_daemon_sys) is up - the app video injector needs it" >> $LOG
      # A late replacement is not enough: the platform's injector client
      # binds to the media server once, so a copy that comes up after the
      # platform has already bound leaves the app video broken until the
      # TV is rebooted (measured 2026-12-18 18:35).  Say so, instead of
      # letting the log read like everything is fine.
      UPTIME=$(sed -n 's/^\([0-9]*\)\..*/\1/p' /proc/uptime 2>/dev/null)
      if [ -n "$UPTIME" ] && [ "$UPTIME" -gt 120 ]; then
        echo "the media server was replaced LATE (uptime $UPTIME s) - the platform's injector client does not re-bind, so the app video needs a reboot" >> $LOG
      fi
    else
      echo "the media server (mi_daemon_sys) could NOT be started - no app video" >> $LOG
    fi
  fi

  # The hook starts the daemons a moment before this loop begins, so the
  # first iteration can see no pidfile yet and start a second copy. Give
  # them time to write theirs before deciding that anything is missing.
  if [ $i -eq 0 ]; then
    sleep 15
  fi

  # --- the su lanes: the firewall follows the daemon's own state -------
  # The daemon closes a listener when that lane goes idle and writes what
  # it did to the state file, one line per lane ("shell awake <secs>",
  # "command awake <secs>").  While a lane sleeps its port is not there
  # at all: the listener is gone AND the rule is gone, so the only way
  # in is the wake knock.
  #
  # The UDP wake port stays open whatever the lane is doing, or the knock
  # could not reach the daemon.  The daemon puts its own rule back when
  # it binds, so a client that knocks and connects right away is not
  # locked out by the gap until this loop's next pass.
  LAN=$(lan_net)
  [ -n "$LAN" ] || LAN=$SU_LAN_FALLBACK
  if [ -x $IPT ]; then
    for lane in "shell $SU_PORT" "command $SU_CMD_PORT"; do
      LANE=$(echo $lane | awk '{print $1}')
      p=$(echo $lane | awk '{print $2}')
      # The state file has one line per lane: the lanes sleep on their
      # own, and the firewall has to follow each of them.  One lane
      # going idle must not close the other.
      LANES=$(grep "^$LANE " $SU_STATE 2>/dev/null | head -n 1 | awk '{print $2}')
      case "$LANES" in
        asleep*) LANES_OPEN=0 ;;
        *) LANES_OPEN=1 ;;
      esac
      if [ $LANES_OPEN -eq 0 ]; then
        # the lane is asleep: take the rule away, whatever subnet it was
        # added for
        for old in $($IPT -S FIREWALL_IN_EULAON 2>/dev/null | sed -n "s/^-A FIREWALL_IN_EULAON -s \([0-9./]*\) -p tcp -m tcp --dport $p -j ACCEPT$/\1/p"); do
          $IPT -D FIREWALL_IN_EULAON -p tcp -s $old --dport $p -j ACCEPT 2>/dev/null
        done
        continue
      fi
      $IPT -C FIREWALL_IN_EULAON -p tcp -s $LAN --dport $p -j ACCEPT 2>/dev/null
      if [ $? -ne 0 ]; then
        # drop every ACCEPT we left for this port on another subnet, or a
        # DHCP change leaves the host locked out behind an orphaned rule
        for old in $($IPT -S FIREWALL_IN_EULAON 2>/dev/null | sed -n "s/^-A FIREWALL_IN_EULAON -s \([0-9./]*\) -p tcp -m tcp --dport $p -j ACCEPT$/\1/p"); do
          $IPT -D FIREWALL_IN_EULAON -p tcp -s $old --dport $p -j ACCEPT 2>/dev/null
        done
        if $IPT -I FIREWALL_IN_EULAON 1 -p tcp -s $LAN --dport $p -j ACCEPT 2>/dev/null; then
          echo "iptables ACCEPT added for tcp/$p from $LAN" >> $LOG
        else
          # Another process may be holding the xtables lock.  The daemon
          # puts its own rules back, and the next pass tries again.
          echo "iptables ACCEPT for tcp/$p NOT added (the lock was busy?)" >> $LOG
        fi
      fi
      dedupe_port tcp $p
    done
    # the wake port: always reachable, or the lane could never be woken
    $IPT -C FIREWALL_IN_EULAON -p udp -s $LAN --dport $SU_WAKE_PORT -j ACCEPT 2>/dev/null
    if [ $? -ne 0 ]; then
      for old in $($IPT -S FIREWALL_IN_EULAON 2>/dev/null | sed -n "s/^-A FIREWALL_IN_EULAON -s \([0-9./]*\) -p udp -m udp --dport $SU_WAKE_PORT -j ACCEPT$/\1/p"); do
        $IPT -D FIREWALL_IN_EULAON -p udp -s $old --dport $SU_WAKE_PORT -j ACCEPT 2>/dev/null
      done
      if $IPT -I FIREWALL_IN_EULAON 1 -p udp -s $LAN --dport $SU_WAKE_PORT -j ACCEPT 2>/dev/null; then
        echo "iptables ACCEPT added for udp/$SU_WAKE_PORT from $LAN" >> $LOG
      else
        echo "iptables ACCEPT for udp/$SU_WAKE_PORT NOT added (the lock was busy?)" >> $LOG
      fi
    fi
    # The same one-rule-per-port rule for the wake port.
    dedupe_port udp $SU_WAKE_PORT
  fi

  # --- the resolver: point it at the local filter ---
  # The two fallbacks are AdGuard DNS, the DEFAULT pair (94.140.14.14 /
  # 94.140.15.15).  The family-protection pair (.15 / .16) was here first
  # and it broke the YouTube app: family protection answers
  # www.youtube.com and youtubei.googleapis.com with a CNAME to
  # restrictmoderate.youtube.com - Google's restricted page - so the app
  # loaded no feed, no account and no history and looked like it started
  # fresh every time (measured on the TV, 2026-12-11).  Do not put the
  # family pair back.
  # The fallbacks were AdGuard DNS (94.140.14.14 / 94.140.15.15) and
  # they are dead from this network: measured on the TV on 2026-12-17 at
  # 19:10, six queries to each of them timed out while 1.1.1.1 and
  # 1.0.0.1 answered six of six.  The filter's cache hid it for a
  # while - every answer came from the cache, and every cache miss
  # waited for a resolver that never answered.
  #
  # The whole file is compared, not just its first line: the old check
  # only looked at the first line, so a file that still carried the dead
  # fallbacks was left alone.
  RESOLV_LINES="nameserver 1.1.1.1
nameserver 1.0.0.1
options timeout:2 attempts:2"
  # the file can carry the append-only attribute (the DHCP client may
  # only add lines), so it has to be thawed before it can be rewritten
  CHATTR=
  for c in $BASE/bin/chattr /usr/local/bin/chattr /usr/bin/chattr /bin/chattr; do
    if [ -x "$c" ]; then CHATTR=$c; break; fi
  done
  # the filter first, but only while it is installed: a dead
  # "nameserver 127.0.0.1" (the filter is gone, the entry stayed) times
  # every lookup out
  if [ -d "$DNS_DIR" ] && [ -x "$DNS_DIR/vidaa-adblocker" ]; then
    RESOLV_LINES="nameserver 127.0.0.1
$RESOLV_LINES"
  fi
  for rf in $RESOLV /etc/resolv.conf; do
    if [ -w "$rf" ]; then
      CUR=$(cat "$rf" 2>/dev/null)
      if [ "$CUR" != "$RESOLV_LINES" ]; then
        [ -n "$CHATTR" ] && "$CHATTR" -a "$rf" 2>/dev/null
        printf '%s\n' "$RESOLV_LINES" > "$rf" 2>/dev/null &&
          echo "resolver re-pinned (the filter first while it is installed): $rf" >> $LOG
      fi
      # the mode is the fix for the app-level "Network Error": Chromium has
      # to be able to READ this file (v18)
      chmod 644 "$rf" 2>/dev/null
    fi
  done
  # The DHCP client rewrites the resolver at every boot from its saved
  # state.  A dead filter entry in there comes back at every boot and
  # every lookup times out on it.
  DHCP_STATE=$BASE/etc/resolv.conf.wlan0
  if [ -f "$DHCP_STATE" ]; then
    if grep -q "nameserver 127.0.0.1" "$DHCP_STATE" 2>/dev/null; then
      # rewritten IN PLACE: a temp file plus a rename would leave a
      # root-owned file behind (the owner is nwksrv) and the DHCP client
      # writes this file itself - it would lose the right to
      [ -n "$CHATTR" ] && "$CHATTR" -a "$DHCP_STATE" 2>/dev/null
      if grep -v "nameserver 127.0.0.1" "$DHCP_STATE" > "$DHCP_STATE.new" 2>/dev/null; then
        cat "$DHCP_STATE.new" > "$DHCP_STATE" 2>/dev/null
        rm -f "$DHCP_STATE.new" 2>/dev/null
        echo "the dead filter entry was removed from the DHCP state" >> $LOG
      fi
    fi
  fi

  # --- the IPv6 network: off ---
  # The TV has no IPv6 address and no IPv6 route.  The filter used to
  # hand out AAAA records anyway, and a client that prefers IPv6 waits
  # for a connection that can never be made - "the app freezes when the
  # video loads".  The kernel drops IPv6 on every interface here, and
  # the filter answers AAAA with no records.
  # The switch is per interface: the driver reads
  # /proc/sys/net/ipv6/conf/<if>/disable_ipv6 when the interface comes
  # up, so it is set on every interface (lo excepted - the vendor's own
  # services talk to each other over ::1), on "default" so an interface
  # that appears later comes up disabled, and on "all" for the ones that
  # are already there.
  # lo keeps its IPv6: the vendor's own services talk to each other
  # over ::1.  It is the network that is blocked, not the loopback, and
  # the "all" switch takes lo down with it, so it is put back here.
  if [ -w /proc/sys/net/ipv6/conf/lo/disable_ipv6 ]; then
    CUR=$(cat /proc/sys/net/ipv6/conf/lo/disable_ipv6 2>/dev/null)
    if [ "$CUR" != "0" ]; then
      echo 0 > /proc/sys/net/ipv6/conf/lo/disable_ipv6 2>/dev/null &&
        echo "IPv6 kept on the loopback" >> $LOG
    fi
  fi
  for v6dir in /proc/sys/net/ipv6/conf/*; do
    [ -d "$v6dir" ] || continue
    v6if=$(echo "$v6dir" | sed 's#.*/##')
    [ "$v6if" = "lo" ] && continue
    v6="$v6dir/disable_ipv6"
    [ -w "$v6" ] || continue
    CUR=$(cat "$v6" 2>/dev/null)
    [ "$CUR" = "1" ] && continue
    if echo 1 > "$v6" 2>/dev/null; then
      echo "IPv6 disabled in the driver on $v6if" >> $LOG
    fi
  done

  # --- the timezone ---
  # The zone is detected from the TV's own public IP (tv-timezone.sh) and
  # re-applied when the vendor's settings service puts the factory file
  # back.  The detection needs the network, so the script only makes it
  # while the zone is still unknown - this loop never talks to the API.
  if [ -x $BASE/tv-timezone.sh ]; then
    sh $BASE/tv-timezone.sh ensure >> $LOG 2>&1
  fi

  # --- the clock ---
  # The vendor's cloud sets the clock at boot and it has been exact, but
  # the TV does not have to depend on that.  busybox has an ntpd applet,
  # and one sync an hour is plenty - the marker file keeps it to that.
  if [ -x /usr/local/bin/busybox ]; then
    NOW=$(date +%s)
    LAST=$(cat $BASE/etc/.ntp-last 2>/dev/null)
    case "$LAST" in ''|*[!0-9]*) LAST=0 ;; esac
    if [ $((NOW - LAST)) -ge 3600 ]; then
      # busybox's ntpd is the wrong shape for this job.  -q returns
      # WITHOUT setting the clock (measured 2026-12-10: the clock was
      # five minutes out and -q left it there), and without -q it runs
      # forever.  So it runs the form that does set the clock, detached
      # and capped at five minutes, with its answers in the log.  The
      # same measurement: the clock five minutes out came back to the
      # second.
      setsid /var/local/bin/timeout 300 /usr/local/bin/busybox ntpd -n -d -p time.google.com >> $LOG 2>&1 < /dev/null &
      echo $NOW > $BASE/etc/.ntp-last
    fi
  fi

  # --- the two services: their own service files start them, the loop
  # only makes sure they are running.  The same two files the boot hook
  # calls, so there is one launcher per service.
  if [ -x $BASE/vidaa-adblocker-service.sh ]; then
    sh $BASE/vidaa-adblocker-service.sh >> $LOG 2>&1
  fi
  if [ -x $BASE/vidaa-su-service.sh ]; then
    sh $BASE/vidaa-su-service.sh >> $LOG 2>&1
  fi

  # --- the cast switch: AirPlay and screen sharing stay OUT unless the
  # owner turns them on with cast-switch.sh.  The script holds the policy,
  # this loop enforces it - so the state survives a reboot, and a daemon
  # that comes back on its own is stopped again.
  if [ -x $BASE/alvidaa/cast-switch.sh ]; then
    sh $BASE/alvidaa/cast-switch.sh enforce >> $LOG 2>&1
  fi

  # --- debloat: the log reporter ---
  # hi_logreport_se is the vendor's telemetry reporter (the same service the
  # patched log policy belongs to).  systemserver starts it again the
  # moment it dies, so the only way to keep it out is to kill it on every
  # pass.  Measured 2026-12-11: ~0.5% of one core and a link to the
  # vendor's cloud.
  #
  # The other daemons are left alone on purpose: dialserver is the DIAL
  # server the phone apps use to send video to the TV, vidaa_ai_service is
  # the AI picture quality, mdnsd is the discovery daemon and QDA belongs
  # to the vendor's app manager.  Together they are under 0.2% of a core
  # (measured 2026-12-11): the process COUNT is not what makes this TV
  # slow - it uses ~8% of the machine while idle.
  # Only the log reporter is killed here: systemserver starts it again the
  # moment it dies, so it needs a loop.
  for p in /proc/[0-9]*; do
    c=""; read c 2>/dev/null < $p/comm
    [ "$c" = "hi_logreport_se" ] && kill ${p#/proc/} 2>/dev/null
  done

  # --- the two vendor daemons: masman and dlna_service ---
  # daemon-switch.sh holds the policy (off = they stay down, on = they run)
  # and this loop enforces it, so the state survives a reboot and a late
  # start or a respawn cannot undo it.  Measured 2026-12-11: neither
  # respawns after a kill, and together they cost ~0 CPU but ~6 MB of RAM,
  # two processes and one listening socket.
  if [ -x $BASE/alvidaa/daemon-switch.sh ]; then
    sh $BASE/alvidaa/daemon-switch.sh enforce >> $LOG 2>&1
  fi

  # --- content sharing: the DLNA renderer stays off.  The vendor's own
  # marker is what dlna_service reads, so the marker is what is restored.
  if [ ! -f $BASE/upnpstack/dlna_off ]; then
    mkdir -p $BASE/upnpstack 2>/dev/null
    : > $BASE/upnpstack/dlna_off 2>/dev/null
    chmod 644 $BASE/upnpstack/dlna_off 2>/dev/null
    echo "dlna marker restored" >> $LOG
  fi

  # --- debloat: restore the patched files when the cloud pushes them back ---
  # md5 comparison, not grep -q: grep's exit status is unreliable here.
  for pair in "$MAP $MAP_PATCH" "$POLICY $POLICY_PATCH" "$POLICY2 $POLICY2_PATCH"; do
    LIVE=${pair%% *} ; PATCH=${pair#* }
    if [ -f $LIVE ] && [ -f $PATCH ]; then
      A=$(md5sum $LIVE 2>/dev/null); A=${A%% *}
      B=$(md5sum $PATCH 2>/dev/null); B=${B%% *}
      if [ "$A" != "$B" ]; then
        cat $PATCH > $LIVE 2>>$LOG && echo "debloated $LIVE restored" >> $LOG
      fi
    fi
  done

  # --- the native Home: an OTA puts the factory launcher back ----
  # The launcher keeps its own state: "phase" says which bundle is live
  # ("switch" and "install" are ours, "restored" is the stock one).  The
  # update replaces app.js with the factory copy and leaves the state
  # alone, so the Home the owner chose goes with it.
  #
  # We step in only when the live bundle is not ours and the state says
  # ours: a rollback the owner did by hand is left alone.
  HOME_APP=$(home_app)
  if [ -n "$HOME_APP" ] && [ -f $HOME_DIR/candidate.md5 ] && [ -f $HOME_DIR/switch-home.sh ]; then
    PHASE=$(cat $HOME_DIR/phase 2>/dev/null)
    case "$PHASE" in
      switch|install)
        A=$(md5sum $HOME_APP 2>/dev/null); A=${A%% *}
        B=$(awk '{print $1}' $HOME_DIR/candidate.md5 2>/dev/null)
        if [ -n "$A" ] && [ -n "$B" ] && [ "$A" != "$B" ]; then
          echo "the native Home drifted ($A is not $B) - restoring it" >> $LOG
          # The switch script stops the UI engine and brings it back, so
          # it runs detached and out of the loop's way.
          setsid /bin/sh $HOME_DIR/switch-home.sh switch >> $LOG 2>&1 < /dev/null &
        fi
        ;;
    esac
  fi

  # --- DoH escape hatch: Google's DoH endpoints, by IP only. A hostname
  # match would also cut this TV's own sessions, so these are address rules.
  # v17 (2026-12-18): only while the DNS filter is installed.  The block
  # stops the TV from resolving vidaahub.com through Google's DoH behind
  # the filter's back; with the filter gone it had no purpose and it cut
  # the chromium apps' own DoH resolution, which they report as "the
  # network is not connected".
  # v18 (2026-12-18): the block is opt-in, through a marker file.
  #   With the filter installed the resolver points at 127.0.0.1, and the
  #   platform's Chromium has no explicit DoH configuration (dohServers is
  #   empty in this build), so the filter stays in force without it.  The
  #   block is still a risk: if anything on the box does use Google's DoH
  #   in secure mode, a rejected query is a dead lookup - and the apps
  #   report a dead lookup as "the network is not connected".  So the
  #   block is applied only when the owner asks for it:
  #     touch /var/local/doh-block.on
  #   and removed again when the marker is gone.
  if [ -f "$BASE/doh-block.on" ] && [ -d "$DNS_DIR" ]; then
    $IPT -C OUTPUT -p tcp -d 8.8.8.8 --dport 443 -j REJECT 2>/dev/null
    if [ $? -ne 0 ]; then
      $IPT -I OUTPUT 1 -p tcp -d 8.8.8.8 --dport 443 -j REJECT 2>/dev/null
      $IPT -I OUTPUT 1 -p tcp -d 8.8.4.4 --dport 443 -j REJECT 2>/dev/null
      $IPT -I OUTPUT 1 -p tcp -d 8.8.8.8 --dport 853 -j REJECT 2>/dev/null
      $IPT -I OUTPUT 1 -p tcp -d 8.8.4.4 --dport 853 -j REJECT 2>/dev/null
      echo "DoH escape blocked (8.8.8.8/8.8.4.4 :443,:853)" >> $LOG
    fi
  else
    # no filter: the rules must not be there
    for ip in 8.8.8.8 8.8.4.4; do
      for port in 443 853; do
        while $IPT -C OUTPUT -p tcp -d $ip --dport $port -j REJECT 2>/dev/null; do
          $IPT -D OUTPUT -p tcp -d $ip --dport $port -j REJECT 2>/dev/null
        done
      done
    done
  fi

  i=$((i+1))
  sleep 30
done
