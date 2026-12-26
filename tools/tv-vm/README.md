# Virtual TV Lab (`tools/tv-vm/`)

A **3-tier local development and regression-testing environment** for `alvidaa`.
Raw MediaTek `MTK9602`/`MTK9618`/`MTK9655` vendor kernels cannot boot unmodified
in QEMU because of proprietary display/Fusion/Mali/TrustZone blobs; this toolkit
splits TV testing into three progressively deeper tiers so most regressions
reproduce in under one second without touching a physical TV.

```mermaid
flowchart LR
  SRC["Rooted TV (RO pull) or synthetic_rootfs.py"] --> T1["Tier 1: ARMv7 Rootfs Container\n(bwrap + qemu-arm-static / docker)"]
  SRC --> T2["Tier 2: Hardware-Shimmed Userspace\n(mock_tv_ipc + dfb_shim + lane3_harness)"]
  SRC --> T3["Tier 3: Full Kernel QEMU virt VM\n(Linux 4.19/5.4 + overlayfs + noexec + snapshots)"]
```

## Tier Overview

| Tier | Tools | Purpose | Speed | Live TV Needed? |
| --- | --- | --- | --- | --- |
| **Tier 1** | [`pull-rootfs.sh`](pull-rootfs.sh), [`run-rootfs.sh`](run-rootfs.sh), [`synthetic_rootfs.py`](synthetic_rootfs.py) | ARMv7 rootfs container, `GLIBCXX` ceiling checks, BusyBox applet parity (`cmp`/`nc`/`id`/`mktemp`), and `install-standalone.py` staging checks | ~0.5 s | Optional (synthetic works offline) |
| **Tier 2** | [`mock_tv_ipc.py`](mock_tv_ipc.py), `profiles/*.json`, [`dfb_shim/`](dfb_shim/dfb_shim.c), [`lane3_harness.py`](lane3_harness.py) | Replayable Model-RPC (`kilby.sl2.*`), APM app-status / launch admission (`70A6K` Ginga quirk), DirectFB `libdirectfb-1.4.so.0` framebuffer shim, and Lane 3 WebView/Phoenix `:9009` harness | <1 s | No |
| **Tier 3** | [`build-virt-vm.sh`](build-virt-vm.sh), [`run-virt-vm.sh`](run-virt-vm.sh), [`snapshot.sh`](snapshot.sh) | Mainline ARMv7 Linux 4.19/5.4 under `qemu-system-arm -M virt` with overlayfs, `/var/local` `noexec`, FUSE, `iptables`, SELinux, SSH/`:2222`+`:8008` and `vidaa-su`/`:2323`+`:2324` port forwards, and qcow2 `savevm`/`loadvm` rollback | <3 s rollback | Optional |

## Legal, Privacy & Git Hygiene Boundary

- **Zero vendor binaries in git.** All pulled TV files, VM images, qcow2
  overlays, and compiled `.so` shims stay strictly local and gitignored:
  - `firmware/tv-rootfs/` — pulled or synthetic rootfs trees
  - `firmware/tv-vm/` — QEMU `virt` workspaces, kernels, and qcow2 overlays
  - `tools/tv-vm/dfb_shim/build/` and `*.so` / `*.o` — local shim build outputs
- **Read-only pulls only.** `pull-rootfs.sh` writes nothing to the TV and
  enforces [never-touch.json](../launcher-host/never-touch.json) plus hard
  refusals on `/OAD`, `/var/local/oem`, raw `/dev/mmcblk*`, factory-reset /
  IPK triggers, backup files, and root key directories.
- **Clean-room ABI.** `dfb_shim` compiles directly against the repository's
  clean-room [directfb.h](../../backends/directfb-launcher/dfb_abi/include/directfb.h).

## Quickstart (Zero Physical TV Required)

### 1. Generate a synthetic TV rootfs & run Tier 1 doctor/smoke

```bash
# Generate synthetic fixtures for any built-in profile (50A51HUV, 100U7SAU, 70A6K, 55M650ME)
python3 tools/tv-vm/synthetic_rootfs.py --profile 70A6K --force

# Run ABI ceiling, BusyBox parity (catches missing cmp/nc/id/mktemp), and staging checks
./tools/tv-vm/run-rootfs.sh smoke synthetic-70A6K
```

### 2. Reproduce regional & firmware quirks in Tier 2 (<1 s)

Built-in model profiles under `tools/tv-vm/profiles/`:

- [`50A51HUV.json`](profiles/50A51HUV.json) — MTK9602, `hisenseUI`, `09.01O.P0813`, SELinux permissive, in-place restore, `brand=his`, open Phoenix `:9009`
- [`100U7SAU.json`](profiles/100U7SAU.json) — MTK9655, `SystemUI`, `V02.09.50U.Q0311`, SELinux enforcing, reboot restore, extra graphics nodes, `kmq`/`kimodelrpc`
- [`70A6K.json`](profiles/70A6K.json) — MTK9602, `V0000.09.09K.P1124`, BRA **Ginga DTV `ginga=started`** idle-status quirk (PR #210), missing `cmp`/`nc`/`id`/`mktemp`
- [`55M650ME.json`](profiles/55M650ME.json) — MTK9602, `V0000.09.62Q.Q1012`, `vidaa-su` transport, 09.62 app-service vocabulary (`getAppList`/`removeApp`), Toshiba OEM `brand=tos`, `0640` `resolv.conf` quirk, `503 appconfig` gate

```bash
# Start the replayable Mock Vendor IPC Daemon for 70A6K (BRA Ginga quirk)
python3 tools/tv-vm/mock_tv_ipc.py --profile 70A6K --port 19009

# In another terminal, observe the exact PR #210 launch refusal:
curl -s -X POST http://127.0.0.1:19009/apm/launch \
  -H 'Content-Type: application/json' \
  -d '{"appId":"netflix"}'

# Verify the fix when ginga:started is whitelisted:
curl -s -X POST http://127.0.0.1:19009/apm/launch \
  -H 'Content-Type: application/json' \
  -d '{"appId":"netflix","allowIdleStatuses":["ginga:started"]}'
```

### 3. Run the Lane 3 WebView & Probe Harness

```bash
# Test launcher/fingerprint-full.html against an open 09.01 profile or a 503-gated 09.62 profile
python3 tools/tv-vm/lane3_harness.py --profile 55M650ME --port 8771
# Open http://127.0.0.1:8771/fingerprint-full.html in Chromium
```

### 4. Build and run the DirectFB Shim (`libdirectfb-1.4.so.0`)

```bash
# Compile for host (or --target armv7 for Tier 1 container execution)
./tools/tv-vm/dfb_shim/build-shim.sh --target host --out /tmp/alvidaa-dfb-shim/host

# Start the local framebuffer viewer & remote-key injector
python3 tools/tv-vm/dfb_shim/viewer.py \
  --bmp /tmp/alvidaa-dfb-frame.bmp \
  --key-file /tmp/alvidaa-dfb-keys.txt \
  --port 8780

# Run any DirectFB binary against the shim:
LD_LIBRARY_PATH=/tmp/alvidaa-dfb-shim/host \
DFB_SHIM_BMP=/tmp/alvidaa-dfb-frame.bmp \
DFB_SHIM_KEY_FILE=/tmp/alvidaa-dfb-keys.txt \
  /path/to/your-dfb-binary
```

## Pulling a Real Rootfs Snapshot (Own Rooted TV Only)

```bash
# Validate paths against never-touch.json first (no network connection)
./tools/tv-vm/pull-rootfs.sh --host 192.168.0.11 --model 50A51HUV --transport ssh --dry-run

# Pull read-only snapshot over SSH (default)
./tools/tv-vm/pull-rootfs.sh --host 192.168.0.11 --model 50A51HUV --transport ssh --port 2222

# Or pull over vidaa-su for SSH-free models like 55M650ME (see tools/launcher-host/SU-TRANSPORT.md)
./tools/tv-vm/pull-rootfs.sh --host 192.168.0.11 --model 55M650ME --transport su

# Inspect ABI ceiling, BusyBox applets, and staging parity
./tools/tv-vm/run-rootfs.sh doctor 50A51HUV

# Launch an interactive ARMv7 shell inside the snapshot (requires bwrap + qemu-arm-static or docker)
./tools/tv-vm/run-rootfs.sh 50A51HUV -- /bin/sh
```

## Tier 3 — Full Kernel QEMU `virt` VM

Prerequisites on the host (only needed for live VM boot, not for `--dry-run` or tests):
`qemu-system-arm`, `qemu-img`, `cpio`, `gzip`, and a mainline ARMv7 `zImage`
built with the Kconfig fragment written to `firmware/tv-vm/<name>/kernel.config`
(`CONFIG_OVERLAY_FS`, `CONFIG_FUSE_FS`, `CONFIG_IP_NF_IPTABLES`, `CONFIG_SECURITY_SELINUX`,
`CONFIG_VIRTIO_BLK`, `CONFIG_VIRTIO_NET`, `CONFIG_9P_FS`).

```bash
# Prepare workspace (Linux 4.19 MTK9602-class or 5.4 MTK9618/9655-class)
./tools/tv-vm/build-virt-vm.sh \
  --name 50A51HUV-virt \
  --rootfs synthetic-50A51HUV \
  --kernel-class 4.19 \
  --selinux permissive

# Preview the exact QEMU command line without booting
./tools/tv-vm/run-virt-vm.sh --vm-dir 50A51HUV-virt --print-cmd

# Boot the VM (forwards SSH :2222/:8008 and vidaa-su :2323/:2324 to localhost)
./tools/tv-vm/run-virt-vm.sh --vm-dir 50A51HUV-virt

# Snapshot & <3s rollback between installer / adblocker / exfat-fuse runs
./tools/tv-vm/snapshot.sh save 50A51HUV-virt clean-base
./tools/tv-vm/snapshot.sh load 50A51HUV-virt clean-base
```

## Running the Offline Test Suite

All tests run completely offline with zero live TV, zero QEMU binaries, and zero
tracked build outputs:

```bash
python3 -m unittest discover -s tools/tv-vm -p 'test_*.py' -v
./scripts/check.sh
```
