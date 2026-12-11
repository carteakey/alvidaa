#!/bin/sh
# alvidaa hardening loop v10 - Toshiba 55M650ME / V0000.09.09C.P0930.
#
# Everything here is RAM-only or owned by another daemon, so it is re-applied
# on a loop instead of once:
#   - iptables ACCEPT for the su lanes: the firewall chain is rebuilt at boot,
#     and the chain ends in DROP, so an unopened port is silently unreachable
#   - iptables REJECT for Google's DoH endpoints (RAM-only rules)
#   - /var/local/etc/resolv.conf (the DHCP client rewrites it)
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
SU_LAN_FALLBACK=192.168.0.0/24
DNS_DIR=$BASE/vidaa-adblocker
MAP=/APPS/domain/domain_list.json
MAP_PATCH=$DNS_DIR/domain_list.patched.json
POLICY=/APPS/varlocal/logservice/xml/report_policy_xml_file.xml
POLICY_PATCH=$DNS_DIR/report_policy.patched.xml
POLICY2=/APPS/varlocal/logservice/xml/report_obtained_policy_xml_file.xml
POLICY2_PATCH=$DNS_DIR/report_obtained_policy.patched.xml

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


i=0
while [ 1 = 1 ]; do
  # the kill switch, re-checked every iteration so an immortal loop still
  # disarms without this file being edited
  if [ -s $BASE/hook.off ]; then
    echo "kill switch - hardening loop exit" >> $LOG
    break
  fi

  # The hook starts the daemons a moment before this loop begins, so the
  # first iteration can see no pidfile yet and start a second copy. Give
  # them time to write theirs before deciding that anything is missing.
  if [ $i -eq 0 ]; then
    sleep 15
  fi

  # --- the su lanes: both ports, on the subnet the TV actually joined ---
  LAN=$(lan_net)
  [ -n "$LAN" ] || LAN=$SU_LAN_FALLBACK
  if [ -x $IPT ]; then
    for p in $SU_PORT $SU_CMD_PORT; do
      $IPT -C FIREWALL_IN_EULAON -p tcp -s $LAN --dport $p -j ACCEPT 2>/dev/null
      if [ $? -ne 0 ]; then
        # drop every ACCEPT we left for this port on another subnet, or a
        # DHCP change leaves the host locked out behind an orphaned rule
        for old in $($IPT -S FIREWALL_IN_EULAON 2>/dev/null | sed -n "s/^-A FIREWALL_IN_EULAON -s \([0-9./]*\) -p tcp -m tcp --dport $p -j ACCEPT$/\1/p"); do
          $IPT -D FIREWALL_IN_EULAON -p tcp -s $old --dport $p -j ACCEPT 2>/dev/null
        done
        $IPT -I FIREWALL_IN_EULAON 1 -p tcp -s $LAN --dport $p -j ACCEPT 2>/dev/null
        echo "iptables ACCEPT added for tcp/$p from $LAN" >> $LOG
      fi
    done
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
  if [ -w $RESOLV ]; then
    CUR=$(head -n 1 $RESOLV 2>/dev/null)
    if [ "$CUR" != "nameserver 127.0.0.1" ]; then
      printf 'nameserver 127.0.0.1\nnameserver 94.140.14.14\nnameserver 94.140.15.15\noptions timeout:2 attempts:2\n' > $RESOLV
      echo "resolver re-pinned to the local DNS filter" >> $LOG
    fi
  fi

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

  # --- DoH escape hatch: Google's DoH endpoints, by IP only. A hostname
  # match would also cut this TV's own sessions, so these are address rules.
  $IPT -C OUTPUT -p tcp -d 8.8.8.8 --dport 443 -j REJECT 2>/dev/null
  if [ $? -ne 0 ]; then
    $IPT -I OUTPUT 1 -p tcp -d 8.8.8.8 --dport 443 -j REJECT 2>/dev/null
    $IPT -I OUTPUT 1 -p tcp -d 8.8.4.4 --dport 443 -j REJECT 2>/dev/null
    $IPT -I OUTPUT 1 -p tcp -d 8.8.8.8 --dport 853 -j REJECT 2>/dev/null
    $IPT -I OUTPUT 1 -p tcp -d 8.8.4.4 --dport 853 -j REJECT 2>/dev/null
    echo "DoH escape blocked (8.8.8.8/8.8.4.4 :443,:853)" >> $LOG
  fi

  i=$((i+1))
  sleep 30
done
