# 55A6NV (55A60QUV) / V0000.09.60L.Q0623 — launcher lane verified (MTK9603, BRA/AM)

**Status:** External Alvidaa Home and key-only root SSH are verified on the
exact firmware. On 2026-11-30, the root SSH service returned after a cold boot
through a reversible `rc.local` hook; the native Home also passed its
post-reboot bundle, engine and frame checks. Pairing, MQTT control, the Home
tile, the Home-button watcher bounce and the web Doom tile are verified too.

> **Applies to `55A6NV` (platform model `55A60QUV`) on `MTK9603`, VIDAA `U09.60`,
> firmware `V0000.09.60L.Q0623`.** The same build string was reported as
> `V0000.09.60L.10623` in TV Settings → Support → About; the browser API reports
> the Q0623 variant. SSDP now answers: `transport_protocol=3290`, `region=13`,
> `brand=his`, `platform=1`, `vidaa_support=1`. BRA is the reported country code,
> AM the vendor region.

> **Verified by the TV owner via AI-driven session (2026-11-26, again 2026-11-29).**
> After the registry was recreated, the TV was power-cycled, the "Home" tile
> entered the MQTT applist (45 → 46 apps), the Home button returned to Alvidaa,
> and the Doom web tile ran. A second mains cycle on 2026-11-29 reproduced it,
> this time pressing Home on the first boot without opening Alvidaa by hand.
>
> **Identity gate (still present):** the direct page `fileWrite` / "INSTALL AS APP"
> path returns `503 client request permission check error, please check appconfig`.
> The tile is created through the FaaS `fetchFile` lane instead, which runs as
> uid 314. That lane is the working write primitive on this firmware; it does not
> turn the per-app gate off.

## What the launcher chain rests on

1. **MQTT pairing validates client certificate CA at TLS layer.** The 2024
   `VidaaAppAndroidV01` certificate (`res/raw/client_mobile_android.p12` from
   `com.universal.remote.multi` 1.09.x) completes TLS handshake; self-signed
   certs are rejected with `tlsv1 alert unknown CA`.
2. **The browser exposes `Hisense_*` bridge functions.** 85 callable functions
   observed in page context, including `Hisense_GetModelName()`,
   `Hisense_GetFirmWareVersion()`, etc. SSDP exposes `transport_protocol=3290`.
3. **External-server Home lane (Lane 1) works end-to-end.** The Alvidaa server
   serves the launcher page and the WebSocket state. The Home watcher bounces
   from VIDAA Home to `vidaa-home` once the registry entry has reached the
   boot-time applist. Before that ingest, `launch_home()` falls back to the
   configured `serverUrl` with `urlType: "1"` — the same shape as `/api/open`.

## What was measured

| Claim | Evidence | Source |
|---|---|---|
| Model / SoC / firmware | verified | UA `Model/VIDAA-MTK9603 VIDAA/9.0(Hisense;SmartTV;55A60QUV;MTK9603/V0000.09.60L.Q0623;UHD;55A6LE;)`, browser fingerprint |
| Pairing: cert-CA-checked TLS | verified | `TLSv1.2 ECDHE-RSA-AES512-GCM-SHA384` handshake |
| Pairing: modern profile, colon MAC | verified | `tokenissuance` with 2-day access / 30-day refresh |
| MQTT control (state, applist, sourcelist) | verified | MQTT responses confirmed |
| Launcher page load + WS | verified | page rendered on TV, WebSocket connected |
| Registry write via FaaS `fetchFile` (uid 314) | verified | 425-byte registry created; `alreadyInstalled` on re-run |
| Home tile in MQTT applist | verified | 45 → 46 apps after a full power cycle; `Home`, icon `/icon/vidaa-home`; survives a second cycle (2026-11-29) |
| Home watcher redirect | verified | `launched: 'Home'`, `url: http://<server>:8765/`; first Home press after boot, no manual app launch (2026-11-29) |
| Doom web tile | verified | `doom-web-ready` in `server/probe-report.json`; native framebuffer path remains blocked |
| Key-only root SSH across cold boot | verified once | `rc.local` runs a root-owned script via `/var/local/otaTest.sh` symlink to executable `/APPS`; TCP 2222 remains limited to notebook `192.168.15.99` (2026-11-30) |
| SSDP `transport_protocol` | verified | `transport_protocol=3290`, `region=13` (2026-11-26) |
| Build date | unknown | not independently verified |

## What this guide includes and leaves out

| Included | Left out |
|---|---|
| fingerprint and firmware constants | root/exploitation payloads |
| the launcher chain properties | SSH keys, certificates, tokens |
| pairing verification | the exact Lane 1 command sequence |
| launcher measurements and root SSH findings/runbooks | root payloads and private SSH material |
| launcher and SSH teardown paths | file bridge probing |

The launcher Lane 1 is verified end-to-end. The Lane 2 root route is now also
verified: FaaS stages the IPK as uid 314, Superwatch command 82 runs its
`postinst` as root, and key-only Dropbear accepts the notebook key on port
2222. Boot re-arming is verified once on this exact firmware; see the
[Lane 2 findings](findings/06-lane2-root-ssh.md) and
[boot-persistence test](findings/08-boot-persistent-root-ssh.md).
Direct browser `fileWrite` remains gated; this is independent of the working
package route.

## Teardown

To undo the external launcher:

1. On the TV: Settings → Apps → Alvidaa Home → Uninstall (removes the custom
   tile and stored launcher URL).
2. On the server: stop the Python server process.
3. Optionally: remove the host's keys from `server/keys/` if they were
   generated for this TV.

SSH files and host keys are under `/APPS/.alvidaa-lane2ssh`; no system
partition was changed. The hook is `/var/local/otaTest.sh`, a symlink to the
root-owned service script on executable `/APPS`. It listens on port 2222 with
public-key authentication only, and the firewall permits the notebook at
`192.168.15.99`. Rollback steps are in finding 08.

## Open items

- Build date confirmation (the About screen shows a date-like substring but
  it has not been independently verified).
- Direct page `fileWrite` / "INSTALL AS APP" remains gated at 503; only the FaaS
  lane is verified.
- File bridge traversal: `HiUtils_createRequest` / `fileRead` beyond the mode base.
- Root SSH returned after one cold boot. Further boot cycles, VIDAA OTA
  behavior, and access after the notebook's IP changes are untested; access is
  intentionally restricted to `192.168.15.99`.
- Native Home (lane 3): a hardware-verified variant is temporarily installed. It
  passed bundle/engine/frame checks and rendered the live Apps overlay with 46
  apps. The owner confirmed apps open normally, all tested inputs/sources
  switch, and system Settings opens separately from Alvidaa as on the stock
  Home; BACK returns from system Settings to Alvidaa. BACK from the apps row
  moves focus to TV Channels as expected. It is hardware-verified on this exact
  firmware. Rollback to the stock bundle and reinstallation of Alvidaa both
  passed installer checks. After the 2026-11-30 cold boot, its bundle, engine
  and rendered frame passed the verifier again. The original launcher and
  JS caches are backed up on the TV; root SSH is re-armed by the verified
  boot hook in finding 08. The owner chose to keep Alvidaa active and update it
  periodically. See
  [finding 07](findings/07-lane3-native-home-preflight.md).
- The 2026-11-25 registry disappearance was not explained. The recreated registry
  survived two cold boots (2026-11-26 and 2026-11-29), which makes an ordinary
  boot-time cleanup less likely, not more.

## Cross-reference

- [Launcher architecture](../../../launcher/LANES.md)
- [Installation guide](../../../launcher/ALVIDAA-HOME-INSTALL.md)
- [Server migration guide](../../../launcher/ALVIDAA-HOME-SERVER-MIGRATION.md)
- [Recovery from factory reset](./RECOVERY.md) — how to reinstall Lane 1 after a reset
- [Lane 1 installation (2026-11-25)](./findings/INSTALL-LANE1.md) — step-by-step installation procedure
- [Registry recovery (2026-11-26)](./findings/02-registry-recovery.md) — missing registry file and installer fix
- [Post-reboot verification (2026-11-26)](./findings/03-post-reboot-verification.md) — app list, Home, and Doom
- [Second power cycle (2026-11-29)](./findings/04-second-power-cycle.md) — tile survives; Home responds on the first press
- [Lane 2 root SSH (2026-11-29)](./findings/06-lane2-root-ssh.md) — method summary and `uid=0` verification
- [Lane 3 native Home preflight (2026-11-29)](./findings/07-lane3-native-home-preflight.md) — read-only bundle and SDK contract comparison
- [Model-specific tests and diagnostics](./tests/README.md) — diagnostic pages, legacy materials, and archived reports
- [01-firmware-fingerprint.md](./findings/01-firmware-fingerprint.md)
- [Project progress](./findings/00-project-progress.md)
- [Tested models inventory](../../../research/TESTED-MODELS.md)
- [Method catalogue](../../../research/EXPLOITS.md)
