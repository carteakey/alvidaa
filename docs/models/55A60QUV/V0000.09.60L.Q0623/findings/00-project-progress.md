# Alvidaa project progress — 55A6NV (platform model 55A60QUV)

**Status snapshot:** 2026-11-30
**Purpose:** Give the TV owner, future readers, and AI agents a concise,
evidence-aware starting point for understanding the project's goal and current
progress. This is a living status note, not a new compatibility or security
claim.

> **Update 2026-11-29:** A second mains cycle reproduced the whole chain: the
> "Home" tile is still visible, and the Home button bounces to Alvidaa on the
> **first** press after boot, without opening the app by hand. The earlier
> "nothing happens until I open Alvidaa once" symptom was the server's MQTT
> client still inside paho's default reconnect backoff (up to 120 s); it is now
> pinned to 1–5 s, and every `statetype` transition is logged so the watcher's
> input is visible. See
> [04-second-power-cycle.md](./04-second-power-cycle.md).

> **Update 2026-11-29 — Lane 2:** After reset and reinstalling Lane 1,
> Superwatch command 82 installed a standard IPK whose `postinst` started
> key-only ARMv7 Dropbear on port 2222. A real SSH session returned
> `Uid: 0 0 0 0`. On 2026-11-30, a root-owned `rc.local` hook re-armed SSH
> after one cold boot; the returned session again confirmed UID 0. See
> [06-lane2-root-ssh.md](./06-lane2-root-ssh.md) and
> [08-boot-persistent-root-ssh.md](./08-boot-persistent-root-ssh.md).

> **Update 2026-11-30 — Lane 3:** With the original Hisense Home open and the
> custom Home closed, we completed a stock-only `SystemUI` restart test, then
> installed the candidate native Home temporarily. The installer verified the
> bundle, engine restart and a content-bearing 1080p frame; the captured screen
> showed the Alvidaa Apps overlay with 46 apps. The owner confirmed apps open
> normally and BACK from the apps row returns focus to TV Channels, as designed.
> The owner also confirmed all inputs/sources switch, apps run, and system
> Settings opens from Alvidaa and while using HDMI. Settings opens on a separate
> VIDAA page, as on the stock Home, and BACK returns to Alvidaa. The variant is
> hardware-verified on this exact firmware during the current boot. The owner
> tested rollback to the stock bundle and immediate reinstallation of Alvidaa;
> both passed installer checks. The candidate is active again, with the stock
> bundle and caches backed up. A later cold boot preserved the native Home;
> the install verifier passed again. See
> [finding 07](./07-lane3-native-home-preflight.md).

> **Owner decision 2026-11-30:** Keep the Alvidaa native Home active and update
> it periodically; do not restore the Hisense stock Home unless requested.
> Rollback to stock and reinstallation both passed. One cold boot has since
> confirmed root SSH re-arm and the native Home's bundle/engine/frame checks.
> The saved stock bundle and caches are retained for recovery; additional
> boots and VIDAA OTA behavior remain untested.

> **Update 2026-11-26:** The web-app registry (`/APPS/websdk/Appinfo.json`) had
> disappeared, which is why reinstalling got harder after a restart. The
> installer now creates it when missing. After recreating it and doing a real
> power cycle, the "Home" tile entered the applist (45 → 46 apps), the Home
> button returns to Alvidaa, and Doom runs. See
> [02-registry-recovery.md](./02-registry-recovery.md) and
> [03-post-reboot-verification.md](./03-post-reboot-verification.md).

## Project goal

Alvidaa aims to provide a simpler, owner-controlled VIDAA Home experience—with
a clock, inputs, and apps—without relying on the sponsored stock home screen.
The project also records what is and is not verified on each exact TV model and
firmware. Its two launcher paths are described in [LANES.md](../../../../../docs/launcher/LANES.md):

1. **External-server Home:** a reversible web app on the TV served by a
   computer on the local network.
2. **Native/on-TV path:** a more self-contained design that depends on
   model-specific TV capabilities and is not interchangeable between devices.

The project-wide entry point is the repository [README](../../../../../README.md).

## Current result on the owner's TV

### External Alvidaa Home — working end-to-end, owner-confirmed (2026-11-26, re-confirmed 2026-11-29)

**Status:** Registry recreated, TV power-cycled twice, tile in the applist, Home
button bounces to Alvidaa on the first press after boot, Doom runs.

**Installation process (2026-11-26):**
1. Read-only FaaS probe found `/APPS/websdk/Appinfo.json` missing (`ENOENT`);
   `/APPS/websdk/` held only `hasgamehub.json`
2. Fixed `install-alvidaa-home.js` to treat `ENOENT` as factory state and create
   `{"AppInfo": []}`; uid 314 still enforced, gid/mode recorded and chmod 664
3. Fixed `install-alvidaa-home.html` to report to `/api/probe` (the old
   `AlvidaaConfig.reportUrl` `/report` returned 404)
4. Reinstalled via `/install-alvidaa-home.html?install=confirm` → registry
   425 B, uid 314, mode 664, one `vidaa-home` entry
5. Owner power-cycled the TV (mains)
6. Registry survived unchanged (same size and mtime); applist went 45 → 46 apps
   and listed `Home` with `/icon/vidaa-home`
7. Home button → watcher logged `launched: 'Home'` with the server URL
8. Doom web tile booted (`doom-web-ready`, wasm + `doom1.wad`)

**Second cycle (2026-11-29):** the owner powered the TV off at the mains again
and pressed Home **without opening Alvidaa first**. The tile was still visible,
and the server logged `state: app name='home' appId='vidaa-home'` followed by
`launched: 'Home'` and `GET / 200`. See
[04-second-power-cycle.md](./04-second-power-cycle.md).

**Watcher:** `launch_home()` now falls back to the configured `serverUrl` with
`urlType: "1"` when no applist entry matches, so the Home button works even
before the next boot ingests the registry. On this TV the applist entry exists,
so the applist path is what actually fires.

**Reconnect window:** the watcher only acts while its MQTT session is up, and
paho's default backoff climbs to 120 s — which is why, after a mains cycle, the
first Home presses could go unanswered until Alvidaa had been opened by hand.
`reconnect_delay_set(min_delay=1, max_delay=5)` keeps that window a few seconds,
and one log line per `statetype` transition now records the watcher's input.


**Identity gate:** unchanged — direct page `fileWrite` and "INSTALL AS APP"
return `503 client request permission check error, please check appconfig`. The
FaaS `fetchFile` lane (uid 314) is the working write primitive.

The current deployment uses the Python server on the notebook (IP: `192.168.15.99`). The server is now being run with:
```bash
python3 -I server/vidaa_server.py 192.168.15.30 8765
```

The server URL is centralized in `server/config.json` as `serverUrl`, and the
installer and migration pages consume that setting. The installed TV tile also
stores its own URL, so changing the host address requires updating that TV-side
entry using the documented migration flow. See [installation](../../../../../docs/launcher/ALVIDAA-HOME-INSTALL.md)
and [server migration](../../../../../docs/launcher/ALVIDAA-HOME-SERVER-MIGRATION.md).

### Host reliability — stable for current use; 24/7 migration deferred

The notebook remains the current host, with its LAN address configured locally.
The owner plans a dedicated 24/7 host later, but does not need to migrate now.
`server/start-visible.sh` documents a repeatable way to start the current
server; automatic startup is not enabled. Keep only one server connected to
the TV with the paired credentials at a time. The
[migration procedure](../../../../../docs/launcher/ALVIDAA-HOME-SERVER-MIGRATION.md)
is for the later move and retains a rollback path.

### Native Home on this model — hardware verified for current-boot behavior

The native Alvidaa Home was installed and exercised on this exact TV and
firmware. The owner verified app launch, all tested inputs/sources, system
Settings, return to Alvidaa with BACK, and BACK focus returning from the apps
row to TV Channels. The rollback and immediate reinstall were both tested
successfully during this boot. On 2026-11-30, one cold boot verified root SSH
re-arm and the native Home bundle, engine and frame again. More boot cycles and
VIDAA OTA behavior remain untested; see
[finding 08](./08-boot-persistent-root-ssh.md).

A read-only lane-3 preflight on 2026-11-29 found that the active operation-ui
channel is CHB and its stock launcher bundle has the same SHA-256 as the
documented 65A85QEVS / U09.60A bundle. Static inspection of this TV's
app-service, all-inputs and APC modules also found the core method signatures
used by the U09.60 native adapter. On 2026-11-30, a stock-only SystemUI
restart test succeeded using a temporary switch script in an isolated
`/var/local` directory; the directory was removed after verification. The later
native trial replaced the launcher bundle, reset the JS caches, and retained
the original bundle and caches in the on-TV rollback directory. See
[finding 07](./07-lane3-native-home-preflight.md).

## Model identity and compatibility record

The owner reports these values from **TV Settings → Support → About**
(2026-11-22):

- Model: `55A6NV`
- Software version: `V0000.09.60L.10623`
- Extended version: `X0002.W01.Y01.J01`
- Minor version: `L.Q0623.9.61.00-aa20260727u`
- RC version: `ERF2J38V1.05`

The owner reports that the rear label says `55A6NV`. The recon user-agent
reported platform `55A60QUV`, `MTK9603`, VIDAA `9.0`,
`V0000.09.60L.Q0623`, and Chromium `111.5563.5.1` (Odin, armv7l). A separate
read-only browser fingerprint called `Hisense_GetModelName()`,
`Hisense_GetChipSetName()`, `Hisense_GetOSVersion()`,
`Hisense_GetFirmWareVersion()`, `Hisense_GetCountryCode()`, and
`Hisense_GetRegion()`. The returned values were `55A60QUV`, `MTK9603`,
`U09.60`, `V0000.09.60L.Q0623`, `BRA`, and `AM`, respectively. The fingerprint
confirms the `55A6NV` product label and `55A60QUV` platform name refer to the
same TV; see [01-firmware-fingerprint.md](./01-firmware-fingerprint.md).

The About screen's software field says `V0000.09.60L.10623`, while its minor
version and the browser user-agent contain `Q0623`. The read-only
`Hisense_GetFirmWareVersion()` result is `V0000.09.60L.Q0623`, matching the
user-agent. Preserve both About and API strings as reported. SSDP was silent on
the first attempt but answers now: the MediaRenderer description at
`http://192.168.15.30:18400/MediaServer/rendererdevicedesc.xml` reports
`transport_protocol=3290`, `region=13`, `platform=1`, `brand=his`,
`vidaa_support=1`. The reported country and vendor region are `BRA` and `AM`,
respectively; the SSDP `region` is a numeric vendor code, not the country.

The official [tested-models inventory](../../../../../docs/research/TESTED-MODELS.md)
now records the platform firmware `V0000.09.60L.Q0623` and the product/platform
model names together. Pairing, the external launcher end-to-end, and temporary
key-only root SSH are recorded with their limits; other capabilities remain
untested.

## Next steps

1. Keep the working external Home path on the notebook; defer the 24/7 host
   migration until a destination is chosen.
2. Root SSH boot re-arm is implemented and verified once. Test repeatability
   and behavior across VIDAA OTA before relying on it indefinitely; see
   [finding 08](./08-boot-persistent-root-ssh.md).
3. Build date is the remaining unknown inventory field.
4. The 2026-11-25 registry disappearance still has no explanation; two surviving
   boots make an ordinary boot-time cleanup less likely.
5. Keep the native Home active and update it periodically as requested. Its
   bundle and rendered frame passed verification after one cold boot; see
   [finding 07](./07-lane3-native-home-preflight.md).
6. Use the project [TODO](../../../../../TODO.md) as the canonical list for
   broader engineering work rather than duplicating it here.

## Updating this note

Update the dated status when a new owner-confirmed observation or test changes
one of the states above. Separate direct device observations from plans and
inferences; link to the detailed record; preserve negative results; and do not
copy credentials, tokens, private keys, or other pairing secrets into findings.
