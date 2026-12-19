# 55M650ME V0000.09.09C.P0930 (55M650ME) — evidence ledger

Every row below was measured on the owner's own unit on 2026-12-08, LAN-local,
from the stock TV Browser. "verified" means a value was read back off the
device; "not tested" means the lane was not attempted.

| Claim | Evidence | Source |
| --- | --- | --- |
| Firmware `V0000.09.09C.P0930` | `Hisense_GetFirmWareVersion()` returned the string | fingerprint page (read-only) |
| VIDAA OS `U09.09` | `Hisense_GetOSVersion()` | fingerprint page |
| SoC MTK9602, armv7l | `Hisense_GetChipSetName()` + UA `armv7l` | fingerprint page |
| Model `55M650ME` | `Hisense_GetModelName()` | fingerprint page |
| Brand `TOSHIBA` | `Hisense_GetBrand()` | fingerprint page |
| Kernel `4.19.79+`, built 2025-09-30 | `fileRead` of `../proc/version` returned the real kernel string | bridge probe |
| `rc.local` is 4189 bytes / 135 lines | `fileRead` of `../etc/rc.d/rc.local` | bridge probe |
| `rc.local` lines 105-109 run `/var/local/otaTest.sh` as root, uncommented | full file read; the "OTA auto test" block has no `#` | bridge probe |
| `/var/local/otaTest.sh` was absent at probe time | `fileRead` → `ENOENT` (staged later the same day) | write probe v2, step 0 |
| `rc.local.partial` (653 B) has no `otaTest` | full file read | hook probe |
| SELinux permissive | `fileRead` of `../sys/fs/selinux/enforce` → `0` | bridge probe |
| Bridge process context | `fileRead` of `../proc/self/attr/current` → `user_u:object_r:unconfined_process` | bridge probe |
| `HiUtils_createRequest` exists | called successfully; also invisible to the fingerprint page's `Hisense_*`/`WebSDK_*` enumeration | bridge probe |
| `../` traversal, read | `../proc/version` returned a kernel string the page did not contain | bridge probe |
| `../` traversal, write | `fileWrite` to `../var/local/alvidaa-tvcheck-probe.txt` → `ret: true, msg: "success"` | write probe v2, step 1 |
| Write read back byte-identical | 96 bytes, first line matched the payload exactly | write probe v2, steps 2-3 |
| Teardown to empty works | overwrite with empty content → `success`; re-read → 0 bytes | write probe v2, steps 4-5 |
| `fileWrite` does not create parent dirs | write to `../var/local/alvidaa-tvcheck/scratch.txt` → `ENOENT` on the resolved path `/APPS/../var/local/alvidaa-tvcheck/scratch.txt` | write probe v1 |
| `/var/local` exists as a directory | `fileRead` of `../var/local/` → `EISDIR` | write probe v2, step 0 |
| No `fileDelete` / `fileRename` | bridge API exposes read/write only; a written file can be emptied but not unlinked | bridge probe |
| phoenix bridge on `:9009` refuses a session | `{"ret":false,"msg":"service register failed","session":-1}` | bridge probe |
| `ws://localhost:9888` errors | no WebSocket handshake | bridge probe |
| 83 `Hisense_*` functions, 0 `WebSDK_*` | enumeration from the fingerprint page | fingerprint page |
| No `Hisense_installApp`, no `WebSDK_createFileRequest`, no `WebSDK_hiSecurity` | absent from the enumeration and from direct calls | bridge probe |
| SSDP: model `55M650ME`, manufacturer `TOSHIBA` | `tools/ssdp-descriptor.sh` | SSDP descriptor |
| `transport_protocol` absent | the unit's `dd.xml` (427 B stub) carries no such field | SSDP descriptor |
| MAC `<tv-wifi-mac>` | decoded from the UDN ASCII payload, confirmed by ARP | SSDP descriptor + `ip neigh` |
| Open ports `:3366`, `:3367`, `:36669`; `9009`/`18400`/`22`/`2222`/`2323`/`8008`/`5555`/`9222` closed | port scan | subnet scan |
| MQTT broker enforces mTLS | self-signed client cert → `tlsv1 alert unknown CA` before CONNECT | TLS probe |
| RemoteNow pairing | **not tested** — needs the genuine `CN=VidaaAppAndroidV01` cert, absent from `server/keys/` | — |
| `/proc/mounts` | `/var/local` = `/dev/mmcblk0p39`, `rw,seclabel,relatime` — **no `noexec`**, no `nosuid`; `/APPS` = `mmcblk0p41` rw; `/opt` = `dm-6` ro but exec-capable | `/proc/mounts` on the unit |
| Root at boot | **achieved** — the hook ran as uid 0 (TV report `recon-20261208-140321.json`: uptime 45.17 s, proof bytes 5211, `root: true`); over the channel: `Uid: 0 0 0 0`, `CapEff: 0000003fffffffff`, `Seccomp: 0` | the unit, 2026-12-08 |
| Firmware dump | **done** — 42 partitions, 3 873 572 352 bytes (3.61 GiB), sha256 per image, 183 s at ~22 MB/s | the dump log, 2026-12-08 |
| Firmware image assembled | **done** — 42 partitions at their true offsets, one file of 3 875 669 504 bytes, sha256 `b4aa1caace52b9f5da76a25b3752603d63f2ba017de34583b2ba8878630d3a4c`; every partition read back out of the finished image and matched against the manifest | the image manifest |
| Partition layout | **contiguous** — p1 start 4096 and p42 start 5726467 read from `/sys/block/mmcblk0/mmcblk0p*/start`, and the cumulative sum lands on the p42 anchor exactly | `/sys/block/mmcblk0/mmcblk0p*/start` on the unit |
| The image has no partition table | the first 4096 sectors were never dumped; the restore is per partition and the writer refuses a device | the dump method ([MODDING.md §3](MODDING.md#3-firmware-dump--done-on-this-unit)) |
| Native Home variant installed | **done** — the `tvos` variant swapped in over the su transport; the engine restarted (pid 13673 → 2977) and `switch.done` read `OK mode=install new=2977` | `switch.done` on the unit, 2026-12-08 |
| Switch script refused to install after a rollback | **verified** — the guard `cache backup already present` locked the installer out of the TV; the fixed script was pushed by hand and the install then worked | the switch script's own log |
| Rollback with the pristine cache restored gave a black, striped Home | **verified** — the cache is now cleared and regenerated instead of restored | the switch script's own log |
| Web engine is Cobalt | `/opt/hisenseUI/lib/libcobalt.so` (24 MB); 358 604 strings | `/opt/hisenseUI/lib/libcobalt.so` on the unit |
| Engine CSS support | grid 0, `gap` 0, custom properties 0, `position:sticky` 0, `object-fit` 0 in the engine binary; flexbox, `box-shadow`, `transform`, `transition`, `rem`, `border-radius`, `linear-gradient` present. A CSS framework would silently depend on the absent features | `strings` on the engine binary |
| Remote key map | `HOME` 36, `LAUNCHER` 547, `SOURCE` 505, `KEYPAD_INPUT` 610, `ALLAPP` 615, `MENU_SRC` 409, `INFO` 410, `ENTER` 13, `BACK` 8, arrows 37–40 — from the vendor's own map in `sdk.js` | the vendor's `sdk.js` |
| Network contract | `sdk.me.network()` → `getNetworkAvailableState()` (1/0), `getIpAddress()`; `modeljs.getIntValue("kilby.sl2.i32.local.network.available")`, `getStringValue("kilby.sl2.str.network.ip-address")`, `…network.ssid`. The module's getters are bound — they need their own receiver | the vendor's SDK |

Full narrative, including the trap that cost the first probe and the teardown
list: [README.md](README.md) and [MODDING.md](MODDING.md).

The tvOS Home variant, the two switch-script defects, the engine's CSS
capability and the key/network contracts are in the rows above and in
[README.md](README.md).
