#!/bin/sh
# media-patch.sh - install or roll back the exFAT Media app patch.
#
# The patch is the hi-media bundle (apps/hi-media/js/app.js) with the
# exFAT device added to the device list and our own lister answering the
# file reads for it.  Everything else in the bundle is stock.
#
# Same shape as the native-home switch script for this model, because the
# same two traps apply:
#   - the Cobalt JS cache must be reset, or the engine keeps running the
#     bundle it compiled before (the cache lives in
#     /var/local/hisenseUI/cobalt_home/.cache/cobalt),
#   - the bundle may only be swapped while the UI engine (hisenseUI) is
#     down, and APM restarts it (isKeepAlive), with secure_exec as the
#     fallback.
#
# /var/local is mounted seclabel, so a direct shebang exec fails; run it
# through /bin/sh:
#   /bin/sh /var/local/alvidaa/media-exfat/media-patch.sh install
#
# MODES
#   status    print the bundle hash, the engine pid and the phase
#   install   stock -> patched (idempotent), reset the JS cache, restart
#   rollback  patched -> stock, reset the JS cache, restart
#
# Teardown: MODE=rollback puts the stock bundle back.  Nothing outside the
# writable operation-ui package and /var/local is touched.

PATH=/usr/local/bin:/usr/local/scripts:/bin:/usr/bin:/sbin:/usrbin:/opt/bin
export PATH
trap "" HUP

MODE="${1:-status}"
DIR=/var/local/alvidaa/media-exfat
APP=/APPS/pkgs/tv.vidaa.app.operationui/CHA/apps/hi-media/js/app.js
CACHE=/var/local/hisenseUI/cobalt_home/.cache/cobalt
BACKUP=$DIR/backup
CANDIDATE=$DIR/app.js.exfat
ENVF=$DIR/engine.env
LOG=$DIR/media-patch.log
DONE=$DIR/media-patch.done
STOCK_MD5=f1c3bce3a67183c0146b941f858e509b
CANDIDATE_MD5=$(/bin/cat "$DIR/app.js.exfat.md5" 2>/dev/null)

log() { printf '%s\n' "$*" >> "$LOG"; }
fail() { log "FAIL $*"; printf '%s\n' "FAIL $*" > "$DONE"; exit 1; }
md5of() { /bin/md5sum "$1" | /bin/sed 's/[^0-9a-f].*//'; }

live_engine() {
  out=""
  for d in /proc/[0-9]*; do
    p=${d#/proc/}
    [ -e "$d/exe" ] || continue
    /bin/ls -l "$d/exe" 2>/dev/null | /bin/grep -q "/opt/hisenseUI/bin/hisenseUI$" || continue
    st=$(/bin/grep '^State:' "$d/status" 2>/dev/null)
    case "$st" in *Z*) continue ;; esac
    out="$out $p"
  done
  set -- $out
  printf '%s\n' "$*"
}

stop_engine() {
  pids=$(live_engine)
  [ -n "$pids" ] || return 0
  /bin/kill -TERM $pids 2>/dev/null
  i=0
  while [ "$i" -lt 20 ]; do
    [ -z "$(live_engine)" ] && return 0
    /bin/sleep 1
    i=$((i + 1))
  done
  return 1
}

wait_engine() {
  limit=${1:-30}
  i=0
  while [ "$i" -lt "$limit" ]; do
    p=$(live_engine)
    if [ -n "$p" ]; then
      set -- $p
      printf '%s\n' "$1"
      return 0
    fi
    /bin/sleep 1
    i=$((i + 1))
  done
  return 1
}

if [ "$MODE" = status ]; then
  printf 'app.js md5 %s\n' "$(md5of "$APP")"
  printf 'stock md5  %s\n' "$STOCK_MD5"
  printf 'candidate   %s\n' "$CANDIDATE_MD5"
  printf 'engine pid %s\n' "$(live_engine)"
  printf 'phase      %s\n' "$(/bin/cat "$DIR/phase" 2>/dev/null || echo unknown)"
  exit 0
fi

/bin/rm -f "$DONE"
log "=== media-patch mode=$MODE ==="

case "$MODE" in
  install)
    [ -f "$CANDIDATE" ] || fail "no candidate bundle at $CANDIDATE"
    [ "$(md5of "$CANDIDATE")" = "$CANDIDATE_MD5" ] || fail "candidate hash mismatch"
    if [ "$(md5of "$APP")" != "$STOCK_MD5" ] && [ "$(md5of "$APP")" != "$CANDIDATE_MD5" ]; then
      # an older patch of ours is fine to replace; anything else is not ours
      # to touch.
      if ! /bin/grep -c "__alvidaaExfat" "$APP" > /dev/null 2>&1; then
        fail "the live bundle is neither the stock nor one of our patches"
      fi
      log "the live bundle is an older patch; replacing it"
    fi
    [ -f "$BACKUP/app.js.stock" ] || { /bin/mkdir -p "$BACKUP" && /bin/cp -p "$APP" "$BACKUP/app.js.stock"; }
    ;;
  rollback)
    [ -f "$BACKUP/app.js.stock" ] || fail "no stock backup at $BACKUP/app.js.stock"
    ;;
  *) fail "unknown mode: $MODE" ;;
esac

old=$(live_engine)
set -- $old
old=$1
if [ -n "$old" ] && [ -r "/proc/$old/environ" ]; then
  /bin/cat "/proc/$old/environ" > "$ENVF" || fail "cannot capture engine env"
  printf '\0' >> "$ENVF"
  log "captured env from pid=$old"
fi

stop_engine || fail "SIGTERM did not clear hisenseUI; refusing to launch a second engine"
log "engine stopped"

if [ "$MODE" = install ]; then
  tmp="$APP.alvidaa-tmp"
  /bin/cp "$CANDIDATE" "$tmp" || fail "cannot stage the patched bundle"
  /bin/chown 305:909 "$tmp" || fail "cannot set owner 305:909"
  /bin/chmod 0640 "$tmp" || fail "cannot set mode 0640"
  /bin/mv -f "$tmp" "$APP" || fail "cannot install the patched bundle"
  printf '%s\n' patched > "$DIR/phase"
  log "patched bundle installed"
else
  tmp="$APP.alvidaa-tmp"
  /bin/cp -p "$BACKUP/app.js.stock" "$tmp" || fail "cannot stage the stock bundle"
  /bin/chown 305:909 "$tmp" || fail "cannot set owner 305:909"
  /bin/chmod 0640 "$tmp" || fail "cannot set mode 0640"
  /bin/mv -f "$tmp" "$APP" || fail "cannot restore the stock bundle"
  printf '%s\n' restored > "$DIR/phase"
  log "stock bundle restored"
fi

# The Cobalt JS cache holds the compiled bundle; without this the engine
# keeps running the old code even though the file on disk changed.
for d in compiled_js uncompiled_js; do
  /bin/rm -rf "$CACHE/$d" || fail "cannot clear $d"
  /bin/mkdir "$CACHE/$d" || fail "cannot recreate $d"
  /bin/chown 311:311 "$CACHE/$d" || fail "cannot own $d"
  /bin/chmod 0751 "$CACHE/$d" || fail "cannot chmod $d"
  log "$d cleared; the engine recompiles it"
done

if [ -n "$(live_engine)" ]; then
  log "engine appeared during the swap; stopping it once more"
  stop_engine || fail "could not clear the engine that appeared during the swap"
fi

new=$(wait_engine 5)
if [ -z "$new" ]; then
  log "APM did not restore the engine; launching through secure_exec"
  (
    cd /opt/hisenseUI || exit 1
    while IFS= read -r -d '' item; do
      case "$item" in *=*) export "$item" ;; esac
    done < "$ENVF"
    trap "" HUP
    exec /usr/local/bin/secure_exec hisenseUI /opt/hisenseUI/startgui.sh \
      >/dev/null 2>&1 </dev/null
  ) >/dev/null 2>&1 </dev/null &
  new=$(wait_engine) || fail "engine did not start"
fi

printf '%s\n' -1000 > "/proc/$new/oom_score_adj" 2>/dev/null || true
log "OK mode=$MODE old=$old new=$new"
log "app.js md5 now $(md5of "$APP")"
printf '%s\n' "OK mode=$MODE new=$new" > "$DONE"
