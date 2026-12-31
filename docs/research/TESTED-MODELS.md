# Tested models & how to report yours

[Search and filter reports](../compatibility.md) or browse the table below.
Match the **model and full firmware string** in the table, then check the
[model guide](../models/README.md) and the evidence below before installing.
A missing row means we lack a report for that build.

- **External Launcher** (`launcher`) runs from a separate LAN host. A working
  result requires a reported launcher run. Pairing, a diagnostic page or an
  On-TV Bridge run alone cannot establish support. Check the notes for tile
  installation limits even when the launcher runs.
- **Native Launcher** (`directfb`) uses DirectFB on a rooted TV.
- **Legacy Native Home** (`native_home`) runs inside the vendor Home runtime.
  For grouped models, read the observations to see which units were tested.
- **trial** means a temporary run succeeded. Persistent installation remains unverified.
- **partial** means some functions work. Read the limitations below.
- **untested** means no result was recorded. **blocked** means a test hit a known obstacle.

[Report your TV by pull request](../../CONTRIBUTING.md) with docs and JSON only.
For a read-only check use [fingerprint-full.html](../../launcher/fingerprint-full.html)
on your own LAN.

## The full matrix

<!-- INVENTORY:START -->
| Model | Region | SoC | VIDAA OS | Firmware | `transport_protocol` | Browser | External Launcher | Native Launcher (DirectFB) | Legacy Native Home | Root chain | Tested by |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 50A51HUV | US/CAN | MTK9602 | U09.01 | 09.01O.P0813 | 3290 | Chromium 111 "odin" | working | working | working | achieved | [@carteakey](https://github.com/carteakey) |
| 55S7NEVS (MT9618 unit; S7N board family — same build covers 55U75LEVS / 65S7NAVS / 75S7NAVS) | EU | MTK9618 | U09.60 | 09.60X.Q0609 (2026-06) | ? | Chromium 111 | untested | untested | untested | achieved | [u/possibly_matt](https://reddit.com/user/possibly_matt) |
| 55A60LEVS | EU_A | MTK9603 | 9.0 | 09.60V.Q0612 (2026-07 EU_A) | 3290 | Chromium 111.5563.5.1 | untested | untested | untested | blocked | [u/Affectionate-End-601](https://reddit.com/user/Affectionate-End-601) |
| 43A60LEVS | EU_A (ITA) | MTK9603 | U09.60 | 09.60V.Q0612 (2026-07) | 3290 | Chromium 111 (armv7l; UA SurfMaster/7.1.10) | working | untested | untested | untested | [u/Wing-Tsit-Chong](https://reddit.com/user/Wing-Tsit-Chong), unit owner |
| ? | ? | MTK9603 | 9.0 | 09.60V.Q0612 (build date unconfirmed) | ? | ? | untested | untested | untested | untested | [u/____dls](https://reddit.com/user/____dls) |
| 65U8HAU (65E83GAVT, serial type 65U8H / intl 65U8HQ) | AU (EM_C / AUS, SSDP region 0) | MTK9900 (aarch64) | U06.29 | V0000.06.29X.P0813 (AU) | 3160 | Chrome 88.0.4324.182 (Linux aarch64, Odin) | working | untested | untested | blocked | [@MewX](https://github.com/MewX) |
| 65U7H (board 65A65GAVT) | India (EM_C, countryID IND) | MTK9900 (aarch64) | U06.29 | V0000.06.29X.P0813 (IN) | 3160 | Chrome 88.0.4324.182 (Linux aarch64, Odin) | untested | untested | untested | blocked | [u/pavanjadhaw](https://reddit.com/user/pavanjadhaw) |
| HE40E5600FFWTS | ? (EU, German-language docs) | MT53xx / MT5863 class (armv7 Cortex-A53) | pre-9 (Linux 3.18.25, glibc 2.18, BusyBox 1.18.5, sysvinit) | V0100.01.00A.N0410 | untested (vector did not use MQTT) | hisenseUI (Chromium 59.0.3071.115, opera4x) + hisense_browser (separate process, DevTools 9224, --disable-web-security) | untested | untested | untested | achieved | [@oOHiyoriOo](https://github.com/oOHiyoriOo) |
| 100U7Q (100U70QEVS) | EU_A | MT9655 (32-bit ARM userland) | U09.60 | V0000.09.60I.Q0813 | untested | untested | untested | untested | untested | achieved | [@oOHiyoriOo](https://github.com/oOHiyoriOo) |
| 75UR9S | EU (Czech Republic) | MT9655 (32-bit ARM userland) | U09.0 | V0000.09.60W.Q0624 | untested | untested | untested | untested | untested | achieved | [@EvzenP](https://github.com/EvzenP) |
| 43E7DS (43Q60SEVS_02, serial type 43E7SE) | EU_A (DEU); EU_A (ITA) | MTK9603 | U09.60 | 09.60W.Q0612 | ? | Chromium 111 "odin" (multi-shell UAs: WebExplorer/1.2.8, SurfMaster/7.0.0, Weblayer, NetSurfer) | working | untested | working | achieved | [@ryjr2ddznn-lab](https://github.com/ryjr2ddznn-lab), [@mattiacolombomc](https://github.com/mattiacolombomc) |
| 50A6Q (50A60QXVT) | UAE / intl (SSDP region 4) | NT72690 (Novatek; aarch64 kernel, armhf ELF32 userland) | U09.61 | V0000.09.61B.Q0721 | 3290 | Odin Chromium 111.5563.5.1 (aarch64) | untested | untested | untested | achieved | [@aadnaane](https://github.com/aadnaane) |
| 55A7KAU (internal 55U66GAVT) | AU (AUS; GetCountryCode AUS, SSDP region 6) | MTK9602 | U09.09 | V0000.09.09O.P1015 | 3290 | Chromium 111 "odin" | working | working | untested | achieved | [@JacksonDCollins](https://github.com/JacksonDCollins) |
| 75U8QTUK | UK (GBR; internal region EU_A) | MTK9655 (aarch64 kernel; 32-bit ARM userland confirmed on-device: phoenix worker process.arch=arm, 2026-11-06) | U09.60 | V0000.09.60I.Q0813 (UK) | not-exposed-over-SSDP (dd.xml stub on :3366; SSDP modelName reports 75U8QE; pairing handled by Sidee, profile 'modern') | Chromium 111 "WebViewer/1.2.1" (odin, aarch64 UA) | untested | untested | working | achieved | [@kingpandacc](https://github.com/kingpandacc) |
| 43A5LE (internal 43A60LEVS_0002) | EU_A (ITA) | MTK9603 | U09.60 | V0000.09.60A.Q0707 | ? | Chromium 111 (armv7l; UA SurfMaster/3.0.1) | working | untested | untested | untested | [@antmagl](https://github.com/antmagl) |
| 43E7NQ | EU_A (ITA) | ? | U09.60 | V0002.09.60A.Q0707 | ? | Chromium 111 (armv7l; UA NetSurfer/6.15 in the Browser app and Weblayer/7.0.5 in the app webview) | untested | untested | untested | untested | LO (unit owner) |
| 43A5FE | EU | MTK9602 | U07.51 | V0010.09.09A.P0930 | 3290 | Chromium 111 "odin" | untested | untested | untested | achieved | [@gitgost-sa2](https://github.com/gitgost-sa2) |
| 55E7QTUK (internal 55E70QEVS_0002, serial type 55E7QE) | UK (GBR; bridge region EU_A; SSDP blob region=0) | MTK9603 | U09.09 | V0000.09.09D.P1001 (UK) | 3290 | Chromium 111 "odin" (armv7l UA, Odin/111.5563.5.1, api 3.0.1) | working | untested | untested | achieved | [@damiennnnn](https://github.com/damiennnnn) |
| 32A35HUV | CAN | MTK9602 | U09.01 | V0000.09.01O.P0814 | 3290 | Chromium 111 | working | untested | untested | achieved | [@EmoFa](https://github.com/EmoFa) |
| 50A7HAU (internal 50A6GA) | AU (Australia) | MTK9602 | U06.12 | V0000.06.12X.N1212 | 3290 | Chromium 88.0.4324.182 (armv7l) | untested | untested | untested | untested | [@gonzule](https://github.com/gonzule) |
| 55E75LEVS | EU_A (BIH) | MTK9618 (mt5879; aarch64 kernel, armhf userland) | U09.61 | V0000.09.61B.Q0704 | 3290 | Chromium 111 "odin" (ViewPort/5.2.20, aarch64 UA) | untested | untested | working | achieved | [@mustafaGlobal](https://github.com/mustafaGlobal) |
| 55U61KEVS; 75E86GAVS (retail 75U8KQTUK); 75E7KQ Pro; 65U6KE; 55E86GEVS (retail 55U8KQ) | EU_A (DEU); EU_A (HUN); AT/EU; EU_A (UKR) | MTK9618 (aarch64 kernel, armhf userland) | U09.62 | V0000.09.62C.Q0924 | 3290 | Chromium 111 "odin" (aarch64 UA) | untested | untested | working | achieved | [@miramaki](https://github.com/miramaki), [@jaypaulb](https://github.com/jaypaulb), [@JustSchwendi](https://github.com/JustSchwendi), [@phaltmea](https://github.com/phaltmea), [@am1re](https://github.com/am1re) |
| 43A6K (internal 43A53FEVS_0011) | EU_A (SSDP region 0) | MTK9602 (DevKit platform MTK9602_EU_A; armv7l) | U09.09 | V0000.09.09C.P0930 | 3290 | Chromium 111.0.0.0 UA / odin (armv7l; exact patch unconfirmed) | working | untested | working | achieved | [@Hlushok](https://github.com/Hlushok) |
| 65C350LE (Toshiba-branded) | ? | ? | U09.09 | V0000.09.09H.P0930 | not-exposed-over-SSDP (dd.xml stub on :3366 carrying only friendlyName/manufacturer/modelName; pairing handled by Sidee, profile 'modern', brand 'tos') | ? | untested | untested | untested | untested | [@VaheSaroyan](https://github.com/VaheSaroyan) |
| 50U7DSE (internal 50U73SEVS_01, serial type 50U7SE) | EU_A (DEU) | MTK9618 (mt16587/mt5879; aarch64 kernel, armhf userland) | U09.62 | V0000.09.62N.Q0923 | 3290 | Chromium 111 "odin" (multi-shell UA: Weblayer/1.2.1, WebNavigator/6.1.10; aarch64) | untested | untested | working | achieved | [@roelven](https://github.com/roelven) |
| VS1165UD1_0400 (Toshiba/Vestel; retail model unconfirmed) | EU_A (DevKit platform MT9602_EU_A; country unconfirmed) | MTK9602 (MT9602_EU_A; armv7l) | U06.10 | V0000.06.10S.N1222 | 2140 | Chromium 88 (armv7l) | untested | untested | untested | untested | [@PureBreadBagel](https://github.com/PureBreadBagel) |
| 65A85QEVS | EU_A (Czech Republic) | MTK9618 (aarch64 kernel, 32-bit ARM userland) | U09.60 | V0000.09.60A.Q0602 | untested (SSDP silent; 36669/7000 only) | odin resources present; UA not recorded | untested | untested | working | achieved | [@LastThylacine](https://github.com/LastThylacine) |
| 55U67LEVS (55U6LE series) | EU_A | MTK9603 | U09.60 | V0000.09.60A.Q0707 (55U67LEVS) | ? | Chromium 111.5563.5.1 "Odin" (armv7l) | untested | untested | untested | achieved | [unit owner](https://github.com/carteakey/alvidaa) |
| 75U7KQ; 65E86GEVS; 65A67GEVS (75U63KAVS / 65E8GE / 65A67GEVS_0002) | EU_A (CZE); EM_B (65E86GEVS); EU_A (DEU) (65A67GEVS) | MTK9618 (mt5879; aarch64 kernel, armhf userland) | U09.09 | V0000.09.09O.P0930 | 3290 | Chromium 111 "odin" (api 3.0.1) | untested | untested | working | achieved | [@noctonca](https://github.com/noctonca), [@aleskxyz](https://github.com/aleskxyz), [@FloGerber](https://github.com/FloGerber) |
| 65A70LAVT (serial type 65A7NA) | AU (EM_C, countryID AUS) | MTK9603 (MT5896) | U09.60 | V0000.09.60A.Q0707 (65A70LAVT) | ? | Chromium 111.5563.5.1 "Odin" (armv7l) | untested | untested | untested | achieved | [u/sl3yr84](https://reddit.com/user/sl3yr84) |
| 55U65QEVS (retail 55U7QTUK; serial type 55U6QE) | EU_A (Great Britain) | MTK9618 (aarch64 kernel 5.4.302, 32-bit ARM userland; mt5879) | U09.60 | V0000.09.60A.Q0602 (55U65QEVS) | untested (SSDP silent in recon; 36669/7000 answer) | Chromium 111 "odin" (WebExplorer/5.2.1) | untested | untested | working | achieved | [@gwerneckp](https://github.com/gwerneckp) |
| 65U7NQTUK | UK | unknown | U09.61 | 09.61B.Q0704 | unknown | unknown | blocked | untested | untested | untested | [@ponciusz](https://github.com/ponciusz) |
| 65U70QEVS (65U7QE) | EU_A (ESP) | MT9655 (aarch64 native — unlike 100U7Q which is 32-bit ARM) | U09.60 | V0000.09.60I.Q0804 | 3290 | Chromium 111.0.0.0 "Odin" (aarch64) | working | untested | untested | achieved | [@jasimancas](https://github.com/jasimancas) |
| 100U7SAU (SSDP modelName 100U7QE) | AU (EUEM AUS) | MT9655 (aarch64 kernel 5.15.180, aarch64 userland) | 9.05.00 | V02.09.50U.Q0311 | not exposed (stub dd.xml on :3366) | Chromium 111 (odin) | untested | trial | working | achieved | [@rtype-cpu](https://github.com/rtype-cpu) |
| 55A6NV (platform model 55A60QUV) | BRA (Hisense_GetRegion AM; SSDP region 13) | MTK9603 | U09.60 | V0000.09.60L.Q0623 | 3290 | Chromium 111.5563.5.1 "Odin" (armv7l) | working | untested | working | achieved | [@TioLen](https://github.com/TioLen) |
| 85U7SE | AU (owner-confirmed; AU presets in applist) | MTK9655 (MT5896 die, mt5877 family) | U09.62 | V0000.09.62M.Q0921 | not-exposed-over-SSDP | Chromium 111 "odin" WebViewer/3.0.0 (aarch64 UA, arm32 userland) | untested | untested | untested | achieved | [@vsinh14](https://github.com/vsinh14) |
| 65UR9S | ? | MT9655 (32-bit ARM userland) | U09.0 (from the 09.60 firmware generation; not read from the device) | V0000.09.60V.Q0618 | untested | Chromium 111 "WebViewer/7.0.15" (Cobalt, aarch64 UA) | untested | untested | untested | achieved | unit owner |
| 43E7HQ (internal 43A56FEVS) | FR (EU) | MTK9602 (armv7l) | U09.09 (build family; Hisense_GetOSVersion not read) | V0000.09.09G.P0930 | ? | Chromium 111 (Linux armv7l) | untested | untested | working | achieved | [@AlexBsrd](https://github.com/AlexBsrd) |
| 85U75LEVS (serial type 85U7LE) | EU_B (RUS) | MTK9618 (aarch64 kernel 5.4.302, armhf userland) | U09.61 | V0000.09.61B.Q0704 (EU_B) | ? | Chromium 111 "odin" (Browser/8.3.2, aarch64 UA) | untested | untested | untested | achieved | [@vitokornelio](https://github.com/vitokornelio) |
| 55U61KEVS | EU_A (DNK) | MTK9618 | U07.50 | V0000.07.50T.N1222 | ? | Chromium 100.0.4896.127 | untested | untested | untested | achieved | [@davidfeldner](https://github.com/davidfeldner) |
| 55U77SL (internal 55U73SEVS_26, serial type 55U7SE) | EU_B (RUS) | MTK9618 (mt5879; aarch64 kernel 5.4.302, armhf userland) | U09.60 | V0000.09.60B.Q0516 | ? | Chromium 111 "odin" (armv7l; UA PageReader/5.2.1) | untested | untested | working | achieved | [@Malifer1](https://github.com/Malifer1) |
| VS1140FE2_0407 (Toshiba-Vestel, brand tve) | EU (tve) | Novatek NT72690 (aarch64 kernel, armhf userland) | U09.09 | V0000.09.09R.Q0107 | 2140 | Chromium (armv7l) | untested | untested | untested | achieved | [@jasimancas](https://github.com/jasimancas) |
| 43Q60QUV (retail 43Q6QV) | BRA / AM | MediaTek MTK9603 (opkg arch mtk9603; device tree mt5896 / mt5873, armv7l) | U09.60 | V0000.09.60L.Q0623 (43Q60QUV) | ? (SSDP M-SEARCH gave no response) | Chromium 111.5563.5.1 "Odin" (armv7l, UA VIDAA/9.0) | working | untested | working | achieved | [@lhenr1que](https://github.com/lhenr1que) |
| 43E70QEVS (retail 43Q6Q) | IND / EM_C | MediaTek MTK9603 | U09.60 | V0000.09.60W.Q0612 (43E70QEVS) | 3290 | Chromium 111.5563.5.1 "Odin" (armv7l, UA VIDAA/9.0) | working | untested | untested | untested | [@SayanthD](https://github.com/SayanthD) |
| 55U70QEVS (serial type 55U7QE) | EU_A (PRT) | MediaTek MTK9655 (aarch64 native) | U09.60 | V0000.09.60I.Q0804 (55U70QEVS) | not-exposed-over-SSDP (dd.xml stub on :3366) | Chromium 111.0.0.0 "WebExplorer/3.0.5" (aarch64) | working | untested | untested | achieved | [@crazz](https://github.com/crazz) |
| 55A56FEVS | FR | NT72671D | U06.12 | V0000.06.12K.N1213 | ? | ? | blocked | untested | untested | untested | [@Bakanda07](https://github.com/Bakanda07) |
| 32A4Q | EU_A | NT72690 | U09.60 | V0008.09.60U.Q0609 | 3290 | Chromium 111 / WebViewer 4.5.0 (aarch64) | working | untested | untested | untested | [@SiMo3373](https://github.com/SiMo3373) |
| 55M650ME | ? | MTK9602 (armv7l) | U09.09 | V0000.09.09C.P0930 (55M650ME) | ? | Chromium 111 "odin" (armv7l) | untested | untested | working | achieved | [@SGNight](https://github.com/SGNight) |
| 55M650ME | ? | MTK9602 (armv7l) | U09.62 | V0000.09.62Q.Q1012 | ? | Chromium (cobalt) "odin" (armv7l), not re-read on this build | untested | untested | working | achieved | [@SGNight](https://github.com/SGNight) |
| 50A6GV | US (MEX) | MTK9602 | U09.01 | V0015.09.01X.P0819 | 3290 | Chromium 111 "odin" | working | untested | untested | achieved | [@JavToscano](https://github.com/JavToscano) |
| 70A6K (internal 70A51HSV) | BRA (SSDP region 8) | MTK9602 (armv7l) | U09.09 | V0000.09.09K.P1124 | 3290 | Chromium 111 "odin" (Odin/111.5563.5.1, Chrome/111.0.5563.146 UA) | untested | blocked | untested | achieved | [@GabrielRoc](https://github.com/GabrielRoc) |
| 50A53FEVS_0006 (HAAM / Welcome OEM, brand=wel) | EM_A (SAU) | MTK9602 | U09.09 | V0000.09.09F.P0930 | not-exposed-over-SSDP (dd.xml stub on :3366) | Chromium 111 (Linux armv7l, API 3.0.1) | working | untested | untested | untested | [@elshorbagy38](https://github.com/elshorbagy38) |
| 55S7SA (internal 55S7SAVS_01, serial type 55S7SA) | EU_A (CHE) | MTK9618 (mt5879; aarch64 kernel 5.4.302, armhf userland) | U09.60 | V0000.09.60E.Q0516 (55S7SA) | not-exposed-over-SSDP (dd.xml stub on :3366) | Chromium 111 "SurfMaster/6.1.0" (aarch64 UA) | untested | untested | untested | achieved | [@Eisenfisch](https://github.com/Eisenfisch) |
| 75A61GEVS | EU | MTK9602 (armv7l) | U09.09 | V0000.09.09A.P0930 (75A61GEVS) | not confirmed on this unit (SSDP descriptors on :18400 and :3366 returned empty, as on sibling 43E7HQ) | Chromium 111 "odin" (armv7l), not re-read on this unit | untested | working | working | achieved | [@fernandesyuri33](https://github.com/fernandesyuri33) |
| 43A5FE | EU_A | MTK9602 | U09.09 | V0000.09.09F.P0930 (43A5FE) | 3290 | Chromium 111 "odin" | untested | working | untested | achieved | [@krisstakos](https://github.com/krisstakos) |
| 65Q70QEVS_0002 | EU (country not probed) | MTK9618 (aarch64 kernel 5.4.302, 32-bit ARM userland) | U09.60 | V0000.09.60A.Q0602 (65Q70QEVS_0002) | untested (not probed) | Chromium 111 | untested | partial | untested | achieved | [@MacRib](https://github.com/MacRib) |
| 43A6KTUK (internal 43A53FEVS_0011) | ? | ? | U09.09 (build family; Hisense_GetOSVersion not read) | V0011.09.09C.P0930 | ? | ? | untested | untested | working | achieved | [u/Sufficient_Damage541](https://reddit.com/user/Sufficient_Damage541) |
| 43Q70QEVS | EU_A / Ireland | MTK9618 (aarch64 kernel 5.4.302, 32-bit ARM userland) | U09.60 | V0000.09.60A.Q0602 (43Q70QEVS) | 3290 | Chromium 111 (Odin) | untested | blocked | working | achieved | [@williamoconnorme](https://github.com/williamoconnorme) |
<!-- INVENTORY:END -->

## What each token means on each unit

Every capability cell above is a single vocabulary token —
`working | trial | partial | gated | closed | open | armed | achieved | blocked | untested | n-a` —
so the matrix stays sortable and diffable. The measurement behind the token
lives in the optional `capability_detail` object of the same row in
`inventory.json` and renders below. Generated by `scripts/gen-inventory.py`;
never hand-edit between the markers.

<!-- INVENTORY_DETAIL:START -->
**50A51HUV — 09.01O.P0813**
- `launcher` **working** — The external canvas launcher ran on this unit. The on-TV bridge was also tested separately.
- `native_home` **working** — Free My TV generic build, owner-confirmed 2026-11-09; the Inputs/Settings/app-launch paths are not yet exercised (findings 13).
- `directfb` **working** — Lane 4 verified on this unit as the second mtk9602-hisenseui profile (`models.json`); see docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md and the 55A7KAU findings for the install/teardown path, which is the same supervisor.

**55A60LEVS — 09.60V.Q0612 (2026-07 EU_A)**
- `root` **blocked** — Blocked at the fileWrite gate: this build offers no write primitive for the fetcher/postinst chain. Community report, no model guide; validator and identity-gate shape in notes.

**43A60LEVS — 09.60V.Q0612 (2026-07)**
- `launcher` **working** — Owner-confirmed Lane 1 no-root Home installed and opened from the TV using the external Alvidaa server on the local network; the PC host must remain available. Root not tested by this report.

**65U8HAU (65E83GAVT, serial type 65U8H / intl 65U8HQ) — V0000.06.29X.P0813 (AU)**
- `launcher` **working** — Web UI + WebSocket + server-side install and Home-watcher bounce verified; the Appinfo.json self-install lane stays gated (see file_bridge_write).
- `file_bridge_traversal` **gated** — /file/fileRead of ../etc/shells and ../proc/version returns an empty body from a LAN HTTP origin (4 mode bases 0..3). The earlier 65U7H community claim of an open bridge did not reproduce here and has no public source.
- `file_bridge_write` **gated** — /file/fileWrite returns an empty body from a LAN HTTP origin.
- `identity_gate` **working** — The origin gate on /file/* and /hiSecurity/* is the identity gate in effect; /tvapi/initialData and /tvapi/deviceCode stay ungated and deviceCode is unmasked.
- `euladpp_untar` **gated** — /file/fileRead of ../APPS/euladpp/* returns an empty body from a LAN HTTP origin — the arming condition cannot even be read, let alone armed.
- `devtools_forge` **gated** — /tvapi/deviceCode is unmasked and TCP 9226 unfiltered (ECONNREFUSED), but /hiSecurity/* returns an empty body from a LAN HTTP origin, so the checkAccessCode forge is unreachable from this origin.
- `root` **blocked** — Blocked at the origin gate: /file/* and /hiSecurity/* return an empty body from LAN HTTP origins, and TCP 2222/2323/8008 are firewall-dropped. See the model guide's MODDING.md (LAN TCP port filter / DevTools surface).

**65U7H (board 65A65GAVT) — V0000.06.29X.P0813 (IN)**
- `pairing` **working** — Credentials are issued, but the ui_service actions stay silent: pairing completes, control does not.
- `file_bridge_traversal` **working** — WebSDK file bridge (POST localhost:9009/file/<api>) with ../ traversal, origin-gated to vidaahub.com and working over plain HTTP too. Mode bases 0=/tmp, 2=channelA, 6=/APPS, 7=/OAD.
- `file_bridge_write` **working** — Same WebSDK route as traversal; binary reads NUL-truncate and POSTs to /hiSecurity/* kill the handler with nothing supervising it back.
- `root` **blocked** — No exec door found on this build — bridge reads and writes, rc.local ships the /var/local/otaTest.sh call commented out, and /hiSecurity/* POSTs kill the handler. WIP (contributed by pavanjadhaw; issue #2).

**HE40E5600FFWTS — V0100.01.00A.N0410**
- `launcher` **untested** — Custom-UI templates ship (start-UI.sh + /3rd_rw/UI/index.html, PIXI) but the lane was never run end to end.
- `file_bridge_traversal` **open** — The browser runs as uid 0 with full CapEff, single-process, no seccomp — there is no sandbox to escape.
- `file_bridge_write` **open** — File.write is text-only (EINVAL for binary payloads); binaries land via File.download/curl.
- `euladpp_untar` **n-a** — The generation lacks the package.
- `devtools_forge` **n-a** — DevTools is already exposed (hisenseUI on 9223, hisense_browser on 9224) — there is nothing to forge.
- `root` **achieved** — Root + key-only Dropbear SSH on 22 with PTY; boot persistence owner-verified across multiple reboots (2026-11-04) via the HamService wrapper.

**100U7Q (100U70QEVS) — V0000.09.60I.Q0813**
- `root` **achieved** — Key-only root SSH on 8008 with PTY verified. No boot persistence: a real reboot closes 8008, and the chain re-arms with superwatch 83 (uninstall) + 82 (install).

**75UR9S — V0000.09.60W.Q0624**
- `root` **achieved** — Root + key-only SSH on 8008 verified 2026-11-04; boot persistence verified 2026-11-06 — the re_sshd serviceList autostart re-arms dropbear at every cold boot.

**43E7DS (43Q60SEVS_02, serial type 43E7SE) — 09.60W.Q0612**
- `launcher` **working** — A Mac-hosted launcher worked through the custom-app fallback and Home-state broadcasts. Browser self-install returned 503.
- `native_home` **working** — Free My TV 75U8QTUK port built against this unit's operationui CHB app.js (stock sha256 5c9e0aea…); SDK contracts identical to 75U8QTUK incl. module id 740m. Owner-verified with HAL screenshots on the ITA unit, survives reboots; needs the compiled_js/uncompiled_js cache reset.
- `file_bridge_traversal` **open** — String paths are confined to /APPS ('../' -> invalid path). A one-element array path (path: ["../proc/uptime"]) reads outside /APPS as uid 314; read-only. Measured on the ITA unit.
- `identity_gate` **working** — The gate blocks the websdk self-install (fileWrite on websdk/Appinfo.json -> 503); the FaaS fetcher write route is not gated.
- `root` **achieved** — The IPK postinst runs as uid 0 (13 installs observed). No Dropbear ships on this build, so persistence comes from the vendor service manager: a two-file service in an already-rw vendor package plus one serviceList.json entry, run at every boot as uid 314 and proven across a power-cycle. Second unit (ITA): the same service re-sends superwatch 83/82 at boot, so the postinst runs as uid 0 on every power-on without a click (about 45 s after reboot; four supervised reboots).

**50A6Q (50A60QXVT) — V0000.09.61B.Q0721**
- `file_bridge_traversal` **closed** — The validator rejects with a literal string, not an errno.
- `file_bridge_write` **gated** — Direct fileWrite returns 503; the ungated fetcher (empty permission block) is the working writer.
- `identity_gate` **working** — Bypassed in-process: an ISC request with origintype=service skips the check.
- `euladpp_untar` **blocked** — /APPS/euladpp/eulaDpp.tar.gz is root-owned.
- `devtools_forge` **achieved** — The checkAccessCode forge is accepted — security level 9, DevTools reachable on 9226.
- `root` **achieved** — Boot-persistent PFM/eval chain running as uid 0 plus key-only SSH on 2222, verified 2026-11-06. The vendor PFM debug framework evals PFMCheck lines as root at boot; a 10 s re-plant loop and a 15 s firewall-strip loop counter the runtime watchdog that deletes the gate flag.

**55A7KAU (internal 55U66GAVT) — V0000.09.09O.P1015**
- `launcher` **working** — The external server delivered the launcher, WebSocket and icons. The TV displayed the actual app list.
- `directfb` **working** — The most complete Lane 4 vetting in the repo: RAM trial, watchdog recovery, cold boot, app launch/return, short and deep STR standby, and uninstall all owner-verified on the standalone C++ supervisor. Profile `mtk9602-hisenseui`. See docs/models/55A7KAU/V0000.09.09O.P1015/findings/151-standalone-staging-requires-mktemp.md.
- `root` **achieved** — Boot-persistent 2026-11-06: the re_sshd serviceList autostart re-arms dropbear at every cold boot with an offline re-arm path. Chain and evidence in docs/models/55A7KAU/V0000.09.09O.P1015/findings/02-root-ssh.md.

**75U8QTUK — V0000.09.60I.Q0813 (UK)**
- `pairing` **working** — Sidee, profile 'modern', applist round-trip 2026-11-06 (findings/02).
- `launcher` **untested** — A test page loaded over LAN. The External Launcher was not tested.
- `native_home` **working** — Native DOM Home replaces the /Launcher route component in the writable operation-ui app.js, preserving the vendor lifecycle and routes; app list, inputs, TV Settings and app launch confirmed on screen. v2 merges apps and inputs into one list and adds CSS-gradient wallpapers (findings/09, findings/10); the swap survived a reboot (findings/11). Rollback is one command.
- `file_bridge_traversal` **open** — hiutils.fileRead traverses only with an array path: path:['../proc/uptime'] returns ret:true, while bare-string paths are rejected 'invalid path' (findings/05).
- `file_bridge_write` **open** — The write primitive is the FaaS fetcher: basic/fetcher fetchFile returns ret:true 'download finished', with markers written to /APPS and /APPS/pkgs/tv.vidaa.jsservice.basic/CHA/ (findings/05).
- `root` **achieved** — The 100U7Q chain armed 2026-11-06 (owner-authorized): the IPK postinst ran as uid 0 with CapEff 000001ffffffffff and ssh -p 8008 (dedicated ed25519 key in server/keys/, gitignored) gives uid 0 + PTY, with /etc/shadow and /data readable. Boot persistence achieved 2026-11-07: the re_sshd service re-arms SSH automatically at every boot — a supervised reboot at uptime 84000 s returned SSH at uptime 16.39 s with no browser re-arm (findings/11). The earlier state of this row (no autostart; re-arm with superwatch 83+82) was the pre-findings/11 measurement from findings/08. Teardown: findings/09 (native Home) and findings/11 (persistence hook).

**43A5LE (internal 43A60LEVS_0002) — V0000.09.60A.Q0707**
- `launcher` **working** — External server page, WebSocket, icon proxy and Home watcher verified. Browser self-install was blocked.

**43E7NQ — V0002.09.60A.Q0707**
- `launcher` **untested** — Only removal of a pre-existing Home tile and stock Home restoration were verified. Pairing and launcher operation were not tested.
- `file_bridge_traversal` **untested** — Bare-string ../ rejected 'invalid path' at every depth (recon-e7qtuk ladder, 2026-12-23); the one-element array path that works on the V0000 build was not tried on this unit.
- `file_bridge_write` **working** — Fetcher fetchFile + FaaS exec as uid 314 verified end-to-end: the module edited the registry and self-verified by readback; repeat runs correctly reported the entry already removed.

**43A5FE — V0010.09.09A.P0930**
- `launcher` **untested** — The local launcher report covers an on-device bridge. There is no verified External Launcher run for this firmware.

**55E7QTUK (internal 55E70QEVS_0002, serial type 55E7QE) — V0000.09.09D.P1001 (UK)**
- `launcher` **working** — The server-hosted launcher tile appeared after restart and the owner confirmed the canvas rendered.

**32A35HUV — V0000.09.01O.P0814**
- `launcher` **working** — The owner installed the launcher tile and verified it ran with the paired host.

**55E75LEVS — V0000.09.61B.Q0704**
- `launcher` **untested** — The external server and Home watcher were not exercised.
- `native_home` **working** — Native lane 3: the Free My TV component swap in the writable operation-ui app.js, with the owner allowlist (YouTube / Stremio Lite / TV Browser) and the merged inputs shelf; rendered on screen and survived a cold boot. Bridge lanes 1/2 (pairing + home watcher) were not exercised.
- `file_bridge_traversal` **open** — hiutils.fileRead traverses with a one-element array path (../proc/uptime read); bare strings are rejected 'invalid path'.
- `file_bridge_write` **open** — basic/fetcher fetchFile wrote markers as uid 314 to /APPS and to tv.vidaa.jsservice.basic/CHA/; direct hiutils.fileWrite was not tested.
- `devtools_forge` **untested** — not needed for this chain; the superwatch/IPK path was used instead.
- `root` **achieved** — fetcher.fetchFile → superwatch 83/82 → vendor opkg postinst as uid 0 (CapEff 0000003fffffffff); patched static ARM32 Dropbear with key + owner password on :22; boot-persistent via the re_sshd serviceList autostart (ARMED ~30 s after each of four cold boots).

**55U61KEVS; 75E86GAVS (retail 75U8KQTUK); 75E7KQ Pro; 65U6KE; 55E86GEVS (retail 55U8KQ) — V0000.09.62C.Q0924**
- `launcher` **untested** — The report covers Legacy Native Home only.
- `native_home` **working** — Native lane 3: Free My TV component swap in the writable operation-ui app.js (route[0].component for /Launcher only). The tested SDK interfaces match those of 75U8QTUK (app-service/getAppList, all-inputs/changeSourceTo, setting.open, apc/CMDMETHOD), so the free-my-tv-75u8qtuk adapter was reused unchanged. Home, Input, HDMI switching, TV Settings, and AirPlay verified; survived a cold boot byte-identically. A follow-on 'Arc Home' variant adds MENU->settings (key 409 MENU_SRC), a UTC-safe clock via _V_SDK_.biz.date.getLocalDate, and Recent via _V_SDK_.biz.source.getCurrentAppSource().
- `file_bridge_traversal` **open** — hiutils.fileRead traverses with a one-element array path (../proc/uptime read); bare-string paths are rejected 'invalid path:../proc/uptime'.
- `file_bridge_write` **open** — The write primitive is the FaaS fetcher: basic/fetcher fetchFile returns ret:true 'download finished', writing as uid 314 to /APPS and /APPS/pkgs/tv.vidaa.jsservice.basic/CHA/ (markers + installer.ipk). WebSDK_createFileRequest is not exposed.
- `root` **achieved** — fetcher.fetchFile -> superwatch 83 (uninstall) / 82 (install) -> vendor opkg postinst as uid 0 (CapEff 0000003fffffffff); patched static ARMv7 (EABI5) Dropbear, key-only on :8008; boot-persistent via the re_sshd serviceList autostart (re-arms ~30s after a cold boot). 75E86GAVS notes: same chain; the minimal IPK needs `mv` of every bundled file out of the opkg extract root (/APPS/pkgs/APPS/.re_sshd) before use, and the postinst environment lacks id/rmdir/setsid — read /proc/self/status instead of id, use dropbear's own daemonizing (no setsid).

**43A6K (internal 43A53FEVS_0011) — V0000.09.09C.P0930**
- `pairing` **working** — RemoteNow PIN pairing and subsequent control worked; SSDP transport_protocol 3290 was independently read again on 2026-11-12.
- `launcher` **working** — Adapted Alvidaa-based web launcher: app launch, regular and quick TV settings, and Home-watcher redirect worked. Web relaunch delay remained.
- `native_home` **working** — Owner-observed on 2026-12-04: the upstream alvidaa v3.1 component rendered inside the stock VIDAA Home runtime. The TV displayed nine input sources and reported HDMI1 connected. Trial rollback restored the previous KinoHub launcher byte-for-byte. A subsequent confirmed activation worked and the application registry hash was preserved. Cold-boot persistence and app launch were not tested in this run.
- `file_bridge_traversal` **open** — Native HiUtils file bridge mode 6 reads ../ paths, including the stock rc.local and the hook location.
- `file_bridge_write` **open** — Native text fileWrite staged ../var/local/otaTest.sh and was read back exactly; this does not mean every protected path is writable.
- `identity_gate` **untested** — Per-app identity/origin gate behaviour and the ISC/service-origin bypass were not independently tested on this unit; do not infer their result from successful native file-bridge access.
- `euladpp_untar` **untested** — Not tested; the successful root chain used the existing rc.local / otaTest.sh hook instead.
- `devtools_forge` **untested** — Not demonstrated. The DevKit Device Code was obtained, but an unrelated installation key failed Secure Code verification; this is not a test of checkAccessCode forging.
- `root` **achieved** — Owner-confirmed on 2026-11-11/12: stock rc.local invokes otaTest.sh as uid 0; static Dropbear 2026.94 on :2222 accepts password/key commands and static SFTP works. Boot-ID change and automatic SSH return after restart/Power-on verified without browser re-arm. Normal PTY remains nonfunctional (UNIX98_PTYS disabled; legacy pairs allocate but transfer no data).

**65C350LE (Toshiba-branded) — V0000.09.09H.P0930**
- `pairing` **working** — RemoteNow MQTT pairing over :36669 succeeded first try via Sidee (c5d7598), PIN flow, profile 'modern'. The session has held across helper restarts. Reported 2026-11-12.
- `launcher` **untested** — Not alvidaa's launcher. For the record, a third-party canvas launcher (gilbertmsipha/cleanyourtv-vidaa, helper lane) does run end-to-end on this unit: tile install over MQTT, 1080p render in the TV browser, and Inputs/HDMI switching through the helper. That says the browser, tile-install and remote-control paths are open on this build, but says nothing about alvidaa's own lanes.

**50U7DSE (internal 50U73SEVS_01, serial type 50U7SE) — V0000.09.62N.Q0923**
- `launcher` **untested** — Browser self-install returned 503. No external server run was reported.
- `native_home` **working** — Free My TV (75U8QTUK port) component swap; action paths (app launch / input switch / settings) owner-verified on screen (2026-11-11). The replacement survived a cold boot.
- `file_bridge_traversal` **open** — hiutils.fileRead traverses with a one-element array path (../proc/uptime -> ret:true); bare strings are rejected 'invalid path'.
- `file_bridge_write` **gated** — Browser fileWrite (HiUtils_createRequest) returns 503 'client request permission check error, please check appconfig' — the identity gate. The working write primitive is the FaaS fetcher (basic/fetcher fetchFile, uid 314), a different surface.
- `identity_gate` **working** — Per-app {appid,md5,permissions} gate: the 503 appconfig rejection on browser fileWrite. The fetcher write route is not gated.
- `root` **achieved** — fetcher.fetchFile wrote sw2.js + installer.ipk; superwatch 83/82 installed re.installer; postinst ran uid 0 (CapEff 0000003fffffffff) and started key-only Dropbear on :8008. Boot persistence via re_sshd serviceList autostart re-arms dropbear at every cold boot (~30 s).

**VS1165UD1_0400 (Toshiba/Vestel; retail model unconfirmed) — V0000.06.10S.N1222**
- `pairing` **working** — Python vidaa-control successfully completed RemoteNow MQTT PIN pairing; TV control broker reachable on TCP 36669. End-to-end custom launcher not tested.
- `file_bridge_traversal` **closed** — WebSDK_createFileRequest fileRead of ../proc/version returned an empty string from ordinary HTTP and again through a vidaahub.com DNS-mapped HTTP origin; tested with modes 3 and 0. alvidaa recon v8 returned empty response from WebSDK_createFileRequest for file reads. No successful traversal observed in these tests; whether the cause is an origin gate, path restriction or other interface behaviour is unconfirmed.
- `root` **untested** — No root method executed. Browser file access attempt failed in tested context; IPK prerequisite tests were only run in the normal browser, not an authorised application context. Root remains untested.

**65A85QEVS — V0000.09.60A.Q0602**
- `pairing` **untested** — Not exercised: no client cert on the host. The chain needs no pairing.
- `launcher` **untested** — No external watcher or pairing test was reported.
- `native_home` **working** — Free My TV installed in the stock Home runtime and survived a cold boot.
- `file_bridge_traversal` **open** — hiutils.fileRead traverses with a one-element array path (../proc/uptime -> ret:true); bare strings are rejected. Read-only probe.
- `file_bridge_write` **closed** — Browser fileWrite (HiUtils_createRequest) returns 503 'client request permission check error, please check appconfig'; WebSDK_createFileRequest does not exist on this build. The working write primitive is the FaaS fetcher (basic/fetcher fetchFile, uid 314).
- `identity_gate` **gated** — The 503 appconfig rejection on browser fileWrite; the fetcher route is not gated the same way.
- `root` **achieved** — fetchFile wrote sw2.js + installer.ipk; superwatch 83/82 installed re.installer (Architecture: mtk9618); postinst ran uid 0 and started the Node root shell on :8008. fetchFile cannot create directories, so the PFM payload is planted by the postinst, not by the fetcher.

**55U67LEVS (55U6LE series) — V0000.09.60A.Q0707 (55U67LEVS)**
- `pairing` **working** — modern profile, colon-formatted MAC, one PIN dialog, tokenissuance with a 2-day access / 30-day refresh token (2026-11-14).
- `file_bridge_traversal` **open** — path:['../proc/uptime'] -> ret:true with content; path:'../proc/uptime' -> ret:false 'invalid path' (2026-11-14).
- `root` **achieved** — One-shot uid-0 postinst verified 2026-11-14 (Uid 0, CapEff 000001ffffffffff) after fixing the IPK for the vendor opkg (AppId/AppName + non-empty data.tar.gz). No boot persistence and no shell; /config remounts rw and back cleanly as root.

**75U7KQ; 65E86GEVS; 65A67GEVS (75U63KAVS / 65E8GE / 65A67GEVS_0002) — V0000.09.09O.P0930**
- `pairing` **working** — 75U7KQ @aleskxyz 2026-11-26: CN=VidaaAppAndroidV01 client cert + modern MQTT profile; colon-formatted Wi‑Fi TV_MAC; broker :36669 TLS; PIN accepted, tokenissuance written (2-day access token). 65E86GEVS: pairing not exercised on that unit.
- `launcher` **untested** — 75U7KQ verified pairing only. No External Launcher run was documented for this group.
- `native_home` **working** — 75U7KQ: Free My TV 09o build rendered on screen; survived rollback→install cycle and coexists with boot-persistent root SSH. 65E86GEVS: not installed. 65A67GEVS (2026-11-28): Lane 3 free-my-tv-09o installed via the 75u7kq profile because the live operationui CHB/apps/launcher/js/app.js is byte-identical (md5 8131f9a4…); renders, Prime Video launches, shelf curation (Manage shelf) works, and it survives a full power cycle. Stock app.js + JS cache backed up under /var/local/alvidaa/backup for rollback. 75U7KQ: native lane 3 via free-my-tv-09o component swap in CHB operation-ui app.js (native-install.cjs --model 75u7kq); apps/icons owner-confirmed; stock md5 8131f9a4… pinned under firmware/75u7kq/. 65E86GEVS: operation-ui identified statically (MODULE_LAUNCHER, app-service uses getCurrentShowApps on this branch); bridge lanes 1/2 not exercised.
- `file_bridge_traversal` **open** — HiUtils fileRead with '/' traversal read world-readable files outside the mode base (verified on 65E86GEVS static guide). Array-path hiutils traversal not re-probed on 75U7KQ. 65A67GEVS (2026-11-28): HiUtils_createRequest fileRead mode 6 read ../hidata/critical/config/critical.ini, ../APPS/ModelInfo.ini, ../APPS/websdk/Appinfo.json and ../APPS/domain/domain_list.json from a LAN page.
- `file_bridge_write` **open** — 65E86GEVS: HiUtils fileWrite ret:true to /APPS, /OAD, /var/tvservice and /tmp from a page context. 75U7KQ: basic/fetcher fetchFile staged sw2.js and installer.ipk to jsservice.basic CHA (ret:true 'download finished', uid 314) for the 53/54 install chain. 65A67GEVS (2026-11-28): basic/fetcher fetchFile staged a module into tv.vidaa.jsservice.basic/CHA/functions/fetch/ as uid 314 (ret:true 'download finished').
- `identity_gate` **n-a** — hiutils enforces appconfig per action (setDebugPort/installApplication -> 503) but permits the fileRead/fileWrite pair, and the phoenix permission check is bypassed by an empty identifier regardless. No per-app gate blocks the open APIs on this build. 65A67GEVS (2026-11-28): empty-identifier bypass confirmed on localhost:9009 (hiutils getOSVersion/getDebugPort/deviceCode, system/pkgmgr getInstalledPkgs all ret:true).
- `devtools_forge` **untested** — Not tested. For the record, setDebugPort and installApplication are refused with 503 appconfig while fileRead/fileWrite are allowed. 65A67GEVS (2026-11-28): deviceCode readable and getDebugPort returned ret:true via the empty-identifier bus; the forge/setDebugPort path was not exercised.
- `root` **achieved** — Subclass A (65E86GEVS): superwatch_server UDS gid 616; command 55 RunIpkRestoreCommand builds an unquoted shell command from the pkg-name arg — setuid root shell; persistence mechanism withheld in public guide. Subclass B (75U7KQ, owner-verified 2026-11-26): fetcher → superwatch 54 uninstall / 53 install → vendor opkg postinst as uid 0 (CapEff 0000003fffffffff); u7q mtk9618 Dropbear on :8008; re_sshd serviceList autostart survives cold boot (~20s to listen). Teardown: remove /APPS/.re_sshd artifacts and restore serviceList.json from /var/local/alvidaa/re_sshd-backup/serviceList.json.pristine. 65A67GEVS (2026-11-28): command 55 RunIpkRestoreCommand unquoted pkg-name injection evaluated by root /bin/sh; a benign $(...) wrote the executing shell's /proc/self/status (Uid: 0 0 0 0) to /tmp and the probe read/deleted it. Non-persistent by design: no dropbear, boot hook or re_sshd installed; verified boot untouched. Full payload withheld.

**65A70LAVT (serial type 65A7NA) — V0000.09.60A.Q0707 (65A70LAVT)**
- `pairing` **working** — 2024 VidaaAppAndroidV01 cert + modern credentials; colon-formatted MAC; PIN + tokenissuance.
- `file_bridge_traversal` **open** — bridge ../ escape verified with readable output (mode 0 -> /tmp, mode 4 -> /data).
- `identity_gate` **working** — fileWrite -> 503 'client request permission check error, please check appconfig'; same gate as 43A5LE/55U67LEVS. Cross-confirmed on a second unit (85U8Q, V0000.09.60F.Q0528).
- `root` **achieved** — uid 0 via the rc.local otaTest.sh hook; boot-persistent. Dropbear 2024.86 on :8008, key-only.

**55U65QEVS (retail 55U7QTUK; serial type 55U6QE) — V0000.09.60A.Q0602 (55U65QEVS)**
- `pairing` **working** — Sidee, modern profile; used only as an out-of-band way to open the browser during development.
- `launcher` **untested** — Only Legacy Native Home was reported.
- `native_home` **working** — Lane 3 component swap on CHB; install/rollback identical to 65a85qevs (pinned md5 match).
- `identity_gate` **gated** — Hisense_SupportAppConfig() = true; editing websdk/Appinfo.json byte-identically still returns the 503.
- `root` **achieved** — Node TCP shell on :8008 as uid 0 (no dropbear/sshd/nc on this build; all persistent fs nosuid). Re-armed by the BaseService autostart ~19 s after each boot.

**65U7NQTUK — 09.61B.Q0704**
- `pairing` **working** — Modern profile verified with client_mobile_android.p12 cert/key and colon-separated TV_MAC; PIN accepted and tokens.json written.
- `launcher` **blocked** — Web UI + live state work in TV browser, but non-root app installation is blocked by the appconfig permission check ('client request permission check error please check appconfig') and hisense://debug is unavailable.

**65U70QEVS (65U7QE) — V0000.09.60I.Q0804**
- `pairing` **working** — RemoteNow MQTT on 36669, cert + token auth, auto-pairs with the launcher server.
- `launcher` **working** — Lane 1 operational (web launcher via /api/open). Admin web UI for sources/apps. Lane 3 (native) untested on this unit.
- `file_bridge_traversal` **open** — fileRead resolves relative to /APPS, explicit .. blocking on Q0804. All paths inside /APPS readable.
- `file_bridge_write` **open** — fetchFile (FaaS fetcher) writes arbitrary files as uid 314 to any absolute path under /APPS. Verified with test file write+readback.
- `root` **achieved** — Root SSH on port 8008, key-only ed25519 auth. Dropbear 2022.83 aarch64 static-pie (433 KB, built with zig cc + musl). IPK install via superwatch socket commands 83+82. Postinst runs as uid 0 with full capabilities (CapEff 000001ffffffffff). Firewall rule injected into FIREWALL_IN_EULAON. ALV_BLOCK telemetry chain (15 rules). No boot persistence — reboot clears all; re-arm with the install chain.

**100U7SAU (SSDP modelName 100U7QE) — V02.09.50U.Q0311**
- `pairing` **working** — modern profile via Sidee; an MQTT session kicks a concurrent Sidee session off the broker (one session per TV).
- `launcher` **untested** — No External Launcher run was reported. Lane 2 verified 2026-11-25: alvidaa-home tile registered in launcher/allAppsInfo.txt and launched via ui_service/actions/launchapp after a VIDAA sweep; bridge served the page on 127.0.0.1:8770. Retired in favour of lane 3 the same day.
- `native_home` **working** — alvidaa native Home via the operationui app.js /Launcher route component swap (candidate pinned to stock sha256 96dc95be6afd0d0f8d5806a8c54e14036ee59ca0a8dd84f68c70072875abb31c; candidate md5 e751bee542bcba88148283e6e600bc8a). Stock backup kept on-device (/var/local/app.js.stock-2026-11-25) and off-TV. Rollback = restore stock app.js + reboot. Owner-confirmed working 2026-11-25; survives reboot.
- `directfb` **trial** — Lane 4 `auto-systemui` trial takeover only: SystemUI replacement, GPU, remote, catalog, Netflix/YouTube launch and Home return, STR/focus logging, and reboot restore confirmed on a live contributor sweep. The persistent boot hook and native `app.json` sideloading under enforcing SELinux are still unproven here, so treat this as a trial result, not an install result. See docs/models/100U7SAU/V02.09.50U.Q0311/findings/01-lane4-directfb-launcher.md.
- `root` **achieved** — Key-only SSH on 8009 with root uid 0; boot persistence via re_sshd BaseService in tv.vidaa.jsservice.basic/CHA/services + one serviceList.json autoStart entry; re-arms at every cold boot (ARMED attempt 1, two consecutive boots verified).

**55A6NV (platform model 55A60QUV) — V0000.09.60L.Q0623**
- `pairing` **working** — RemoteNow pairing with modern profile + colon-formatted MAC completed; tokens.json generated. Factory reset required re-pairing.
- `launcher` **working** — External-server Home lane (Lane 1) verified end-to-end: Alvidaa Home page loads, WebSocket connects, the 'Home' tile enters the MQTT applist after a full power cycle, and the Home-button watcher logs launched: 'Home' with the server URL. The web-app registry /APPS/websdk/Appinfo.json is written through the FaaS fetchFile lane as uid 314; the installer now creates it when missing (factory state) and treats a missing file as alreadyRemoved on teardown. Registry and its .alvidaa-home.bak backup survived a cold power cycle. A second cold boot (2026-11-29) kept the tile in the applist, and the Home button bounced on the first press, before any manual app launch; the server's MQTT reconnect window is pinned to 1-5 s so the watcher is live by the time the UI is up. VIDAA Stream/Moonlight's root-managed runtime autostart survived a reboot and served the tile from 127.0.0.1:8870 (HTTP 200). Owner report (2026-12-05): HEVC delay estimated at 500-2000 ms with FPS around 40-80 at 1080p120 and 50-65 at 1080p60; exact measurement method is unknown. After RTC helper installation, owner confirmed Fast/WebRTC displayed video; TV status recorded 15,371 decoded frames, zero lost packets, about 1.45 s mean jitter-buffer delay, then `input-backpressure` termination. Helper-load preflight passed; long-run stability and latency tuning remain open. Reported 690/520 Mbps throughput does not measure LAN latency or jitter; see MOONLIGHT.md.
- `native_home` **working** — Lane 3 Alvidaa native Home is active and owner-confirmed independent of the external server. Bundle, SystemUI and rendered-frame verification plus cold-boot survival are documented in docs/models/55A60QUV/V0000.09.60L.Q0623/findings/07-lane3-native-home-preflight.md and docs/models/55A60QUV/V0000.09.60L.Q0623/findings/00-project-progress.md.
- `identity_gate` **gated** — fileWrite returns 503 'client request permission check error, please check appconfig'; the browser 'INSTALL AS APP' path fails with the same permission check. The FaaS fetchFile lane is the working write primitive.
- `root` **achieved** — Superwatch operation 82 installs a standard IPK whose postinst starts key-only ARMv7 Dropbear on TCP 2222. SSH reported Uid: 0 0 0 0. The model-specific root hook re-arms Dropbear with sources limited to the owner's LAN hosts, and starts the Phoenix Moonlight runtime as UID 0 on loopback; autostart survived a reboot. The hook backup, kill-switch, and rollback are recorded in finding 08.

**85U7SE — V0000.09.62M.Q0921**
- `pairing` **working** — Modern-profile PIN pairing via the RemoteNow broker; applist 33 entries (AU presets).
- `root` **achieved** — Same chain as 75UR9S/75U8QTUK. Verified interactive root shell over key-only dropbear 2022.83 (static aarch64, no-pie relink required); postinst log retained at /APPS/.re_sshd/installer_log.txt. Rollback documented in the model guide.

**65UR9S — V0000.09.60V.Q0618**
- `root` **achieved** — Root shell on TCP 8008 verified 2026-11-22 (uid 0, CapEff 000001ffffffffff, from the operator PC over the LAN). Boot persistence verified across a real reboot: the re_sshd service armed the channel on its first attempt, ~31 s after boot, with no browser and no operator action.

**43E7HQ (internal 43A56FEVS) — V0000.09.09G.P0930**
- `pairing` **working** — server/pair.py with the 2024 app certificate, profile 'modern': PIN accepted, tokens issued (2026-11-26).
- `launcher` **untested** — Lane-1 bridge started and paired, launcher not installed as an app; home watcher not exercised.
- `native_home` **working** — Generic native-platform.js + native-entry.js route swap on /APPS/channelA/operation-ui/apps/launcher/js/app.js (stock md5 e988dfe7…, 305:305, mode 0664). Rendered (HAL screenshot); owner launched apps from it and returned with Home. Input switching with a live source not specifically confirmed.
- `file_bridge_traversal` **open** — fileRead mode 6 with ../ from a plain TV Browser page reads /etc/rc.d/rc.local, /proc and /sys/fs/selinux/enforce.
- `file_bridge_write` **open** — fileWrite (writedata, mode 6) under ../var/local writes and reads back byte-identical. A write followed by a quick mains pull left a 0-byte file: wait or sync.
- `identity_gate` **untested** — Not tested; not needed for the hook chain.
- `euladpp_untar` **untested** — Not tested; the rc.local otaTest.sh hook was used instead.
- `devtools_forge` **untested** — Not tested.
- `root` **achieved** — Verified 2026-11-26: hook log shows Uid 0 at uptime ~6 s; persists across cold boot and /bin/reboot (busybox reboot is ignored). /sys/fs/selinux/enforce = 0.

**85U75LEVS (serial type 85U7LE) — V0000.09.61B.Q0704 (EU_B)**
- `file_bridge_traversal` **open** — hiutils.fileRead traverses with a one-element array path (['../proc/uptime'] read); bare-string paths are rejected 'invalid path'.
- `file_bridge_write` **open** — basic/fetcher fetchFile wrote markers, sw2.js, and installer.ipk as uid 314 (ret:true 'download finished') to /APPS and tv.vidaa.jsservice.basic/CHA/functions/fetch/; direct hiutils.fileWrite was not probed.
- `root` **achieved** — fetcher.fetchFile -> superwatch 83/82 -> vendor opkg postinst as uid 0 (CapEff 0000003fffffffff); patched static ARMv7 musl Dropbear 2022.83 key-only on :22 with PTY; boot-persistent via re_sshd serviceList autostart (verified across /sbin/reboot on 2026-11-27, SSH back ~45-50 s after boot).

**55U61KEVS — V0000.07.50T.N1222**
- `pairing` **working** — RemoteNow pairing and the MQTT control lane were exercised on 2026-11-28; not required by this chain.
- `file_bridge_write` **open** — fileWrite mode 6 (base /APPS) works with the writedata key and ../ traversal; there is no mkdir/list/symlink API.
- `identity_gate` **n-a** — serviceManager.checkIdentifier() returns true unconditionally; no appconfig/503 gate on this build.
- `root` **achieved** — Verified uid 0 with CapEff 0000003fffffffff; key-only Dropbear 2022.83 on 8008; PTY; 8008 ACCEPT in INPUT + FIREWALL_IN_EULAON; boot-persistent across a cold boot.

**55U77SL (internal 55U73SEVS_26, serial type 55U7SE) — V0000.09.60B.Q0516**
- `launcher` **untested** — Neither web bridge was exercised.
- `native_home` **working** — Free My TV (75U8QTUK port) component swap into the CHB operation-ui app.js (byte-identical to 65A85QEVS / 09.60A); rendering + cold-boot survival verified.
- `file_bridge_write` **open** — basic/fetcher fetchFile wrote sw2.js and installer.ipk as uid 314 ('download finished'); direct hiutils.fileWrite was not probed.
- `root` **achieved** — Fetcher (basic/fetcher fetchFile, uid 314) → superwatch 83/82 → opkg postinst uid 0 (CapEff 0000003fffffffff) → key-only static ARMv7 Dropbear 2022.83 on :8008. Boot persistence via re_sshd serviceList autostart (re-arms ~30s after cold boot, verified across two cold boots).

**VS1140FE2_0407 (Toshiba-Vestel, brand tve) — V0000.09.09R.Q0107**
- `file_bridge_write` **open** — HiUtils_createRequest fileWrite with writedata param (not data as on MTK builds); path traversal via ../ from /APPS/ chroot reaches system files.
- `root` **achieved** — FaaS module dropped via file bridge → knode loads it at localhost:9009/function/basic/fetch/<name> → net.createConnection to /var/run/superwatch_socket → commands 52/54/56/58 compose shell unquoted → $() evaluated as root. Persistence: kilby debug boot hook (/OAD/start-kilby.sh on writable /vddt partition), verified across 3 reboots.

**43Q60QUV (retail 43Q6QV) — V0000.09.60L.Q0623 (43Q60QUV)**
- `pairing` **working** — RemoteNow MQTT pairing against the owner's server is owner-verified: connected and paired, state app; /api/open loads a page in the TV browser.
- `launcher` **working** — External-server launcher lane verified by the owner; the native lane-3 Home is the native_home capability.
- `native_home` **working** — deskbox-home installed over the operation-ui CHB bundle (stock app.js 323,476 bytes, sha256 5c9e0aea...); renders at 1920x1080 in SystemUI and survives a software reboot. Stock bundle and both JS caches are backed up; installer rollback restores them.
- `file_bridge_traversal` **open** — A one-element array path (path: ["../proc/uptime"]) reads outside /APPS as uid 314 (phoenix, group 616). A string '../' path is rejected as invalid path. Read-only primitive.
- `file_bridge_write` **gated** — fileWrite on websdk/Appinfo.json returns 503 'client request permission check error, please check appconfig'. The browser self-install lane is closed; the fetcher write is a different surface.
- `identity_gate` **working** — The per-app {appid,md5,permissions} gate is present on this 09.60 build and is what refuses the browser fileWrite above.
- `euladpp_untar` **untested** — Not tested on this unit.
- `devtools_forge` **untested** — Not tested on this unit.
- `root` **achieved** — basic/fetcher fetchFile writes as uid 314; /var/run/superwatch_socket (group 616) accepts uninstall/install from uid 314 and refuses uid 0; the IPK postinst runs as uid 0 (CapEff 000001ffffffffff). Channels: static ARMv7 Dropbear on 2222 (key-only) and Node/phoenix TCP shell on 8008. Persistence: resvc service in tv.vidaa.jsservice.basic/CHA/services re-arms 83/82 at every boot; observed across software reboots, not a mains cycle. Package Architecture must be mtk9603.

**43E70QEVS (retail 43Q6Q) — V0000.09.60W.Q0612 (43E70QEVS)**
- `launcher` **working** — External server page, WebSocket, icons and backgrounds verified. Direct browser self-install returned 503.

**55U70QEVS (serial type 55U7QE) — V0000.09.60I.Q0804 (55U70QEVS)**
- `pairing` **working** — RemoteNow MQTT 36669, cert + token auth via owner's external Lane 1 server.
- `launcher` **working** — Lane 1 operational on owner's server (/api/open page delivery verified).
- `file_bridge_traversal` **open** — vowOS/hiutils fileRead works inside /APPS (FaaS tree readable); .. jail documented on Q0804 (sibling finding 01), not re-measured here.
- `file_bridge_write` **open** — basic/fetcher fetchFile writes as uid 314 into /APPS; marker write + readback verified on this unit.
- `root` **achieved** — Key-only SSH root on 8008, boot-persistent via re_sshd autostart (verified cold reboot 2026-12-13). Dropbear 2026.94 aarch64 static-pie (zig cc musl); fill_passwd patch mandatory. Teardown: serviceList.json.bak + rm service + 83 uninstall + rm /APPS/.re_sshd.

**55A56FEVS — V0000.06.12K.N1213**
- `launcher` **blocked** — The canvas loaded over the legacy MQTT connection, but browser self-install was blocked.

**32A4Q — V0008.09.60U.Q0609**
- `pairing` **working** — RemoteNow MQTT PIN pairing and subsequent control verified by the owner.
- `launcher` **working** — Lane 1 external-server launcher operational in daily use on a UGREEN DXP2800 NAS using Docker. Native app launching, HDMI switching, standby, reconnect, Home watcher and favorite-button return verified. Launcher and watcher modified from alvidaa v3.3; upstream v4.0 not tested.

**55M650ME — V0000.09.09C.P0930 (55M650ME)**
- `pairing` **untested** — Not tested. The RemoteNow broker on :36669 enforces mTLS at the TLS layer - a self-signed client certificate is rejected with 'tlsv1 alert unknown CA' before MQTT CONNECT - and the genuine CN=VidaaAppAndroidV01 certificate from the official VIDAA app is not present in server/keys/. The file-bridge lane needs no pairing, so it was used instead.
- `launcher` **untested** — The pairing-based launcher was not tested on this build.
- `native_home` **working** — Working. Installed over the SSH-free root channel (tools/launcher-host/root-channel.cjs --transport su), because this unit has no OpenSSH and no dropbear: the vidaa-su command lane carries the install. The variant pairing alvidaa x 55M650ME / V0000.09.09C.P0930 is now listed as verified. The Free My TV (U09.09 operation-ui) variant installs and passes the installer's frame check on this unit but renders only the input tile - no clock, no apps, no dock - so it is NOT listed as verified here. See the model guide. Working on the native lane (lane 3), which needs no pairing: the repo's own alvidaa variant is installed as the TV's main launcher and was seen rendering (clock, focused input name, device art, Apps/Settings/Launcher dock). Install -> rollback -> install all verified; rollback restores the stock bundle byte-for-byte (md5 e988dfe7...). The pairing-based lanes (1 and 2) still need the VIDAA app certificate, so they remain untested on this unit.
- `file_bridge_traversal` **open** — Verified: HiUtils_createRequest exists (it is invisible to the fingerprint page's Hisense_*/WebSDK_* enumeration - absence there is a probe blind spot, not a missing function). fileRead mode 6 with ../ reaches ../proc/version, ../etc/rc.d/rc.local (4189 bytes), ../sys/fs/selinux/enforce and ../proc/self/attr/current.
- `file_bridge_write` **open** — Verified: fileWrite mode 6 with writedata to ../var/local/alvidaa-tvcheck-probe.txt returned ret:true/'success', read back 96 bytes byte-identical, and teardown (overwrite with empty content) was re-verified as 0 bytes. The bridge does NOT create parent directories: a write to ../var/local/<new-dir>/<file> returns ENOENT on the resolved path. No fileDelete/fileRename exists, so a written file can be emptied but not unlinked.
- `identity_gate` **untested** — Not tested. Do not infer the gate result from the successful native file-bridge access on this unit.
- `euladpp_untar` **untested** — Not tested; the intended root lane uses the stock rc.local / otaTest.sh hook, not the euladpp untar condition.
- `devtools_forge` **untested** — Not tested.
- `root` **achieved** — ACHIEVED and verified on the owner unit 2026-12-08. The stock rc.local runs /var/local/otaTest.sh as uid 0; the hook was staged through the mode-6 file bridge and ran after a power cycle (TV report: uptime 45.17 s, proof bytes 5211, root true). Over the channel: Uid 0 0 0 0, CapEff 0000003fffffffff, Seccomp 0, /bin/sh -> /openbox/bin/bash. Three channels: reverse /bin/sh over bash /dev/tcp to the owner host, a file-bridge command slot with a completion-token marker, and the vidaa-su daemon (static armv7 musl Rust) on TCP 2323, LAN-scoped. Persistence: the hook re-pins the resolver and re-applies the iptables rules at every boot, because iptables is RAM-only and the DHCP client rewrites resolv.conf. transport_protocol is still unread on this unit (its dd.xml carries no such field); pairing remains untested (mTLS, missing CN=VidaaAppAndroidV01 cert).

**55M650ME — V0000.09.62Q.Q1012**
- `pairing` **untested** — Still untested, unchanged from 09.09: the RemoteNow broker enforces mTLS and the CN=VidaaAppAndroidV01 certificate is not in server/keys/. The file-bridge and the native lanes are what this unit uses.
- `launcher` **untested** — The pairing-based launcher was not tested on this build.
- `native_home` **working** — Working. The Home renders the wallpaper, the clock, the input chip and the app band; the adapter asks the older app-service key first and falls back to the newer one, so one adapter serves both the 09.09 and the 09.62 generation and a downgraded TV keeps working. Apps list (17 tiles) and apps launch (owner-verified 2026-12-17 13:13). The Home's date line now uses the short month name (DEC, not DECEMBER) at the owner's request. Working on the native lane (lane 3), which needs no pairing. The candidate was rebuilt against the 09.62 stock bundle (the stock changed: 323599 B, md5 b4d0f0b8..., sha256 a51d5632...), installed as owner 305:909 mode 0640 - the ownership the 09.62 stock ships with - and the live app.js md5 is 5143901850acced5b2360a96d2e6e5b1. Install -> switch -> rollback all work through the launcher's own switch script; the stock backup on the TV holds the 09.62 stock, so a rollback lands on the running firmware. The pairing-based lanes (1 and 2) remain untested on this unit.
- `file_bridge_traversal` **untested** — Not re-tested on this build. It was verified on 09.09 (fileRead mode 6 with ../ reaches ../proc/version, ../etc/rc.d/rc.local and ../sys/fs/selinux/enforce) and the update did not change the browser, but the traversal was not exercised after the update.
- `file_bridge_write` **untested** — Not re-tested on this build. It was verified on 09.09 (fileWrite mode 6 under /var/local, read back byte-identical, teardown by overwriting with empty content); the bridge does not create parent directories and has no fileDelete/fileRename.
- `identity_gate` **untested** — Not tested; do not infer the gate result from the native lane.
- `euladpp_untar` **untested** — Not tested; the root lane on this unit is the stock rc.local hook, not the euladpp untar condition.
- `devtools_forge` **untested** — Not tested, and the forge lane is not even open here: the engine process carries --remote_debugging_port=9666 and --webdriver_port=4445, but nothing listens on either and a connect to 127.0.0.1:9666 from the TV itself is refused.
- `root` **achieved** — ACHIEVED and verified on the owner unit after the update, 2026-12-17 12:26 (uptime 179 s): the vidaa-su daemon (pid 926, static armv7 musl Rust) on 2323 (shell) and 2324 (adb-shaped command lane), the hardening loop (pid 940) and the boot hook (pid 941) all came back by themselves. The chain is unchanged from 09.09: /etc/rc.d/rc.local runs /var/local/otaTest.sh as uid 0. The daemon fails closed at boot while the network is still down and re-asserts the rules once it is up. Re-verified after a controlled reboot the same day (14:32): every lane came back by itself - the daemon, the adblocker, the hardening loop (exactly one), the firewall rules, the resolver pin and the Home.

**50A6GV — V0015.09.01X.P0819**
- `launcher` **working** — Pairing and launcher installation through the host server were verified before teardown.
- `root` **achieved** — rc.local hook v14 (launcher/hookinstall.html), cross-compiled busybox+dropbear for arm-linux-musleabihf via zig cc; key-only SSH on 2222 with a freshly generated keypair (never the sample key in the repo), telnetd backup on 2323. See MODDING.md for the full build/teardown notes.

**70A6K (internal 70A51HSV) — V0000.09.09K.P1124**
- `pairing` **working** — Sidee (Empi9245/Sidee) modern profile (static rc=5, modern rc=0), brand his; applist round-trip 2026-12-22; findings/01.
- `launcher` **untested** — The model guide reports no External Launcher test. The app launch failure affected DirectFB.
- `directfb` **blocked** — The owner confirmed rendering and remote navigation after cold boot, but vendor apps refused to launch. Auto-probed profile auto-hisenseui (restore in-place, hotkeys application-config-na-sa.ini); supervisor + alvidaa-ui ran at boot, stock hisenseUI stopped; uninstall verified in-place restore (stockPid 4721, hookRestored, bootTweaksRestored). status action hangs on this unit (supervisor --status over SSH) — use ps + runtime files. Region gap: BRA/Ginga units need the idle-status whitelist extended before vendor launches work — test an actual app launch, not just render/navigation. findings/07,09.
- `file_bridge_traversal` **working** — Single ../ escapes the /APPS base; errno objects leak the full resolved path; text reads only (binary reads kill the bridge transport).
- `file_bridge_write` **working** — Both hiutils fileWrite and fetcher fetchFile write as uid 314 into /APPS and the jsservice.basic package dirs; four benign markers verified by readback; findings/03.
- `root` **achieved** — Session root verified over SSH: /proc/self/status Uid 0, CapEff 0000003fffffffff (no id binary on this build). Boot-persistent via the native rc.d/rc.local otaTest.sh hook: cold-boot verified 2026-12-22, hook fired ~6 s into boot, SSH back unattended; findings/04-05.

**50A53FEVS_0006 (HAAM / Welcome OEM, brand=wel) — V0000.09.09F.P0930**
- `pairing` **working** — brand=his returns rc=135; brand=wel with lowercase MAC pairs cleanly (PIN accepted, tokens written).
- `launcher` **working** — Lane 1 external launcher + watcher verified on LAN (working, measured slow on 5-app layout).

**55S7SA (internal 55S7SAVS_01, serial type 55S7SA) — V0000.09.60E.Q0516 (55S7SA)**
- `file_bridge_traversal` **open** — hiutils/vowOS fileRead works with a one-element array path (../proc/uptime, ../proc/version, ../proc/mounts, ModelInfo.ini, opkg status, serviceList.json); bare-string path not probed on this unit.
- `file_bridge_write` **open** — basic/fetcher fetchFile writes as uid 314 into existing /APPS paths: sw2.js into tv.vidaa.jsservice.basic/CHA/functions/fetch/ and installer.ipk to /APPS (ret:true 'download finished'; sw2.js read back). The system package has no functions/fetch. Browser fileWrite not probed.
- `root` **achieved** — Fetcher (uid 314) -> superwatch 83/82 -> opkg postinst uid 0 (CapEff 0000003fffffffff) -> key-only static ARMv7 musl Dropbear 2022.83 on 0.0.0.0:8008 (fill_passwd + /etc/shells->/APPS/shell patches). Boot persistence via re_sshd serviceList autostart; verified across two cold boots (/sbin/reboot). Teardown in the model guide.

**75A61GEVS — V0000.09.09A.P0930 (75A61GEVS)**
- `pairing` **working** — RemoteNow PIN pairing with the 2024 app certificate, profile modern; paired and controlled over MQTT.
- `launcher` **untested** — RemoteNow pairing and MQTT control were verified, with no reported External Launcher run.
- `native_home` **working** — Lane 3: component swap in the stock app.js (byte-identical to 43E7HQ, mode 0775), rendered and launched apps, returned with Home.
- `directfb` **working** — Lane 4: own DirectFB C++/GLES standalone launcher on the v4.1 stack installed via install-standalone.py over root SSH; first frame drawn, inputs/HDMI/AirPlay and stock TV Settings reachable, cold-boot persistent, falls back to stock hisenseUI on failure.
- `root` **achieved** — Stock rc.local runs /var/local/otaTest.sh as uid 0 (hook log Uid: 0 0 0 0, CapEff 0000003fffffffff); hook planted via a browser file-bridge ../ write into /var/local (ext4, rw, no noexec). SELinux Permissive. Persists across a mains pull (~30 s) and a software reboot. Payload and write sequence withheld; teardown in MODDING.md.

**43A5FE — V0000.09.09F.P0930 (43A5FE)**
- `pairing` **blocked** — All four MQTT auth profiles (modern/middle/standard/legacy) got no CONNACK; a raw TLS probe isolated this to the TLS layer, not MQTT auth: a self-signed client cert is rejected with TLSV1_ALERT_UNKNOWN_CA. This build's broker validates the client certificate's CA, unlike the 50A51HUV reference unit (any cert completes the handshake there) — the same stricter behavior already recorded for 55A7KAU and 55A56FEVS. Not retried with the real CN=VidaaAppAndroidV01 cert from the official Android app.
- `directfb` **working** — DirectFB native C++ launcher (Lane 4). install-standalone.py doctor auto-matched the verified mtk9602-hisenseui profile; ABI gate passes (TV libstdc++ GLIBCXX 3.4.28 / CXXABI 1.3.12 >= the bundle's 3.4.22/1.3.9 ceiling), SELinux Permissive so in-place restore with no reboot. 60 s RAM trial rendered on-panel (first-frame ~0.8 s) and restored stock cleanly; then installed persistently to /APPS/alvidaa/directfb (immutable folder protection) with boot autostart hooked into /var/local/otaTest.sh (--hook-script, since --auto-hook found no /APPS/installer.ipk). Bundle: carteakey/alvidaa v4.0 release asset, sha256 1efc0e13...48ef59cf. Reboot-persistence confirmed across a full power cycle (launcher auto-started on cold boot, OTA freeze re-applied). Requires a relaxed-pin profile (mtk9602-hisenseui-09f: lmq/lomodelrpc bindings, skipFirmwarePins, empty Plex/secureExec pins) saved at docs/models/43A5FE/V0000.09.09F.P0930/directfb-models.json: the stock verified mtk9602-hisenseui profile's P1015 SHA pins block startup (preparation-error), and the generic auto profile breaks the power/standby key; with the adapted profile power/standby works (owner-confirmed). Vendor reboot is /bin/reboot->/basic/mtk_reboot run in the foreground. Teardown via install-standalone.py uninstall.
- `file_bridge_traversal` **open** — HiUtils_createRequest fileRead mode 6 with ../ from /APPS read /etc/rc.d/rc.local, /usr/local/scripts/start-hisense.sh, /usr/local/scripts/start-superwatch.sh, /usr/local/scripts/OEMfacstart.sh, /opt/hisenseUI/startgui.sh and /proc/uptime; correct ENOENT for nonexistent paths. /usr/local/bin/openssh does not exist on this build, unlike some sibling models.
- `file_bridge_write` **open** — Binary-safe (full 0x00-0xFF round-trips) and byte-exact at 256 B through 49152 B, repeatedly. At 65536 B one trial corrupted on readback (+1 byte) while a repeat trial at the identical size was clean — intermittent, not a hard reproducible boundary. At 262144 B readback was corrupted (+3 bytes) in the one trial run. At 1,048,576 B the write call reported success but the immediate fileRead of the same path failed outright. At 1,966,080 B (the real size of a typical static-binary bundle) the fileWrite call itself failed. Practical reading: do not trust a single large fileWrite on this build above roughly 50 KiB without reading back and verifying — chunking plus per-chunk verification was then exercised (c.html): at 48 KiB parts ~23% corrupted on readback (3 of 13), so per-part write-verify-retry is required and the chain pivoted to the fetch lane for binaries. Root cause (browser-bridge IPC framing vs. something else) not isolated.
- `root` **achieved** — Primitive confirmed present and unmodified: /etc/rc.d/rc.local runs as root at boot and unconditionally execs /var/local/otaTest.sh if it exists (verbatim read, quoted in the README). /var/local is the rw ext4 partition (mmcblk0p39) and gets chmod 777 at boot, matching AGENTS.md. No existing hook, log or kill-switch file on this unit (otaTest.sh/otaTest.log/hook.off all ENOENT) at first testing. Root achieved in the 2026-12-17 follow-up via the fetch lane: the text hook was written to /var/local/otaTest.sh byte-exact through the bridge (read-back verified), rc.local ran it as root at boot, it fetched a stripped armv7 static-PIE tvtools bundle (busybox 1.36.1 + dropbear) over /dev/tcp, untarred to /var/local/tvtools and started dropbear on :2222. Root login confirmed (Uid 0 0 0 0); persistence verified across reboots (binaries on mmcblk0p39 ext4, self-contained hook). No interactive TTY — kernel has no devpts and no legacy BSD ptys, so a no-PTY pipe shell is used. OTA frozen in the hook (iptables OUTPUT REJECT of Google DoH 8.8.8.8/8.8.4.4:443 + /tmp/hosts null-route of the ota-tv/upgrade-plc-tv update hosts, nsswitch files-before-dns).

**65Q70QEVS_0002 — V0000.09.60A.Q0602 (65Q70QEVS_0002)**
- `pairing` **untested** — Not exercised: this report used the root/SSH lane directly, not this repo's MQTT pairing flow.
- `directfb` **partial** — The unmodified native-app-starter example (MIT, already in this repo) joined the TV's running Fusion session as a slave (session=0, force-slave, no-init-layer, no-sighandler) without stopping the vendor Home/SystemUI process. Two bounded runs (6s, 30s) over SSH; owner confirmed the window and tiles on screen, remote arrows moved the on-screen tile, OK played an audible chime (18 key presses on the 30s run), and the process exited cleanly on SIGTERM both times with no leftover window or process. Full Native Launcher replacement of SystemUI was not attempted, so recorded as partial.
- `root` **achieved** — fetchFile wrote the installer IPK as uid 314; superwatch 83/82 installed it (Architecture: mtk9618); postinst ran as uid 0 with full capabilities and deployed a static key-only Dropbear on TCP 2222. A proof-and-revert cycle (write three markers, check, uninstall, re-check absence) ran before the persistent install.

**43A6KTUK (internal 43A53FEVS_0011) — V0011.09.09C.P0930**
- `native_home` **working** — Community reported (Reddit chat, 2026-12-29): stock launcher bundle md5 e988dfe7992a8d2eecea72c24896de05 matches the 43E7HQ profile; deployed directly with switch-home-43e7hq.sh after copying stock app.js to backup/app.js.stock. Cobalt notes: inline images as base64 data URIs (backdrop-filter and remote URLs ignored), step opacity in JS (CSS transition snaps), and use https://www.youtube.com/tv?launch=voice&vq=YouTube%20Music for the YouTube Music tile.
- `file_bridge_traversal` **open** — Community reported: HiUtils fileRead/fileWrite with ../ traversal is open on this build.
- `file_bridge_write` **open** — Community reported: HiUtils fileWrite with ../ traversal is open and used to plant /var/local/otaTest.sh.
- `root` **achieved** — Community reported (Reddit chat, 2026-12-29): SELinux permissive; rc.local still has the uncommented otaTest.sh hook. Static Dropbear on port 2222 works when started with an explicit -r keyfile only (-R fails because /etc/dropbear/ does not exist; HAVE_GETUSERSHELL=1 falls back to /bin/sh without patching /etc/shells). A boot loop in otaTest.sh re-applies -I INPUT 1 / -I FIREWALL_IN_EULAON 1 ACCEPT on 2222 (and -D INPUT -j FIREWALL_IN_EULAON) every 30 s for ~10 min because a vendor daemon reloads firewall rules after rc.local.

**43Q70QEVS — V0000.09.60A.Q0602 (43Q70QEVS)**
- `pairing` **untested** — Fresh PIN pairing was not repeated. A pre-existing Sidee session (modern profile) was copied to isolated state, its access token refreshed, and an applist/list_tiles round-trip succeeded (18 tiles); this verifies an existing pairing, not the fresh pairing flow on this unit.
- `native_home` **working** — Installed the free-my-tv-75u8qtuk and existing tvos variants into /APPS/pkgs/tv.vidaa.app.operationui/CHB/apps/launcher/js/app.js via the existing 65a85qevs switch profile with --force --no-watcher (no bridge watcher configuration exists). The stock bundle hashes match the profile, the installer bundle/engine/frame checks passed, and both candidates rendered after install and survived a cold boot through the vendor boot chain. Remote D-pad navigation, app launch and input switching were not exercised; rollback to stock was not exercised end-to-end.
- `directfb` **blocked** — Native DirectFB launcher v4.3 auto-probed as auto-systemui and its doctor passed, but a bounded trial stopped stock SystemUI, registered/focused the UI and failed before the first frame because the model-service health check was false (supervisor reason broker-failed; the logged stock-owner label was the UI fallback, not a competing owner). --replacement-service-check returned result -1 with KMQ and with forced kimodelrpc; this unit carries only libcsp-kmq-r2tcp.so. No persistent install: the trial directory was removed, /APPS/alvidaa was absent, the stock startgui.sh hash was unchanged, and a reboot restored stock SystemUI.
- `root` **achieved** — fetcher.fetchFile wrote the installer as uid 314; superwatch 83/82 installed it (Architecture mtk9618); postinst ran as uid 0 with CapEff 0000003fffffffff and Seccomp 0 and started a key-only static ARMv7 Dropbear 2022.83 on TCP 2222; password authentication was refused and PTY worked. The vendor BaseService alvidaa_rearm re-arms the install at boot as uid 314; four cold boots restored the shell. The postinst re-adds the RAM-only 2222 ACCEPT rules on each re-arm. Teardown was not exercised end-to-end.
<!-- INVENTORY_DETAIL:END -->

## Community reports awaiting details

- [uzueta reported](https://reddit.com/r/Hisense/comments/1xj3pc2/comment/19rwnxey9q5j5/)
  that the launcher-only setup worked, but did not provide a model or firmware
  and did not try root. This is a useful launcher report, not a verified matrix
  entry until those details are available; the full watcher flow was not
  separately described.

## Fields

| Field | Where to get it | Why it matters |
| --- | --- | --- |
| Model | TV Settings → Support → device info | panel/board family |
| Region | SSDP device descriptor (`region=`) | ad/OTA server behavior differs |
| SoC | `Hisense_GetChipSetName()` from any page in the TV browser | **decides the root chain** (MTK vs HiSilicon paths differ) |
| VIDAA OS | `Hisense_GetOSVersion()` or Settings → About | feature generation |
| Firmware | `Hisense_GetFirmWareVersion()` or Settings → About | exact build |
| `transport_protocol` | SSDP descriptor (`modelDescription` leaks it) | **the single most predictive number** — selects the MQTT auth generation (3290 = the 2024+ wall) |
| Browser | UA string from any page the TV browser opens | rendering constraints (Chrome 77 vs Chromium 111) |
| Launcher ✅/❌ | pairing → install → watcher | generation-dependent only |
| Root chain ✅/❌ | recon → hook → SSH | SoC-specific |

`Launcher` and `Root chain` (and every other capability) hold exactly one
vocabulary token in `inventory.json`; the prose goes in that row's
`capability_detail`, which the section above renders.
| Tested by / Source | Platform handle in `tested_by` | provenance and attribution without ghost-mentions |

## Getting the numbers

- **SSDP**: M-SEARCH `ssdp:all` finds the TV as a DLNA MediaRenderer; the
  device descriptor's `modelDescription` leaks `mac=`, `region=`,
  `brand=`, `vidaa_support=`, `transport_protocol=`.
  See [01-mqtt-bridge.md](../models/50A51HUV/09.01O.P0813/findings/01-mqtt-bridge.md) §1.
- **From the TV browser**: open any page (e.g. the launcher URL) and call
  the bridge functions via the console, or run
  [launcher/recon.html](../../launcher/recon.html) — its report includes
  chip, firmware, browser, and the whole bridge surface.
- **Root chain fields**: only after reading
  [the 50A51HUV / MTK9602 guide](../models/50A51HUV/09.01O.P0813/README.md) and [SECURITY.md](../../SECURITY.md). The recon page
  alone is read-only and safe.
- **Attribution format** in `inventory.json` (`tested_by` array):
  - GitHub: `"gh:username"` (renders `[@username](https://github.com/username)`)
  - Reddit: `"reddit:username"` or `"u/username"` (renders `[u/username](https://reddit.com/user/username)`)
  - Custom link: `{"name": "...", "url": "https://..."}`

## Reporting launcher results

Edit [inventory.json](inventory.json) and regenerate the table. For a working
External Launcher result, describe the host and observed launcher behavior
in `capability_detail.launcher`. Record pairing separately. Keep each
untested launcher marked `untested` even if another launcher works.
