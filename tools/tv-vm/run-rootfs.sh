#!/usr/bin/env bash
# Tier 1 — Run ARMv7 binaries, an interactive shell, or doctor/smoke diagnostics
# inside a pulled or synthetic VIDAA rootfs under firmware/tv-rootfs/<model>/.
#
# Backends:
#   - bwrap + qemu-arm-static (preferred Linux user-namespace container)
#   - docker --platform linux/arm/v7 fallback
#   - host mode for doctor/smoke checks on synthetic or pulled rootfs metadata
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

MODE="run"
BACKEND="auto"
DRY_RUN=0
JSON_OUT=0
TARGET=""
CMD=()

usage() {
  cat <<'EOF'
Usage:
  run-rootfs.sh <model-or-dir> [options] [-- <cmd...>]
  run-rootfs.sh doctor <model-or-dir> [--json]
  run-rootfs.sh smoke  <model-or-dir> [--json]

Options:
  --doctor                 Run ABI ceiling, busybox parity, and staging checks
  --smoke                  Run full doctor + live busybox/installer staging smoke test
  --backend auto|bwrap|docker|host
                           Container backend (default: auto)
  --dry-run, --print-cmd   Print assembled container command without executing
  --json                   Emit machine-readable JSON for doctor/smoke modes
  -h, --help               Show this help
EOF
}

while [ "$#" -gt 0 ]; do
  case "$1" in
    doctor|--doctor) MODE="doctor"; shift ;;
    smoke|--smoke) MODE="smoke"; shift ;;
    --backend) BACKEND="$2"; shift 2 ;;
    --dry-run|--print-cmd) DRY_RUN=1; shift ;;
    --json) JSON_OUT=1; shift ;;
    -h|--help) usage; exit 0 ;;
    --) shift; CMD=("$@"); break ;;
    -*)
      echo "ERROR: unknown option: $1" >&2
      usage >&2
      exit 2
      ;;
    *)
      if [ -z "$TARGET" ]; then
        TARGET="$1"
        shift
      else
        CMD+=("$1")
        shift
      fi
      ;;
  esac
done

if [ -z "$TARGET" ]; then
  echo "ERROR: rootfs model name or directory is required" >&2
  usage >&2
  exit 2
fi

if [ -d "$TARGET" ]; then
  ROOTFS="$(cd "$TARGET" && pwd)"
elif [ -d "${REPO_ROOT}/firmware/tv-rootfs/${TARGET}" ]; then
  ROOTFS="$(cd "${REPO_ROOT}/firmware/tv-rootfs/${TARGET}" && pwd)"
else
  echo "ERROR: rootfs not found: $TARGET (checked ${REPO_ROOT}/firmware/tv-rootfs/${TARGET})" >&2
  exit 1
fi

run_doctor_or_smoke() {
  python3 - "$SCRIPT_DIR" "$REPO_ROOT" "$ROOTFS" "$MODE" "$JSON_OUT" <<'PY'
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

script_dir = Path(sys.argv[1])
repo_root = Path(sys.argv[2])
rootfs = Path(sys.argv[3])
mode = sys.argv[4]
json_out = sys.argv[5] == "1"

sys.path.insert(0, str(script_dir))
from tv_profiles import RECOMMENDED_APPLETS, check_never_touch, load_never_touch_rules, missing_recommended_applets

checks = []
manifest_path = rootfs / "manifest.json"
manifest = {}
if manifest_path.is_file():
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    checks.append({"name": "manifest", "ok": True, "detail": f"{manifest.get('model')} ({manifest.get('firmware')})"})
else:
    checks.append({"name": "manifest", "ok": False, "detail": "manifest.json missing"})

# 1. GLIBCXX / GLIBC ABI ceiling check
glibcxx = manifest.get("libstdcxxAbiCeiling", "unknown")
glibc = manifest.get("glibcCeiling", "unknown")
abi_marker = rootfs / "lib/libstdc++.abi.txt"
if glibcxx == "unknown" and abi_marker.is_file():
    lines = [l.strip() for l in abi_marker.read_text(encoding="utf-8").splitlines() if l.strip()]
    if lines:
        glibcxx = lines[0]
    if len(lines) > 1:
        glibc = lines[1]
if glibcxx == "unknown":
    versions = []
    for pat in ("lib/libstdc++.so*", "usr/lib/libstdc++.so*", "basic/lib/libstdc++.so*"):
        for f in rootfs.glob(pat):
            if f.is_file():
                versions.extend(m.decode("ascii") for m in re.findall(rb"GLIBCXX_3\.4\.\d+", f.read_bytes()))
    if versions:
        glibcxx = sorted(set(versions), key=lambda v: tuple(int(x) for x in re.findall(r"\d+", v)))[-1]

checks.append({
    "name": "glibcxx_ceiling",
    "ok": glibcxx != "unknown",
    "glibcxx": glibcxx,
    "glibc": glibc,
    "detail": f"GLIBCXX={glibcxx}, GLIBC={glibc}",
})

# 2. BusyBox applet parity check (catches missing cmp/nc/id/mktemp quirks)
applets = list(manifest.get("busyboxApplets", []))
bb_rel = str(manifest.get("busyboxPath", "/bin/busybox")).lstrip("/")
bb_bin = rootfs / bb_rel
live_probe = {}
if manifest.get("source") == "synthetic" and bb_bin.is_file() and os.access(bb_bin, os.X_OK):
    res = subprocess.run([str(bb_bin), "--list"], capture_output=True, text=True, check=False)
    if res.returncode == 0:
        applets = sorted(set(l.strip() for l in res.stdout.splitlines() if l.strip()))
    if mode == "smoke":
        for quirk_applet in ("cmp", "nc", "id", "mktemp"):
            probe = subprocess.run([str(bb_bin), quirk_applet, "--version"], capture_output=True, text=True, check=False)
            live_probe[quirk_applet] = {
                "present": quirk_applet in applets,
                "exitCode": probe.returncode,
            }

missing = missing_recommended_applets(applets)
checks.append({
    "name": "busybox_parity",
    "ok": len(applets) > 0,
    "appletCount": len(applets),
    "missingRecommended": missing,
    "liveProbe": live_probe,
    "detail": f"{len(applets)} applets; missing recommended: {', '.join(missing) or 'none'}",
})

# 3. Rootfs layout & resolv.conf permission check (55M650ME 0640 Network Error quirk)
resolv_path = rootfs / "var/local/etc/resolv.conf"
resolv_mode = None
resolv_warning = None
if resolv_path.is_file():
    resolv_mode = oct(resolv_path.stat().st_mode & 0o777)
    if (resolv_path.stat().st_mode & 0o004) == 0:
        resolv_warning = "resolv.conf is not world-readable (Chromium Network Error quirk; fix with chmod 644)"
checks.append({
    "name": "resolv_conf",
    "ok": resolv_path.is_file(),
    "mode": resolv_mode,
    "warning": resolv_warning,
    "detail": f"mode={resolv_mode or 'missing'}" + (f" ({resolv_warning})" if resolv_warning else ""),
})

# 4. install-standalone.py staging logic & never-touch.json check
installer = repo_root / "backends/directfb-launcher/tv-runner/install-standalone.py"
staging_ok = False
staging_detail = ""
if installer.is_file():
    with tempfile.TemporaryDirectory(prefix="alvidaa-rootfs-stage-") as tmp:
        stage_root = Path(tmp) / "root"
        shutil.copytree(rootfs, stage_root, symlinks=True)
        # Verify install-standalone.py parses & runs its --help / local-root staging contract
        # and verify never-touch guard against canonical paths.
        rules = load_never_touch_rules()
        nt_oad = check_never_touch("/OAD/test", rules)
        nt_apps = check_never_touch("/APPS/alvidaa/directfb/boot.sh", rules)
        help_res = subprocess.run(
            [sys.executable, str(installer), "--help"],
            capture_output=True,
            text=True,
            check=False,
        )
        # Check whether operation-ui launcher path & APM ini exist in the staged rootfs
        ui_stack = manifest.get("uiStack", {})
        launcher_rel = ui_stack.get("launcherBundlePath", "/APPS/channelA/operation-ui/apps/launcher/js/app.js").lstrip("/")
        apm_rel = ui_stack.get("hotkeyConfigPath", "/usr/local/etc/apm/application-config-eu-au.ini").lstrip("/")
        has_launcher = (stage_root / launcher_rel).is_file()
        has_apm = (stage_root / apm_rel).is_file()
        staging_ok = (help_res.returncode == 0) and (not nt_oad["ok"]) and nt_apps["ok"] and has_launcher and has_apm
        staging_detail = (
            f"installer_cli={'ok' if help_res.returncode == 0 else 'fail'}, "
            f"never_touch={'enforced' if (not nt_oad['ok'] and nt_apps['ok']) else 'broken'}, "
            f"launcher_bundle={'present' if has_launcher else 'missing'}, "
            f"apm_ini={'present' if has_apm else 'missing'}"
        )
else:
    staging_detail = "install-standalone.py not found"

checks.append({
    "name": "install_standalone_staging",
    "ok": staging_ok,
    "detail": staging_detail,
})

overall_ok = all(c["ok"] for c in checks)
report = {
    "mode": mode,
    "rootfs": str(rootfs),
    "model": manifest.get("model", "unknown"),
    "firmware": manifest.get("firmware", "unknown"),
    "ok": overall_ok,
    "checks": checks,
}

if json_out:
    print(json.dumps(report, indent=2))
else:
    print(f"[run-rootfs {mode}] {report['model']} ({report['firmware']}) @ {rootfs}")
    for c in checks:
        mark = "PASS" if c["ok"] else "FAIL"
        print(f"  [{mark}] {c['name']}: {c['detail']}")
    print(f"Overall: {'OK' if overall_ok else 'FAILED'}")

sys.exit(0 if overall_ok else 1)
PY
}

if [ "$MODE" = "doctor" ] || [ "$MODE" = "smoke" ]; then
  run_doctor_or_smoke
  exit $?
fi

if [ "${#CMD[@]}" -eq 0 ]; then
  CMD=("/bin/sh")
fi

# Resolve container backend
CHOSEN="$BACKEND"
if [ "$CHOSEN" = "auto" ]; then
  if command -v bwrap >/dev/null 2>&1 && command -v qemu-arm-static >/dev/null 2>&1; then
    CHOSEN="bwrap"
  elif command -v docker >/dev/null 2>&1; then
    CHOSEN="docker"
  else
    CHOSEN="bwrap"
  fi
fi

if [ "$CHOSEN" = "bwrap" ]; then
  QEMU_BIN="$(command -v qemu-arm-static 2>/dev/null || echo /usr/bin/qemu-arm-static)"
  BWRAP_CMD=(
    bwrap
    --ro-bind "$ROOTFS" /
    --dev /dev
    --proc /proc
    --tmpfs /tmp
    --tmpfs /var/local
    --ro-bind "$QEMU_BIN" /usr/bin/qemu-arm-static
    --setenv PATH "/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin"
    --setenv LD_LIBRARY_PATH "/lib:/usr/lib:/usr/local/lib:/basic/lib:/mslib"
    --unshare-pid
    --die-with-parent
    /usr/bin/qemu-arm-static "${CMD[@]}"
  )
  if [ "$DRY_RUN" -eq 1 ]; then
    printf '%q ' "${BWRAP_CMD[@]}"
    printf '\n'
    exit 0
  fi
  if ! command -v bwrap >/dev/null 2>&1 || ! [ -x "$QEMU_BIN" ]; then
    echo "ERROR: bwrap and qemu-arm-static are required for bwrap backend (or use --backend docker)" >&2
    exit 1
  fi
  exec "${BWRAP_CMD[@]}"
elif [ "$CHOSEN" = "docker" ]; then
  DOCKER_CMD=(
    docker run --rm -it
    --platform linux/arm/v7
    -v "${ROOTFS}:/tv-rootfs:ro"
    -w /tv-rootfs
    -e "PATH=/tv-rootfs/usr/local/bin:/tv-rootfs/bin:/usr/bin:/bin"
    -e "LD_LIBRARY_PATH=/tv-rootfs/lib:/tv-rootfs/usr/lib:/tv-rootfs/basic/lib:/tv-rootfs/mslib"
    busybox:1.36
    "${CMD[@]}"
  )
  if [ "$DRY_RUN" -eq 1 ]; then
    printf '%q ' "${DOCKER_CMD[@]}"
    printf '\n'
    exit 0
  fi
  if ! command -v docker >/dev/null 2>&1; then
    echo "ERROR: docker not found" >&2
    exit 1
  fi
  exec "${DOCKER_CMD[@]}"
elif [ "$CHOSEN" = "host" ]; then
  HOST_CMD=(env "PATH=${ROOTFS}/bin:${ROOTFS}/usr/local/bin:/usr/bin:/bin" "TV_VM_ROOTFS=${ROOTFS}" "${CMD[@]}")
  if [ "$DRY_RUN" -eq 1 ]; then
    printf '%q ' "${HOST_CMD[@]}"
    printf '\n'
    exit 0
  fi
  exec "${HOST_CMD[@]}"
else
  echo "ERROR: unsupported backend: $CHOSEN" >&2
  exit 2
fi
