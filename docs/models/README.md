# Model and firmware guides

This directory holds **model- and firmware-specific** root and modding guides.
A guide is published only for the exact model *and* firmware string it was
recorded on. Cross-model material lives in `docs/research/`.

Cross-model indexes: [tested-model matrix](../research/TESTED-MODELS.md) · [method inventory](../research/EXPLOITS.md) · [raw inventory.json](../research/inventory.json)

## Which guide applies to my TV?

Only the one whose **model and firmware both match**. Check the firmware string
in the TV's system information and compare it character by character.

| Model | Firmware | SoC class | Result | Persistence | Guides |
|---|---|---|---|---|---|
| `43A5FE` | `V0010.09.09A.P0930` (VIDAA `U07.51`, SDK 6.1.2) | MediaTek MTK9602 | root via browser path traversal + `otaTest.sh` boot hook; native Node v20; native UI debloat | `rc.local` hook, observed across cold reboots | [README](43A5FE/V0010.09.09A.P0930/README.md) |
| `50A51HUV` | `09.01O.P0813` (VIDAA `U09.01`, US/CAN) | MediaTek MTK9602 | root via browser `../` traversal + `otaTest.sh` boot hook; key-only SSH | `rc.local` hook, observed across boot | [README](50A51HUV/09.01O.P0813/README.md) · [FINDINGS](50A51HUV/09.01O.P0813/FINDINGS.md) |
| `50C350LS` (Toshiba OEM, `brand=tos`) | `V0000.09.09M.P1124` (VIDAA `U09.09`, SA/Brazil) | MediaTek MTK9602 | root via superwatch FaaS family (same as `09.09O` / `09.09D`); pairing requires `brand=tos`; fetcher is a service | **none automatic**; manual re-arm; not tested across reboot | [README](50C350LS/V0000.09.09M.P1124/README.md) |
| `HE40E5600FFWTS` | `V0100.01.00A.N0410` | MediaTek MT53xx / MT5863 class, ARMv7 Cortex-A53 | root via browser + loader shadow; key-only Dropbear SSH on 22; PTY | `HamService` wrapper; owner-verified across reboots (2026-11-04) | [README](HE40E5600FFWTS/V0100.01.00A.N0410/README.md) · [EVIDENCE](HE40E5600FFWTS/V0100.01.00A.N0410/EVIDENCE.md) · [MODDING](HE40E5600FFWTS/V0100.01.00A.N0410/MODDING.md) |
| `100U7Q` (`100U70QEVS`) | `V0000.09.60I.Q0813` (VIDAA `U09.60`, EU_A) | MediaTek MT9655, 32-bit ARM userland | root via `fetcher` write + package `postinst`; key-only root SSH on 8008; PTY | **none automatic**; re-arm with uninstall `83` + install `82` after each reboot | [README](100U7Q/V0000.09.60I.Q0813/README.md) · [EVIDENCE](100U7Q/V0000.09.60I.Q0813/EVIDENCE.md) · [MODDING](100U7Q/V0000.09.60I.Q0813/MODDING.md) |
| `65U70QEVS` (`65U7QE`) | `V0000.09.60I.Q0804` (VIDAA `U09.60`, EU_A/ESP) | MediaTek MT9655, **aarch64 native** (unlike the 32-bit 100U7Q) | 100U7Q chain confirmed on Q0804; aarch64 static Dropbear on 8008; ALV_BLOCK telemetry chain | **none automatic**; re-arm with uninstall `83` + install `82` | [README](65U70QEVS/V0000.09.60I.Q0804/README.md) |
| `75UR9S` | `V0000.09.60W.Q0624` (VIDAA `U09.0`, EU — Czech Republic) | MediaTek MT9655, 32-bit ARM userland | same chain as 100U7Q on the `09.60W` build; key-only root SSH on 8008; PTY | **boot-persistent** (verified 2026-11-06): `re_sshd` serviceList autostart service re-arms dropbear via the superwatch trigger at every cold boot | [README](75UR9S/V0000.09.60W.Q0624/README.md) |
| `43Q60SEVS` (`43E7DS`, serial type `43E7SE`) | `V0000.09.60W.Q0612` (VIDAA `U09.60`, EU_A) | MediaTek MTK9603 | root via the same fetcher write + package `postinst`; no Dropbear on this build; replicated on a second unit (ITA) with array-path read and native Home via the 75U8QTUK port | **vendor service manager** (`serviceList.json` entry + two-file service); on the second unit the service re-sends superwatch `83`/`82`, so root returns at every boot | [README](43Q60SEVS/V0000.09.60W.Q0612/README.md) · [01](43Q60SEVS/V0000.09.60W.Q0612/findings/01-second-unit-ita.md) |
| `43A5LE` (internal `43A60LEVS_0002`) | `V0000.09.60A.Q0707` (VIDAA `U09.60`, EU_A/ITA) | MediaTek MTK9603 | launcher only: pairing, page/WS, and home-watcher bounce verified; native `Appinfo.json` self-install blocked at `fileWrite` 503; root not attempted | external server (Lane 1); TV unchanged | [README](43A5LE/V0000.09.60A.Q0707/README.md) |
| `55U67LEVS` (`55U6LE` series) | `V0000.09.60A.Q0707` (VIDAA `U09.60`, region not read) | MediaTek MTK9603 | **one-shot uid-0 root verified** (2026-11-14): pairing (cert-CA-checked TLS) + array-path traversal + FaaS `fetcher` write + `/function/basic/fetch` exec as uid 314 + superwatch install `82` → opkg `postinst` as uid 0 (`CapEff 000001ffffffffff`) | none (one-shot proof; no boot persistence or shell armed) | [README](55U67LEVS/V0000.09.60A.Q0707/README.md) · [FINDINGS](55U67LEVS/V0000.09.60A.Q0707/findings/00-session-2026-11-14.md) |
| `65A70LAVT` (serial type `65A7NA`) | `V0000.09.60A.Q0707` (VIDAA `U09.60`, AU/EM_C) | MediaTek MTK9603 (`MT5896`) | root + boot-persistent SSH on 8008 via FaaS `fetchfile` write + `/var/local/otaTest.sh` symlink to `/APPS/boot_hook.sh` (bypasses `/var/local` `noexec`); unit died next day so treat as field report | `rc.local` → `/var/local/otaTest.sh` symlink to `/APPS` | [README](65A70LAVT/V0000.09.60A.Q0707/README.md) |
| `55A6NV` (platform `55A60QUV`) | `V0000.09.60L.Q0623` (VIDAA `U09.60`, BRA/AM) | MediaTek MTK9603 | Lane 1 external Home (via FaaS `fetchFile` workaround for `503 appconfig`), Lane 3 `alvidaa-55a60quv`, and key-only root SSH verified | **boot-persistent** (reversible `rc.local` hook; cold-boot SSH & native Home verified) | [README](55A60QUV/V0000.09.60L.Q0623/README.md) |
| `50A6Q` (`50A60QXVT`) | `V0000.09.61B.Q0721` (VIDAA `U09.61`, UAE/intl) | Novatek NT72690, aarch64 kernel + armhf userland | root via the vendor PFM debug framework (`DebugPowerup` gate → `pfm-manager.sh` evals `PFMCheck` lines as root); key-only Dropbear SSH on 2222 | **boot-persistent + self-healing** (10 s re-plant loop, 15 s firewall-strip loop) | [README](50A6Q/V0000.09.61B.Q0721/README.md) · [FINDINGS](50A6Q/V0000.09.61B.Q0721/FINDINGS.md) |
| `65U8HAU` (`65E83GAVT`, serial type `65U8H` / intl `65U8HQ`) | `V0000.06.29X.P0813` (VIDAA `U06.29`, AU / `EM_C` / `AUS`) | MediaTek MTK9900 (`aarch64`) | MQTT pairing + actions (`state`, `sourcelist`, `applist`, `launchapp`), launcher web UI + WS, and `WebSDK_*` / `Hisense_Get*` bridge surface verified; `/file/*` and `/hiSecurity/*` gated on LAN HTTP origins | n/a (launcher lane active; server-side `config.json` registration fallback) | [README](65U8HAU/V0000.06.29X.P0813/README.md) · [EVIDENCE](65U8HAU/V0000.06.29X.P0813/EVIDENCE.md) · [MODDING](65U8HAU/V0000.06.29X.P0813/MODDING.md) |
| `55A7KAU` (`55U66GAVT`) | `V0000.09.09O.P1015` (VIDAA `U09.09`, AU/AUS) | MediaTek MTK9602 | root over the superwatch chain (fetcher write → `sw2` → `ipk_install.sh`), same family as 100U7Q/75UR9S with `09.09O` constants | **boot-persistent** (`re_sshd` serviceList autostart, offline re-arm, verified 2026-11-06) | [README](55A7KAU/V0000.09.09O.P1015/README.md) · [EVIDENCE](55A7KAU/V0000.09.09O.P1015/EVIDENCE.md) · [MODDING](55A7KAU/V0000.09.09O.P1015/MODDING.md) |
| `55S7NEVS` (S7N family: 55U75LEVS / 65S7NAVS / 75S7NAVS same build) | `V0000.09.60X.Q0609` (VIDAA `U09.60`, EU) | MediaTek MTK9618 (`mt5879`), aarch64 Cortex-A72 | root via `fetcher` write + pkgmgr hook + vendor package path (same family as 100U7Q) — contributed docs-only by possibly_matt; payload not republished | **boot-persistent** (cold-boot re-fire verified 2026-11-03 on the contributor's unit; deep mirror in `/vendor/persist`) | [README](55S7NEVS/V0000.09.60X.Q0609/README.md) · [FINDINGS](55S7NEVS/V0000.09.60X.Q0609/findings/10-boot-chain.md) |
| `65U7H` (board `65A65GAVT`) | `V0000.06.29X.P0813` (VIDAA `U06.29X`, India/EM_C) | MediaTek MTK9900, aarch64 | bridge read/write verified (WebSDK file bridge, origin-gated to `vidaahub.com`, `../` traversal); MQTT pairing issues tokens but actions stay silent; **no exec door found — root not achieved (WIP)** | none — no root (WIP) | [README](65U7H/V0000.06.29X.P0813/README.md) |
| `50A7HAU` (`50A6GA`) | `V0000.06.12X.N1212` (VIDAA `U06.12`, AU) | MediaTek MTK9602, armv7l | fingerprint only, read-only recon; `transport_protocol` 3290 (newer handshake than the 3160 U6 report) | untested | [README](50A7HAU/V0000.06.12X.N1212/README.md) |
| `VS1140FE2_0407` (Toshiba-Vestel, brand `tve`) | `V0000.09.09R.Q0107` (VIDAA `U09.09`, EU/tve) | Novatek NT72690, aarch64 kernel + armhf userland | **root achieved** (2026-12-06): superwatch **commands 52/54/56/58** (`RunIpkClearBackup`/`Uninstall`/`RecreateSoftlink`/`Install`) — unquoted shell composition via knode FaaS; file bridge open (`HiUtils_createRequest` `writedata` param); no SSH/telnet/nc available, shell via HTTP polling | **boot-persistent** (kilby debug hook: `init_kilby.sh` `kilbyDebug=1` → `/OAD/start-kilby.sh` on writable ext4 `/vddt`; verified across 3 reboots) | [README](VS1140FE2_0407/V0000.09.09R.Q0107/README.md) · [01](VS1140FE2_0407/V0000.09.09R.Q0107/findings/01-superwatch-ipkclear-injection.md) · [02](VS1140FE2_0407/V0000.09.09R.Q0107/findings/02-kilby-debug-boot-hook.md) |
| `VS1165UD1_0400` (Toshiba / Vestel) | `V0000.06.10S.N1222` (VIDAA `U06.10`, EU_A) | MediaTek MT9602, ARMv7 | MQTT pairing working; alvidaa recon v8 returned empty responses from `WebSDK_createFileRequest`; browser root method unsuccessful; IPK prerequisites inconclusive; root not achieved | Not tested | [README](VS1165UD1_0400/V0000.06.10S.N1222/README.md) |
| `75U8QTUK` | `V0000.09.60I.Q0813` (VIDAA `U09.60`, UK/GBR) | MediaTek MTK9655, aarch64 kernel | [root achieved](75U8QTUK/V0000.09.60I.Q0813/README.md) — the 100U7Q fetcher → superwatch → IPK postinst chain armed (uid 0, CapEff `000001ffffffffff`), key-only SSH on 8008; native DOM Home installed and owner-verified (findings/07, /09, /10) | **verified** — the `re_sshd` service autostart re-armed SSH after a supervised reboot (uptime 84000 s → up again at uptime 16.39 s), [findings/11](75U8QTUK/V0000.09.60I.Q0813/findings/11-boot-persistence.md) | [README](75U8QTUK/V0000.09.60I.Q0813/README.md) · [EVIDENCE](75U8QTUK/V0000.09.60I.Q0813/EVIDENCE.md) · [MODDING](75U8QTUK/V0000.09.60I.Q0813/MODDING.md) |
| `32A35HUV` | `V0000.09.01O.P0814` (VIDAA `U09.01`, CAN) | MTK9602 | [root achieved](32A35HUV/V0000.09.01O.P0814/README.md) — the [50A51HUV reference chain](50A51HUV/09.01O.P0813/README.md) replayed unchanged on a second MTK9602 board: bridge traversal open, `fileWrite` of `/var/local/otaTest.sh`, proof hook logged `uid=0` at uptime ~6 s, dropbear 2025.88 key-only on 2222 | **verified** — `/etc/rc.d/rc.local` → `otaTest.sh` boot hook proven after a real power cycle (standby does not re-run `rc.local`) | [README](32A35HUV/V0000.09.01O.P0814/README.md) · [EVIDENCE](32A35HUV/V0000.09.01O.P0814/EVIDENCE.md) · [MODDING](32A35HUV/V0000.09.01O.P0814/MODDING.md) |
| `55E7QTUK` (internal `55E70QEVS_0002`, serial type `55E7QE`) | `V0000.09.09D.P1001` (VIDAA `U09.09`, UK/GBR) | MediaTek MTK9603, armv7 | **root achieved — boot-persistent** (2026-11-08, owner-authorized): launcher self-install verified; recon v1–v4; pre-root hook lane blocked by enforcing SELinux (first measured `09.09D` divergence); the superwatch chain fired instead — wire `4B-LE length+payload`, install id `53` / uninstall `54`, opkg `mtk9603`; static ARMv7 dropbear 2026.94 (own build; aarch64 ENOEXEC + MULTIUSER flag traps), keys-only `0.0.0.0:8008` with `-D authorized_keys dir`, `Uid 0` `CapEff 000001ffffffffff`; OTA freeze (DoH lane + ota CDN IP) first in the postinst, then adsfw ad block and a dnsmasq device resolver on the same boot-timed postinst | **boot-persistent** (`re_sshd` serviceList autostart, cold-boot verified 2026-11-08 via kernel sysrq; ad block + OTA freeze re-apply every cold boot). Every-boot DNS coverage has a same-day re-arm failure mode — see findings/09 for the states and the no-SSH recovery playbook | [README](55E7QTUK/V0000.09.09D.P1001/README.md) · [EVIDENCE](55E7QTUK/V0000.09.09D.P1001/EVIDENCE.md) · [MODDING](55E7QTUK/V0000.09.09D.P1001/MODDING.md) · [00](55E7QTUK/V0000.09.09D.P1001/findings/00-fingerprint.md) · [05](55E7QTUK/V0000.09.09D.P1001/findings/05-root-ssh.md) · [06](55E7QTUK/V0000.09.09D.P1001/findings/06-boot-persistence.md) · [09](55E7QTUK/V0000.09.09D.P1001/findings/09-device-dns-resolver.md) |
| `55U61KEVS` (retail `55U7KQ`) | `V0000.09.62C.Q0924` (VIDAA `U09.62`, EU_A/DEU) | MediaTek MTK9618, aarch64 kernel + armhf userland | root via `fetcher` write + superwatch `83`/`82` + IPK `postinst` (uid 0, `CapEff 0000003fffffffff`); key-only Dropbear on 8008 | **boot-persistent** (`re_sshd` serviceList autostart, verified across a cold boot) | [README](55U61KEVS/V0000.09.62C.Q0924/README.md) · [EVIDENCE](55U61KEVS/V0000.09.62C.Q0924/EVIDENCE.md) · [MODDING](55U61KEVS/V0000.09.62C.Q0924/MODDING.md) |
| `65U6KE` | `V0000.09.62C.Q0924` (VIDAA `U09.62`, EU_A/DEU) | MediaTek MTK9618, aarch64 kernel + armhf userland | Owner reported UID 0 on one unit | Root access returned after a cold boot without operator action | [README](65U6KE/V0000.09.62C.Q0924/README.md) · [EVIDENCE](65U6KE/V0000.09.62C.Q0924/EVIDENCE.md) · [MODDING](65U6KE/V0000.09.62C.Q0924/MODDING.md) · [01](65U6KE/V0000.09.62C.Q0924/findings/01-sni-ota-freeze.md) |
| `43A6K` (internal `43A53FEVS_0011`) | `V0000.09.09C.P0930` (VIDAA `U09.09`, EU_A) | DevKit MTK9602, armv7l | root via native file bridge + stock `otaTest.sh` hook; password/key SSH commands and SFTP on 2222; ordinary PTY remains broken | observed across kernel restart and owner Power-on without browser re-arm; separate mains-removal test unconfirmed | [README](43A6K/V0000.09.09C.P0930/README.md) |
| `43E7HQ` (internal `43A56FEVS`) | `V0000.09.09G.P0930` (VIDAA `U09.09` family, FR) | MediaTek MTK9602, armv7l | root via browser file bridge `../` + stock `otaTest.sh` hook (43A6K chain, SELinux permissive); native lane-3 Home on the generic contract | `rc.local` hook, observed across cold boot and `/bin/reboot` | [README](43E7HQ/V0000.09.09G.P0930/README.md) |
| `50U7DSE` (internal `50U73SEVS_01`, serial type `50U7SE`) | `V0000.09.62N.Q0923` (VIDAA `U09.62`, EU_A/DEU) | MediaTek MTK9618 (mt16587/mt5879), aarch64 kernel + armhf userland | root via `fetcher` write → superwatch 83/82 → IPK postinst uid 0; key-only static ARM32 Dropbear on 8008; native lane-3 Home (Free My TV 75U8QTUK adapter); browser self-install gated (503 appconfig) | **boot-persistent** (`re_sshd` serviceList autostart, re-arms ~30 s after each of two cold boots; native Home survives reboot byte-identically) | [README](50U7DSE/V0000.09.62N.Q0923/README.md) |
| `65E86GEVS` (serial type `65E8GE`) | `V0000.09.09O.P0930` (VIDAA `U09.09`, EM_B) | MediaTek MTK9618 (`mt5879`), aarch64 kernel + armhf userland | **root achieved** (2026-10-24): superwatch **command 55 `RunIpkRestoreCommand`** — the restore path composes a shell command from the pkg name **unquoted** (`$(...)` evaluated by root `/bin/sh`); a different command id and an *injection* (not postinst-policy) subclass vs the install-id chains (83/82, 53/54); file bridge open both ways (no 503); launcher Home = `tv.vidaa.app.operationui` (AppId `launcher`), pairing/native Home untested | writable-service boot hook (payload withheld); vendor defect remains after our cleanup | [README](65E86GEVS/V0000.09.09O.P0930/README.md) · [01](65E86GEVS/V0000.09.09O.P0930/findings/01-superwatch-restore-injection.md) · [02](65E86GEVS/V0000.09.09O.P0930/findings/02-permission-gate-bypass.md) · [03](65E86GEVS/V0000.09.09O.P0930/findings/03-operationui-launcher.md) |
| `65A67GEVS` (serial type `65A67GE`) | `V0000.09.09O.P0930` (VIDAA `U09.09`, EU_A/DEU) | MediaTek MTK9618 (`mt5879`), aarch64 kernel + armhf userland | **root confirmed (2026-11-28, non-persistent proof) + Lane 3 native Home verified:** same superwatch **command 55 `RunIpkRestoreCommand`** unquoted injection as 65E86GEVS -> benign `$(...)` ran as `Uid 0`; file bridge open, fetcher write uid 314, socket `root:superwatch` 0660 gid 616; Lane 3 `free-my-tv-09o` installed (`app.js` byte-identical to `75U7KQ`, md5 `8131f9a4…`), renders, launches Prime Video, shelf curation works; pairing/lane-1 untested | no root boot persistence (proof only); Lane 3 native Home persists across full power cycle (backed up under `/var/local/alvidaa/backup/`) | [README](65A67GEVS/V0000.09.09O.P0930/README.md) · [EVIDENCE](65A67GEVS/V0000.09.09O.P0930/EVIDENCE.md) · [MODDING](65A67GEVS/V0000.09.09O.P0930/MODDING.md) |
| `75U7KQ` (internal `75U63KAVS`, serial type `75U6KX`) | `V0000.09.09O.P0930` (VIDAA `U09.09`, EU_A/CZE) | MediaTek MTK9618, operation-ui **CHB** | **owner session (2026-11-25/26):** `tools/u7q` fetcher → superwatch **53/54** → IPK postinst; key-only Dropbear on 8008; lane-3 **`free-my-tv-09o`** (`getCurrentShowApps`, not `getAppList`) | **boot-persistent** (`re_sshd` + cold-boot SSH verified); matrix row [`V0000.09.09O.P0930`](../research/inventory.json) (`gh:aleskxyz`) | [README](75U7KQ/V0000.09.09O.P0930/README.md) |
| `55U65QEVS` (retail `55U7QTUK`, serial type `55U6QE`) | `V0000.09.60A.Q0602` (VIDAA `U09.60`, EU_A/GBR) | MediaTek MTK9618, aarch64 kernel / 32-bit ARM userland | root via fetcher → superwatch 83/82 → IPK postinst uid 0; static armv7 dropbear on `:2222` (key-only), Node shell on `:8008` | `BaseService` serviceList autostart, re-arms the install at every boot; observed across a power cycle | [README](55U65QEVS/V0000.09.60A.Q0602/README.md) |
| `65A85QEVS` (internal `65A8QE`) | `V0000.09.60A.Q0602` (VIDAA `U09.60`, EU_A/CZE) | MediaTek MTK9618, aarch64 kernel / 32-bit ARM userland | root via fetcher → superwatch 83/82 → IPK postinst uid 0; root shell is the vendor Node runtime on `:8008` (no cross-compiled binary, busybox has no `nc`) | PFM lane (`DebugPowerup` + `pfmParse/PFMCheck`, eval'd as uid 0) with self-replant after the vendor wipe; cold boot pending | [README](65A85QEVS/V0000.09.60A.Q0602/README.md) · [FINDINGS](65A85QEVS/V0000.09.60A.Q0602/FINDINGS.md) |
| `100U7SAU` (`100U7QE`) | `V02.09.50U.Q0311` (OperationUI `9.05.00`, AU) | MediaTek MT9655, aarch64 kernel + aarch64 userland | pairing, lane 2 (retired), lane 3 native Home (75U8QTUK adapter), and boot-persistent key-only root SSH on 8009 via fetcher → superwatch → opkg postinst | **boot-persistent** (`re_sshd` BaseService + `serviceList.json` autoStart, verified across two cold boots) | [README](100U7SAU/V02.09.50U.Q0311/README.md) |
| `85U7SE` (UR8S) | `V0000.09.62M.Q0921` (VIDAA `U09.62`, AU) | MediaTek MTK9655 (`MT5896`, aarch64 kernel + arm32 userland) | root via fetcher write → superwatch → IPK `postinst` (uid 0, full CapEff); aarch64 static Dropbear key-only on 8008 + SFTP; OTA uid-304 block | **boot-persistent** (`re_sshd` serviceList autostart, verified across cold reboot) | [README](85U7SE/V0000.09.62M.Q0921/README.md) · [EVIDENCE](85U7SE/V0000.09.62M.Q0921/EVIDENCE.md) · [MODDING](85U7SE/V0000.09.62M.Q0921/MODDING.md) |
| `65UR9S` (UR9S family, sibling of the `75UR9S`) | `V0000.09.60V.Q0618` (VIDAA `U09.60`, region not read) | MediaTek MTK9655, 32-bit ARM userland | root via fetcher FaaS write → superwatch `83`/`82` → IPK `postinst` uid 0; root shell is the vendor Node runtime on `:8008` (no sshd, no dropbear, no nc/wget/curl, busybox without an `nc` applet) | **boot-persistent** (`re_sshd` serviceList autostart, verified 2026-11-22 across a real reboot — channel armed ~31 s after boot, no browser and no operator action) | [README](65UR9S/V0000.09.60V.Q0618/README.md) · [01](65UR9S/V0000.09.60V.Q0618/findings/01-recon.md) · [02](65UR9S/V0000.09.60V.Q0618/findings/02-install-chain.md) · [03](65UR9S/V0000.09.60V.Q0618/findings/03-root-and-persistence.md) |
| `55U61KEVS` (retail `55U7KQ`) | `V0000.07.50T.N1222` (VIDAA `U07.50`, EU_A/DNK) | MediaTek MTK9618, aarch64 kernel / 32-bit ARM userland | root via FaaS `require` execution as uid 314 + noexec symlink boot hook (`/var/local/otaTest.sh` → `/APPS` script); key-only Dropbear 2022.83 on 8008 | **boot-persistent** (rc.local runs the hook every boot; verified across a cold boot; 8008 ACCEPT re-applied every 30 s) | [README](55U61KEVS/V0000.07.50T.N1222/README.md) · [EVIDENCE](55U61KEVS/V0000.07.50T.N1222/EVIDENCE.md) · [MODDING](55U61KEVS/V0000.07.50T.N1222/MODDING.md) · [01](55U61KEVS/V0000.07.50T.N1222/findings/01-recon.md) · [02](55U61KEVS/V0000.07.50T.N1222/findings/02-exec-as-314.md) · [03](55U61KEVS/V0000.07.50T.N1222/findings/03-root-chain.md) |
| `85U75LEVS` (serial type `85U7LE`) | `V0000.09.61B.Q0704` (VIDAA `U09.61`, `EU_B`/RUS) | MediaTek MTK9618, aarch64 kernel (`5.4.302`) + 32-bit ARM userland | root via `basic/fetcher` write → superwatch `83`/`82` → IPK `postinst` (uid 0, `CapEff 0000003fffffffff`); patched static ARMv7 Dropbear 2022.83 key-only on `:22` with PTY; verified boot green | **boot-persistent** (`re_sshd` serviceList autostart, verified 2026-11-27 across `/sbin/reboot` — SSH back ~45–50 s after boot, no browser) | [README](85U75LEVS/V0000.09.61B.Q0704/README.md) |
| `55U77SL` (internal `55U73SEVS_26`, serial type `55U7SE`) | `V0000.09.60B.Q0516` (VIDAA `U09.60`, `EU_B`/RUS) | MediaTek MTK9618 (`mt5879`), aarch64 kernel (`5.4.302`) + 32-bit ARM userland | root via `basic/fetcher` write → superwatch `83`/`82` → opkg `postinst` (uid 0, `CapEff 0000003fffffffff`); key-only static ARMv7 Dropbear 2022.83 on `:8008`; lane-3 native Home (`free-my-tv-75u8qtuk` via `65a85qevs` profile, byte-identical CHB `app.js`) | **boot-persistent** (`re_sshd` serviceList autostart re-arms ~30 s after each of two cold boots; native Home survives cold boot) | [README](55U77SL/V0000.09.60B.Q0516/README.md) · [EVIDENCE](55U77SL/V0000.09.60B.Q0516/EVIDENCE.md) · [MODDING](55U77SL/V0000.09.60B.Q0516/MODDING.md) |
| `55U8KQ` (internal `55E86GEVS`, serial type `55E8GE`) | `V0000.09.62C.Q0924` (VIDAA `U09.62`, `EU_A`/UKR) | MediaTek MTK9618, aarch64 kernel (`5.4.302`) + armhf userland | root via `basic/fetcher` write → superwatch `83`/`82` → IPK `postinst` (uid 0, `CapEff 0000003fffffffff`); static ARMv7 Dropbear 2022.83 with `-s` on `:8008`; pages opened in the TV browser by an already-paired Home Assistant (`vidaa.launch_app`), so no second MQTT client | **boot-persistent** (`re_sshd` serviceList autostart; re-armed after a vendor `reboot` and after a later boot the same day — dropbear running 12 s after boot; mains cycle not claimed) | [README](55U8KQ/V0000.09.62C.Q0924/README.md) · [EVIDENCE](55U8KQ/V0000.09.62C.Q0924/EVIDENCE.md) · [MODDING](55U8KQ/V0000.09.62C.Q0924/MODDING.md) · [01](55U8KQ/V0000.09.62C.Q0924/findings/01-root-chain.md) · [02](55U8KQ/V0000.09.62C.Q0924/findings/02-boot-persistence.md) · [03](55U8KQ/V0000.09.62C.Q0924/findings/03-pages-and-runtime.md) · [04](55U8KQ/V0000.09.62C.Q0924/findings/04-ota-and-resolver.md) |

| `43Q60QUV` (retail `43Q6QV`) | `V0000.09.60L.Q0623` (VIDAA `U09.60`, BRA / AM) | MediaTek MTK9603, armv7l | root via app-context `fetcher` write → superwatch socket → IPK `postinst` (uid 0, `CapEff 000001ffffffffff`); key-only static ARMv7 Dropbear on 2222 and Node shell on 8008; lane-3 native Home (`deskbox-home`) renders in `SystemUI` | **boot-persistent** via a `resvc` service in `tv.vidaa.jsservice.basic/CHA/services` that re-arms uninstall/install every boot; observed across software reboots, mains cycle untested | [README](43Q60QUV/V0000.09.60L.Q0623/README.md) · [EVIDENCE](43Q60QUV/V0000.09.60L.Q0623/EVIDENCE.md) · [MODDING](43Q60QUV/V0000.09.60L.Q0623/MODDING.md) |
| `43E70QEVS` (retail `43Q6Q`) | `V0000.09.60W.Q0612` (VIDAA `U09.60`, IND / EM_C) | MediaTek MTK9603 | untested (pairing, Lane 1 launcher, and `basic/fetcher` uid 314 write verified; direct `fileWrite` 503 gated) | none (no root attempted) | [README](43E70QEVS/V0000.09.60W.Q0612/README.md) · [EVIDENCE](43E70QEVS/V0000.09.60W.Q0612/EVIDENCE.md) · [MODDING](43E70QEVS/V0000.09.60W.Q0612/MODDING.md) |
| `55U70QEVS` | `V0000.09.60I.Q0804` (VIDAA `U09.60`, EU_A (PRT)) | MediaTek MTK9655 (aarch64 native) | 100U7Q chain (fill_passwd patch mandatory); key-only Dropbear :8008 | boot-persistent (re_sshd autostart, verified cold reboot) | [README](55U70QEVS/V0000.09.60I.Q0804/README.md) · [EVIDENCE](55U70QEVS/V0000.09.60I.Q0804/EVIDENCE.md) · [MODDING](55U70QEVS/V0000.09.60I.Q0804/MODDING.md) |
| `55A56FEVS` | `V0000.06.12K.N1213` (VIDAA `U06.12`, FR) | Novatek `NT72671D` | untested (no root attempted; legacy 2018 RemoteNOW cert + MQTT works, Lane 1 canvas loads, self-install blocked — `WebSDK_createFileRequest` `fileRead` returns empty string independent of origin) | none (read-only session; nothing written to TV) | [README](55A56FEVS/V0000.06.12K.N1213/README.md) · [EVIDENCE](55A56FEVS/V0000.06.12K.N1213/EVIDENCE.md) · [MODDING](55A56FEVS/V0000.06.12K.N1213/MODDING.md) |
| `32A4Q` | `V0008.09.60U.Q0609` (VIDAA `U09.60`, EU_A) | NT72690 | Not attempted | Not tested | [README](32A4Q/V0008.09.60U.Q0609/README.md) · [EVIDENCE](32A4Q/V0008.09.60U.Q0609/EVIDENCE.md) · [MODDING](32A4Q/V0008.09.60U.Q0609/MODDING.md) |
| `55M650ME` | `V0000.09.09C.P0930` (VIDAA `U09.09`) | MTK9602 (armv7l) | root via the stock `rc.local` → `/var/local/otaTest.sh` hook (write under `/var/local` verified); no OpenSSH and no dropbear, so the root lane is the `vidaa-su` daemon (shell 2323 + adb-shaped command lane 2324); lane-3 native Home (`alvidaa` variant) installed and seen rendering; the wall clock is right because the timezone is **detected from the TV's own public IP** and the Home reads the engine's (system-zone) clock, not the vendor's market clock | **boot-persistent** (rc.local runs the hook every boot; verified 2026-12-08; the hook is v7 and names the two current projects, `vidaa-su` and `vidaa-adblocker`; the on-TV DNS filter and the resolver pin are re-applied by the hardening loop) | [README](55M650ME/V0000.09.09C.P0930/README.md) · [EVIDENCE](55M650ME/V0000.09.09C.P0930/EVIDENCE.md) · [MODDING](55M650ME/V0000.09.09C.P0930/MODDING.md) |
| `55M650ME` | `V0000.09.62Q.Q1012` (VIDAA `U09.62`, ?) | MTK9602 (armv7l) | root via the stock `rc.local` → `/var/local/otaTest.sh` hook (unchanged from 09.09; the daemon, the on-TV DNS filter, the firewall rules and the resolver pin all came back through the update, verified 2026-12-17 12:26); no OpenSSH and no dropbear, so the root lane is the `vidaa-su` daemon (shell 2323 + adb-shaped command lane 2324); the update moved the launcher bundle into the app package (`/APPS/pkgs/tv.vidaa.app.operationui/CHA/…`) and renamed the app service's keys, so the lane-3 native Home was rebuilt against the new stock — it now lists the apps and **launches** them (owner-verified 2026-12-17) | **boot-persistent** (`rc.local` runs the hook every boot; the hook survived the OTA; the hardening loop is v15 and *resolves* the launcher bundle path instead of assuming one) | [README](55M650ME/V0000.09.62Q.Q1012/README.md) · [EVIDENCE](55M650ME/V0000.09.62Q.Q1012/EVIDENCE.md) · [MODDING](55M650ME/V0000.09.62Q.Q1012/MODDING.md) |
| `50A6GV` | `V0015.09.01X.P0819` (VIDAA `U09.01`, US (MEX)) | MTK9602 | [root achieved](50A6GV/V0015.09.01X.P0819/README.md) — the [50A51HUV reference chain](50A51HUV/09.01O.P0813/README.md) replayed unchanged on a third MTK9602 board: bridge traversal open, `fileWrite` of `/var/local/otaTest.sh`, key-only dropbear on 2222 (busybox+dropbear cross-compiled from source with `zig cc`, three toolchain-side build fixes documented) | **verified** — `rc.local` → `otaTest.sh` boot hook proven after a real power cycle; hook removed and TV returned to stock root state after reporting | [README](50A6GV/V0015.09.01X.P0819/README.md) · [EVIDENCE](50A6GV/V0015.09.01X.P0819/EVIDENCE.md) · [MODDING](50A6GV/V0015.09.01X.P0819/MODDING.md) |

New guides start from [_TEMPLATE.md](_TEMPLATE.md), which carries the
fingerprint, the evidence labels and the required *What this guide includes
and leaves out* section.

This table is hand-maintained; the [tested-model matrix](../../README.md#tested-models)
is generated from `inventory.json` and wins if the two disagree. `scripts/check.sh`
fails if a guide exists here without a row.

These chain families are **different and not interchangeable** (see [EXPLOITS.md](../research/EXPLOITS.md) for the full catalogue):

| | 50A51HUV (`09.01O`) | HE40 (`01.00A`) | 100U7Q / 75UR9S / `09.60+` | 50A6Q (Novatek `09.61B`) | 65E86GEVS / VS1140FE2 |
|---|---|---|---|---|---|
| Entry point | browser file bridge `../` | browser runs as root; file-API whitelist bypass | app-context FaaS `fetcher` write + privileged `superwatch` socket | vendor PFM debug gate (`DebugPowerup`) | FaaS write + `superwatch` unquoted command injection (`55` or `52`/`54`/`56`/`58`) |
| Root execution | `rc.local` `otaTest.sh` hook | shadow library `DT_INIT` in the browser | IPK `postinst` via the root package daemon | `pfm-manager.sh` evals `PFMCheck` as root | shell command composition in root `superwatch` |
| Boot persistence | `rc.local` hook (or `/APPS` symlink when `noexec`) | `HamService` wrapper | `re_sshd` / `resvc` serviceList autostart (or manual re-arm) | self-healing PFM re-plant loop | service autostart / `kilbyDebug` hook |
| Recovery | remove hook + reboot | `rollback.sh` + reboot | uninstall `83` + remove `re_sshd` + reboot | remove `PFMCheck` / `DebugPowerup` | remove hook/service + reboot |

For rooted TVs that ship neither SSH nor `adb`, see [tools/vidaa-su/](../../tools/vidaa-su/README.md).

The 50A51HUV entry is the original MTK9602 record; it shares no steps with the
other two. Do not apply one model's paths to another.

**75UR9S is the same chain as 100U7Q**, not a fourth one — same entry point,
same `postinst`, same 8008 daemon. Only the FaaS package that hosts `fetch`
differs (`tv.vidaa.jsservice.basic` instead of `...system`). Read the 100U7Q
guide first, then the [75UR9S deltas](75UR9S/V0000.09.60W.Q0624/README.md).

**43Q60SEVS is the same entry point again** (fetcher write → `/function` exec →
superwatch install), on MTK9603. What differs is the exit: this build ships no
Dropbear, so persistence comes from the vendor's own service manager instead of
a shipped daemon. See the [43Q60SEVS guide](43Q60SEVS/V0000.09.60W.Q0612/README.md).

## How to read the labels

Every guide uses the same vocabulary:

| Label | Meaning |
|---|---|
| **CONFIRMED live (recorded)** | the author's record reports a device observation, usually with output or an artifact. A record claim, not an independent re-test. |
| **CONFIRMED host/build** | reproduced on a build host, not on the TV. |
| **owner-verified** | stated by the device owner after the record; no file in the record set contains the observation. |
| **documented code** | quoted device source/configuration or a build recipe. |
| **UNVERIFIED** | not tested, or explicitly open. Never a recipe. |
| **DEAD END** | tried and rejected; listed so nobody repeats it. |

The HE40 and 100U7Q pages carry an EVIDENCE.md claim matrix with a `file:line`
basis and short quotes; the 50A51HUV record uses FINDINGS.md as its lab-notebook
index. The README page carries the procedure. The MODDING page carries the
system layout and the modding surface, with its own verified/unverified table.

## Ground rules

These guides are for **hardware you own**, on your own LAN.

- **No flashing, no `.pkg`, no UART, no case opening** is the design property of
  these chains. Read-only partitions stay untouched; verified boot stays green.
- **No vendor binaries and no keys are shipped.** Payloads and SSH binaries are
  rebuilt from your own device and the documented patches. Private keys never
  leave your machine.
- **Keep a recovery path.** A root shell or command loop is the way back from a
  broken UI or boot hook. Do not close it until you are done.
- **One change at a time.** Back up every file you replace. Reboot to test.
- **Do not expose debug interfaces to the internet.** The HE40 recon server is
  unauthenticated and drives a root browser; the SSH daemons are key-only root
  access on your LAN.
- **A failed observation applies to one route and one device.** It is not proof
  that a firmware is safe in general.

See [SECURITY.md](../../SECURITY.md) for the disclosure stance and
[AGENTS.md](../../AGENTS.md) if an AI session is doing the work.

## Tools

The scripts referenced by the guides live under [tools/](../../tools/):

| Tree | Contents |
|---|---|
| [tools/he40/](../../tools/he40/) | USB prep, recon server/page, payload and Dropbear builds, TV-side deploy/verify/rollback, templates |
| [tools/u7q/](../../tools/u7q/) | pairing, installer and trigger scripts, install/trigger pages, FaaS helper |
| [tools/fw/](../../tools/fw/) | firmware inventory/map/OTA tooling (not used by the device chains) |
| [tools/tvshell.py](../../tools/tvshell.py) | generic SSH wrapper |
| [tools/deploy-overlay.sh](../../tools/deploy-overlay.sh) | launcher deployment helper |

`tools/*/bin` and `tools/*/tools/pub` are **drop points**, not binary
distributions. Build or supply your own.

## Contributing a model

Add the model to [inventory.json](../research/inventory.json) first, then report
the method result in [exploits.json](../research/exploits.json) — the generated
tables in the repository README and [EXPLOITS.md](../research/EXPLOITS.md) come
from those files. A model guide is worth writing only when the firmware string
is exact and the observations are separable from the inferences. Follow the
status vocabulary above; keep unknowns unknown.
Field definitions for a device report:
[TESTED-MODELS.md](../research/TESTED-MODELS.md).
## Attribution

The 50A51HUV / MTK9602 research and original write-up is by
[@carteakey](https://github.com/carteakey). The HE40 and 100U7Q research is by
[@oOHiyoriOo](https://github.com/oOHiyoriOo); the sanitized source notes are
included under each model's `source/` directory. The guides themselves are
original English text under the repository's MIT license — see
[LICENSE](../../LICENSE).
