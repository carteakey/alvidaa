#!/usr/bin/env bash
# Build libdirectfb-1.4.so.0 for the Tier 2 DirectFB shim (host or ARMv7).
#
# Output defaults to /tmp/alvidaa-dfb-shim/<target> (never tracked in git).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
ABI_INC="${REPO_ROOT}/backends/directfb-launcher/dfb_abi/include"

TARGET="host"
OUT_DIR=""
DRY_RUN=0

usage() {
  cat <<'EOF'
Usage: build-shim.sh [--target host|armv7] [--out <dir>] [--dry-run]

Options:
  --target host|armv7   Build for host native arch (default) or armv7hf
  --out <dir>           Output directory (default: /tmp/alvidaa-dfb-shim/<target>)
  --dry-run             Print compiler command without compiling
  -h, --help            Show this help
EOF
}

while [ "$#" -gt 0 ]; do
  case "$1" in
    --target) TARGET="$2"; shift 2 ;;
    --out) OUT_DIR="$2"; shift 2 ;;
    --dry-run) DRY_RUN=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "ERROR: unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

if [ "$TARGET" != "host" ] && [ "$TARGET" != "armv7" ]; then
  echo "ERROR: --target must be 'host' or 'armv7', got '$TARGET'" >&2
  exit 2
fi

if [ -z "$OUT_DIR" ]; then
  OUT_DIR="/tmp/alvidaa-dfb-shim/${TARGET}"
fi

if [ ! -f "${ABI_INC}/directfb.h" ]; then
  echo "ERROR: clean-room DirectFB ABI header not found at ${ABI_INC}/directfb.h" >&2
  exit 1
fi

CC_CMD=()
BOOTLIN_ARM_CC="${REPO_ROOT}/firmware/arm-runtime/toolchain/bin/arm-buildroot-linux-gnueabihf-gcc"
if [ "$TARGET" = "host" ]; then
  CC_BIN="${CC:-cc}"
  CC_CMD=("$CC_BIN")
else
  if [ -n "${CC:-}" ]; then
    CC_CMD=("$CC")
  elif [ -x "$BOOTLIN_ARM_CC" ]; then
    CC_CMD=("$BOOTLIN_ARM_CC")
  elif command -v arm-linux-gnueabihf-gcc >/dev/null 2>&1; then
    CC_CMD=("arm-linux-gnueabihf-gcc")
  elif command -v zig >/dev/null 2>&1; then
    CC_CMD=("zig" "cc" "-target" "arm-linux-gnueabihf")
  else
    CC_CMD=("arm-linux-gnueabihf-gcc")
  fi
fi

SO_OUT="${OUT_DIR}/libdirectfb-1.4.so.0"
BUILD_CMD=(
  "${CC_CMD[@]}"
  -std=c11
  -O2
  -fPIC
  -shared
  -Wall -Wextra -Werror
  "-Wl,-soname,libdirectfb-1.4.so.0"
  "-I${ABI_INC}"
  "${SCRIPT_DIR}/dfb_shim.c"
  -o "$SO_OUT"
)

if [ "$DRY_RUN" -eq 1 ]; then
  printf '%q ' "${BUILD_CMD[@]}"
  printf '\n'
  exit 0
fi

if ! command -v "${CC_CMD[0]}" >/dev/null 2>&1; then
  echo "ERROR: compiler not found: ${CC_CMD[0]}" >&2
  exit 1
fi

mkdir -p "$OUT_DIR"
"${BUILD_CMD[@]}"
ln -sf "libdirectfb-1.4.so.0" "${OUT_DIR}/libdirectfb.so"
ln -sf "libdirectfb-1.4.so.0" "${OUT_DIR}/libdirectfb-1.4.so.0.2.0"

echo "[dfb_shim] Built ${SO_OUT} (target=${TARGET})"
