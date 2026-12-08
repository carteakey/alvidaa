# Lane 4 DirectFB launcher on the 50A51HUV (2026-12-08)

**Owner-authorized, LAN-local verification** on `50A51HUV` (`09.01O.P0813`,
`MTK9602`, NA/SA, SELinux permissive). Root SSH target `<tv-ip>:2222`.

This records the first live hardware deployment of the standalone Lane 4
DirectFB launcher (`backends/directfb-launcher/`) on the `50A51HUV`, using the
prebuilt CI bundle without touching `/var/local/otaTest.sh` or any read-only
partition.

## Bundle and live auto-probe

- **Bundle:** prebuilt CI artifact `alvidaa-directfb-armv7` from GitHub
  Actions run `47992013380` (`6.13 MiB` uncompressed footprint, `79` asset
  files).
- **Auto-probe (`install-standalone.py`):**

| Field / Probe | Observed Value |
| --- | --- |
| Profile | `auto-hisenseui` |
| Target UI process | `proc=hisenseUI` |
| Install directory | `/var/local/alvidaa/directfb` |
| Restore strategy | `in-place` |
| APM hotkey config | `/usr/local/etc/apm/application-config-na-sa.ini` |
| On-TV busybox | `/usr/local/bin/busybox` v1.34.1 |
| C++ runtime | `/lib/libstdc++.so.6.0.28` |
| Vendor IPC / dock libs | `libcsp-lmq-r2tcp.so`, `liblodock.so` |

## Ephemeral RAM trials (`15s` and `3s`)

Two ephemeral RAM-backed trials (`15s` and `3s`) passed before staging to
`/var/local/alvidaa/directfb`:

- **Time to first frame:** ~`1.0 s`.
- **In-place stock `hisenseUI` restoration:** clean recovery with
  `failure: false`, `recovery.ok: true`, `overrideRemoved: true`,
  `sameBoot: true`, `lowerUnchanged: true`.

## Live staged deployment

Staged to `/var/local/alvidaa/directfb` without modifying
`/var/local/otaTest.sh`:

- **Detached launch:** started via
  `/var/local/tvtools/busybox setsid /var/local/alvidaa/directfb/boot.sh`
  (this firmware has no `nohup` command; see [11-firmware-notes.md](11-firmware-notes.md)).
- **Time to first frame:** ~`1.19 s`.
- **Visual verification (`1920x1080` HAL screenshot via `/usr/local/bin/screenshot`):**
  - `Nordic Fjord` backdrop rendered cleanly.
  - EST local clock displayed via glibc `localtime_r`.
  - 5 studio-rendered dock cards visible: `TV Channels▶`, `AV`, `HDMI1`,
    `PlayStation 5` (`LIVE`), and `Fire TV Stick` (`LIVE`).

## Operational trap: `otaTest.sh` v13 30 s dropbear kill loop

During live trials and installation, long SSH commands (`trial`, `install`,
`status`) were repeatedly severed with exit code `255` on a 30-second cadence.

- **Root cause:** `otaTest.sh` v13's immortal watchdog loop checked
  `pgrep -f 'dropbear -F' > /dev/null`, and its boot check ran
  `pgrep -f dropbear > /dev/null`. `pgrep` is absent on `50A51HUV`
  (`pgrep: command not found`), so the watchdog check failed every 30 s and
  fell into the fallback branch `kill -9 $(pidof dropbear)` — terminating the
  running `dropbear` daemon and every active SSH session along with it before
  restarting `dropbear`.
- **Deployment workaround:** pausing `/var/local/otaTest.sh` with
  `SIGSTOP`/`SIGCONT` around long-running deployment steps prevented the
  30 s kills without editing the TV's boot hook mid-test.
- **Canonical template fix:** [tools/otaTest-hook.sh](../../../../../tools/otaTest-hook.sh)
  is updated to v14, replacing both `pgrep -f dropbear` and
  `pgrep -f 'dropbear -F'` with `pidof dropbear > /dev/null 2>&1` (matching
  `pidof telnetd` and `pidof alvidaa-bridge` on the same watchdog line).

## Unverified on `50A51HUV` (not yet exercised)

- Persistent boot hook integration in `/var/local/otaTest.sh` (and cold-boot
  verification with the v14 watchdog fix installed on the TV).
- Physical remote testing inside native apps and STR standby/resume on
  `50A51HUV`.
- Native app sideloading on `50A51HUV`.
