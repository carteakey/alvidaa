# 55U8KQ V0000.09.62C.Q0924 — evidence ledger

Labels follow [the publication policy](https://github.com/carteakey/alvidaa/blob/main/docs/DISCLOSURE.md#verification-labels).
Every **verified** row was observed on the owner's own unit, and the finding
in the last column links to that observation, including raw lines where they
were published. Nothing here rests on another owner's report.

## Fingerprint

| Claim | Evidence | Source |
| --- | --- | --- |
| Internal model `55E86GEVS`, serial type `55E8GE` | verified — browser user agent and the `Hisense_GetDeviceInfo` reply, 2026-11-28 | [01](findings/01-root-chain.md) |
| Firmware `V0000.09.62C.Q0924`, build `C.Q0924.9.61.00-a20260922t` | verified — three readings agree: device-info reply, `/APPS/ModelInfo.ini`, Settings → About | [01](findings/01-root-chain.md) |
| VIDAA `U09.62` | verified — `vowOS.tvinfo.getOSVersion()` | [01](findings/01-root-chain.md) |
| SoC MTK9618; kernel `5.4.302`, aarch64 | verified — `chipsetName`, `SocModel`, `ChipVersion`; `uname -a` | [01](findings/01-root-chain.md) |
| Region `EU_A`, country `UKR` | verified — `region` in the device-info reply; `CountryStrAcr = UKR`; `country: UKR` in the update switch | [01](findings/01-root-chain.md), [04](findings/04-ota-and-resolver.md) |
| Static ARMv7 EABI5 hard-float binaries run; an aarch64 build was not tried | verified — dropbear, dropbearkey and BusyBox execute | [01](findings/01-root-chain.md) |
| `transport_protocol` | untested — not read on this unit | — |

## Chain

| Claim | Evidence | Source |
| --- | --- | --- |
| Fetcher writes as uid 314 | verified — page server logged `true "download finished"` for the helper (06:44:55Z) and the package (06:46:14Z); both afterwards on the TV, owner uid 314 | [01](findings/01-root-chain.md) |
| Command ids: 82 install, 83 uninstall | verified — replies `801:-1` (6 bytes) and `802:0` (5 bytes) to two harmless requests, before any install | [01](findings/01-root-chain.md) |
| Socket reachable from uid 314 | verified — `srw-rw---- root superwatch`; `superwatch:x:616`; the service process's groups include 616 | [01](findings/01-root-chain.md) |
| `postinst` runs as uid 0 | verified — `Uid: 0 0 0 0`, `CapEff: 0000003fffffffff` in the installer log | [01](findings/01-root-chain.md) |
| Package registered | verified — `re.installer` 1.0.0, `mtk9618`, `install user installed` | [01](findings/01-root-chain.md) |
| Root SSH on `:8008`, key-only | verified — `id` gives uid 0; the daemon's command line carries `-s` | [01](findings/01-root-chain.md) |
| Binaries match the build record | verified — sizes and sha256 re-checked on the host before packaging; the package's sha256 re-checked on the TV | [01](findings/01-root-chain.md) |
| `fileRead` inside the mode base | verified — `hiutils.fileRead` mode 6 returned the installer log from `/APPS` | [01](findings/01-root-chain.md) |
| `fileRead` `..` traversal | untested — not probed | — |
| Identity gate, devtools forge, euladpp untar | untested — not probed | — |

## Persistence

| Claim | Evidence | Source |
| --- | --- | --- |
| Re-armed after boot 1 (vendor `reboot`) | verified — marker `ARMED: dropbear up` 22 s after the service start | [02](findings/02-boot-persistence.md) |
| Re-armed after boot 2 | verified — service `starttime` 635 ticks and dropbear `starttime` 1,230 ticks after boot; marker `ARMED` about 35 s after boot | [02](findings/02-boot-persistence.md) |
| Wall clock about 25 minutes stale early in boot 2 | verified — marker `06:55:47` against `/proc` `07:20:49Z` | [02](findings/02-boot-persistence.md) |
| BusyBox `reboot` does nothing; `/sbin/reboot` reboots | verified — run record: the applet returned and uptime continued; the vendor path rebooted | [02](findings/02-boot-persistence.md) |
| One IPv4 `ACCEPT` for tcp/8008 at the top of the captured `FIREWALL_IN_EULAON` prefix | verified as the install's rule; the listing was cut off before the chain policy, so a later rule for 8008 was not recorded | [02](findings/02-boot-persistence.md) |
| Persistence across a mains cycle | untested — how boot 2 was started was not recorded | [02](findings/02-boot-persistence.md) |

## Pages

| Claim | Evidence | Source |
| --- | --- | --- |
| An already-paired Home Assistant opens a URL in the TV browser | verified — `vidaa.launch_app` with `app: "TV Browser"` loaded both pages of the run; the server captured each step | [03](findings/03-pages-and-runtime.md) |
| Pairing, alvidaa launcher, native Home | untested — not attempted | — |

## Runtime

| Claim | Evidence | Source |
| --- | --- | --- |
| Stock tool gaps and session PATH | verified — directory listing of the four PATH directories | [03](findings/03-pages-and-runtime.md) |
| `iptables` lives in `/usr/local/bin` | verified — found there; absent from the session PATH | [03](findings/03-pages-and-runtime.md) |
| Mounts: root read-only, `/var/local` `noexec`, `/APPS` writable | verified — `mount` | [03](findings/03-pages-and-runtime.md) |
| One IPv4 `ACCEPT` for tcp/8008 at the top of `FIREWALL_IN_EULAON` | verified — the install's rule. The `iptables` listing was cut off before the chain policy; stock default-deny and IPv6 filter coverage were not recorded | [03](findings/03-pages-and-runtime.md) |
| Kernel hostname is `SmartTV-` followed by twelve hex digits | verified — `uname -a`, `/proc/version`, and the root prompt (redacted here) | [03](findings/03-pages-and-runtime.md) |
| Stock launcher `app.js` matches the 55U61KEVS pin | verified — 323,596 B, `0640`, md5 `8b1c61935b182beb9f476ee9d00e54f5` | [03](findings/03-pages-and-runtime.md) |
| Native-Home adapters work on this unit | hypothesis — the stock file matches the pin; nothing was installed | [03](findings/03-pages-and-runtime.md) |

## OTA and resolver

| Claim | Evidence | Source |
| --- | --- | --- |
| Update switch off | verified — `/OAD/AppUpgradeSwitch.json` `upgradeFlag: "0"` | [04](findings/04-ota-and-resolver.md) |
| Domain map names `ota-tv.vidaahub.com`, `upgrade-plc-tv-ee.vidaahub.com`, and a DoH server for `vidaahub.com` | verified — `/APPS/domain/domain_list.json` | [04](findings/04-ota-and-resolver.md) |
| System resolver follows DHCP | verified — `/etc/resolv.conf` generated by dhcpcd from the Wi-Fi interface | [04](findings/04-ota-and-resolver.md) |
| Router-side freeze stops an update on this unit | untested — freeze in place; no update check, no capture | [04](findings/04-ota-and-resolver.md) |
| Role of `upgrade-plc-tv-ee.vidaahub.com` | untested — not investigated | [04](findings/04-ota-and-resolver.md) |

## Teardown

| Claim | Evidence | Source |
| --- | --- | --- |
| Stock `ptmx` modes on this unit | untested — not recorded before the install changed them | [MODDING](MODDING.md#teardown) |
| Teardown works as written | untested — not run; the root lane is in use | [MODDING](MODDING.md#teardown) |
