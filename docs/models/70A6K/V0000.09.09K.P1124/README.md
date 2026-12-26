# 70A6K — V0000.09.09K.P1124

- **Model:** 70A6K (retail) / `70A51HSV` (`Hisense_GetModelName()`)
- **Firmware:** V0000.09.09K.P1124
- **SoC:** MTK9602 (`Hisense_GetChipSetName()`)
- **Region:** BRA
- **VIDAA OS:** U09.09 (`Hisense_GetOSVersion()`)
- **Browser:** Chromium 111.0.0.0 "odin", Linux armv7l (UA)
- **Reported by:** [@GabrielRoc](https://github.com/GabrielRoc) (own unit)

## Root — superwatch FaaS family (verified 2026-12-22)

**Root achieved, live-verified, and boot-persistent** on the owned unit:
session root via the superwatch chain, persistence via the native
`rc.d/rc.local → otaTest.sh` hook — cold-boot verified (hook fired 6.09 s
into boot, root SSH back at ~29 s uptime, no manual step). Full record:
[findings/04-root-ssh.md](findings/04-root-ssh.md),
[findings/05-boot-persistence.md](findings/05-boot-persistence.md).

```
pair (Sidee, modern profile, brand his)
  → fetcher service fetchFile places sw2.js + installer.ipk (uid 314)
  → POST /function/basic/fetch/sw2 — superwatch install 53 / uninstall 54
  → ipk_install.sh → opkg --force-reinstall → postinst Uid 0,
    CapEff 0000003fffffffff
  → key-only static ARMv7 dropbear 2022.83 on 8008 + iptables ACCEPT
```

- Proof: `ssh -p 8008` → `/proc/self/status` `Uid: 0` (the build has no
  `id` binary; this is a literal reading, not the indirect grade).
- Write surface: browser `fileWrite` **ungated** on this build; both
  hiutils `fileWrite` and fetcher `fetchFile` verified by marker readback
  ([findings/03](findings/03-write-surface.md)).
- **Delta vs the sister P1124 report:** `/etc/rc.d/rc.local` **exists**
  here and execs `/var/local/otaTest.sh` as root when present — the
  09.01O hook door is open on this unit (earlier "no rc.local" readings
  checked `/etc/rc.local`). busybox is present at `/usr/local/bin/busybox`.
- OTA: `upgradeFlag:"0"` (BRA) in `/OAD/AppUpgradeSwitch.json` (readable
  only as root), owner menu disable + router DNS block of
  `ota-tv.vidaahub.com`.
- Recon, mounts, SELinux (permissive), kernel/build evidence:
  [findings/02](findings/02-recon-ladder.md). Pairing:
  [findings/01](findings/01-pairing.md). Fingerprint:
  [findings/00](findings/00-fingerprint.md).

Teardown list (every write is on rw partitions; verified boot green):
[findings/04 § State on the TV now](findings/04-root-ssh.md).

## Modding layers (2026-12-22, owner-approved)

- **Ad/telemetry blocking — LIVE.** `vidaa-adblocker` on the TV
  (127.0.0.1:53, 230 837-host merged policy with new **-la family**
  rules), resolver pinned with AdGuard-default fallbacks, vendor debloat
  (10 `domain_list.json` endpoints emptied + log-service reporting off)
  with `.orig` backups and hook self-restore; DoH REJECT backstop.
  No vendor DoH lane on this build (`dohServers`/`dohDomains` empty).
  Streaming apps owner-confirmed working.
  [findings/06](findings/06-adblock-debloat.md).
- **Launcher Lane 4 (DirectFB) — TRIALED, INSTALLED, then REVERTED.**
  Trial/install/cold-boot/render/navigation all passed, but **every
  vendor-app launch was refused**: the BRA **Ginga** DTV middleware
  holds the shared app-status slot (`ginga=started`) and the broker's
  idle-status whitelist does not know it — a region gap (reference units
  are AU/NA/EU, no Ginga). Owner elected to revert; uninstall restored
  the stock home in place (no reboot), hook fragment and boot tweaks
  restored from manifest backups.
  [findings/07](findings/07-launcher-directfb.md),
  [findings/09](findings/09-launcher-revert.md).
- **Homebrew — 4 native apps installed, dormant.** native-starter
  (verified MTK9602), vidaa-doom, vidaa-gzdoom, vidaa-livetv-hdhr
  (experimental; need WADs / an HDHomeRun). They only run under the
  Lane 4 supervisor; receipts + teardowns remain for a future attempt.
  [findings/08](findings/08-homebrew.md).

## Identity

Collected with `launcher/fingerprint-full.html` on the owned unit
(handoff received 2026-12-22). See
[findings/00-fingerprint.md](findings/00-fingerprint.md).

| Field | Observed value |
| --- | --- |
| Retail model | 70A6K |
| `Hisense_GetModelName()` | `70A51HSV` |
| `Hisense_GetChipSetName()` | `MTK9602` |
| `Hisense_GetOSVersion()` | `U09.09` |
| `Hisense_GetFirmWareVersion()` | `V0000.09.09K.P1124` |
| Browser / arch | Chromium 111.0.0.0, armv7l (odin) |
| SSDP `transport_protocol` | not yet collected |

## Closest references in this repo

- [50C350LS / V0000.09.09M.P1124](../../50C350LS/V0000.09.09M.P1124/README.md)
  — sister P1124 build (MTK9602, U09.09, Brazil), root verified via the
  superwatch FaaS family; documents the P1124 deltas (fetcher is a service,
  no `rc.local`/`otaTest.sh`/`jsservice.system`, no `id`/`busybox`).
- [43A6K / V0000.09.09C.P0930](../../43A6K/V0000.09.09C.P0930/README.md)
  — same retail A6K family, older P0930 build; its `rc.local → otaTest.sh`
  hook is absent on P1124.
- [55A7KAU / V0000.09.09O.P1015](../../55A7KAU/V0000.09.09O.P1015/findings/02-root-ssh.md)
  — the 09.09 superwatch chain reference (install command 53/54).