# 55U8KQ / V0000.09.62C.Q0924 — root SSH, re-armed at boot, on a fifth 09.62C unit (MTK9618, EU_A)

**Status:** Root (uid 0, `CapEff 0000003fffffffff`) over key-only SSH, and the
`re_sshd` boot re-arm, were observed on the owner's unit on 2026-12-03 across
two boots. The chain is the one already recorded for
[55U61KEVS](../../55U61KEVS/V0000.09.62C.Q0924/README.md) on this build; no
new primitive was needed. Not tested on this unit: pairing, the alvidaa
launcher, native Home, `fileRead` traversal, and a teardown that was actually
run.

> **Applies to `55U8KQ` (internal `55E86GEVS`, serial type `55E8GE`, MTK9618,
> VIDAA `U09.62`, region `EU_A`, country `UKR`) running `V0000.09.62C.Q0924`,
> build `C.Q0924.9.61.00-a20260922t`.** The same build is recorded on four
> other units — 55U61KEVS, 75E86GAVS, 75E7KQ Pro and 65U6KE — each tested by
> its owner. None was cross-tested.

> **Contributed by [@am1re](https://github.com/am1re).** Own
> device, owner-run. The published chain was followed as recorded. What
> changed is how the pages reached the TV browser (no second MQTT client) and
> one line of the `postinst`; both are noted below.

## What the chain rests on

The properties of this build that make the result possible, in dependency
order. They are the same four the 55U61KEVS guide lists.

1. **A page in the TV browser can have the FaaS fetcher write files as uid
   314.** The fetcher is started over the local bridge socket and fetches a
   URL of the page's choosing into a directory of the page's choosing. That
   reaches the FaaS functions directory of `tv.vidaa.jsservice.basic`, where
   the helper that talks to superwatch is placed, and the app area, where the
   installer package is staged.
2. **That uid can reach the superwatch socket, and its install command
   reaches the vendor package manager.** `/var/run/superwatch_socket` is
   `root:superwatch`, mode `0660`, and gid 616 is among the service runtime's
   groups. On this build the command ids are 83 = uninstall and 82 = install,
   as on 55U61KEVS and 55E75LEVS. A bogus-path install answers `-1` and an
   uninstall of a package that is not installed answers `0`, so both ids can
   be confirmed without changing the package database.
3. **A package `postinst` runs as uid 0 with full capabilities**, from a
   package that was staged in the writable app area.
4. **The vendor service manager starts autostart services in
   `tv.vidaa.jsservice.basic` as uid 314 on every boot.** A service there can
   check for the SSH listener and, when it is missing, send the uninstall and
   install commands again, which re-runs the `postinst` as root.

The first three are the
[55U61KEVS chain](../../55U61KEVS/V0000.09.62C.Q0924/findings/01-root-chain.md);
the fourth is its persistence. Nothing differed on this unit apart from
timings, the install reply (this unit timed out; the 55U61KEVS marker shows
`install=[91:0]`), and the notes in the findings.

## What was measured

Every row marked verified was observed on the owner's unit. "Verified" means
the observation is recorded in the linked finding.

| Claim | Evidence | Source |
| --- | --- | --- |
| Fingerprint: `55E86GEVS`, serial type `55E8GE`, `V0000.09.62C.Q0924`, MTK9618, `EU_A`, `UKR`, VIDAA `U09.62` | verified | browser user agent and `Hisense_GetDeviceInfo` reply; `/APPS/ModelInfo.ini`, `critical.ini`, `/OAD/AppUpgradeSwitch.json` over root SSH |
| Kernel `5.4.302` aarch64 | verified | `uname -a` |
| Static ARMv7 EABI5 hard-float binaries run; an aarch64 build was not tried | verified | dropbear, dropbearkey, and BusyBox |
| Fetcher `fetchFile` write as uid 314 | verified | page server saw both fetches succeed; both files then found on the TV, owner uid 314 |
| superwatch ids: install 82, uninstall 83 | verified | bogus-path install answered `-1`, uninstall answered `0`; reply bytes captured |
| Socket reachable from uid 314 | verified | socket `root:superwatch` `0660`; the service runtime's groups include 616 |
| `postinst` runs as uid 0 | verified | `Uid: 0 0 0 0`, `CapEff: 0000003fffffffff` in the installer log |
| Root SSH on `:8008`, key-only | verified | `ssh -p 8008` gives uid 0 and full caps; dropbear runs with `-s` |
| Boot re-arm, boot 1 (vendor `reboot`) | verified | marker: service start to `ARMED: dropbear up` in 22 s |
| Boot re-arm, boot 2 (same day, later) | verified | service started 6.4 s after boot and dropbear 12.3 s after boot, from `/proc` |
| Wall clock about 25 minutes stale early in boot 2 | verified | marker stamps against `/proc/uptime` and `date` |
| An already-paired Home Assistant can open a page in the TV browser | verified | `vidaa.launch_app` with `app: "TV Browser"` and a URL loaded every page used |
| `/OAD` upgrade switch is off | verified | `/OAD/AppUpgradeSwitch.json` has `upgradeFlag: "0"` |
| This build names `ota-tv.vidaahub.com` and lists a DoH server for `vidaahub.com` | verified | `/APPS/domain/domain_list.json` |
| The system resolver follows DHCP on this unit | verified | `/etc/resolv.conf` is generated by dhcpcd from `wlan0` |
| Stock launcher `app.js` matches the 55U61KEVS pin | verified | 323,596 bytes, md5 `8b1c61935b182beb9f476ee9d00e54f5` |
| A router-side update freeze stops an update on this unit | untested | the freeze was in place; no update check or capture was run |
| Stock `ptmx` modes on this unit | untested | not recorded before the install changed them |
| Persistence across a mains cycle | untested | boot 2 was a later boot; how it was started was not recorded |
| Pairing, launcher, native Home, `fileRead` traversal | untested | not attempted |

## What this guide includes and leaves out

| Included | Left out |
| --- | --- |
| the fingerprint and firmware constants | the installer package, its `postinst`, and the binaries in it |
| the chain at the architecture level | the pages, the FaaS helper, and the persistence service source |
| the evidence for each claim, with the supporting observation and any raw lines that were published | key material, host names, addresses, device identifiers |
| the teardown path | vendor binaries |

The line falls where the 55U61KEVS guide draws it. This is a replay of a
published chain, so the guide adds measurements and nothing that executes.

## Teardown

The ordered steps, with the tool locations that differ from the sibling
guide, are in [MODDING.md](MODDING.md#teardown). In short: restore the
pristine `serviceList.json` and remove the service directory, uninstall the
package through superwatch (83), delete the files the install placed under
`/APPS`, delete the install's `ACCEPT` for tcp/8008 from `FIREWALL_IN_EULAON`,
restore the `ptmx` modes, and reboot. The read-only root filesystem and
`/OAD` staging were never written.

**The teardown was not run on this unit** (the root lane is in use), and the
stock `ptmx` modes were not recorded here before they were changed.

## Open items

- **How boot 2 was started.** The owner did not record whether it was the
  vendor `reboot` command or a power cycle, so this guide claims persistence
  across two boots and not across a mains cycle.
- **The router-side freeze is unverified.** The domain map now names the
  update host, so a capture during a manual update check would settle it; the
  procedure is in the 65U6KE network finding.
- **`upgrade-plc-tv-ee.vidaahub.com`** sits next to the OTA host in the
  domain map. Its role was not investigated.
- **Stock `ptmx` modes** on this unit. Record `ls -l /dev/ptmx /dev/pts/ptmx`
  before the first install; the 55U61KEVS teardown restores `660` and `000`.
- **`fileRead` traversal and the identity gate** were not probed.
- **Native Home** was not installed. The stock `app.js` matches the pin, so
  the existing adapters are the first thing to try.

## Cross-reference

- Same build, other units: [55U61KEVS](../../55U61KEVS/V0000.09.62C.Q0924/README.md),
  [65U6KE](../../65U6KE/V0000.09.62C.Q0924/README.md)
- Findings here: [01 root chain](findings/01-root-chain.md) ·
  [02 boot persistence](findings/02-boot-persistence.md) ·
  [03 pages and runtime](findings/03-pages-and-runtime.md) ·
  [04 OTA and resolver](findings/04-ota-and-resolver.md)
- Method catalogue: [EXPLOITS.md](https://github.com/carteakey/alvidaa/blob/main/docs/research/EXPLOITS.md)
- Publication policy: [DISCLOSURE.md](https://github.com/carteakey/alvidaa/blob/main/docs/DISCLOSURE.md)
