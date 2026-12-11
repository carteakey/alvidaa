#!/bin/sh
# alvidaa root hook v8 - Toshiba 55M650ME / V0000.09.09C.P0930 (MTK9602)
# Runs as uid 0 from /etc/rc.d/rc.local at every boot.
#
# This is the copy in the tree; the live one on the TV carries the real
# addresses.  It is this unit's own hook - not the 50A family template in
# tools/otaTest-hook.sh, which is the dropbear/bridge one.
#
# Two channels out:
#   1. reverse /bin/sh over TCP to the owner host (needs /bin/bash for /dev/tcp)
#   2. vidaa-su: a LAN-scoped TCP root-shell daemon (Rust, static armv7 musl)
#
# Boot-persistent state that must be re-applied every time (all RAM-only or
# owned by another daemon):
#   - iptables ACCEPT for the su port: the firewall chain is rebuilt at boot
#   - iptables REJECT for Google's DoH endpoints: the rules are RAM-only
#   - /var/local/etc/resolv.conf: the DHCP client (nwksrv) rewrites it
#   - the DNS filter must be listening on 127.0.0.1:53
#   - the debloated files: the cloud re-pushes the domain map and the log
#     policy, so the patched copies are restored whenever they drift
#
# The resolver points at the local DNS filter (127.0.0.1), which blocks the
# vendor telemetry and ad hosts and the YouTube/Google ad hosts from
# firmware/adguard-blocklist.txt, and forwards everything else to AdGuard
# DNS (94.140.14.14 / 94.140.15.15) - the plain-DNS face of
# https://adguard-dns.com/dns-query. The two resolvers stay in resolv.conf
# as fallbacks: if the filter dies, the TV keeps working DNS.
#
# v9 (2026-12-11): the upstream is AdGuard's DEFAULT pair, not the
# family-protection pair. Family protection answers www.youtube.com and
# youtubei.googleapis.com with a CNAME to restrictmoderate.youtube.com -
# Google's restricted page - so the YouTube app loaded no feed, no account
# and no history, and it looked like the app started fresh every time
# (measured on the TV). Do not put the family pair back.
#
# v6 (2026-12-10): the two projects were renamed, and the file-bridge
# command slot was retired.
#   - the DNS filter is vidaa-adblocker now - the directory, the binary and
#     the pidfile all carry the new name.  v5 still looked for alvidaa-dns,
#     so after a reboot the hook's own section logged "no dns filter binary
#     found" and the lanes came up from the hardening loop instead.  A
#     rename has to reach this file, or the boot quietly stops doing what
#     the log says it does.
#   - the su daemon's binary is vidaa-su; v5 looked for alvidaa-su and said
#     "no su daemon binary found in /var/local".
#   - the file-bridge command slot is gone: alvidaa-cmd.sh and the files it
#     used were deleted, so the loop only slept.  The su daemon is the
#     sanctioned command lane.
#
# v7 (2026-12-10): the pidfile paths, and the daemon's own guard.
#   - v6 still read the pidfile at the old name (alvidaa-su.pid), so the
#     check never matched and every manual start tried to launch a second
#     daemon.  The pidfile is vidaa-su.pid, like the binary.
#   - the pidfile is NOT deleted before the launch any more: vidaa-su
#     reads it itself, refuses to start when a live daemon holds it, and
#     takes over a stale one.  Deleting it first threw that guard away.
#
# v8 (2026-12-10): the two services are launched by their own service
# files, not by this hook.
#   - vidaa-su-service.sh and vidaa-adblocker-service.sh are the rc.local
#     entries of the two projects: they start their own service, they are
#     idempotent, and they are the only place that knows the command.
#   - this hook calls them and keeps the alvidaa extras (the debloat, the
#     DoH rules, the resolver pin and the hardening loop).
#   - the launch has to survive a reboot: /etc is read-only here, so the
#     stock rc.local can only run /var/local/otaTest.sh, and that file
#     calls the service files.
#
# v10 (2026-12-11): the reverse channel is behind a marker file.
#   - /var/local/tcp-channel.on turns it on; without it the retry loop does
#     not start.  Measured after a reboot: nothing listens on the owner host
#     any more (the su daemon is the lane), so the loop was forking a bash
#     every ten seconds for two hours and filling the log with "Connection
#     refused".
#
# Kill switch : write /var/local/hook.off  (non-empty => disarmed)
# Teardown    : overwrite this file with an empty body (0 bytes)
umask 022
cd /
BASE=/var/local
LOG=$BASE/alvidaa-root.log
HOST=192.168.0.12
PORT=5555
SU_PORT=2323
SU_CMD_PORT=2324
SU_LAN=192.168.0.0/24
IPT=/usr/local/bin/iptables
RESOLV=$BASE/etc/resolv.conf

# the DNS filter and the debloat policy it enforces
DNS_DIR=$BASE/vidaa-adblocker
MAP=/APPS/domain/domain_list.json
MAP_PATCH=$DNS_DIR/domain_list.patched.json
POLICY=/APPS/varlocal/logservice/xml/report_policy_xml_file.xml
POLICY_PATCH=$DNS_DIR/report_policy.patched.xml
POLICY2=/APPS/varlocal/logservice/xml/report_obtained_policy_xml_file.xml
POLICY2_PATCH=$DNS_DIR/report_obtained_policy.patched.xml

# The firmware ships toybox but only links some of its applets; the rest
# live in $BASE/bin (linked by the toybox install step).
export PATH=$BASE/bin:$PATH

# --- kill switch: checked before anything is started -------------------
if [ -s $BASE/hook.off ]; then
  echo "=== alvidaa hook start ===" >> $LOG
  echo "kill switch present - hook exits" >> $LOG
  exit 0
fi

echo "=== alvidaa hook start ===" >> $LOG
# who am i - read Uid from /proc/self/status without grep (grep exits 0 here)
MYUID=
while read k v rest; do
  if [ "$k" = "Uid:" ]; then MYUID=$v; fi
done < /proc/self/status
echo "uid=$MYUID" >> $LOG
if [ "$MYUID" != "0" ]; then
  echo "NOT ROOT - hook exits" >> $LOG
  exit 0
fi
echo "--- mounts ---" >> $LOG
cat /proc/mounts >> $LOG
echo "--- partitions ---" >> $LOG
cat /proc/partitions >> $LOG
echo "--- shells ---" >> $LOG
ls -l /bin/sh >> $LOG 2>&1
# find a real bash: the reference family points /bin/sh at /openbox/bin/bash,
# so /bin/bash may not exist at all. Detect by version string, not by path.
BASH=
for b in /bin/bash /openbox/bin/bash /usr/bin/bash /usr/local/bin/bash /bin/sh; do
  if [ -x $b ]; then
    V=$($b -c 'echo $BASH_VERSION' 2>/dev/null)
    if [ -n "$V" ]; then BASH=$b; echo "BASH=$b version=$V" >> $LOG; break; fi
  fi
done
if [ -z "$BASH" ]; then echo "NO BASH FOUND - reverse channel disabled" >> $LOG; fi
for t in /usr/local/bin/nc /bin/nc /usr/bin/nc /usr/local/bin/wget /usr/local/bin/curl /usr/local/bin/openssl; do
  if [ -x $t ]; then echo "TOOL=$t" >> $LOG; fi
done

# --- the two services: their own service files start them ------------
# /var/local/vidaa-su-service.sh and /var/local/vidaa-adblocker-service.sh
# are the rc.local entries of the two projects.  The hook only calls them,
# so the launch does not live in this file - and each service file knows
# how to start only its own service.
if [ -x $BASE/vidaa-su-service.sh ]; then
  $BASE/vidaa-su-service.sh >> $LOG 2>&1
fi
if [ -x $BASE/vidaa-adblocker-service.sh ]; then
  $BASE/vidaa-adblocker-service.sh >> $LOG 2>&1
fi

# --- boot-persistent hardening (re-applied for a while after boot) ----
# The TV rebuilds the firewall chain, the DHCP client rewrites
# resolv.conf, and the cloud re-pushes the domain map and the log policy,
# so all of them are re-applied on a loop instead of once. The loop lives in
# its own script so a session can start it without running the whole hook
# (two command-slot loops would run every command twice).
if [ -f $BASE/alvidaa-hardening.sh ]; then
  # the file arrives by push, which does not carry the exec bit
  chmod 755 $BASE/alvidaa-hardening.sh 2>/dev/null
  "$BASE/alvidaa-hardening.sh" >> $LOG 2>&1 &
  echo "hardening loop started" >> $LOG
fi

# --- channel 1: reverse /bin/sh over /dev/tcp, retried until the net is up
# The TV's WiFi comes up after the hook, so the retries have to outlast the
# network: two hours, ten seconds apart.
#
# v10 (2026-12-11): the channel is OFF unless the marker file
# /var/local/tcp-channel.on exists.  Measured after a reboot: nothing
# listens on the owner host any more (the su daemon is the lane), so the
# loop was forking a bash every ten seconds for two hours and filling
# the log with 'Connection refused'.  Touch the marker to turn it back
# on; the retry loop itself is unchanged.
(
  i=0
  while [ $i -lt 720 ] && [ -f $BASE/tcp-channel.on ]; do
    if [ -n "$BASH" ]; then
      "$BASH" -c "export PATH=$BASE/bin:\$PATH; exec 3<>/dev/tcp/$HOST/$PORT; exec /bin/sh <&3 >&3" >> $LOG 2>&1
      echo "tcp channel attempt $i ended" >> $LOG
    fi
    i=$((i+1))
    sleep 10
  done
) &

echo "=== alvidaa hook end ===" >> $LOG
