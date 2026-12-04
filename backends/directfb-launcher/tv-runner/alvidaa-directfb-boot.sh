#!/bin/sh
# Standalone boot entrypoint for the DirectFB native launcher (Group 3).
# Runs in the background at boot; never blocks stock boot or Dropbear SSH.
# Any missing precondition, kill-switch, or per-boot fallback marker leaves
# stock hisenseUI running untouched.

set -u

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" 2>/dev/null && pwd)
ROOT=${ALVIDAA_DIRECTFB_ROOT:-${SCRIPT_DIR:-/var/local/alvidaa/directfb}}
PROC=${ALVIDAA_PROC_ROOT:-/proc}
MAX_WAIT=${ALVIDAA_BOOT_WAIT_SEC:-90}
MIN_UPTIME=${ALVIDAA_MIN_UPTIME_SEC:-15}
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

# The kernel reports the real path; on MTK9655 /opt and /usr/local/bin are
# symlinks into /mnt/tvroot. -ef compares device and inode (BusyBox test has it);
# where it is missing the string comparison still covers the plain case.
has_exe() {
    target=$1
    for p in "$PROC"/[0-9]*; do
        [ -L "$p/exe" ] || continue
        link=$(read_link "$p/exe")
        if [ "$link" = "$target" ] || [ "$p/exe" -ef "$target" ] 2>/dev/null; then
            return 0
        fi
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

elapsed=0
while [ "$elapsed" -lt "$MAX_WAIT" ]; do
    [ -f "$ENABLED_FLAG" ] && [ ! -e "$DISABLED_FLAG" ] || exit 0
    if baseline_ready; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

[ -f "$ENABLED_FLAG" ] && [ ! -e "$DISABLED_FLAG" ] || exit 0
baseline_ready || exit 0

# SELinux on MTK9655 denies /dev/shm to us: log beside the runtime state instead
# (persistent there, so keep one rotated copy).
if ! ( : >>"$LOG_FILE" ) 2>/dev/null; then
    LOG_FILE="$RUNTIME_DIR/supervisor.log"
    if [ -f "$LOG_FILE" ] && [ "$(wc -c <"$LOG_FILE" 2>/dev/null || echo 0)" -gt 262144 ]; then
        mv -f "$LOG_FILE" "$LOG_FILE.1" 2>/dev/null || true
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
