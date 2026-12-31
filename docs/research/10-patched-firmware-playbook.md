# Firmware comparison and patched-firmware playbook — MTK9603 / 09.60V

> Consolidated lane map for firmware generations where the `../` file-bridge
> escape is closed. Community-maintained: every probe result lands here by
> PR. Primitives with full detail live in modules 03–07.

## Generation status

<!-- INVENTORY:START -->
| Generation | SoC | Traversal (`../`) | `fileWrite` | Identity gate | euladpp | Root | Source |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 09.01O.P0813 (50A51HUV, US/CAN) | MTK9602 | open | open | n-a | armed | achieved | [@carteakey](https://github.com/carteakey) |
| 09.60X.Q0609 (2026-06) (55S7NEVS (MT9618 unit; S7N board family — same build covers 55U75LEVS / 65S7NAVS / 75S7NAVS), EU) | MTK9618 | untested | untested | untested | untested | achieved | [u/possibly_matt](https://reddit.com/user/possibly_matt) |
| 09.60V.Q0612 (2026-07 EU_A) (55A60LEVS, EU_A) | MTK9603 | closed | gated | working | armed | blocked | [u/Affectionate-End-601](https://reddit.com/user/Affectionate-End-601) |
| 09.60V.Q0612 (2026-07) (43A60LEVS, EU_A (ITA)) | MTK9603 | untested | untested | untested | untested | untested | [u/Wing-Tsit-Chong](https://reddit.com/user/Wing-Tsit-Chong), unit owner |
| 09.60V.Q0612 (build date unconfirmed) (?, ?) | MTK9603 | closed | untested | untested | untested | untested | [u/____dls](https://reddit.com/user/____dls) |
| V0000.06.29X.P0813 (AU) (65U8HAU (65E83GAVT, serial type 65U8H / intl 65U8HQ), AU (EM_C / AUS, SSDP region 0)) | MTK9900 (aarch64) | gated | gated | working | gated | blocked | [@MewX](https://github.com/MewX) |
| V0000.06.29X.P0813 (IN) (65U7H (board 65A65GAVT), India (EM_C, countryID IND)) | MTK9900 (aarch64) | working | working | untested | untested | blocked | [u/pavanjadhaw](https://reddit.com/user/pavanjadhaw) |
| V0100.01.00A.N0410 (HE40E5600FFWTS, ? (EU, German-language docs)) | MT53xx / MT5863 class (armv7 Cortex-A53) | open | open | n-a | n-a | achieved | [@oOHiyoriOo](https://github.com/oOHiyoriOo) |
| V0000.09.60I.Q0813 (100U7Q (100U70QEVS), EU_A) | MT9655 (32-bit ARM userland) | untested | untested | untested | untested | achieved | [@oOHiyoriOo](https://github.com/oOHiyoriOo) |
| V0000.09.60W.Q0624 (75UR9S, EU (Czech Republic)) | MT9655 (32-bit ARM userland) | untested | untested | untested | untested | achieved | [@EvzenP](https://github.com/EvzenP) |
| 09.60W.Q0612 (43E7DS (43Q60SEVS_02, serial type 43E7SE), EU_A (DEU); EU_A (ITA)) | MTK9603 | open | gated | working | untested | achieved | [@ryjr2ddznn-lab](https://github.com/ryjr2ddznn-lab), [@mattiacolombomc](https://github.com/mattiacolombomc) |
| V0000.09.61B.Q0721 (50A6Q (50A60QXVT), UAE / intl (SSDP region 4)) | NT72690 (Novatek; aarch64 kernel, armhf ELF32 userland) | closed | gated | working | blocked | achieved | [@aadnaane](https://github.com/aadnaane) |
| V0000.09.09O.P1015 (55A7KAU (internal 55U66GAVT), AU (AUS; GetCountryCode AUS, SSDP region 6)) | MTK9602 | working | untested | untested | untested | achieved | [@JacksonDCollins](https://github.com/JacksonDCollins) |
| V0000.09.60I.Q0813 (UK) (75U8QTUK, UK (GBR; internal region EU_A)) | MTK9655 (aarch64 kernel; 32-bit ARM userland confirmed on-device: phoenix worker process.arch=arm, 2026-11-06) | open | open | untested | untested | achieved | [@kingpandacc](https://github.com/kingpandacc) |
| V0000.09.60A.Q0707 (43A5LE (internal 43A60LEVS_0002), EU_A (ITA)) | MTK9603 | untested | gated | working | untested | untested | [@antmagl](https://github.com/antmagl) |
| V0002.09.60A.Q0707 (43E7NQ, EU_A (ITA)) | ? | untested | working | untested | untested | untested | LO (unit owner) |
| V0010.09.09A.P0930 (43A5FE, EU) | MTK9602 | open | open | closed | untested | achieved | [@gitgost-sa2](https://github.com/gitgost-sa2) |
| V0000.09.09D.P1001 (UK) (55E7QTUK (internal 55E70QEVS_0002, serial type 55E7QE), UK (GBR; bridge region EU_A; SSDP blob region=0)) | MTK9603 | open | open | untested | n-a | achieved | [@damiennnnn](https://github.com/damiennnnn) |
| V0000.09.01O.P0814 (32A35HUV, CAN) | MTK9602 | open | open | untested | untested | achieved | [@EmoFa](https://github.com/EmoFa) |
| V0000.06.12X.N1212 (50A7HAU (internal 50A6GA), AU (Australia)) | MTK9602 | untested | untested | untested | untested | untested | [@gonzule](https://github.com/gonzule) |
| V0000.09.61B.Q0704 (55E75LEVS, EU_A (BIH)) | MTK9618 (mt5879; aarch64 kernel, armhf userland) | open | open | untested | untested | achieved | [@mustafaGlobal](https://github.com/mustafaGlobal) |
| V0000.09.62C.Q0924 (55U61KEVS; 75E86GAVS (retail 75U8KQTUK); 75E7KQ Pro; 65U6KE; 55E86GEVS (retail 55U8KQ), EU_A (DEU); EU_A (HUN); AT/EU; EU_A (UKR)) | MTK9618 (aarch64 kernel, armhf userland) | open | open | untested | untested | achieved | [@miramaki](https://github.com/miramaki), [@jaypaulb](https://github.com/jaypaulb), [@JustSchwendi](https://github.com/JustSchwendi), [@phaltmea](https://github.com/phaltmea), [@am1re](https://github.com/am1re) |
| V0000.09.09C.P0930 (43A6K (internal 43A53FEVS_0011), EU_A (SSDP region 0)) | MTK9602 (DevKit platform MTK9602_EU_A; armv7l) | open | open | untested | untested | achieved | [@Hlushok](https://github.com/Hlushok) |
| V0000.09.09H.P0930 (65C350LE (Toshiba-branded), ?) | ? | untested | untested | untested | untested | untested | [@VaheSaroyan](https://github.com/VaheSaroyan) |
| V0000.09.62N.Q0923 (50U7DSE (internal 50U73SEVS_01, serial type 50U7SE), EU_A (DEU)) | MTK9618 (mt16587/mt5879; aarch64 kernel, armhf userland) | open | gated | working | untested | achieved | [@roelven](https://github.com/roelven) |
| V0000.06.10S.N1222 (VS1165UD1_0400 (Toshiba/Vestel; retail model unconfirmed), EU_A (DevKit platform MT9602_EU_A; country unconfirmed)) | MTK9602 (MT9602_EU_A; armv7l) | closed | untested | untested | untested | untested | [@PureBreadBagel](https://github.com/PureBreadBagel) |
| V0000.09.60A.Q0602 (65A85QEVS, EU_A (Czech Republic)) | MTK9618 (aarch64 kernel, 32-bit ARM userland) | open | closed | gated | untested | achieved | [@LastThylacine](https://github.com/LastThylacine) |
| V0000.09.60A.Q0707 (55U67LEVS) (55U67LEVS (55U6LE series), EU_A) | MTK9603 | open | untested | untested | untested | achieved | [unit owner](https://github.com/carteakey/alvidaa) |
| V0000.09.09O.P0930 (75U7KQ; 65E86GEVS; 65A67GEVS (75U63KAVS / 65E8GE / 65A67GEVS_0002), EU_A (CZE); EM_B (65E86GEVS); EU_A (DEU) (65A67GEVS)) | MTK9618 (mt5879; aarch64 kernel, armhf userland) | open | open | n-a | untested | achieved | [@noctonca](https://github.com/noctonca), [@aleskxyz](https://github.com/aleskxyz), [@FloGerber](https://github.com/FloGerber) |
| V0000.09.60A.Q0707 (65A70LAVT) (65A70LAVT (serial type 65A7NA), AU (EM_C, countryID AUS)) | MTK9603 (MT5896) | open | gated | working | untested | achieved | [u/sl3yr84](https://reddit.com/user/sl3yr84) |
| V0000.09.60A.Q0602 (55U65QEVS) (55U65QEVS (retail 55U7QTUK; serial type 55U6QE), EU_A (Great Britain)) | MTK9618 (aarch64 kernel 5.4.302, 32-bit ARM userland; mt5879) | open | closed | gated | untested | achieved | [@gwerneckp](https://github.com/gwerneckp) |
| 09.61B.Q0704 (65U7NQTUK, UK) | unknown | untested | untested | untested | untested | untested | [@ponciusz](https://github.com/ponciusz) |
| V0000.09.60I.Q0804 (65U70QEVS (65U7QE), EU_A (ESP)) | MT9655 (aarch64 native — unlike 100U7Q which is 32-bit ARM) | open | open | untested | untested | achieved | [@jasimancas](https://github.com/jasimancas) |
| V02.09.50U.Q0311 (100U7SAU (SSDP modelName 100U7QE), AU (EUEM AUS)) | MT9655 (aarch64 kernel 5.15.180, aarch64 userland) | untested | untested | untested | untested | achieved | [@rtype-cpu](https://github.com/rtype-cpu) |
| V0000.09.60L.Q0623 (55A6NV (platform model 55A60QUV), BRA (Hisense_GetRegion AM; SSDP region 13)) | MTK9603 | untested | untested | gated | untested | achieved | [@TioLen](https://github.com/TioLen) |
| V0000.09.62M.Q0921 (85U7SE, AU (owner-confirmed; AU presets in applist)) | MTK9655 (MT5896 die, mt5877 family) | open | open | untested | untested | achieved | [@vsinh14](https://github.com/vsinh14) |
| V0000.09.60V.Q0618 (65UR9S, ?) | MT9655 (32-bit ARM userland) | untested | untested | untested | untested | achieved | unit owner |
| V0000.09.09G.P0930 (43E7HQ (internal 43A56FEVS), FR (EU)) | MTK9602 (armv7l) | open | open | untested | untested | achieved | [@AlexBsrd](https://github.com/AlexBsrd) |
| V0000.09.61B.Q0704 (EU_B) (85U75LEVS (serial type 85U7LE), EU_B (RUS)) | MTK9618 (aarch64 kernel 5.4.302, armhf userland) | open | open | untested | untested | achieved | [@vitokornelio](https://github.com/vitokornelio) |
| V0000.07.50T.N1222 (55U61KEVS, EU_A (DNK)) | MTK9618 | open | open | n-a | untested | achieved | [@davidfeldner](https://github.com/davidfeldner) |
| V0000.09.60B.Q0516 (55U77SL (internal 55U73SEVS_26, serial type 55U7SE), EU_B (RUS)) | MTK9618 (mt5879; aarch64 kernel 5.4.302, armhf userland) | untested | open | untested | untested | achieved | [@Malifer1](https://github.com/Malifer1) |
| V0000.09.09R.Q0107 (VS1140FE2_0407 (Toshiba-Vestel, brand tve), EU (tve)) | Novatek NT72690 (aarch64 kernel, armhf userland) | open | open | n-a | untested | achieved | [@jasimancas](https://github.com/jasimancas) |
| V0000.09.60L.Q0623 (43Q60QUV) (43Q60QUV (retail 43Q6QV), BRA / AM) | MediaTek MTK9603 (opkg arch mtk9603; device tree mt5896 / mt5873, armv7l) | open | gated | working | untested | achieved | [@lhenr1que](https://github.com/lhenr1que) |
| V0000.09.60W.Q0612 (43E70QEVS) (43E70QEVS (retail 43Q6Q), IND / EM_C) | MediaTek MTK9603 | untested | blocked | untested | untested | untested | [@SayanthD](https://github.com/SayanthD) |
| V0000.09.60I.Q0804 (55U70QEVS) (55U70QEVS (serial type 55U7QE), EU_A (PRT)) | MediaTek MTK9655 (aarch64 native) | open | open | untested | untested | achieved | [@crazz](https://github.com/crazz) |
| V0000.06.12K.N1213 (55A56FEVS, FR) | NT72671D | untested | untested | untested | untested | untested | [@Bakanda07](https://github.com/Bakanda07) |
| V0008.09.60U.Q0609 (32A4Q, EU_A) | NT72690 | untested | untested | untested | untested | untested | [@SiMo3373](https://github.com/SiMo3373) |
| V0000.09.09C.P0930 (55M650ME) (55M650ME, ?) | MTK9602 (armv7l) | open | open | untested | untested | achieved | [@SGNight](https://github.com/SGNight) |
| V0000.09.62Q.Q1012 (55M650ME, ?) | MTK9602 (armv7l) | untested | untested | untested | untested | achieved | [@SGNight](https://github.com/SGNight) |
| V0015.09.01X.P0819 (50A6GV, US (MEX)) | MTK9602 | open | open | untested | untested | achieved | [@JavToscano](https://github.com/JavToscano) |
| V0000.09.09K.P1124 (70A6K (internal 70A51HSV), BRA (SSDP region 8)) | MTK9602 (armv7l) | working | working | n-a | untested | achieved | [@GabrielRoc](https://github.com/GabrielRoc) |
| V0000.09.09F.P0930 (50A53FEVS_0006 (HAAM / Welcome OEM, brand=wel), EM_A (SAU)) | MTK9602 | untested | untested | untested | untested | untested | [@elshorbagy38](https://github.com/elshorbagy38) |
| V0000.09.60E.Q0516 (55S7SA) (55S7SA (internal 55S7SAVS_01, serial type 55S7SA), EU_A (CHE)) | MTK9618 (mt5879; aarch64 kernel 5.4.302, armhf userland) | open | open | untested | untested | achieved | [@Eisenfisch](https://github.com/Eisenfisch) |
| V0000.09.09A.P0930 (75A61GEVS) (75A61GEVS, EU) | MTK9602 (armv7l) | untested | open | untested | untested | achieved | [@fernandesyuri33](https://github.com/fernandesyuri33) |
| V0000.09.09F.P0930 (43A5FE) (43A5FE, EU_A) | MTK9602 | open | open | untested | untested | achieved | [@krisstakos](https://github.com/krisstakos) |
| V0000.09.60A.Q0602 (65Q70QEVS_0002) (65Q70QEVS_0002, EU (country not probed)) | MTK9618 (aarch64 kernel 5.4.302, 32-bit ARM userland) | untested | untested | untested | untested | achieved | [@MacRib](https://github.com/MacRib) |
| V0011.09.09C.P0930 (43A6KTUK (internal 43A53FEVS_0011), ?) | ? | open | open | untested | untested | achieved | [u/Sufficient_Damage541](https://reddit.com/user/Sufficient_Damage541) |
| V0000.09.60A.Q0602 (43Q70QEVS) (43Q70QEVS, EU_A / Ireland) | MTK9618 (aarch64 kernel 5.4.302, 32-bit ARM userland) | untested | untested | untested | untested | achieved | [@williamoconnorme](https://github.com/williamoconnorme) |
<!-- INVENTORY:END -->

**Read of the table:** the July EU_A reporter observed `fileWrite` rejected
by an identity/permissions gate. On a different MTK9618 build, possibly_matt
reported a root shell using an IPK post-install path; the `/var/local` write
they initially investigated was not used in that chain. The report does not
establish that the same method works on the EU_A unit.

## Model-specific roots (Nov 3–4)

The matrix now carries several generations, four of them rooted:

- **MTK9618 / 09.60X.Q0609 (possibly_matt):** root achieved via the IPK
  channel's post-install script — the rc.local `otaTest.sh` hook is absent
  on that build, so the blind-exec door is generation-specific. Write-up
  pending; sharing privately first (patch-risk concern).
- **HE40E5600FFWTS / V0100.01.00A.N0410 ([@oOHiyoriOo](https://github.com/oOHiyoriOo),
  pre-9 Opera era):** a fundamentally different chain on a fundamentally
  different generation — the *browser itself runs as root* (uid 0, full
  CapEff, no seccomp), a dangling ext4 symlink (`tvi`) bypasses the
  `IsSubDentry` whitelist for binary delivery, and a `LD_LIBRARY_PATH` shadow
  lib with an appended `DT_INIT` payload executes when the browser next
  starts. Boot persistence comes from a `HamService` wrapper. Model guide:
  [HE40E5600FFWTS / V0100.01.00A.N0410](../models/HE40E5600FFWTS/V0100.01.00A.N0410/README.md);
  tools: [tools/he40/](../../tools/he40/).
- **100U7Q / V0000.09.60I.Q0813 ([@oOHiyoriOo](https://github.com/oOHiyoriOo)):**
  root via the `fetcher` FaaS write and the superwatch socket's IPK
  `postinst`, then a patched key-only Dropbear on 8008. There is no automatic
  boot persistence on this build; re-arm after reboot. Model guide:
  [100U7Q / V0000.09.60I.Q0813](../models/100U7Q/V0000.09.60I.Q0813/README.md);
  tools: [tools/u7q/](../../tools/u7q/).

## Observations and candidate primitives

### 1. MQTT control + remote page loading
On one 43A60LEVS running 09.60, a community reporter paired using the modern
credentials and an **app-style, colon-formatted MAC** for `client_id`; a TV
MAC had failed for them. They also reported remote page loading. This does
not establish that the same identity rule or actions work on every model; see
the attributed report in 01. A separate U6 report paired with a different
profile but observed no action responses.

### 2. The file bridge is a mode-indexed prefix list (09.01 decode)

```js
const path_list = [
    '/tmp/',                              // mode 0  ← console-gate tmpfs
    '/APPS/varlocal/applications/UI/',    // mode 1
    '/APPS/channelA/',                    // mode 2  ← the stock home UI
    '/APPS/varlocal/',                    // mode 3
    '/data/',                             // mode 4
    '/vddt/',                             // mode 5
    '/APPS/',                             // mode 6
    '/OAD/'                               // mode 7  ← OTA staging
]
const full_path = path_list[params.mode] + params.path
```

On 09.01 the `../` escape was unfiltered concatenation. These bases are from
that firmware's `tv.vidaa.jsservice.basic/CHA/services/hiutils/fileOperation.js`;
their presence or accessibility on 09.60 is not established. Even if a newer
firmware retains the same bases, path selection alone does **not** establish
write access: the EU_A reporter observed a separate API-level permission
gate. Do not write to `/OAD` staging.

### 3. The identity gate (09.60 EU_A only, so far)

New native layer on fileRead/fileWrite: `{"appid","md5","permissions"}`
injected per app; md5 is `md5(appid)` (forgeable), but all 12 registered
app contexts carry `permissions:""`, hand-claimed permissions are
rejected, and URL apps get the literal string `"undefined"`. The gate is
API-level, not path-dependent. **Open question:** does any context ever
carry non-empty permissions? The pre-acceptance setup wizard is a candidate
for investigation, but its permissions and write behavior are unverified.

### 4. The security-code forge → devtools (09.01 live-tested; check yours)

`hiSecurity.js` (same ODM base — verify on 09.60):

- The raw-API action `deviceCode` returns `md5(GetDeviceCode)[:6]` to any
  page — one forge input handed over by the TV itself.
- auth = `HMAC-SHA1(key = base64(<that>), msg = mac + "2015-01-01" +
  level)[5..8] % 1e8`; the 16+-char security code embeds the auth code,
  a validity window in days since 2021-01-01, and the **level digit —
  chosen by the caller**.
- `checkAccessCode(forged)` → level 9 → `setDebugPort(1)` →
  `devtoolSwitch = 2` ("develop devtool" — Chromium devtools on the TV
  browser). Live-tested on 09.01: forged code accepted, switch confirmed
  via `getDebugPort`. The port binds on browser restart; the EULA firewall
  guards it externally (a boot-hook ACCEPT rule opens it — that is a
  policy decision, not a technical blocker, on rooted units).
- **Oracle:** a mismatched attempt logs the computed
  `local_access_code` (found in `/var/log/log.txt` on rooted units).

### 5. euladpp: root file-ops, no exec

Root untars `/APPS/euladpp/eulaDpp.tar.gz` at boot when `current/` is
broken; root `mv upgrade current` in the upgrade flow. Both operate on the
rw partition — but the untar runs **GNU tar 1.17**, which hardens both
classic slip vectors (symlink members unlinked, `..` members detected and
sanitized) and the post-processing `chown`/`chmod` strips setuid. File
ops as root only. Detail in 04.

### 6. Robustness bugs (disclosure-grade, EU_A 09.60)

- A 1 MB path string **crashes phoenix** (100 KB is fine) — unhandled
  failure between validation and `open()`.
- `sendPlatformMessage` with deep JSON **freezes the renderer** (sync
  native call, no timeout).

### 7. Chromium 111.5563.5.1 N-days

The heavyweight lane if the bridge stays gated: the browser is 2.5+ years
behind upstream. **armv7 means no pointer compression and no V8 sandbox**
— a favorable target for anyone porting public renderer N-days. The
renderer escape lands inside the TV's own privileged browser context.

### 8. Downgrade

Per-model signed `.bin`s; MTK anti-rollback likely armed on 2026 firmware;
the TechPowerUp community thread is the only public archive. Long shot.

## Candidate chains for 09.60, ranked

1. **Identity-gate bypass → mode-list writes.** Where does the native
   injection read `permissions` from? If it is a readable/mutable config,
   the gate collapses. If the setup-wizard context is the one writer,
   find how its identity is claimed (factory-reset probe is destructive;
   first-boot capture is clean).
2. **Security-code forge → devtools** (test `deviceCode` action + forge on
   09.60; needs `hiSecurity.js` unchanged).
3. **possibly_matt's report** — on MTK9618 firmware `V0000.09.60X.Q0609`,
   they report root code execution via an IPK post-install path followed by a
   telnet root shell. They say the `otaTest.sh` hook was not present and the
   earlier `/var/local` write wasn't used. A detailed write-up, replication,
   boot persistence, exact model and region are still pending; this is not yet
   a documented or independently verified chain for other firmware.
4. **Chromium N-days** — port a public renderer exploit for 111.x to
   armv7; highest effort, works even if every gate above is patched.

## Hygiene (applies to every generation)

Freeze auto-updates first (`AppUpgradeSwitch.json` is server-stamped and
md5-checked; router-side OTA domain blocks are the durable freeze), DNS-
block the TV from the open web (the file bridge answers unauthenticated
with CORS `*`), and keep the tested-models matrix row coming by PR.

**Device resolver technique (55E7QTUK, findings/09):** with boot-persistent
root, ad/telemetry blocking can move from per-IP REJECT loops to a real
resolver — static armv7 dnsmasq (`COPTS="-DNO_DHCP -DNO_TFTP"`, zig
crossbuild) shipped by the installer IPK, `address=/family/` file generated
from the unit's own domain map, answering NXDOMAIN over loopback. On
09.09D the resolver file is a symlink into rw `/var/local/etc` — react to
DHCP rewrites every boot from the postinst (lane W), with bind-mount and
owner-exempt-nat as fallbacks and a verify-or-restore safe-degrade inside
the stage. Same-day caveats also worth re-testing on other 09.x units:
this static build rejects `--daemon` (use `--no-daemon &`); vendored
`opkg` needs `LD_LIBRARY_PATH=/usr/local/lib`; and the every-boot re-arm
contexts (serviceList JS service, rc.local `otaTest` hook) both failed to
fire on this branch — verify which boot lane actually runs before
claiming boot-native coverage.

## U6 comparison: 65U7H community report

A user-supplied report describes an India-region 65U7H, board 65A65GAVT,
MTK9900 aarch64, updated from `V0000.06.21U.N1023` to
`V0000.06.29X.P0813`, with `transport_protocol=3160` and Chromium 88 Odin.
The report was attributed to `pavanjadhaw` in the README; a public source is
still pending. These observations
have not been independently verified by this project:

- PIN pairing was reported using the newer client certificate, a
  colon-formatted controller identity, and the RemoteNOW profile; actions
  reportedly stayed silent after token issuance. Launcher installation was
  not reported as tested.
- The reporter described `WebSDK_*` file calls rather than the U9
  `HiUtils_createRequest` shim, a `vidaahub.com` origin restriction, and
  working path traversal when the file service was healthy. Four mode bases
  were reported; the complete 09.01 mode list and write permissions have not
  been confirmed for U6.
- Binary reads, some denied paths, and `hiSecurity` requests reportedly killed
  the file handler, with no automatic restart observed. The reported
  `otaTest.sh` boot block was commented out and root remained in progress.
- The extracted rootfs was reported to use an unsupported SquashFS
  compression ID. The corresponding compressor has not been established.

The reporter offered a model-entry and U6 findings PR. Preserve their
attribution and source when available, and treat the report separately from
the 09.60 EU_A findings above.

## Fifth root: NT72690 Novatek (50A6Q, 09.61B) — PFM/eval chain and the dropbear gauntlet

First Novatek-lane root, first aarch64 unit. Complete record in
[the 50A6Q findings](../models/50A6Q/V0000.09.61B.Q0721/FINDINGS.md). Shape:

1. Traversal is closed (validator string, not errno), but the `fetcher`
   service ships with an empty permission list — `fetchFile` writes anywhere
   phoenix (uid 314) can.
2. Code running inside phoenix calls gated services in-process; the identity
   check sees `origintype='service'` and returns true — the HTTP identifier
   gate is moot for in-process callers.
3. `checkAccessCode` forge (md5(deviceCode)[:6] + HMAC-SHA1) reaches security
   level 9 and enables the browser DevTools port.
4. Root: the vendor's own PFM debug framework — the `DebugPowerup` gate flag
   makes start-kilby run `pfm-manager.sh` (root), which `eval`s each line of
   `/var/local/pfmParse/PFMCheck` at every boot. Boot-persistent uid=0.
5. SSH: the same five-lock dropbear gauntlet as the MTK lane (EULA firewall
   chain created late by a vendor daemon, keys dir on a read-only home,
   /etc/shells check, pubkey-perms check, factory gate shell) — solved with an
   eternal firewall-strip loop, `-D` keys dir, three source patches, a
   MULTIUSER=1 rebuild (MULTIUSER=0 kills every connection child with
   `String too long`), and a native-format hostkey. A 10 s re-plant loop
   counters a runtime watchdog that deletes the gate flag.

New techniques worth stealing for other lanes: the in-process ISC bypass
(permission checks vanish for anything running inside phoenix), the PFM/eval
boot primitive (Hisense's own debug framework left in production firmware),
and a wrapper-as-binary pattern that makes boot-time services fully logged.

## IPv4 OTA filtering on 65U6KE

The owner reported that a FRITZ!OS per-device domain blacklist failed to stop
an OTA connection on V0000.09.62C.Q0924. The firmware's DoH configuration is
consistent with that result. A TV-side hostname rule counted OTA traffic
during an IPv4 test and reappeared after a cold boot. UDP coverage depended
on the tested address and IPv6 coverage was untested. See the
[network findings](../models/65U6KE/V0000.09.62C.Q0924/findings/01-sni-ota-freeze.md).

## Update host and resolver on 55U8KQ (09.62C)

A fifth V0000.09.62C.Q0924 unit (retail 55U8KQ, internal 55E86GEVS, EU_A/UKR)
adds two readings for the same question. The firmware's own domain map
(`/APPS/domain/domain_list.json`) names `ota-tv.vidaahub.com` as the TV OTA
service and lists `dns.google/dns-query` as a DoH server for `vidaahub.com`.
That is the setting the 65U6KE report inferred from its traffic, read here
from the file. And `/etc/resolv.conf` on this unit is generated by dhcpcd and
names the LAN resolver, where the 50A51HUV notes record a hardcoded public
one. `/OAD/AppUpgradeSwitch.json` is already `upgradeFlag: "0"`. A
router-side freeze was in place on this unit but was not checked by an update
run. See the [OTA and resolver notes](../models/55U8KQ/V0000.09.62C.Q0924/findings/04-ota-and-resolver.md).

## The rc.local door: check `/etc/rc.d/rc.local`, not `/etc/rc.local` (70A6K, P1124)

The 70A6K (70A51HSV, MTK9602, U09.09, `V0000.09.09K.P1124`, BRA,
[@GabrielRoc](https://github.com/GabrielRoc), 2026-12-22) took the
superwatch FaaS chain (install 53, postinst uid 0, key-only dropbear
8008) and then **boot persistence through the native hook door**:
`/etc/init.d/rcS` invokes `/etc/rc.d/rc.local`, which execs
`/var/local/otaTest.sh` as root when present. The hook was armed with a
dropbear+firewall re-arm loop and verified across a cold boot (fired
6.09 s into boot, ARMED on attempt 0, SSH back at ~29 s uptime, no
manual step; SELinux permissive, `/var/local` rw without noexec).

The technique-level lesson: the earlier "no rc.local / hook absent"
readings on the sister P1124 build (50C350LS) and on 09.09O (55A7KAU)
checked **`/etc/rc.local`** — not the `/etc/rc.d/rc.local` path rcS
actually invokes. Whether those units carry the `rc.d` file is an open
question; their reports stand as measured, but a negative hook claim is
only complete after reading the `rc.d` path (and the rcS text that names
it). On builds where the door exists, it is a lighter persistence lane
than `re_sshd`: one file on `/var/local`, no serviceList edit, no phoenix
dependency. Evidence:
[70A6K findings/02](../models/70A6K/V0000.09.09K.P1124/findings/02-recon-ladder.md),
[findings/05](../models/70A6K/V0000.09.09K.P1124/findings/05-boot-persistence.md).

## Evidence

- 09.01 decode: modules 03/04 (this repo), live-verified.
- [09.60 EU_A preflight](https://raw.githubusercontent.com/dsu851/alvidaa/refs/heads/main/docs/models/50A51HUV/09.01O.P0813/findings/10-owner-tv-preflight.md): Affectionate-End-601's fork; setup-wizard permissions remain unverified.
- [09.60 pairing port](https://reddit.com/r/Hisense/comments/1xj3pc2/comment/19rx89p6gsqyq/): Wing-Tsit-Chong's community report.
- [MTK9618 root-shell report](https://reddit.com/r/Hisense/comments/1xj3pc2/comment/19s1t59bjad1d/): possibly_matt reports a telnet root shell after an IPK post-install path; detailed write-up and persistence are pending.
- 65U7H U6: community report attributed to `pavanjadhaw`; public source pending. The report describes a different WebSDK bridge, successful pairing with silent actions, and a disabled `otaTest.sh` hook. Independent confirmation is pending.
