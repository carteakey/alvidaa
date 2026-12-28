#!/bin/sh
# Standalone boot entrypoint for the DirectFB native launcher (Group 3).
# Runs in the background at boot; never blocks stock boot or Dropbear SSH.
# Any missing precondition, kill-switch, or per-boot fallback marker leaves
# stock hisenseUI running untouched.

set -u

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" 2>/dev/null && pwd)
ROOT=${ALVIDAA_DIRECTFB_ROOT:-${SCRIPT_DIR:-/APPS/alvidaa/directfb}}
PROC=${ALVIDAA_PROC_ROOT:-/proc}
MAX_WAIT=${ALVIDAA_BOOT_WAIT_SEC:-90}
MIN_UPTIME=${ALVIDAA_MIN_UPTIME_SEC:-10}
LOG_FILE=${ALVIDAA_LOG_FILE:-/dev/shm/alvidaa-directfb-supervisor.log}

SUPERVISOR="$ROOT/bin/alvidaa-supervisor"
UI_BIN="$ROOT/bin/alvidaa-ui"
ASSETS_DIR="$ROOT/assets"
STATE_DIR="$ROOT/state"
RUNTIME_DIR="$ROOT/runtime"
PROFILE_FILE="$ROOT/model-profile.json"
ENABLED_FLAG="$ROOT/enabled"
DISABLED_FLAG="$ROOT/disabled"
PID_FILE="$RUNTIME_DIR/supervisor.pid"

# Instant opt-in / kill-switch check before waiting or touching anything.
[ -f "$ENABLED_FLAG" ] || exit 0
[ ! -e "$DISABLED_FLAG" ] || exit 0

# Verify staged binaries and directories exist.
[ -x "$SUPERVISOR" ] || exit 0
[ -x "$UI_BIN" ] || exit 0
[ -d "$ASSETS_DIR" ] || exit 0
[ -d "$STATE_DIR" ] || exit 0

mkdir -p "$RUNTIME_DIR" 2>/dev/null || exit 0
chmod 711 "$RUNTIME_DIR" 2>/dev/null || true

read_link() {
    if command -v readlink >/dev/null 2>&1; then
        readlink "$1" 2>/dev/null || true
        return
    fi
    line=$(ls -ld "$1" 2>/dev/null || true)
    case "$line" in
        *' -> '*) printf '%s\n' "${line#* -> }" ;;
    esac
}

HAVE_EF=0
[ "$PROC/$$/exe" -ef "$PROC/$$/exe" ] 2>/dev/null && HAVE_EF=1

# Prefer shell builtin -ef (zero forks, works across bind/symlink mounts like
# MTK9655 where /opt and /usr/local/bin symlink into /mnt/tvroot); fall back to
# read_link only when -ef is unavailable or PROC is a synthetic test directory.
has_exe() {
    target=$1
    if [ "$HAVE_EF" = "1" ]; then
        for p in "$PROC"/[0-9]*; do
            [ -L "$p/exe" ] || continue
            [ "$p/exe" -ef "$target" ] 2>/dev/null && return 0
        done
        return 1
    fi
    for p in "$PROC"/[0-9]*; do
        [ -L "$p/exe" ] || continue
        link=$(read_link "$p/exe")
        [ "$link" = "$target" ] && return 0
    done
    return 1
}

boot_uptime_ok() {
    [ "$MIN_UPTIME" -le 0 ] && return 0
    [ -r "$PROC/uptime" ] || return 1
    IFS=' ' read -r up _rest < "$PROC/uptime" || return 1
    secs=${up%%.*}
    case "$secs" in ''|*[!0-9]*) return 1 ;; esac
    [ "$secs" -ge "$MIN_UPTIME" ]
}

baseline_ready() {
    boot_uptime_ok || return 1
    if [ "${ALVIDAA_BOOT_SKIP_BASELINE:-0}" = "1" ]; then
        return 0
    fi
    has_exe "/usr/local/bin/systemserver" || return 1
    has_exe "/usr/local/bin/tvmain" || return 1
    has_exe "/basic/app_man" || return 1
    has_exe "/opt/hisenseUI/bin/hisenseUI" || \
        has_exe "/opt/hisenseUI/bin/SystemUI" || return 1
    return 0
}

ready=0
elapsed=0
while [ "$elapsed" -lt "$MAX_WAIT" ]; do
    [ -f "$ENABLED_FLAG" ] && [ ! -e "$DISABLED_FLAG" ] || exit 0
    if baseline_ready; then
        ready=1
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

[ "$ready" = "1" ] || exit 0
[ -f "$ENABLED_FLAG" ] && [ ! -e "$DISABLED_FLAG" ] || exit 0

# SELinux on MTK9655 denies /dev/shm to us: log beside the runtime state instead
# (persistent there, so keep one rotated copy).
if ! ( : >>"$LOG_FILE" ) 2>/dev/null; then
    LOG_FILE="$RUNTIME_DIR/supervisor.log"
    if [ -f "$LOG_FILE" ] && [ "$(wc -c <"$LOG_FILE" 2>/dev/null || echo 0)" -gt 262144 ]; then
        mv -f "$LOG_FILE" "$LOG_FILE.1" 2>/dev/null || true
    fi
fi

# On firmware with rescueOTA, checkEmergentOTA.sh expects /tmp/tvstatuschecker.txt
# once a UI renders. If Lane 4 takes over before stock hisenseUI creates it, touch
# it only after Lane 4 confirms first-frame so rescueOTA stays armed on failure.
if [ -x /usr/local/bin/rescueOTA/rescueOTA ] && [ ! -e /tmp/tvstatuschecker.txt ]; then
    has_first_frame() {
        [ -r "$LOG_FILE" ] || return 1
        while IFS= read -r line; do
            case "$line" in
                *'"stage":"first-frame"'*) return 0 ;;
            esac
        done < "$LOG_FILE"
        return 1
    }
    (
        i=0
        while [ "$i" -lt 45 ]; do
            [ -e /tmp/tvstatuschecker.txt ] && exit 0
            if has_first_frame; then
                if [ ! -e /tmp/tvstatuschecker.txt ]; then
                    : > /tmp/tvstatuschecker.txt 2>/dev/null && \
                        chown 311:311 /tmp/tvstatuschecker.txt 2>/dev/null && \
                        chmod 640 /tmp/tvstatuschecker.txt 2>/dev/null
                fi
                exit 0
            fi
            sleep 1
            i=$((i + 1))
        done
    ) </dev/null >/dev/null 2>&1 &
fi

# Optional Moonlight tile on models with the installed BusyBox service bundle.
# runsv holds its own singleton lock and restarts the unprivileged HTTP service.
# A missing or failed Moonlight installation must not delay the launcher.
MOONLIGHT_SERVICE=/APPS/tiles/moonlight/service
MOONLIGHT_BUSYBOX=/var/local/tvtools/busybox
if [ "$ROOT" = /APPS/alvidaa/directfb ] && [ -x "$MOONLIGHT_BUSYBOX" ] && \
   [ -x "$MOONLIGHT_SERVICE/run" ] && [ -x /APPS/tiles/moonlight/moon-service ]; then
    if ! "$MOONLIGHT_BUSYBOX" sv status "$MOONLIGHT_SERVICE" >/dev/null 2>&1; then
        "$MOONLIGHT_BUSYBOX" chpst -u 19001:19001 "$MOONLIGHT_BUSYBOX" env -i \
            PATH=/usr/local/bin:/usr/bin:/bin \
            LD_LIBRARY_PATH=/usr/local/lib:/vendor/lib:/lib:/usr/lib \
            LD_BIND_NOW=1 LC_ALL=C "$MOONLIGHT_BUSYBOX" runsv "$MOONLIGHT_SERVICE" \
            </dev/null >/dev/null 2>&1 &
    fi
fi

# Supervisor itself enforces the per-boot fallback marker, startup first-frame
# timeout, independent watchdog restore, and stock UI fallback.
set -- --run \
    --ui "$UI_BIN" \
    --assets "$ASSETS_DIR" \
    --state "$STATE_DIR" \
    --boot-state "$RUNTIME_DIR" \
    --stop-file "$DISABLED_FLAG" \
    --pid-file "$PID_FILE"
if [ -f "$PROFILE_FILE" ]; then
    set -- "$@" --profile "$PROFILE_FILE"
fi
exec "$SUPERVISOR" "$@" >>"$LOG_FILE" 2>&1
