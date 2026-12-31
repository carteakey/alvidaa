# 43Q70QEVS / V0000.09.60A.Q0602 — boot-persistent root, Lane 3 native Home, blocked DirectFB trial (MTK9618, EU_A / Ireland)

**Status:** verified on 2026-12-31 on one own unit: the FaaS `fetcher.fetchFile` write (uid 314) → `superwatch` 83/82 → IPK `postinst` chain reached uid 0. A vendor BaseService re-armed the installed IPK at every boot, and the key-only Dropbear on TCP 2222 returned across four cold boots. The Lane 3 native Home rendered through the vendor boot chain after a cold boot with the `free-my-tv-75u8qtuk` and `tvos` variants. A Lane 4 DirectFB trial failed before its first frame at the model-service check; the stock UI returned. Fresh PIN pairing was not repeated.

> **Applies to `43Q70QEVS` (retail `43Q7QE`; serial type `43Q7QE`) running `V0000.09.60A.Q0602`:** MTK9618, aarch64 kernel 5.4.302 with a 32-bit ARM userland, VIDAA `U09.60`, region `EU_A` / Ireland. AirPlay `/info` reports `firmwareRevision 09.6010.260602` and `firmwareBuildDate May 14 2026`; the inventory build date uses that field, and the kernel build date was not captured. The same firmware string also appears on `65A85QEVS`, `55U65QEVS` and `65Q70QEVS_0002`; those are separate units with separate guides, and this one does not establish results for them.
>
> **Contributed by [@williamoconnorme](https://github.com/williamoconnorme).** Own unit only; all checks were run from the owner's LAN. No payload, key, vendor bundle or screenshot is published with this guide.

## Fingerprint

| Field | Value |
| --- | --- |
| Platform model (`Hisense_GetModelName`) | `43Q70QEVS` |
| Retail model / serial type | `43Q7QE` / `43Q7QE` (`Hisense_GetSerialType`) |
| SoC / kernel / userland | `MTK9618`; Linux `5.4.302` aarch64; 32-bit ARM userland (`Architecture: mtk9618`) |
| Firmware / VIDAA | `V0000.09.60A.Q0602` / `U09.60` |
| Region | `EU_A`, country code `IRL` (Ireland) |
| Browser | Chromium 111, "Odin" (`Chrome/111.0.0.0 Odin/111.5563.5.1`), platform `Linux aarch64` |
| AirPlay `/info` | `firmwareRevision 09.6010.260602`, `firmwareBuildDate May 14 2026` |
| `transport_protocol` | `3290` |
| Panel reported by the browser API | 3840x2160 |

## What the chain rests on

1. **The app-context FaaS fetcher can write files.** `fetcher.fetchFile` runs as uid 314. On this unit it wrote the helper to `/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/functions/fetch/sw2.js` and the installer to `/APPS/installer.ipk`; both returned `true "download finished"`. Writes through the `current` path also succeeded, while the `CHB` path returned `ENOENT` because it does not exist. No directory creation was needed for these landed files.
2. **Superwatch is reachable through the vendor FaaS route.** Calling `/function/basic/fetch/sw2` returned success for uninstall 83 of `re.installer` and then install 82 of `/APPS/installer.ipk`. opkg installed the package with `Architecture: mtk9618`.
3. **The package postinst is uid 0.** The installer captured `Uid: 0 0 0 0`, `CapEff: 0000003fffffffff` and `Seccomp: 0`. The postinst deployed a key-only, static ARMv7 Dropbear 2022.83 on TCP 2222, inserted an ACCEPT rule for 2222 into both `INPUT` and `FIREWALL_IN_EULAON`, and started it. Password authentication was refused; an interactive PTY worked.
4. **The vendor service manager provides boot persistence.** A BaseService (`alvidaa_rearm`) in `/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services/alvidaa_rearm/`, containing a `package.json`, plus one entry added to that channel's `serviceList.json` (`autoStart: true`, `isKeepAlive: true`), starts as uid 314 at boot. If nothing is listening on 2222, it sends superwatch 83/82 to re-install `/APPS/installer.ipk`; the postinst then restarts Dropbear and re-adds the RAM-only firewall rules. Four cold boots brought the shell back with no operator action. The active basic channel is `CHA`; the `current` path also resolves to it. Compare the `65Q70QEVS_0002` guide, whose active directory was literally `current`.
5. **The stock operationui bundle is the Lane 3 target.** The active Home runtime is the vendor `operationui` package on channel `CHB`. Its stock `app.js` hash matches the existing `65a85qevs` launcher profile, which is what made both native-Home variants buildable without inventing a new profile.

## Root shell and persistence (verified)

Root is a static, key-only Dropbear on TCP **2222** (not the vendor Node shell some sibling reports used on `:8008`). `id`, `uname` and similar tools are not on the non-root PATH; use `/usr/local/bin/busybox` when checking state over the shell.

The service appends its log to `/APPS/alvidaa_rearm.log` and `/tmp/alvidaa_rearm.log`. The final line observed after the last cold boot was `ARMED: dropbear up on 2222` at `2026-12-31T11:15:21Z`. Pristine copies of the touched vendor JSON files were kept under `/APPS/.re_sshd/` before the service was added.

## Lane 3 native Home (verified rendering; remote input untested)

The active bundle is:

- `/APPS/pkgs/tv.vidaa.app.operationui/CHB/apps/launcher/js/app.js`
- stock bundle: 323,476 bytes, MD5 `45626039103fb60060618545dba6f0f5`, SHA-256 `5c9e0aeaa2eb5653cc8fda0fab7690ed0bacefd2f3801c8f61be9e99c41720d3` — identical to the `65a85qevs` profile's pinned stock
- stock backup kept at `/var/local/alvidaa/backup/app.js.stock`, hash-verified against the stock bundle after the candidate switches

Two candidate variants were installed in sequence through the existing `65a85qevs` switch profile, both with `--force --no-watcher`:

1. **Free My TV** (`free-my-tv-75u8qtuk`): candidate MD5 `46a588a18de736cdf88c54ab9534df9d`, 356,367 bytes.
2. **tvOS Home** (the repository's existing `tvos` variant): candidate MD5 `f9918d864cfdba293632631df7ce73a8`, 782,769 bytes, SHA-256 `e71a5a570ff1b66e1e3a40bb73eae8f972bae5d94e22a5291f7ac22c1b19392d`.

`--force` was needed because neither variant's verified-model list included `43Q70QEVS`; `--no-watcher` was used because this unit has no bridge watcher configuration. For each candidate the installer reported the expected bundle, a SystemUI engine restart, and a rendered 1920x1080 frame. After a real cold boot, SystemUI came up on the candidate through the vendor boot chain and its `app.js` still matched the expected MD5. There is no page load or manual launcher launch in that boot path.

**Not exercised:** remote D-pad navigation, app launch and input switching on these native-Home variants. **Not exercised end-to-end:** restoring the stock bundle through the installer's rollback path; the backup and hash are in place, and the switch between candidates itself was exercised.

## DirectFB lane 4 (blocked)

The DirectFB native-launcher v4.3 trial auto-probed as `auto-systemui` (restore by reboot), and its doctor passed. The bounded trial stopped the stock SystemUI, the UI registered and received focus, and then the session failed before the first frame because the model-service health check was false. The supervisor ended with `broker-failed`; the trial's `stock-owner` label was the UI's fallback after that failure, not a competing owner. The launcher's `--replacement-service-check` returned `result: -1` for the default KMQ route and again with `kimodelrpc` forced; this unit carries only `libcsp-kmq-r2tcp.so`.

No persistent install remains: the trial directory was removed, `/APPS/alvidaa` was absent afterwards, the stock `startgui.sh` hash was unchanged, and a reboot restored the stock SystemUI. This failed observation applies only to that route on this build; it does not establish that all DirectFB approaches are blocked.

## Pairing (fresh pairing not run)

Fresh PIN pairing was deliberately not repeated, so `pairing` is recorded as **untested**. A pre-existing Sidee session (modern profile) was copied to isolated state, its access token refreshed, and a `list_tiles` / applist round-trip succeeded with 18 tiles. That verifies an existing paired-control session, not a new pairing exchange on this unit.

## What was measured

Every claim below is labelled with the repository's evidence vocabulary ([publication policy](../../../DISCLOSURE.md#verification-labels)).

| Claim | Evidence | Source |
| --- | --- | --- |
| Identity and firmware | **verified**: browser `Hisense_Get*` read-back gives model `43Q70QEVS`, serial type `43Q7QE`, chipset `MTK9618`, firmware `V0000.09.60A.Q0602`, OS `U09.60`, region `EU_A`, country `IRL` | own testing, 2026-12-31 |
| AirPlay build metadata | **verified**: AirPlay `/info` returned `firmwareRevision 09.6010.260602` and `firmwareBuildDate May 14 2026`; kernel build date was not captured | own testing |
| Browser and discovery | **verified**: Chromium 111 "Odin" UA on `Linux aarch64`; `transport_protocol` `3290` | own testing |
| FaaS fetcher writes as uid 314 | **verified**: `sw2.js` and `/APPS/installer.ipk` both returned `download finished`; the CHA and `current` paths accepted the helper, CHB returned `ENOENT` | own testing |
| Superwatch 83/82 installs the IPK | **verified**: the FaaS route returned success for the uninstall and install payloads; opkg installed `re.installer` for `mtk9618` | own testing |
| Postinst runs as uid 0 | **verified**: `Uid: 0 0 0 0`, `CapEff: 0000003fffffffff`, `Seccomp: 0` captured from inside the postinst | own testing |
| Key-only root shell on 2222 | **verified**: static ARMv7 Dropbear 2022.83; key authentication and a PTY worked, password authentication was refused | own testing |
| Boot persistence | **verified**: `alvidaa_rearm` starts as uid 314 and re-installs the IPK when 2222 is absent; the root shell returned across four cold boots, latest `ARMED: dropbear up on 2222` at 2026-12-31T11:15:21Z | own testing |
| Lane 3 stock bundle matches the `65a85qevs` profile | **verified**: MD5/SHA-256 pin match; backup hash reached; installer bundle check passed | own testing |
| Lane 3 native Home renders and survives a cold boot | **verified**: both `free-my-tv-75u8qtuk` and `tvos` candidates rendered after install and came up through the vendor boot chain after a cold boot with matching `app.js` MD5 | own testing |
| DirectFB trial fails before first frame | **verified**: session ended `broker-failed` after the model-service health check; `--replacement-service-check` was `-1`; stock SystemUI restored by reboot with no persistent install | own testing |
| Existing paired-control session works | **verified**: refreshed Sidee session completed a `list_tiles` round-trip (18 tiles) | own testing |
| Fresh PIN pairing | **untested**: not repeated, by choice | no fresh pairing attempt |
| Remote navigation / app launch / input switch | **untested**: not exercised on the native Home | no remote-input test |
| Root teardown and Lane 3 stock rollback | **untested** end-to-end: removal steps and the stock backup are prepared, but the paths were not run through | not exercised |

## What this guide includes and leaves out

| Included | Left out |
| --- | --- |
| the fingerprint and firmware constants | the IPK, its `postinst`, and the `sw2.js` helper |
| the root, persistence and Lane 3 chains at the architecture level | the Dropbear binary, SSH keys and tokens |
| the measured evidence and negative DirectFB result | vendor-derived stock/candidate JS and private logs |
| the teardown path and its limits | the unit's LAN address, MAC addresses, serial and device identifiers, and friendly name |

The line falls at publishable firmware behaviour versus working artifacts and device identity: the chain properties belong in the record, while payloads, keys and the unit's identifiers do not (see [docs/DISCLOSURE.md](../../../DISCLOSURE.md)).

## Teardown

The root teardown below is the **prepared path, not an end-to-end exercised one**. Run it from the existing root shell; do not remove the service before you have confirmed the commands work. The directfb trial was already removed and restored by reboot.

```sh
# 1. Lane 3: restore the stock Home and clear the JS caches
cp -p /var/local/alvidaa/backup/app.js.stock \
      /APPS/pkgs/tv.vidaa.app.operationui/CHB/apps/launcher/js/app.js
chown 305:909 /APPS/pkgs/tv.vidaa.app.operationui/CHB/apps/launcher/js/app.js
chmod 0640 /APPS/pkgs/tv.vidaa.app.operationui/CHB/apps/launcher/js/app.js
for d in compiled_js uncompiled_js; do
  rm -rf "/var/local/hisenseUI/cobalt_home/.cache/cobalt/$d"
  mkdir "/var/local/hisenseUI/cobalt_home/.cache/cobalt/$d"
  chown 311:311 "/var/local/hisenseUI/cobalt_home/.cache/cobalt/$d"
  chmod 0751 "/var/local/hisenseUI/cobalt_home/.cache/cobalt/$d"
done

# 2. Root persistence: restore the pristine serviceList and remove the service
#    (use the pristine copy kept under /APPS/.re_sshd/)
cp -p /APPS/.re_sshd/serviceList.json.pristine-* \
      /APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services/serviceList.json
rm -rf /APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services/alvidaa_rearm
rm -f /APPS/alvidaa_rearm.log \
      /APPS/pkgs/tv.vidaa.jsservice.basic/CHA/functions/fetch/sw2.js \
      /APPS/installer.ipk

# 3. Stop the shell and remove its firewall rules
kill "$(cat /APPS/.re_sshd/dropbear.pid)"
iptables -D INPUT -p tcp --dport 2222 -j ACCEPT
iptables -D FIREWALL_IN_EULAON -p tcp --dport 2222 -j ACCEPT

# 4. Remove the package and the remaining temporary state, then reboot
opkg remove re.installer
rm -rf /APPS/.re_sshd /APPS/shell
/usr/local/bin/busybox reboot -f
```

Without the service entry and directory, the next boot does not re-arm the install. A failed/killed install before that final reboot leaves Dropbear and its firewall rules in RAM only; the stock UI is unaffected.

## Open items

- Remote D-pad navigation, app launch and input switching on the Lane 3 native Home.
- A fresh PIN pairing (deliberately not repeated here) and, if desired, the full pairing flow rather than reusing an existing session.
- DirectFB: this route is blocked at the model-service health check on this build; the doctor passed, so the remaining gap is the model-service connection, not the bundle installation. Other DirectFB routes were not tried.
- The root teardown and the stock-Home rollback were not exercised end-to-end.
- External Lane 1 launcher, the file-bridge fields, `euladpp_untar` and `devtools_forge` were not tested on this unit.
- A dedicated `43Q70QEVS` launcher profile would avoid the `--force` used with the `65a85qevs` profile; that is product-side work and is not part of this report.

## Cross-reference

- Same firmware, different models: [65A85QEVS / V0000.09.60A.Q0602](../../65A85QEVS/V0000.09.60A.Q0602/README.md), [55U65QEVS / V0000.09.60A.Q0602](../../55U65QEVS/V0000.09.60A.Q0602/README.md), [65Q70QEVS_0002 / V0000.09.60A.Q0602](../../65Q70QEVS_0002/V0000.09.60A.Q0602/README.md) (note the different active jsservice channel).
- Method catalogue: [EXPLOITS.md](../../../research/EXPLOITS.md)
- Evidence ledger: [EVIDENCE.md](EVIDENCE.md) · modding notes: [MODDING.md](MODDING.md)
- Publication policy: [DISCLOSURE.md](../../../DISCLOSURE.md)
