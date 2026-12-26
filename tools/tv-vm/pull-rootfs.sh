#!/usr/bin/env bash
# Tier 1 — Pull a strictly read-only rootfs snapshot from a rooted VIDAA TV.
#
# Supports:
#   --transport ssh  (default; uses OpenSSH / dropbear key-only lane)
#   --transport su   (SSH-free vidaa-su daemon lane for 55M650ME-class TVs)
#
# Safety boundaries:
#   - Strictly read-only on the TV (zero writes, zero temporary files on TV).
#   - Enforces tools/launcher-host/never-touch.json and hard-denies triggers,
#     /OAD, /var/local/oem, raw /dev/mmcblk*, backups, and private keys.
#   - Extracts strictly into firmware/tv-rootfs/<model>/ (gitignored) with
#     no device nodes and no ownership changes.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

TRANSPORT="ssh"
TV_HOST="${TV_HOST:-}"
SSH_PORT=""
SSH_USER="root"
SSH_KEY="${REPO_ROOT}/server/keys/tv_root_ed25519"
SU_BIN="${VIDAA_SU_BIN:-vidaa-su}"
MODEL=""
FIRMWARE_OVERRIDE=""
DEST=""
DRY_RUN=0
EXTRA_PATHS=()

DEFAULT_PATHS=(
  "/lib"
  "/usr/lib"
  "/basic/lib"
  "/mslib"
  "/bin"
  "/sbin"
  "/etc"
  "/APPS/channelA/operation-ui"
  "/APPS/pkgs/tv.vidaa.app.operationui"
  "/APPS/pkgs/tv.vidaa.jsservice.*"
  "/usr/local/etc/apm"
)

usage() {
  cat <<'EOF'
Usage: pull-rootfs.sh --host <ip> --model <name> [options]

Options:
  --host <ip>            TV LAN IP (or set TV_HOST)
  --model <name>         Model identifier (e.g. 50A51HUV, 70A6K, 55M650ME, 100U7SAU)
  --transport ssh|su     Root transport (default: ssh)
  --port <port>          SSH port (default: 2222)
  --user <user>          SSH user (default: root)
  --ssh-key <path>       SSH private key path (default: server/keys/tv_root_ed25519)
  --su-bin <path>        vidaa-su client binary (default: vidaa-su)
  --firmware <ver>       Optional firmware string override
  --dest <dir>           Output rootfs dir (default: firmware/tv-rootfs/<model>)
  --extra-path <path>    Additional read-only TV path to pull (repeatable; checked against never-touch.json)
  --dry-run              Validate never-touch rules and print the read-only pull plan without connecting
  -h, --help             Show this help
EOF
}

while [ "$#" -gt 0 ]; do
  case "$1" in
    --host) TV_HOST="$2"; shift 2 ;;
    --model) MODEL="$2"; shift 2 ;;
    --transport) TRANSPORT="$2"; shift 2 ;;
    --port) SSH_PORT="$2"; shift 2 ;;
    --user) SSH_USER="$2"; shift 2 ;;
    --ssh-key) SSH_KEY="$2"; shift 2 ;;
    --su-bin) SU_BIN="$2"; shift 2 ;;
    --firmware) FIRMWARE_OVERRIDE="$2"; shift 2 ;;
    --dest) DEST="$2"; shift 2 ;;
    --extra-path) EXTRA_PATHS+=("$2"); shift 2 ;;
    --dry-run) DRY_RUN=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "ERROR: unknown argument: $1" >&2; usage >&2; exit 2 ;;
  esac
done

if [ -z "$MODEL" ]; then
  echo "ERROR: --model is required" >&2
  exit 2
fi
if [ -z "$TV_HOST" ]; then
  echo "ERROR: --host <ip> (or TV_HOST) is required" >&2
  exit 2
fi
if [ "$TRANSPORT" != "ssh" ] && [ "$TRANSPORT" != "su" ]; then
  echo "ERROR: --transport must be 'ssh' or 'su', got '$TRANSPORT'" >&2
  exit 2
fi

if [ -z "$SSH_PORT" ]; then
  SSH_PORT="2222"
fi
if [ -z "$DEST" ]; then
  DEST="${REPO_ROOT}/firmware/tv-rootfs/${MODEL}"
fi

PULL_PATHS=("${DEFAULT_PATHS[@]}")
if [ "${#EXTRA_PATHS[@]}" -gt 0 ]; then
  PULL_PATHS+=("${EXTRA_PATHS[@]}")
fi

# Enforce tools/launcher-host/never-touch.json and read-only safety boundary on every path.
python3 - "$SCRIPT_DIR" "${PULL_PATHS[@]}" <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
from tv_profiles import check_readonly_pull_path, load_never_touch_rules

rules = load_never_touch_rules()
failed = []
for p in sys.argv[2:]:
    res = check_readonly_pull_path(p, rules)
    if not res["ok"]:
        failed.append(f"REFUSED {p}: {res.get('reason', 'blocked')}")

if failed:
    for msg in failed:
        print(msg, file=sys.stderr)
    sys.exit(1)
PY

# Assemble read-only remote command (writes nothing to the TV).
REMOTE_TAR_EXPR='existing=""; for p in'
for p in "${PULL_PATHS[@]}"; do
  REMOTE_TAR_EXPR+=" $p"
done
REMOTE_TAR_EXPR+='; do [ -e "$p" ] && existing="$existing $p"; done; tar cf - $existing 2>/dev/null'

REMOTE_PROBE_CMD='printf "ARCH=%s\nKERNEL=%s\n" "$(uname -m 2>/dev/null || echo unknown)" "$(uname -r 2>/dev/null || echo unknown)"; '
REMOTE_PROBE_CMD+='BB=""; for b in /bin/busybox /usr/local/bin/busybox /sbin/busybox; do [ -x "$b" ] && BB="$b" && break; done; '
REMOTE_PROBE_CMD+='printf "BUSYBOX=%s\n" "${BB:-none}"; '
REMOTE_PROBE_CMD+='if [ -n "$BB" ]; then echo "---APPLETS---"; "$BB" --list 2>/dev/null || true; fi'

if [ "$DRY_RUN" -eq 1 ]; then
  echo "DRY-RUN: read-only rootfs pull plan validated against never-touch.json"
  echo "  Model:     $MODEL"
  echo "  Host:      $TV_HOST"
  echo "  Transport: $TRANSPORT"
  if [ "$TRANSPORT" = "ssh" ]; then
    echo "  SSH:       ssh -p $SSH_PORT -i $SSH_KEY ${SSH_USER}@${TV_HOST} (read-only tar stream)"
  else
    echo "  vidaa-su:  $SU_BIN --host $TV_HOST exec ... (read-only command lane)"
  fi
  echo "  Dest:      $DEST"
  echo "  Paths:"
  for p in "${PULL_PATHS[@]}"; do
    echo "    - $p"
  done
  exit 0
fi

mkdir -p "$DEST"

run_remote_ro() {
  local cmd="$1"
  if [ "$TRANSPORT" = "ssh" ]; then
    local ssh_args=(-p "$SSH_PORT" -o BatchMode=yes -o StrictHostKeyChecking=accept-new -o ConnectTimeout=10)
    if [ -f "$SSH_KEY" ]; then
      ssh_args+=(-i "$SSH_KEY")
    fi
    ssh "${ssh_args[@]}" "${SSH_USER}@${TV_HOST}" "export PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin; $cmd"
  else
    if ! command -v "$SU_BIN" >/dev/null 2>&1; then
      echo "ERROR: vidaa-su binary not found: $SU_BIN (build tools/vidaa-su first)" >&2
      exit 1
    fi
    "$SU_BIN" --host "$TV_HOST" exec "$cmd"
  fi
}

echo "[pull-rootfs] Probing read-only TV metadata via $TRANSPORT ($TV_HOST)..."
PROBE_OUT="$(run_remote_ro "$REMOTE_PROBE_CMD")"

echo "[pull-rootfs] Streaming read-only rootfs snapshot to $DEST ..."
# Never create device nodes or preserve root uid/gid locally.
run_remote_ro "$REMOTE_TAR_EXPR" | tar xf - -C "$DEST" --no-same-owner --no-same-permissions --exclude='dev/*' 2>/dev/null || true

# Scan pulled libstdc++.so.6 and libc.so.6 for ABI ceilings and write manifest.json
python3 - "$SCRIPT_DIR" "$DEST" "$MODEL" "$TRANSPORT" "$FIRMWARE_OVERRIDE" "$PROBE_OUT" "${PULL_PATHS[@]}" <<'PY'
import datetime as dt
import json
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, sys.argv[1])
from tv_profiles import missing_recommended_applets

dest = Path(sys.argv[2])
model = sys.argv[3]
transport = sys.argv[4]
fw_override = sys.argv[5]
probe_out = sys.argv[6]
paths_pulled = sys.argv[7:]

arch = "unknown"
kernel = "unknown"
bb_path = "none"
applets = []
in_applets = False
for line in probe_out.splitlines():
    if line == "---APPLETS---":
        in_applets = True
        continue
    if in_applets:
        tok = line.strip()
        if tok:
            applets.append(tok)
    elif line.startswith("ARCH="):
        arch = line.split("=", 1)[1].strip()
    elif line.startswith("KERNEL="):
        kernel = line.split("=", 1)[1].strip()
    elif line.startswith("BUSYBOX="):
        bb_path = line.split("=", 1)[1].strip()

def scan_abi(patterns, regex):
    versions = []
    for pat in patterns:
        for f in dest.glob(pat):
            if not f.is_file():
                continue
            try:
                blob = f.read_bytes()
            except OSError:
                continue
            for m in re.findall(regex, blob):
                versions.append(m.decode("ascii"))
    if not versions:
        return "unknown"
    def key(v):
        nums = re.findall(r"\d+", v)
        return tuple(int(n) for n in nums)
    return sorted(set(versions), key=key)[-1]

glibcxx = scan_abi(
    ["lib/libstdc++.so*", "usr/lib/libstdc++.so*", "basic/lib/libstdc++.so*", "mslib/libstdc++.so*"],
    rb"GLIBCXX_3\.4\.\d+",
)
glibc = scan_abi(
    ["lib/libc.so*", "lib/libc-*.so", "usr/lib/libc.so*"],
    rb"GLIBC_2\.\d+(?:\.\d+)?",
)

applets = sorted(set(applets))
manifest = {
    "schema": 1,
    "source": "tv-pull",
    "pulledAt": dt.datetime.now(dt.timezone.utc).isoformat().replace("+00:00", "Z"),
    "transport": transport,
    "model": model,
    "firmware": fw_override or "unknown",
    "arch": arch,
    "kernelVersion": kernel,
    "libstdcxxAbiCeiling": glibcxx,
    "glibcCeiling": glibc,
    "busyboxPath": bb_path,
    "busyboxApplets": applets,
    "missingRecommendedApplets": missing_recommended_applets(applets),
    "pathsPulled": paths_pulled,
    "readOnly": True,
}
(dest / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
print(f"[pull-rootfs] Wrote {dest / 'manifest.json'} (ABI: {glibcxx} / {glibc}, applets: {len(applets)})")
PY
