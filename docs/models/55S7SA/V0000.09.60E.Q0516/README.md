# 55S7SA / V0000.09.60E.Q0516 — root achieved + boot-persistent (MTK9618, EU_A/CHE)

- **Model:** `55S7SA` (internal `55S7SAVS_01`, serial type `55S7SA`)
- **Firmware:** `V0000.09.60E.Q0516` (ModelInfo `SwVersion = V01.09.60E.Q0516`, kernel build date 2026-05-16)
- **SoC:** MediaTek `MTK9618` (`mt5879`; aarch64 kernel `5.4.302` with 32-bit ARM / armhf userland)
- **Region / Country:** `EU_A` / `CHE`
- **VIDAA OS:** `U09.60` (API `3.0.1`)
- **Browser:** Chromium 111 (`SurfMaster/6.1.0`, aarch64 UA)
- **Reported by:** `gh:Eisenfisch`

**Status:** 2026-12-26, owner's own unit. Root SSH (key-only Dropbear on 8008)
achieved via the 09.60 MTK9618 `fetcher` → superwatch → IPK `postinst` chain and
**boot persistence verified across two cold boots** (`re_sshd` serviceList
autostart re-arms Dropbear ~25 s after the service starts). No pairing, launcher
or MQTT client was needed for the chain: the install page ran in the TV's own
browser.

> **Applies to `55S7SA` (internal `55S7SAVS_01`, serial type `55S7SA`) running
> `V0000.09.60E.Q0516` (ModelInfo `SwVersion = V01.09.60E.Q0516`), MediaTek
> MTK9618 (`mt5879`), kernel `5.4.302` aarch64 with 32-bit ARM (armhf) userland,
> VIDAA `U09.60`, API `3.0.1`, region `EU_A` country `CHE`.** The closest
> documented sibling is [55U77SL / V0000.09.60B.Q0516](../../55U77SL/V0000.09.60B.Q0516/README.md)
> — same `Q0516` branch, one point-release letter apart. The chain is the same
> family as the 09.60 builds [55U65QEVS](../../55U65QEVS/V0000.09.60A.Q0602/README.md),
> [65A85QEVS](../../65A85QEVS/V0000.09.60A.Q0602/README.md) and
> [75UR9S](../../75UR9S/V0000.09.60W.Q0624/README.md).

> **Contributed by [@Eisenfisch](https://github.com/Eisenfisch) (unit owner, own
> LAN).** Read-only fingerprint from the TV browser, read-only preflight before
> the first write, then the sibling 09.60 chain. Docs and JSON only.

## What the chain rests on

1. **Write primitive.** `vowOS.service.syncExecute("basic/fetcher",
   {api:"fetchFile"})` writes as uid 314 into existing `/APPS` paths. The FaaS
   fetch dir `…/tv.vidaa.jsservice.basic/CHA/functions/fetch/` exists and holds
   `fetchfile.js` (newer axios/AbortController/rate-limited version); the
   system package has no `functions/fetch` on this build. `hiutils.fileRead`
   traversal works with a one-element **array** path (`path:["../proc/uptime"]`).
2. **Superwatch install path.** `/var/run/superwatch_socket` accepts commands
   `83` (uninstall) and `82` (install) from the app context (replies `90:0`,
   `91:0`); the vendor `opkg` runs the IPK `postinst` as **uid 0**
   (`CapEff 0000003fffffffff`).
3. **IPK `Architecture:`** is `mtk9618`; `opkg` unpacks `data.tar.gz` under
   `/APPS/pkgs`, so the `postinst` moves the binaries into `/APPS/.re_sshd`.
4. **Root shell.** Key-only static ARMv7 (musl) Dropbear 2022.83 on
   `0.0.0.0:8008` with the `fill_passwd()` patch and the `/etc/shells` →
   `/APPS/shell` literal; `ACCEPT tcp dpt:8008` is inserted in
   `FIREWALL_IN_EULAON` and `INPUT` (iptables at `/usr/local/bin/iptables`).
5. **Boot persistence.** `re_sshd` service in
   `tv.vidaa.jsservice.basic/CHA/services/` plus one `serviceList.json`
   `autoStart` entry. Started as uid 314, it re-sends `83`/`82`; the `postinst`
   restarts Dropbear and re-adds the RAM-only iptables rules. No boot-chain or
   `/etc` writes; `/` and `/application` stay `erofs ro` (dm-verity green).
6. **No MQTT pairing needed.** The install page runs in the TV's own browser;
   the RemoteNow MQTT service on port 36669 is not involved.

## What was measured

| Claim | Evidence | Source |
| --- | --- | --- |
| Fingerprint: model / serial type / FW / SoC / region / country / kernel | verified | [EVIDENCE.md](EVIDENCE.md) |
| Bridge surface: 95 `Hisense_*` getters, no `WebSDK_*`; `wss://localhost:9888` opens, `http://localhost:9009` answers (`sdkVersion 1.5.0`); SSDP `:3366` `dd.xml` stub (no `transport_protocol`); TCP 36669 open | verified | [EVIDENCE.md](EVIDENCE.md) |
| Read-only preflight: array-path `fileRead` (`../proc/uptime`, `../proc/version`, `../proc/mounts`, `ModelInfo.ini`, opkg status, `serviceList.json`); `…/CHA/functions/fetch/` = EISDIR with `fetchfile.js`; system fetch dir = ENOENT; stock `serviceList.json` = `ipchandler`/`tvinfo`/`hiutils`/`fetcher` | verified | [EVIDENCE.md](EVIDENCE.md) |
| `basic/fetcher` `fetchFile` wrote `sw2.js` + `installer.ipk` as uid 314 (`download finished`); `sw2.js` read back (contains `superwatch_socket`) before the trigger | verified | [EVIDENCE.md](EVIDENCE.md) |
| Superwatch `83`/`82` replied `90:0` / `91:0`; `postinst` ran as uid 0 (`Uid: 0 0 0 0`, `CapEff: 0000003fffffffff`) | verified | [EVIDENCE.md](EVIDENCE.md) |
| Root SSH on 8008 as uid 0, full `CapEff`, PTY; `/` and `/application` remain `erofs ro` | verified | [EVIDENCE.md](EVIDENCE.md) |
| Boot persistence: `/sbin/reboot`; boot 1 `re_sshd start pid=2844 uid=314` (13:30:56Z) → `attempt 1 uninstall=[90:0] install=[91:0]` (13:31:16Z) → `ARMED: dropbear up` (13:31:21Z); boot 2 same sequence with `pid=2813` (13:37:20Z → 13:37:46Z), `:1F48` LISTEN and firewall rules restored | verified | [EVIDENCE.md](EVIDENCE.md) |
| Key-only auth: password / keyboard-interactive refused (`Permission denied (publickey)`) | verified | [EVIDENCE.md](EVIDENCE.md) |
| OTA off on the unit (stock): `/OAD/AppUpgradeSwitch.json` `upgradeFlag "0"`, `nightupdate.ini` all `dcm_update=0` | verified | [EVIDENCE.md](EVIDENCE.md) |
| Pairing, Lane 1 launcher, Lane 3 native Home, DirectFB | untested (not attempted) | – |

## What this guide includes and leaves out

| Included | Left out |
| --- | --- |
| the fingerprint and firmware constants | packaged IPK payloads |
| the chain at the architecture level (09.60 MTK9618 family) | the exact arming command sequence and persistence service source |
| the evidence for each claim (preflight, POSTINST identity, boot trace) | turnkey arming scripts and the Dropbear binary |
| the teardown path and build/modding traps | unit identifiers (IP, MAC, serial, device ID), keys, vendor binaries |

The line falls where it does because the chain properties are public while the
artefacts that execute them are not — see the repository's
[publication policy](../../../DISCLOSURE.md).

## Teardown

```sh
S=/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services
# 1. persistence off (pristine copy kept next to the file, md5 8ad68a4d…)
cp -p $S/serviceList.json.pristine $S/serviceList.json
rm -rf $S/re_sshd
# 2. stop Dropbear and remove the payload
kill "$(cat /APPS/.re_sshd/dropbear.pid)"
rm -rf /APPS/.re_sshd /APPS/shell /APPS/installer.ipk
rm -f $S/../functions/fetch/sw2.js
# 3. firewall rules (RAM only; a reboot clears them)
/usr/local/bin/iptables -D FIREWALL_IN_EULAON -p tcp --dport 8008 -j ACCEPT
/usr/local/bin/iptables -D INPUT -p tcp --dport 8008 -j ACCEPT
# 4. unregister the package (or superwatch 83 while sw2.js is still present)
/usr/local/bin/opkg remove re.installer 2>/dev/null
reboot
```

After the reboot the unit is back to stock; `/dev/ptmx` modes and iptables are
recreated by the kernel.

## Open items

- One unit only. The point-release letter (`09.60E` vs the documented `09.60B` /
  `09.60A`) is the main risk for the next reader — run the read-only preflight
  first.
- Browser `fileWrite` (`503 appconfig`) was not probed on this build; pairing,
  Lane 1, launcher and Lane 3 native Home were not exercised.
- `transport_protocol` is not exposed (the `dd.xml` on `:3366` is a stub).
- An OTA could change the fetcher permission block; OTA is off on this unit
  (`upgradeFlag "0"`) and should stay off.

## Cross-reference

- Siblings: [55U77SL / 09.60B.Q0516](../../55U77SL/V0000.09.60B.Q0516/README.md) ·
  [55U65QEVS / 09.60A.Q0602](../../55U65QEVS/V0000.09.60A.Q0602/README.md) ·
  [65A85QEVS / 09.60A.Q0602](../../65A85QEVS/V0000.09.60A.Q0602/README.md) ·
  [75UR9S / 09.60W.Q0624](../../75UR9S/V0000.09.60W.Q0624/README.md) ·
  [75U8QTUK / 09.60I.Q0813](../../75U8QTUK/V0000.09.60I.Q0813/README.md) ·
  [55S7NEVS / 09.60X.Q0609](../../55S7NEVS/V0000.09.60X.Q0609/README.md) ·
  [55U61KEVS / 09.62C.Q0924](../../55U61KEVS/V0000.09.62C.Q0924/README.md)
- Method catalogue: [EXPLOITS.md](../../../research/EXPLOITS.md)
- Publication policy: [DISCLOSURE.md](../../../DISCLOSURE.md)
