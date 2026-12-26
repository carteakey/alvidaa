# Evidence — 50A6GV / V0015.09.01X.P0819

All claims below were observed on the reporting unit, 2026-12-24. Identifiers
are redacted per repo policy (MACs, serial, DeviceId, LAN IPs → placeholders).

| Claim | Evidence | Status |
| --- | --- | --- |
| `transport_protocol=3290`, `brand=his`, `vidaa_support=1` | device descriptor `modelDescription` via SSDP `M-SEARCH ssdp:all` (`http://<tv-ip>:38400/MediaServer/rendererdevicedesc.xml`) | verified |
| SoC MTK9602, firmware V0015.09.01X.P0819, VIDAA U09.01, Chromium 111 "odin", armv7l | `fingerprint-full.html` census: `Hisense_GetChipSetName()`, `Hisense_GetFirmWareVersion()`, `Hisense_GetOSVersion()`, `Hisense_GetDeviceInfo()`, UA string (`Linux armv7l`) | verified |
| Region US / country MEX | census `Hisense_GetRegion()` = US, `Hisense_GetCountryCode()` = MEX | verified |
| Pairing works, coloned MAC required | bare Wi-Fi MAC (`macWifi=` from the SSDP descriptor, 12 hex chars): all four credential profiles rejected (`rc=135`); coloned format + `modern` profile: MQTT session established, PIN flow, `tokenissuance` | verified |
| Launcher bridge works end-to-end | `server/pair.py` → `tokens.json`; `server/vidaa_server.py` served the launcher and `/api/open?url=…` remotely loaded pages in the TV browser with no physical remote use after pairing | verified |
| Launcher tile persists in the Home grid after reboot | not independently re-checked after the root chain superseded the session's focus | untested |
| File-bridge traversal open | minimal read-only page (`HiUtils_createRequest("fileRead", …)`): `/APPS//etc/passwd` → `ENOENT` (errno leak confirms the `/APPS` base); `../etc/passwd`, `../proc/mounts`, `../etc/inittab` all read full contents | verified |
| File-bridge write open | `../var/local/otaTest.sh` written via `launcher/hookinstall.html` (hook v14), immediate readback byte-matched | verified |
| Root achieved (boot hook) | after a real power cycle (not standby), SSH to port 2222 returned `uid=0(root) gid=0(root)`; `uname -a` via `/var/local/tvtools/busybox` reported `Linux hisensetv-<redacted> 4.19.79+ #1 SMP PREEMPT … armv7l` | verified |
| Key-only root SSH | dropbear 2026.94 (cross-compiled, musl, static) on 2222, `-D /var/local/roothome -s`, this reporter's own ed25519 key only | verified |
| Unauthenticated telnetd backup (2323) | `busybox telnetd -p 2323 -l /bin/sh` came up per the hook's design; connectivity confirmed (`nc -z`), not used for a session | verified |
| `zig cc` busybox build obstacles (tc.c, SHA-NI, `--warn-common`/`-Map`) | full build transcript; three targeted `.config`/`scripts/trylink` fixes, documented in README.md divergence 2 | verified |
| Teardown removes the hook | `touch hook.off`, removed `otaTest.sh` + `tvtools` + `roothome`, rebooted; unit returned without the launcher server or hook running | verified |
| `euladpp_untar` | never probed | untested |
| `identity_gate` | never probed | untested |
| `devtools_forge` | never probed | untested |
| Native Home (lane 3) / DirectFB (lane 4) | not attempted on this unit | untested |
| Ad/telemetry `iptables` blocking | not attempted on this unit | untested |

Redaction note: MAC addresses, serial number, DeviceId, and LAN IPs are
replaced with placeholders throughout; raw transcripts and the reporter's
private SSH key stay off-repo (`server/keys/`, gitignored).
