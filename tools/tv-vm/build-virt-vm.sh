#!/usr/bin/env bash
# Tier 3 — Prepare a QEMU ARMv7 `virt` VM workspace (Linux 4.19 or 5.4 class)
# over a pulled or synthetic VIDAA rootfs.
#
# Layout under firmware/tv-vm/<name>/ (gitignored):
#   vm-config.json   - machine-readable VM configuration
#   initramfs/init   - overlayfs + /var/local noexec + FUSE + iptables bootstrap
#   overlay.qcow2    - writable qcow2 overlay backing savevm/loadvm snapshots
#   kernel.config    - required mainline ARMv7 kernel Kconfig fragment
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

NAME=""
ROOTFS=""
OUT_DIR=""
KERNEL_CLASS="4.19"
KERNEL_IMG=""
DISK_SIZE="2G"
SELINUX="permissive"
DRY_RUN=0

usage() {
  cat <<'EOF'
Usage: build-virt-vm.sh --name <vm-name> --rootfs <dir> [options]

Options:
  --name <vm-name>              VM instance name (e.g. 50A51HUV-virt)
  --rootfs <dir>                Pulled or synthetic rootfs directory (or model name under firmware/tv-rootfs/)
  --out <dir>                   Output VM workspace dir (default: firmware/tv-vm/<name>)
  --kernel-class 4.19|5.4       Kernel family: 4.19 (MTK9602-class) or 5.4 (MTK9618/9655-class)
  --kernel <path>               Path to mainline ARMv7 zImage (optional in --dry-run)
  --disk-size <size>            Overlay qcow2 size (default: 2G)
  --selinux permissive|enforcing|disabled
                                SELinux boot mode (default: permissive)
  --dry-run, --print-cmd        Validate config and print build plan without requiring qemu-img/cpio
  -h, --help                    Show this help
EOF
}

while [ "$#" -gt 0 ]; do
  case "$1" in
    --name) NAME="$2"; shift 2 ;;
    --rootfs) ROOTFS="$2"; shift 2 ;;
    --out) OUT_DIR="$2"; shift 2 ;;
    --kernel-class) KERNEL_CLASS="$2"; shift 2 ;;
    --kernel) KERNEL_IMG="$2"; shift 2 ;;
    --disk-size) DISK_SIZE="$2"; shift 2 ;;
    --selinux) SELINUX="$2"; shift 2 ;;
    --dry-run|--print-cmd) DRY_RUN=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "ERROR: unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

if [ -z "$NAME" ]; then
  echo "ERROR: --name is required" >&2
  exit 2
fi
if [ -z "$ROOTFS" ]; then
  echo "ERROR: --rootfs is required" >&2
  exit 2
fi
if [ "$KERNEL_CLASS" != "4.19" ] && [ "$KERNEL_CLASS" != "5.4" ]; then
  echo "ERROR: --kernel-class must be '4.19' or '5.4', got '$KERNEL_CLASS'" >&2
  exit 2
fi
if [ "$SELINUX" != "permissive" ] && [ "$SELINUX" != "enforcing" ] && [ "$SELINUX" != "disabled" ]; then
  echo "ERROR: --selinux must be permissive, enforcing, or disabled" >&2
  exit 2
fi

if [ -d "$ROOTFS" ]; then
  ROOTFS_ABS="$(cd "$ROOTFS" && pwd)"
elif [ -d "${REPO_ROOT}/firmware/tv-rootfs/${ROOTFS}" ]; then
  ROOTFS_ABS="$(cd "${REPO_ROOT}/firmware/tv-rootfs/${ROOTFS}" && pwd)"
else
  echo "ERROR: rootfs directory not found: $ROOTFS" >&2
  exit 1
fi

if [ -z "$OUT_DIR" ]; then
  OUT_DIR="${REPO_ROOT}/firmware/tv-vm/${NAME}"
fi

if [ -z "$KERNEL_IMG" ]; then
  KERNEL_IMG="${OUT_DIR}/zImage-${KERNEL_CLASS}"
fi

OVERLAY_IMG="${OUT_DIR}/overlay.qcow2"
INITRD_IMG="${OUT_DIR}/initramfs.cpio.gz"

KCONFIG_FRAGMENT="$(cat <<'EOF'
# Mainline ARMv7 QEMU virt kernel config fragment for Alvidaa Virtual TV Lab
CONFIG_ARCH_VIRT=y
CONFIG_VEXPRESS_CONFIG=y
CONFIG_VIRTIO=y
CONFIG_VIRTIO_MMIO=y
CONFIG_VIRTIO_BLK=y
CONFIG_VIRTIO_NET=y
CONFIG_NET_9P=y
CONFIG_NET_9P_VIRTIO=y
CONFIG_9P_FS=y
CONFIG_OVERLAY_FS=y
CONFIG_EXT4_FS=y
CONFIG_TMPFS=y
CONFIG_FUSE_FS=y
CONFIG_NETFILTER=y
CONFIG_IP_NF_IPTABLES=y
CONFIG_IP_NF_FILTER=y
CONFIG_SECURITY=y
CONFIG_SECURITY_SELINUX=y
CONFIG_DEVTMPFS=y
CONFIG_DEVTMPFS_MOUNT=y
EOF
)"

if [ "$DRY_RUN" -eq 1 ]; then
  echo "DRY-RUN: Tier 3 QEMU virt VM build plan"
  echo "  VM Name:       $NAME"
  echo "  Kernel Class:  Linux ${KERNEL_CLASS} ($([ "$KERNEL_CLASS" = "4.19" ] && echo "MTK9602-class" || echo "MTK9618/9655-class"))"
  echo "  SELinux Mode:  $SELINUX"
  echo "  Rootfs (ro):   $ROOTFS_ABS"
  echo "  VM Workspace:  $OUT_DIR"
  echo "  Kernel Image:  $KERNEL_IMG"
  echo "  Overlay Disk:  qemu-img create -f qcow2 ${OVERLAY_IMG} ${DISK_SIZE}"
  echo "  Initramfs:     ${INITRD_IMG} (overlayfs + /var/local noexec,nodev,nosuid + FUSE + iptables)"
  echo "  Required Kernel Features: CONFIG_OVERLAY_FS=y CONFIG_FUSE_FS=y CONFIG_IP_NF_IPTABLES=y CONFIG_SECURITY_SELINUX=y"
  exit 0
fi

mkdir -p "${OUT_DIR}/initramfs"
printf '%s\n' "$KCONFIG_FRAGMENT" > "${OUT_DIR}/kernel.config"

cat > "${OUT_DIR}/initramfs/init" <<'INITSH'
#!/bin/sh
# Minimal Tier 3 Virtual TV initramfs bootstrap.
# Mounts the pulled/synthetic rootfs read-only via 9p, layers an overlayfs on
# top of /dev/vda (qcow2), mounts /var/local with noexec,nodev,nosuid (matching
# real VIDAA TVs), enables FUSE, and initializes baseline iptables chains.
set -eu
export PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin

mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev
mkdir -p /dev/pts /dev/shm /mnt/lower /mnt/upper /mnt/work /mnt/newroot
mount -t devpts devpts /dev/pts
mount -t tmpfs -o mode=1777 tmpfs /dev/shm

# Mount host-shared read-only TV rootfs via virtio-9p
mount -t 9p -o trans=virtio,version=9p2000.L,ro tvrootfs /mnt/lower

# Mount writable qcow2 overlay storage (ext4) or fall back to tmpfs
if [ -b /dev/vda ]; then
  mount -t ext4 /dev/vda /mnt/upper 2>/dev/null || mount -t tmpfs tmpfs /mnt/upper
else
  mount -t tmpfs tmpfs /mnt/upper
fi
mkdir -p /mnt/upper/rw /mnt/upper/work /mnt/upper/var_local

# Assemble merged overlayfs root
mount -t overlay overlay \
  -o "lowerdir=/mnt/lower,upperdir=/mnt/upper/rw,workdir=/mnt/upper/work" \
  /mnt/newroot

# Enforce VIDAA /var/local noexec mount constraint
mkdir -p /mnt/newroot/var/local /mnt/newroot/proc /mnt/newroot/sys /mnt/newroot/dev /mnt/newroot/tmp
mount --bind /mnt/upper/var_local /mnt/newroot/var/local
mount -o remount,noexec,nodev,nosuid /mnt/newroot/var/local

# Mount FUSE control filesystem if present
if [ -d /sys/fs/fuse/connections ]; then
  mount -t fusectl fusectl /sys/fs/fuse/connections 2>/dev/null || true
fi

# Bring up loopback + eth0 for QEMU user-mode hostfwd
ip link set lo up 2>/dev/null || ifconfig lo 127.0.0.1 up 2>/dev/null || true
ip link set eth0 up 2>/dev/null || ifconfig eth0 up 2>/dev/null || true
udhcpc -i eth0 -n -q 2>/dev/null || true

# Baseline iptables (accept virtual SSH 2222/8008 and vidaa-su 2323/2324)
if command -v iptables >/dev/null 2>&1; then
  iptables -I INPUT -i lo -j ACCEPT || true
  iptables -I INPUT -p tcp --dport 2222 -j ACCEPT || true
  iptables -I INPUT -p tcp --dport 8008 -j ACCEPT || true
  iptables -I INPUT -p tcp --dport 2323 -j ACCEPT || true
  iptables -I INPUT -p tcp --dport 2324 -j ACCEPT || true
fi

exec switch_root /mnt/newroot /sbin/init 2>/dev/null || exec chroot /mnt/newroot /bin/sh
INITSH
chmod 755 "${OUT_DIR}/initramfs/init"

python3 - "$OUT_DIR" "$NAME" "$ROOTFS_ABS" "$KERNEL_CLASS" "$KERNEL_IMG" "$OVERLAY_IMG" "$INITRD_IMG" "$SELINUX" "$DISK_SIZE" <<'PY'
import json
import sys
from pathlib import Path

out_dir = Path(sys.argv[1])
cfg = {
    "schema": 1,
    "name": sys.argv[2],
    "rootfs": sys.argv[3],
    "kernelClass": sys.argv[4],
    "kernelImage": sys.argv[5],
    "overlayImage": sys.argv[6],
    "initramfsImage": sys.argv[7],
    "selinuxMode": sys.argv[8],
    "diskSize": sys.argv[9],
    "varLocalMountOpts": "noexec,nodev,nosuid",
    "features": {
        "overlayfs": True,
        "fuse": True,
        "iptables": True,
        "selinux": sys.argv[8] != "disabled",
    },
    "ports": {
        "ssh": 2222,
        "sshAlt": 8008,
        "suShell": 2323,
        "suCommand": 2324,
    },
}
(out_dir / "vm-config.json").write_text(json.dumps(cfg, indent=2) + "\n", encoding="utf-8")
PY

if command -v qemu-img >/dev/null 2>&1; then
  if [ ! -f "$OVERLAY_IMG" ]; then
    qemu-img create -f qcow2 "$OVERLAY_IMG" "$DISK_SIZE"
  fi
else
  echo "[build-virt-vm] WARNING: qemu-img not installed; skipped creating ${OVERLAY_IMG}" >&2
fi

if command -v cpio >/dev/null 2>&1 && command -v gzip >/dev/null 2>&1; then
  (cd "${OUT_DIR}/initramfs" && find . -print0 | cpio --null -ov --format=newc 2>/dev/null | gzip -9 > "$INITRD_IMG")
else
  echo "[build-virt-vm] WARNING: cpio/gzip not installed; skipped building ${INITRD_IMG}" >&2
fi

echo "[build-virt-vm] Prepared VM workspace at ${OUT_DIR}"
echo "  Config: ${OUT_DIR}/vm-config.json"
