#!/usr/bin/env bash
# Tier 3 — Boot an ARMv7 QEMU `virt` VM configured by build-virt-vm.sh.
#
# Supports:
#   - Mainline ARMv7 Linux 4.19 (MTK9602-class) or 5.4 (MTK9618/9655-class)
#   - Read-only 9p rootfs + writable qcow2 overlayfs + /var/local noexec
#   - Host port forwards for virtual SSH (:2222/:8008) and vidaa-su (:2323/:2324)
#   - QEMU monitor UNIX socket for fast snapshot.sh savevm/loadvm rollback
#   - --dry-run / --print-cmd for offline command validation without qemu-system-arm
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

VM_DIR=""
ROOTFS_OVERRIDE=""
KERNEL_OVERRIDE=""
KERNEL_CLASS="4.19"
SELINUX=""
MEMORY="1024"
CPUS="2"
SSH_PORT="2222"
SSH_ALT_PORT="8008"
SU_SHELL_PORT="2323"
SU_CMD_PORT="2324"
LOADVM=""
DRY_RUN=0

usage() {
  cat <<'EOF'
Usage: run-virt-vm.sh --vm-dir <dir> [options]

Options:
  --vm-dir <dir>            VM workspace dir (or VM name under firmware/tv-vm/)
  --rootfs <dir>            Override rootfs path
  --kernel <path>           Override ARMv7 zImage path
  --kernel-class 4.19|5.4   Kernel class when no vm-config.json is present (default: 4.19)
  --selinux permissive|enforcing|disabled
                            Override SELinux boot mode
  --memory <MB>             Guest RAM in MB (default: 1024)
  --cpus <N>                Guest vCPUs (default: 2)
  --ssh-port <port>         Local hostfwd port -> guest :2222 (default: 2222)
  --ssh-alt-port <port>     Local hostfwd port -> guest :8008 (default: 8008)
  --su-shell-port <port>    Local hostfwd port -> guest :2323 (default: 2323)
  --su-cmd-port <port>      Local hostfwd port -> guest :2324 (default: 2324)
  --loadvm <snapshot>       Boot directly into a saved qcow2 VM snapshot
  --dry-run, --print-cmd    Print the assembled qemu-system-arm command and exit 0
  -h, --help                Show this help
EOF
}

while [ "$#" -gt 0 ]; do
  case "$1" in
    --vm-dir) VM_DIR="$2"; shift 2 ;;
    --rootfs) ROOTFS_OVERRIDE="$2"; shift 2 ;;
    --kernel) KERNEL_OVERRIDE="$2"; shift 2 ;;
    --kernel-class) KERNEL_CLASS="$2"; shift 2 ;;
    --selinux) SELINUX="$2"; shift 2 ;;
    --memory) MEMORY="$2"; shift 2 ;;
    --cpus) CPUS="$2"; shift 2 ;;
    --ssh-port) SSH_PORT="$2"; shift 2 ;;
    --ssh-alt-port) SSH_ALT_PORT="$2"; shift 2 ;;
    --su-shell-port) SU_SHELL_PORT="$2"; shift 2 ;;
    --su-cmd-port) SU_CMD_PORT="$2"; shift 2 ;;
    --loadvm) LOADVM="$2"; shift 2 ;;
    --dry-run|--print-cmd) DRY_RUN=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "ERROR: unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

if [ -z "$VM_DIR" ]; then
  echo "ERROR: --vm-dir is required" >&2
  exit 2
fi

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

CFG_JSON="${VM_ABS}/vm-config.json"
ROOTFS=""
KERNEL_IMG=""
OVERLAY_IMG="${VM_ABS}/overlay.qcow2"
INITRD_IMG="${VM_ABS}/initramfs.cpio.gz"

if [ -f "$CFG_JSON" ]; then
  eval "$(python3 - "$CFG_JSON" <<'PY'
import json, shlex, sys
cfg = json.load(open(sys.argv[1], encoding="utf-8"))
print(f"ROOTFS={shlex.quote(str(cfg.get('rootfs', '')))}")
print(f"KERNEL_IMG={shlex.quote(str(cfg.get('kernelImage', '')))}")
print(f"OVERLAY_IMG={shlex.quote(str(cfg.get('overlayImage', '')))}")
print(f"INITRD_IMG={shlex.quote(str(cfg.get('initramfsImage', '')))}")
print(f"CFG_KERNEL_CLASS={shlex.quote(str(cfg.get('kernelClass', '4.19')))}")
print(f"CFG_SELINUX={shlex.quote(str(cfg.get('selinuxMode', 'permissive')))}")
PY
)"
  KERNEL_CLASS="${CFG_KERNEL_CLASS:-$KERNEL_CLASS}"
  if [ -z "$SELINUX" ]; then
    SELINUX="${CFG_SELINUX:-permissive}"
  fi
fi

if [ -n "$ROOTFS_OVERRIDE" ]; then ROOTFS="$ROOTFS_OVERRIDE"; fi
if [ -n "$KERNEL_OVERRIDE" ]; then KERNEL_IMG="$KERNEL_OVERRIDE"; fi
if [ -z "$SELINUX" ]; then SELINUX="permissive"; fi
if [ -z "$KERNEL_IMG" ]; then KERNEL_IMG="${VM_ABS}/zImage-${KERNEL_CLASS}"; fi
if [ -z "$ROOTFS" ]; then
  echo "ERROR: rootfs path not set (pass --rootfs or provide vm-config.json)" >&2
  exit 2
fi

SELINUX_ARGS="selinux=1 enforcing=0"
if [ "$SELINUX" = "enforcing" ]; then
  SELINUX_ARGS="selinux=1 enforcing=1"
elif [ "$SELINUX" = "disabled" ]; then
  SELINUX_ARGS="selinux=0"
fi

APPEND_LINE="console=ttyAMA0 root=/dev/ram0 rdinit=/init tv_kernel_class=${KERNEL_CLASS} tv_var_local_opts=noexec,nodev,nosuid tv_fuse=1 tv_iptables=1 ${SELINUX_ARGS}"
MONITOR_SOCK="${VM_ABS}/monitor.sock"

NETDEV_ARG="user,id=net0"
NETDEV_ARG+=",hostfwd=tcp:127.0.0.1:${SSH_PORT}-:2222"
NETDEV_ARG+=",hostfwd=tcp:127.0.0.1:${SSH_ALT_PORT}-:8008"
NETDEV_ARG+=",hostfwd=tcp:127.0.0.1:${SU_SHELL_PORT}-:2323"
NETDEV_ARG+=",hostfwd=tcp:127.0.0.1:${SU_CMD_PORT}-:2324"

QEMU_CMD=(
  qemu-system-arm
  -M virt,highmem=off
  -cpu cortex-a15
  -smp "$CPUS"
  -m "$MEMORY"
  -nographic
  -kernel "$KERNEL_IMG"
  -initrd "$INITRD_IMG"
  -append "$APPEND_LINE"
  -drive "file=${OVERLAY_IMG},if=none,id=hd0,format=qcow2"
  -device virtio-blk-device,drive=hd0
  -virtfs "local,id=fsdev0,path=${ROOTFS},mount_tag=tvrootfs,security_model=none,readonly=on"
  -netdev "$NETDEV_ARG"
  -device virtio-net-device,netdev=net0
  -monitor "unix:${MONITOR_SOCK},server,nowait"
)

if [ -n "$LOADVM" ]; then
  QEMU_CMD+=(-loadvm "$LOADVM")
fi

if [ "$DRY_RUN" -eq 1 ]; then
  python3 -c 'import shlex, sys; print(shlex.join(sys.argv[1:]))' "${QEMU_CMD[@]}"
  exit 0
fi

if ! command -v qemu-system-arm >/dev/null 2>&1; then
  echo "ERROR: qemu-system-arm not found on PATH (install qemu-system-arm or use --dry-run)" >&2
  exit 1
fi
if [ ! -f "$KERNEL_IMG" ]; then
  echo "ERROR: kernel zImage not found: $KERNEL_IMG" >&2
  exit 1
fi
if [ ! -f "$OVERLAY_IMG" ]; then
  echo "ERROR: overlay disk image not found: $OVERLAY_IMG (run build-virt-vm.sh first)" >&2
  exit 1
fi

exec "${QEMU_CMD[@]}"
