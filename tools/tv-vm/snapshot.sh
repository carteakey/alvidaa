#!/usr/bin/env bash
# Tier 3 — QEMU qcow2 snapshot helper (savevm / loadvm / list / delete)
# for <3s clean rollback between end-to-end installer, adblocker, and FUSE runs.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

DRY_RUN=0
ACTION=""
VM_DIR=""
SNAP_NAME=""

usage() {
  cat <<'EOF'
Usage: snapshot.sh <save|load|list|delete> <vm-dir> [snapshot-name] [--dry-run]

Subcommands:
  save   <vm-dir> <name>    Save VM snapshot (live monitor savevm or offline qemu-img snapshot -c)
  load   <vm-dir> <name>    Restore VM snapshot (live monitor loadvm or offline qemu-img snapshot -a)
  list   <vm-dir>           List available snapshots
  delete <vm-dir> <name>    Delete a snapshot

Options:
  --dry-run, --print-cmd    Print the command that would be executed without running qemu-img/monitor
  -h, --help                Show this help
EOF
}

ARGS=()
while [ "$#" -gt 0 ]; do
  case "$1" in
    --dry-run|--print-cmd) DRY_RUN=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) ARGS+=("$1"); shift ;;
  esac
done

ACTION="${ARGS[0]:-}"
VM_DIR="${ARGS[1]:-}"
SNAP_NAME="${ARGS[2]:-}"

if [ -z "$ACTION" ] || [ -z "$VM_DIR" ]; then
  echo "ERROR: action and vm-dir are required" >&2
  usage >&2
  exit 2
fi

case "$ACTION" in
  save|load|delete)
    if [ -z "$SNAP_NAME" ]; then
      echo "ERROR: snapshot name is required for '$ACTION'" >&2
      exit 2
    fi
    if ! [[ "$SNAP_NAME" =~ ^[A-Za-z0-9._-]+$ ]]; then
      echo "ERROR: invalid snapshot name: $SNAP_NAME (use [A-Za-z0-9._-])" >&2
      exit 2
    fi
    ;;
  list) ;;
  *)
    echo "ERROR: unknown action: $ACTION (expected save|load|list|delete)" >&2
    exit 2
    ;;
esac

if [ -d "$VM_DIR" ]; then
  VM_ABS="$(cd "$VM_DIR" && pwd)"
elif [ -d "${REPO_ROOT}/firmware/tv-vm/${VM_DIR}" ]; then
  VM_ABS="$(cd "${REPO_ROOT}/firmware/tv-vm/${VM_DIR}" && pwd)"
elif [ "$DRY_RUN" -eq 1 ]; then
  VM_ABS="$VM_DIR"
else
  echo "ERROR: VM directory not found: $VM_DIR" >&2
  exit 1
fi

OVERLAY_IMG="${VM_ABS}/overlay.qcow2"
MONITOR_SOCK="${VM_ABS}/monitor.sock"

send_monitor() {
  local mon_cmd="$1"
  if [ "$DRY_RUN" -eq 1 ]; then
    printf 'monitor(%s): %s\n' "$MONITOR_SOCK" "$mon_cmd"
    return 0
  fi
  python3 - "$MONITOR_SOCK" "$mon_cmd" <<'PY'
import socket, sys, time
sock_path, cmd = sys.argv[1], sys.argv[2]
with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
    s.settimeout(5.0)
    s.connect(sock_path)
    s.sendall((cmd + "\n").encode("utf-8"))
    time.sleep(0.2)
    try:
        out = s.recv(65536).decode("utf-8", errors="replace")
        if out:
            print(out.strip())
    except socket.timeout:
        pass
PY
}

if [ -S "$MONITOR_SOCK" ]; then
  case "$ACTION" in
    save) send_monitor "savevm ${SNAP_NAME}" ;;
    load) send_monitor "loadvm ${SNAP_NAME}" ;;
    list) send_monitor "info snapshots" ;;
    delete) send_monitor "delvm ${SNAP_NAME}" ;;
  esac
  exit 0
fi

case "$ACTION" in
  save)   IMG_CMD=(qemu-img snapshot -c "$SNAP_NAME" "$OVERLAY_IMG") ;;
  load)   IMG_CMD=(qemu-img snapshot -a "$SNAP_NAME" "$OVERLAY_IMG") ;;
  list)   IMG_CMD=(qemu-img snapshot -l "$OVERLAY_IMG") ;;
  delete) IMG_CMD=(qemu-img snapshot -d "$SNAP_NAME" "$OVERLAY_IMG") ;;
esac

if [ "$DRY_RUN" -eq 1 ]; then
  printf '%q ' "${IMG_CMD[@]}"
  printf '\n'
  exit 0
fi

if ! command -v qemu-img >/dev/null 2>&1; then
  echo "ERROR: qemu-img not found (and no live monitor socket at $MONITOR_SOCK)" >&2
  exit 1
fi
if [ ! -f "$OVERLAY_IMG" ]; then
  echo "ERROR: overlay image not found: $OVERLAY_IMG" >&2
  exit 1
fi

exec "${IMG_CMD[@]}"
