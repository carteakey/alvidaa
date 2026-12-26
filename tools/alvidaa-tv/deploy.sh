#!/bin/sh
# alvidaa deploy: put the hardened vidaa-su build, the adblocker updater and
# the hardening loop on the TV - and repair whatever an update took away.
#
# Run as root - the boot hook's reverse channel or the daemon's command
# lane.  Every step is logged to /var/local/alvidaa-deploy.log and
# printed, so the host sees what happened even when a step fails.
#
# The script is idempotent: every step looks at what is already there and
# only changes what is missing or stale.  That matters because the boot
# hook retries the channel every ten seconds for two hours after a boot,
# so this script runs over and over - it must not restart a healthy
# daemon, and it must not download 6 MB every ten seconds.
#
# The pins are sha256 over the files.  A mismatch refuses the install: a
# corrupt download must never become the daemon that holds a root shell.
# The pins live in this file, next to the names of the files they belong
# to - scripts/update-pins.sh rewrites them from the served artifacts.
#
# The download is done with bash's /dev/tcp, not with wget.  The TV's
# busybox wget answers "wget: response 0" to every request and has no
# -q, so it cannot be used; the reverse channel already proves that
# bash can talk TCP on this box.  The body is copied raw, so a binary
# needs no base64 on the way and none on the way out.

BASE=/var/local
IPT=/usr/local/bin/iptables
CHAIN=FIREWALL_IN_EULAON

# The machine that serves the artifacts, and the port it serves them on.
#
# The host has no default on purpose.  A hardcoded address is one
# owner's LAN: the next owner gets a deploy that fetches from a machine
# that is not theirs, and the LAN address changes when the router hands
# out a new lease.  So the caller names it:
#
#   HOST=192.168.0.5 sh deploy.sh
#
# The deploy refuses to run without it - a fetch from the wrong address
# is worse than no fetch, because the pins would be checked against
# somebody else's file.
HOST=${HOST:-}
PORT=${PORT:-8899}
LOG=$BASE/alvidaa-deploy.log

# the su build and where it goes
NEWROOT=$BASE/vidaa-su-root
NEWBIN=$NEWROOT/vidaa-su
NEWTOK=$NEWROOT/vidaa-su.token
NEWLAUNCH=$NEWROOT/vidaa-su-service.sh
SU_SHA=5c00e90a5cffbe4555aab24137317702e69d7a7ba31185111337ed802b1aa959

# the adblocker's filter and its updater
#
# The system directory holds the files that do NOT change: the binaries,
# the curated policy, the allowlist and the default list.  It is frozen
# read-only when the deploy is done.  The list that does change - the
# merged one - lives on the data partition, so a wiped data partition
# costs the refresh and nothing else: the default list is still there.
ADBDIR=$BASE/vidaa-adblocker
DATA=/data/vidaa-adblocker
ADB=$ADBDIR/vidaa-adblocker
ADB_SHA=00e52b7ede3b17c84ee3ee1127676bbc02e3461591413b26250b57ecde2fc30f
UPD=$ADBDIR/vidaa-adblocker-update
UPD_SHA=289ae0a5c4af247d79cfd944a633898142aaf7661766007e3865f509e7068550
CA_SHA=9a9c1b798f6ae057ecb84545704e38c89e10f3db5519b24cd4647a1bb2dbf299
ADBLOCKER_SERVICE_SHA=40583d3256317f40bf1e5d5636f1fca63d510aea4c3bb40039c4418917defc69
DEFAULT_SHA=b0baa8acc5050145ea9d239e3890aae9fa81b6903deef4c936fc2c57f4e15589

# the freeze: the system is read-only once the changes are in, so a
# power cut cannot damage the files this project writes
FREEZE=$BASE/alvidaa-freeze.sh
FIXNET_SHA=fbfd34505473a911793efb5546f6ded3c8f9d8cefbdf24d1513dd5ad2752ad24
FREEZE_SHA=80bb56ed6650c8d5764c38ca79453d862c5e6a3ec73c860a90bd5979f5e7faf2

# the hardening loop and the launcher that starts the daemon
HARDENING=$BASE/alvidaa-hardening.sh
HARDENING_SHA=531e46fb6e23c65eaff09289c53dec016ddc616df61546a1efbe4558931d23eb
LAUNCH_SHA=85e47a401e39eaf566f54fab720df5f4a6182e5176e421f3df05a5859b34571d

# the state the daemon and the hardening loop share
PIDFILE=$BASE/vidaa-su.pid
DLOG=$BASE/vidaa-su.log
STATE=$BASE/vidaa-su.state
TOKEN=$BASE/root-only/vidaa-su.token
STUB=$BASE/vidaa-su-service.sh
ROOTONLY=$BASE/root-only
WAKE=2325
IDLE=900

# the native Home and the state that says which bundle is live
HOME_DIR=$BASE/alvidaa/native-home

# Where the launcher keeps its bundle.  09.09 shipped it under
# /APPS/channelA/operation-ui, 09.62 under the app package - so the path
# is resolved, never assumed.  The hardening loop resolves it the same way.
home_app() {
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

export PATH=$BASE/bin:$PATH

CHANGED=0

say() {
  echo "$*"
  echo "$*" >> $LOG
}

# No host, no fetch.  A deploy that guessed the address would download
# from a machine that is not the one serving the artifacts, and the pins
# would be checked against somebody else's file - so it refuses instead.
if [ -z "$HOST" ]; then
  say "deploy: HOST is not set - name the machine that serves the artifacts (HOST=<ip> sh deploy.sh)"
  exit 2
fi

sha_of() {
  SUM=$(sha256sum "$1" 2>/dev/null)
  echo "${SUM%% *}"
}

# is a vidaa-su daemon running?  The comm name is the binary's own, so a
# shell that merely mentions it is not counted.
daemon_alive() {
  for p in /proc/[0-9]*; do
    c=""; read c 2>/dev/null < $p/comm
    case "$c" in vidaa-su) return 0 ;; esac
  done
  return 1
}

# --- the fetch: one raw HTTP GET over bash's /dev/tcp ------------------
# pull <path> <outfile>
pull() {
  rm -f "$2" 2>/dev/null
  exec 3<>/dev/tcp/$HOST/$PORT 2>/dev/null || {
    say "pull $1: cannot reach $HOST:$PORT"
    return 1
  }
  printf 'GET %s HTTP/1.0\r\nHost: %s\r\n\r\n' "$1" "$HOST" >&3
  # the headers end with an empty line
  while IFS= read -r -u 3 line; do
    line=${line%$'\r'}
    if [ -z "$line" ]; then break; fi
  done
  cat <&3 > "$2"
  exec 3<&- 3>&-
  if [ -s "$2" ]; then
    return 0
  fi
  say "pull $1: the answer was empty"
  return 1
}

# fetch <url> <path> <sha256> <mode>
#   The file is fetched only when what is on the box is not the pinned
#   build: the boot hook reconnects every ten seconds, so a deploy that
#   downloads the updater every time is a deploy that never stops
#   working.  The new file is renamed over the old one - a running shell
#   script is read by byte offset, so writing over it in place corrupts
#   the loop that is running.
#
#   It says what it did, so that the caller can act on the one file that
#   changed: 0 = the file was installed, 1 = it was already the pinned
#   build, 2 = it was refused.
fetch() {
  if [ "$(sha_of "$2")" = "$3" ]; then
    say "$(basename "$2"): already the pinned build"
    return 1
  fi
  if pull "$1" "$2.new"; then
    FSUM=$(sha_of "$2.new")
    if [ "$FSUM" = "$3" ]; then
      chmod "$4" "$2.new" 2>/dev/null
      mv -f "$2.new" "$2" 2>>$LOG
      say "$(basename "$2"): the pinned build is in place"
      CHANGED=1
      return 0
    fi
    say "REFUSED: $1 does not match the pin ($FSUM) - the running one stays"
  fi
  rm -f "$2.new" 2>/dev/null
  return 2
}

say ""
say "=== deploy run at $(date) ==="
say "uid: $(sed -n 's/^Uid:[[:space:]]*//p' /proc/self/status 2>/dev/null)"
say "root-only: $(ls -l $ROOTONLY 2>&1)"
say "stub: $(cat $STUB 2>&1)"
say "pidfile: $(cat $PIDFILE 2>/dev/null)"
say "state: $(cat $STATE 2>&1)"

# --- 0. the network ----------------------------------------------------
# At boot the WiFi comes up after the hook, so the first attempt can fail
# on the download alone.  Wait for the host to answer before anything is
# changed: a deploy that half-happened is worse than one that did not
# happen at all - and the hook retries the channel every ten seconds for
# two hours, so there is no hurry.
LAN=
WAITED=0
while [ $WAITED -lt 90 ]; do
  if pull /lan.txt $BASE/.alvidaa-lan; then
    LAN=$(cat $BASE/.alvidaa-lan 2>/dev/null)
    say "the host answered after $WAITED s (lan $LAN)"
    break
  fi
  rm -f $BASE/.alvidaa-lan 2>/dev/null
  say "waiting for the network ($WAITED s)"
  sleep 3
  WAITED=$((WAITED + 3))
done
rm -f $BASE/.alvidaa-lan 2>/dev/null
if [ -z "$LAN" ]; then
  LAN=$(ifconfig 2>/dev/null | sed -n 's/.*inet addr:\([0-9][0-9.]*\).*/\1/p' | sed -n '/^127\./!p' | sed -n '1p' | awk -F. '{print $1"."$2"."$3".0/24"}')
fi
say "lan: $LAN"

# --- 0b. the thaw ------------------------------------------------------
# The freeze made the system read-only: the adblocker's directory and
# the two scripts this deploy writes are immutable, and a write into an
# immutable file or directory fails with EPERM.  So the deploy thaws
# first, does its work, and freezes again at the end.
#
# The freeze script is fetched HERE rather than at the end: it has to be
# on the box before it can thaw anything.
fetch /alvidaa-freeze.sh $FREEZE $FREEZE_SHA 755
if [ -x $FREEZE ]; then
  MODE=thaw sh $FREEZE >> $LOG 2>&1
  say "thaw: the system is writable again"
else
  say "thaw: NO FREEZE SCRIPT - the deploy may refuse to write"
fi

# --- 1. the firewall ---------------------------------------------------
# The TV's chain ends in DROP, so a port with no rule is unreachable.
# The lanes' own rules belong to the daemon (it puts them back when it
# binds); the wake port's rule belongs to nobody else, so it is set here
# and the daemon re-checks it every five minutes.
if [ -n "$LAN" ] && [ -x $IPT ]; then
  $IPT -C $CHAIN -p udp -s $LAN --dport $WAKE -j ACCEPT 2>/dev/null
  if [ $? -ne 0 ]; then
    if $IPT -I $CHAIN 1 -p udp -s $LAN --dport $WAKE -j ACCEPT 2>>$LOG; then
      say "wake rule: added for udp/$WAKE from $LAN"
      CHANGED=1
    else
      # Another process was holding the xtables lock - the daemon puts
      # its own rules back, so this is not fatal.
      say "wake rule: NOT added (the lock was busy?) - the daemon owns it too"
    fi
  else
    say "wake rule: already there"
  fi
  say "chain: $($IPT -S $CHAIN 2>&1)"
fi

# --- 2. the su build ---------------------------------------------------
mkdir -p $NEWROOT 2>/dev/null
chmod 700 $NEWROOT 2>/dev/null
fetch /vidaa-su.armv7 $NEWBIN $SU_SHA 755
case $? in
  0) BINARY_CHANGED=1 ;;
  1) BINARY_CHANGED=0 ;;
  *) say "REFUSED: the daemon could not be installed"; exit 1 ;;
esac

# The token the host uses is the one the daemon must have: it is fetched
# from the host rather than copied, so the two cannot drift apart.
if [ -s $TOKEN ] && [ "$(sha_of $TOKEN)" = "$(sha_of $NEWTOK)" ]; then
  say "token: the two copies agree"
elif [ -s $TOKEN ]; then
  cp -f $TOKEN $NEWTOK 2>>$LOG
  chmod 600 $NEWTOK 2>>$LOG
  say "token: copied from the root-only copy ($(ls -l $NEWTOK 2>&1))"
  CHANGED=1
else
  pull /vidaa-su.token $NEWTOK && chmod 600 $NEWTOK 2>>$LOG
  say "token: fetched from the host ($(ls -l $NEWTOK 2>&1))"
  CHANGED=1
fi

# --- 3. the launcher ---------------------------------------------------
fetch /vidaa-su-service.sh $NEWLAUNCH $LAUNCH_SHA 700
say "launcher: $(ls -l $NEWLAUNCH 2>&1)"

# The launcher that the hardening loop calls every 30 s is the stub in
# /var/local.  It points at the root-only copy, which is immutable, so
# the new binary would never be started.  There are three ways out, and
# they are tried in order of how little they change:
#   1. write the stub in place (it is root-owned, so root may do it),
#   2. remove it and create a new one,
#   3. replace the binary inside the root-only copy, so the launcher
#      that is already there starts the new build.
# The stub is two lines: a shebang and an exec of the root-only copy.
#
# The newline is a REAL newline here.  printf '%s' does not expand \n, so
# a stub written from an escaped \n holds the two characters backslash-n
# instead of a line break: the shebang line becomes "/bin/sh\nexec ...",
# the kernel looks for an interpreter called "/bin/sh\nexec" and the boot
# hook says "bad interpreter: No such file or directory".  The stub was
# broken that way on the TV for a whole session - the boot hook could not
# start the daemon and the hardening loop's call to it was a silent
# no-op, so a daemon that died stayed dead.
#
# The comparison strips the trailing newline on both sides (the shell
# does that for a command substitution), so a stub that is already right
# is not rewritten on every run.
STUBLINE="#!/bin/sh
exec $NEWLAUNCH \"\$@\"
"
if [ "$(cat $STUB 2>/dev/null)" = "$(printf '%s' "$STUBLINE")" ]; then
  say "stub: already points at the launcher"
elif printf '%s' "$STUBLINE" > $STUB 2>>$LOG; then
  chmod 755 $STUB 2>>$LOG
  say "stub: rewritten in place -> $(cat $STUB 2>&1)"
  CHANGED=1
elif rm -f $STUB 2>>$LOG; then
  printf '%s' "$STUBLINE" > $STUB 2>>$LOG
  chmod 755 $STUB 2>>$LOG
  say "stub: replaced -> $(cat $STUB 2>&1)"
  CHANGED=1
else
  say "stub: immutable, the root-only launcher keeps its place"
fi

# The root-only copy is the binary the launcher starts.  It cannot be
# written over in place while the daemon is running from it (the kernel
# answers ETXTBSY), so the new file is renamed over the old one: the
# running daemon keeps its inode, and the next start gets the new build.
if [ "$(sha_of "$ROOTONLY/vidaa-su")" = "$SU_SHA" ]; then
  say "root-only: the binary is already the pinned build"
else
  if cp -f $NEWBIN $ROOTONLY/vidaa-su.new 2>>$LOG; then
    chmod 755 $ROOTONLY/vidaa-su.new 2>>$LOG
    mv -f $ROOTONLY/vidaa-su.new $ROOTONLY/vidaa-su 2>>$LOG
    say "root-only: the pinned build is in place"
    CHANGED=1
  else
    say "root-only: the binary could not be replaced - the launcher copy is used"
  fi
fi

# --- 4. the adblocker's filter and its updater -------------------------
mkdir -p $ADBDIR 2>/dev/null
# the data partition holds the list that changes; it can be wiped by an
# update, so it is created on every deploy
mkdir -p $DATA 2>/dev/null
# The filter is the one that answers the TV's queries, so a new build has
# to reach the TV - and the running filter has to be restarted, or the
# old build keeps answering with the answers that froze the video.
fetch /vidaa-adblocker.armv7 $ADB $ADB_SHA 755
case $? in
  0) ADB_CHANGED=1 ;;
  *) ADB_CHANGED=0 ;;
esac
say "filter: $(ls -l $ADB 2>&1)"

fetch /vidaa-adblocker-update.armv7 $UPD $UPD_SHA 755
say "updater: $(ls -l $UPD 2>&1)"

# the curated policy and the allowlist: the updater refuses to refresh
# without the allowlist, so it has to be there.  They carry no pin -
# they are the owner's own lists, and they are pushed by hand when they
# change.
for f in policy.txt allowlist.txt; do
  [ -s $ADBDIR/$f ] || pull /$f $ADBDIR/$f
  say "$f: $(ls -l $ADBDIR/$f 2>&1)"
done

# The root store: the TV has none, so Go refuses every certificate with
# "signed by an unknown authority" and the refresh cannot happen.
fetch /ca-bundle.crt $ADBDIR/ca-bundle.crt $CA_SHA 644

# The default list: the shipped VIDAA list, in the read-only system
# directory.  It is the fallback policy - the filter falls back on it
# when the merged list cannot be read, and the updater installs it when
# a refresh failed and there is no policy on the disk at all.  It is
# fetched read-only (444): nothing on the TV ever writes it.
fetch /default-blocklist.txt $ADBDIR/default-blocklist.txt $DEFAULT_SHA 444
say "default list: $(ls -l $ADBDIR/default-blocklist.txt 2>&1)"

# the service script that starts the updater
fetch /vidaa-adblocker-service.sh $BASE/vidaa-adblocker-service.sh $ADBLOCKER_SERVICE_SHA 755

# A new filter build only counts when it is the one that answers: the
# running filter keeps the old inode, so it is stopped first and the
# service script starts the new one.
if [ "$ADB_CHANGED" = "1" ]; then
  # The pidfile moved to the data partition with the layout change, so the
  # old place is read too: the running filter still keeps its pid there.
  FPID=$(cat $DATA/vidaa-adblocker.pid 2>/dev/null)
  [ -n "$FPID" ] || FPID=$(cat $ADBDIR/vidaa-adblocker.pid 2>/dev/null)
  if [ -n "$FPID" ] && [ -d "/proc/$FPID" ]; then
    kill "$FPID" 2>/dev/null
    for i in 1 2 3 4 5; do
      [ -d "/proc/$FPID" ] || break
      sleep 1
    done
    say "filter: the old build was stopped (pid $FPID)"
  fi
  sh $BASE/vidaa-adblocker-service.sh >> $DATA/vidaa-adblocker.log 2>&1
  say "filter: the new build was started"
fi

# --- 5. the hardening loop ---------------------------------------------
# This is the script that re-asserts the firewall rules, restarts the
# daemon and restores the native Home after an update, so it is the one
# file that has to be the current one.
fetch /alvidaa-hardening.sh $HARDENING $HARDENING_SHA 755
case $? in
  0) HARDENING_CHANGED=1 ;;
  *) HARDENING_CHANGED=0 ;;
esac
say "hardening loop: $(ls -l $HARDENING 2>&1)"
# The loop that is running keeps the file it was started with, so it is
# restarted when the file changed - otherwise the new one only takes
# effect at the next boot.  Only ITS change restarts it: an unrelated
# change (a firewall rule that was missing, say) must not bounce the
# loop and the daemon with it.
if [ $HARDENING_CHANGED -eq 1 ]; then
  # The old loop goes first: two loops put the same firewall rule back
  # twice, and the copies pile up.
  for p in /proc/[0-9]*; do
    pid=${p#/proc/}
    cl=$(cat "$p/cmdline" 2>/dev/null)
    case "$cl" in
      *"/alvidaa-hardening.sh"*) kill "$pid" 2>/dev/null ;;
    esac
  done
  # And wait for it to be gone, or the new loop and the old one both put
  # the rules back.  A SIGTERM ends the loop shell at once (measured on
  # the TV), so a few seconds is enough.
  n=0
  while [ $n -lt 10 ]; do
    LEFT=0
    for p in /proc/[0-9]*; do
      cl=$(cat "$p/cmdline" 2>/dev/null)
      case "$cl" in
        *"/alvidaa-hardening.sh"*) LEFT=1 ;;
      esac
    done
    [ $LEFT -eq 0 ] && break
    sleep 1
    n=$((n + 1))
  done
  # The new loop has to outlive THIS deploy: the deploy's own shell ends
  # when the channel closes, and a background job that is not detached
  # from it dies with it.  Measured 2026-12-17: after a deploy that
  # changed the loop the TV had no loop at all - nothing re-asserted the
  # firewall, nothing restarted the daemon, nothing restored the Home.
  # nohup ignores the hangup, setsid gives it its own session, and the
  # subshell lets the shell that started it go.
  ( nohup setsid /bin/sh $HARDENING >> $LOG 2>&1 < /dev/null & )
  sleep 2
  LOOPPID=""
  for p in /proc/[0-9]*; do
    cl=$(cat "$p/cmdline" 2>/dev/null)
    case "$cl" in
      *"/alvidaa-hardening.sh"*) LOOPPID=${p#/proc/} ;;
    esac
  done
  if [ -n "$LOOPPID" ]; then
    say "hardening loop: restarted on the new file (pid $LOOPPID)"
  else
    say "hardening loop: NOT RUNNING after the restart - the TV has no loop"
  fi
fi

# --- 6. the daemon -----------------------------------------------------
# The daemon is only stopped when it has to be: a live daemon that is
# already the pinned build is left alone, so a deploy that finds nothing
# to do does not interrupt a session.
if daemon_alive; then
  if [ $BINARY_CHANGED -eq 0 ]; then
    say "the daemon is alive and current - left alone"
  else
    say "the daemon is alive - it is restarted on the pinned build"
    for p in /proc/[0-9]*; do
      c=""; read c 2>/dev/null < $p/comm
      case "$c" in vidaa-su) kill ${p#/proc/} 2>/dev/null ;; esac
    done
    sleep 2
    for p in /proc/[0-9]*; do
      c=""; read c 2>/dev/null < $p/comm
      case "$c" in vidaa-su) kill -9 ${p#/proc/} 2>/dev/null ;; esac
    done
    sh $NEWLAUNCH >> $DLOG 2>&1
    sleep 3
  fi
else
  say "the daemon is not running - it is started"
  # The post-mortem: a daemon that dies leaves no message behind (the
  # pidfile stays, so it was not a SIGTERM, and the kernel log shows
  # nothing).  Whatever the kernel said and whatever the log's last
  # words were are the only evidence there is, so they are taken while
  # the corpse is still fresh.
  say "post-mortem: dmesg -> $(dmesg 2>/dev/null | tail -8)"
  say "post-mortem: the log's last words -> $(tail -c 400 $DLOG 2>&1)"
  sh $NEWLAUNCH >> $DLOG 2>&1
  sleep 3
fi
say "state: $(cat $STATE 2>&1)"
say "log: $(tail -c 600 $DLOG 2>&1)"

# the updater is started by the service script, but the script may be
# missing - so it is started here as well, guarded by its own pidfile.
UPID=$(cat $DATA/vidaa-adblocker-update.pid 2>/dev/null)
[ -n "$UPID" ] || UPID=$(cat $ADBDIR/vidaa-adblocker-update.pid 2>/dev/null)
UALIVE=0
if [ -n "$UPID" ] && [ -d "/proc/$UPID" ]; then
  UCL=$(cat "/proc/$UPID/cmdline" 2>/dev/null)
  case "$UCL" in "$UPD"*) UALIVE=1 ;; esac
fi
if [ $UALIVE -eq 1 ]; then
  say "updater: already running (pid $UPID)"
elif [ -x $UPD ]; then
  CAFLAG=
  [ -f $ADBDIR/ca-bundle.crt ] && CAFLAG="--ca-file $ADBDIR/ca-bundle.crt"
  # The list on the disk is in force from the first second of the boot.
  # The updater tries to refresh it when it starts and again every
  # --retry-interval seconds until a fetch works, so a boot before the
  # network is up does not freeze the list.
  setsid "$UPD" --out $DATA/blocklist.txt --ours $ADBDIR/policy.txt \
    --allow $ADBDIR/allowlist.txt --default $ADBDIR/default-blocklist.txt \
    --retry-interval 300 --timeout 30 \
    $CAFLAG --log $DATA/update.log >> $DATA/vidaa-adblocker.log 2>&1 < /dev/null &
  echo $! > $DATA/vidaa-adblocker-update.pid
  say "updater: started"
  CHANGED=1
fi

# --- 7. the native Home -------------------------------------------------
# An update puts the factory launcher bundle back.  The hardening loop
# restores ours (that is what v14 of the loop is for), so the deploy only
# has to say whether the bundle drifted.
HOME_APP=$(home_app)
if [ -n "$HOME_APP" ] && [ -f "$HOME_APP" ] && [ -f $HOME_DIR/candidate.md5 ]; then
  PHASE=$(cat $HOME_DIR/phase 2>/dev/null)
  case "$PHASE" in
    switch|install)
      A=$(md5sum $HOME_APP 2>/dev/null); A=${A%% *}
      B=$(awk '{print $1}' $HOME_DIR/candidate.md5 2>/dev/null)
      if [ -n "$A" ] && [ -n "$B" ] && [ "$A" != "$B" ]; then
        say "the native Home drifted ($A is not $B) - the hardening loop restores it"
      else
        say "the native Home is ours"
      fi
      ;;
    *) say "the native Home is not ours (phase: ${PHASE:-unknown})" ;;
  esac
else
  say "the native Home bundle was not found (path: ${HOME_APP:-unknown})"
fi

# --- 7b. the app-facing network path ----------------------------------
# The apps' Chromium reads /etc/resolv.conf.  The vendor's DHCP client
# creates that file mode 0640 (owner nwksrv, group UGhisTvm) and none of
# the app processes is in that group, so Chromium ended up with an EMPTY
# DNS config: every lookup came back as ERR_NAME_RESOLUTION_FAILED and
# every app said "Network Error - the network is not connected" while the
# shell could still reach the internet.
#
# The repair script puts the mode back, keeps the resolver and the DHCP
# client's saved state in step with the DNS filter, and hooks itself into
# the boot hook so the mode survives the next boot (the DHCP client
# rewrites the file at every boot).  See the model's guide:
# docs/models/55M650ME/V0000.09.62Q.Q1012/README.md
if fetch /fix-app-network.sh $BASE/fix-app-network.sh $FIXNET_SHA 755; then
  sh $BASE/fix-app-network.sh --adblocker=auto >> $LOG 2>&1
  say "the app-facing network path was repaired"
else
  say "the app-facing network path: already in place (or refused)"
fi

# --- 8. the freeze -----------------------------------------------------
# The work is done: the system goes read-only again, so a power cut
# cannot damage the files this project wrote - the write never starts.
# The thaw at the top of this script is the way back.
if [ -x $FREEZE ]; then
  sh $FREEZE >> $LOG 2>&1
  say "freeze: $(tail -n 1 $BASE/alvidaa-freeze.log 2>&1)"
else
  say "freeze: NO FREEZE SCRIPT - the system stays writable"
fi

if [ $CHANGED -eq 0 ]; then
  say "=== deploy: nothing to do ==="
else
  say "=== deploy: repaired ==="
fi
