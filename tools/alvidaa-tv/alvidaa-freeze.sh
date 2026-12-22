#!/bin/sh
# alvidaa freeze - make the system's own files read-only once the
# changes are in.
#
#   alvidaa-freeze.sh             freeze (the default)
#   MODE=thaw alvidaa-freeze.sh   make it writable again
#
# Why this exists: the files this project writes live on partitions that a
# power cut can damage.  A read-only file and an immutable file cannot be
# damaged by a half-finished write - the write never starts.  The thaw is
# the way back: the deploy runs it before it writes a new build, and a
# stuck system needs it by hand.
#
# What it freezes:
#   1. the adblocker's system directory - the binaries, the curated
#      policy, the allowlist and the default list.  Read-only (the write
#      bit is gone) and immutable (chattr +i), so not even root can
#      change them by accident.
#   2. the scripts the deploy writes: the hardening loop, the adblocker's
#      service launcher and the app-network repair.
#   3. the copies the hardening loop leaves behind and the native Home's
#      state - ours, never written at runtime, and a power cut can
#      damage any of them.
#
# What it does NOT freeze: /cache.  The apps write there - the browser's
# cache files, the DRM store, the Netflix environment - so it has to stay
# writable, and its mode has to let a standard app user write in it
# without root.  The freeze asserts that instead of freezing it: the
# mount stays rw and the directory is 1777 (world-writable, sticky).
#
# What stays writable, and why:
#   /var/local        the three daemons write their logs and pidfiles there,
#                     and the DHCP client writes the resolver and its own
#                     state file there - the resolver must stay writable:
#                     it is 0644 so the apps can read it, and the boot
#                     repair puts the mode back after the client writes
#   /data             the adblocker's merged list - the data partition, by
#                     design: it is the one list that changes
#   /cache            the apps write there (the browser's cache files, the
#                     DRM store, the Netflix environment)
#   /APPS             the hardening loop restores the domain map there
#   /certificate      the QDA service writes its keys there
#   /var/tvservice    the UI's own database
#   /OAD              never touch: the OTA staging area
#
# Two of the project's own files are NOT protected, and the reason is the
# whole point of the freeze - it must not close the way back:
#   /var/local/otaTest.sh         the boot hook.  The write lane installs
#                                 it as the Phoenix user (not root), and
#                                 an immutable file cannot be replaced by
#                                 a non-root writer at all.  That lane is
#                                 the way to fix a hook damaged by a power
#                                 cut, so the hook has to stay writable.
#   /var/local/alvidaa-deploy.sh  the deploy script.  The host pushes it
#                                 over the reverse channel, and root
#                                 cannot write an immutable file either
#                                 (verified on the TV), so a frozen deploy
#                                 could never be updated again.
# The deploy script is pushed atomically (a temp file and a rename), so a
# power cut cannot leave it half-written.  The hook cannot be: the Phoenix
# service writes it in place, as a non-root user - which is exactly why it
# has to stay writable, so it can be replaced afterwards.
umask 022
MODE=${MODE:-freeze}
BASE=/var/local
ADBDIR=$BASE/vidaa-adblocker
LOG=$BASE/alvidaa-freeze.log
CACHE=/cache

say() {
  echo "$*" >> $LOG 2>/dev/null
}

# The cache: writable, and writable by a standard app user.  The mount
# stays rw and the directory is 1777, so an app can create and remove its
# own files there without root.
cache_writable() {
  [ -d $CACHE ] || return 0
  if grep -q " $CACHE " /proc/mounts 2>/dev/null; then
    mount -o remount,rw "$CACHE" 2>/dev/null || say "COULD NOT REMOUNT $CACHE rw"
  fi
  chmod 1777 "$CACHE" 2>/dev/null || say "COULD NOT CHMOD $CACHE"
  say "the cache is writable for the app users: $(ls -ld $CACHE 2>&1)"
}

# The files that are protected: the adblocker's system directory and the
# scripts the deploy writes.  The boot hook and the deploy script are
# deliberately NOT here - see the header for why.
protected() {
  echo "$ADBDIR"
  echo "$BASE/alvidaa-hardening.sh"
  echo "$BASE/vidaa-adblocker-service.sh"
  echo "$BASE/fix-app-network.sh"
}

# The files inside the adblocker's directory that the freeze makes
# read-only.  The write bit is what goes; the rest of the mode stays, so
# the thaw puts it back exactly.
adblocker_files() {
  for f in vidaa-adblocker vidaa-adblocker-update ca-bundle.crt \
           policy.txt allowlist.txt default-blocklist.txt; do
    echo "$ADBDIR/$f"
  done
}

# Ours, never written at runtime: the copies the hardening loop leaves
# behind and the native Home's state.
extra_files() {
  for f in "$BASE"/alvidaa-hardening.sh.*; do
    [ -f "$f" ] && echo "$f"
  done
  for f in "$BASE/alvidaa/native-home/switch-home.sh" \
           "$BASE/alvidaa/native-home/candidate.md5" \
           "$BASE/alvidaa/native-home/phase"; do
    [ -f "$f" ] && echo "$f"
  done
  for f in "$BASE/alvidaa/native-home/"*.js; do
    [ -f "$f" ] && echo "$f"
  done
  for f in "$BASE/alvidaa/native-home/backup/"*; do
    [ -f "$f" ] && echo "$f"
  done
  for f in "$BASE/alvidaa/native-home/engine.env"; do
    [ -f "$f" ] && echo "$f"
  done
}

case "$MODE" in
  thaw)
    say "=== thaw $(date) ==="
    # The immutable flag comes off first: with it on, the directory
    # cannot be written to at all, and the chmod below would fail.
    for d in $(protected); do
      [ -e "$d" ] || continue
      chattr -i "$d" 2>/dev/null
    done
    for f in $(adblocker_files); do
      [ -e "$f" ] || continue
      chattr -i "$f" 2>/dev/null
      chmod u+w "$f" 2>/dev/null
    done
    for f in $(extra_files); do
      [ -e "$f" ] || continue
      chattr -i "$f" 2>/dev/null
      chmod u+w "$f" 2>/dev/null
    done
    for d in $(protected); do
      [ -e "$d" ] || continue
      chmod u+w "$d" 2>/dev/null
    done
    cache_writable
    sync
    say "the system is writable again"
    ;;
  *)
    say "=== freeze $(date) ==="
    # Everything is flushed first: a read-only file with writes still in
    # the journal would lose them, and the power cut we are protecting
    # against is exactly what would lose them.
    sync
    for f in $(adblocker_files); do
      [ -e "$f" ] || continue
      chmod a-w "$f" 2>/dev/null
      chattr +i "$f" 2>/dev/null || say "the immutable flag did not take on $f"
    done
    for f in $BASE/alvidaa-hardening.sh $BASE/vidaa-adblocker-service.sh \
             $BASE/fix-app-network.sh; do
      [ -e "$f" ] || continue
      chmod a-w "$f" 2>/dev/null
      chattr +i "$f" 2>/dev/null || say "the immutable flag did not take on $f"
    done
    for f in $(extra_files); do
      [ -e "$f" ] || continue
      chmod a-w "$f" 2>/dev/null
      chattr +i "$f" 2>/dev/null || say "the immutable flag did not take on $f"
    done
    # The directory last: while it is immutable nothing can be created
    # or removed inside it.
    [ -d "$ADBDIR" ] && chmod a-w "$ADBDIR" 2>/dev/null
    [ -d "$ADBDIR" ] && chattr +i "$ADBDIR" 2>/dev/null
    cache_writable
    sync
    say "the system is read-only"
    ;;
esac
exit 0
