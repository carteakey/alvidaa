# 43Q70QEVS V0000.09.60A.Q0602 (43Q70QEVS) — evidence ledger

All rows are own testing on the owner's unit on 2026-12-31 unless stated otherwise. Labels follow the [publication policy](../../../DISCLOSURE.md#verification-labels).

| Claim | Evidence | Source |
| --- | --- | --- |
| Fingerprint | **verified**: `Hisense_GetModelName` `43Q70QEVS`, `Hisense_GetSerialType` `43Q7QE`, `Hisense_GetChipSetName` `MTK9618`, firmware `V0000.09.60A.Q0602`, OS `U09.60`, region `EU_A`, country `IRL` | TV-browser fingerprint read-back |
| SoC and userland | **verified**: `uname` reports aarch64 kernel `5.4.302`; the userland is 32-bit ARM (`process.arch=arm`); the IPK installs as `Architecture: mtk9618` | root shell and opkg record |
| Build metadata | **verified**: AirPlay `/info` returned `firmwareRevision 09.6010.260602` and `firmwareBuildDate May 14 2026`; kernel build date was not captured | AirPlay `/info` |
| Browser and network fingerprint | **verified**: `Chrome/111.0.0.0 Odin/111.5563.5.1`, platform `Linux aarch64`; `transport_protocol` `3290` | TV browser and SSDP descriptor |
| FaaS fetcher as uid 314 | **verified**: `fetcher.fetchFile` wrote the helper and installer; the helper succeeded at `.../tv.vidaa.jsservice.basic/CHA/functions/fetch/sw2.js` and the installer at `/APPS/installer.ipk`, both with `download finished`; helper writes at the basic `current` path succeeded and at `CHB` returned `ENOENT` | TV-browser FaaS calls |
| Superwatch install | **verified**: the basic fetch FaaS route returned success for uninstall 83 and install 82; opkg installed `re.installer` for `mtk9618` | FaaS response and package log |
| Root postinst | **verified**: `Uid: 0 0 0 0`, `CapEff: 0000003fffffffff`, `Seccomp: 0` captured from `/proc/self/status` inside the postinst | postinst proof output |
| Root shell | **verified**: static ARMv7 Dropbear 2022.83 on 2222; key authentication and PTY worked, password authentication was refused | SSH session |
| Boot persistence | **verified**: BaseService `alvidaa_rearm` in the CHA services directory with `package.json` plus one `serviceList.json` entry (`autoStart: true`, `isKeepAlive: true`); it runs as uid 314 and, with 2222 absent, sends superwatch 83/82 for `/APPS/installer.ipk`; root returned across four cold boots, latest `ARMED: dropbear up on 2222` at `2026-12-31T11:15:21Z` | service logs and cold-boot checks |
| RAM-only firewall | **verified**: the postinst re-inserts the 2222 ACCEPT rule into `INPUT` and `FIREWALL_IN_EULAON` on each re-arm | postinst output and live rule listing |
| Lane 3 stock bundle | **verified**: active `operationui` channel `CHB`; stock `app.js` 323,476 bytes, MD5 `45626039103fb60060618545dba6f0f5`, SHA-256 `5c9e0aeaa2eb5653cc8fda0fab7690ed0bacefd2f3801c8f61be9e99c41720d3`; matches the `65a85qevs` profile pin | file hashes and profile comparison |
| Lane 3 install mechanics | **verified**: install/switch through the existing `65a85qevs` profile with `--force --no-watcher`; installer passed bundle, SystemUI engine and rendered-frame checks; stock backup at `/var/local/alvidaa/backup/app.js.stock` remained hash-identical | installer output and TV hash checks |
| Lane 3 Free My TV rendering | **verified**: candidate MD5 `46a588a18de736cdf88c54ab9534df9d`, 356,367 bytes; rendered after install and returned after a cold boot with SystemUI on the candidate | installer/SSH checks and captured frame |
| Lane 3 tvOS rendering | **verified**: candidate MD5 `f9918d864cfdba293632631df7ce73a8`, 782,769 bytes, SHA-256 `e71a5a570ff1b66e1e3a40bb73eae8f972bae5d94e22a5291f7ac22c1b19392d`; rendered after install and returned after a cold boot with SystemUI on the candidate | installer/SSH checks and captured frame |
| DirectFB trial | **verified**: v4.3 auto-probe `auto-systemui`, doctor passed; stock SystemUI stopped, UI registered/focused, session failed before first frame at the model-service check (`broker-failed`); `--replacement-service-check` returned `-1` for KMQ and forced `kimodelrpc`; no persistent install, stock `startgui.sh` hash unchanged, reboot restored stock SystemUI | trial logs and post-trial checks |
| Existing paired session | **verified**: refreshed pre-existing Sidee (modern profile) session completed a `list_tiles`/applist round-trip with 18 tiles | isolated session log |
| Fresh pairing | **untested**: deliberately not repeated | not attempted |
| Remote UI interaction | **untested**: no D-pad navigation, app launch or input-switch test on the native Home | not attempted |
| Teardown / rollback | **untested**: root teardown prepared but not executed end-to-end; Lane 3 stock rollback prepared but not executed end-to-end | not attempted |
| External launcher and other locks | **untested**: Lane 1, file-bridge traversal/write, identity gate, `euladpp_untar`, `devtools_forge` | not attempted |
