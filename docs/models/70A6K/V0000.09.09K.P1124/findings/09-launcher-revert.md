# 09 — Launcher reverted: the Ginga launch gate (2026-12-22)

Owner decision after the install: **revert Lane 4, keep everything else**
(root SSH, ad-blocker, debloat, Homebrew receipts). The launcher itself
installed, booted and rendered correctly ([07](07-launcher-directfb.md));
what failed is **launching vendor apps from it on this BRA unit**.

## Symptom

Every vendor-app launch from the alvidaa home (Netflix, YouTube, …)
answered **"This app cannot be launched right now"**. The sideloaded
native apps use a different admission path.

## Root cause (measured)

`/dev/shm/alvidaa-directfb-supervisor.log`, one line per attempt:

```json
{"stage":"native-launch-refused","route":"1","sourceName":"None",
 "sourceFree":true,"policy":true,"qualified":true,"catalogApp":true,
 "decoded":true,"idleAppsStopped":true,"profileProvided":true,
 "idleStatus":false,"statusAppId":"ginga","appStatus":"started",
 "appStatuses":"42=stopped,AirPlayBridge=background,AirPlayDaemon=stopped,browser=background"}
```

- **Ginga** — the Brazilian interactive-DTV middleware
  (`/opt/hisdk4ginga/bin/ginga`, running as pid 2680, user `UhisGing`;
  APM INI section `[ginga]`, `app_type = nativeType`,
  `receive_focus = true`, `coexist_set = hbbtvBR,HisFactory,opapp,ginga`)
  — holds the TV's shared app-status slot at `ginga=started`.
- The broker's launch admission (`supervisor/broker.hpp`, the `prepare`
  gate) requires `idle_status`: the slot must be `stopped`,
  `launcher/registered`, a `bgAppType` app, or one of the hardcoded
  per-firmware fallbacks (`ai_manager`, `AirPlayDaemon`, `AirPlayBridge`,
  `AirPlayApp`, `phoenix`, `remoteapp_biz_client`, the QDA paused
  profile, native-family paused). **`ginga` is in none of these** — it
  is `nativeType`, so `is_bg_app()` is false, and the reference units
  (55A7KAU AU, 50A51HUV NA, 100U7SAU) have no Ginga.
- Every other gate was green (`sourceFree: true`, `sourceName: None` —
  the launcher owned the screen). The refusal is purely the unknown
  status holder.
- The `idle_apps_` check in `native_replacement.cpp` only queries
  `browser` and `AirPlayBridge` via the vendor
  `AppManagerClient::getAppStatus`; it does not stop or know Ginga.

**Classification:** a region-specific gap in the idle-status whitelist
(BRA / Ginga DTV units), not a defect of this unit's install. The safe
upstream shape would mirror the existing `phoenix` fallback — admit
`ginga=started` as idle, since the independent `sourceFree` gate already
refuses launches while DTV actually owns the screen. **Not pursued**:
the owner elected to revert instead of patching/rebuilding the
supervisor. No vendor process was killed; no TV state was changed to
work around the gate.

## Revert (uninstall) — verified

`install-standalone.py uninstall --host … --execute`:

```json
{"ok":true,"restore":{"rc":0,"json":{"result":{"ok":true,
  "overrideRemoved":true,"lowerUnchanged":true,"sameBoot":true,
  "stockPid":4721,"explicitStockLaunch":false}}},
 "hookRestored":true,
 "bootTweaksRestored":["launcher-boot-curtain","boot-animation-maxtime"],
 "manualPowerCycleRequired":false}
```

Post-uninstall over SSH:
- stock `./bin/hisenseUI` running (pid 4721); no alvidaa process left;
- `/var/local/otaTest.sh` carries **no** `ALVIDAA_DIRECTFB` fragment
  (hook v2 root/adblock/debloat layers untouched);
- `/APPS/alvidaa/directfb` removed; the siblings `apps/`, `app-data/`,
  `homebrew/` remain (the four Homebrew native apps stay installed but
  **dormant** — native apps only run under the Lane 4 supervisor);
- ad-blocker pid 1060 alive, resolver still pinned to 127.0.0.1,
  debloat md5 unchanged.

In-place restore worked without a reboot (the same recovery path the
trial proved). **Owner confirmed (2026-12-22): the stock home is back
and apps launch normally from it.**

## What remains on the TV

Root SSH (boot-persistent), vidaa-adblocker + resolver pin + vendor
debloat (self-restoring), the four dormant Homebrew native apps +
receipts/teardowns, ALV_BLOCK + DoH REJECTs. Teardowns:
[04](04-root-ssh.md), [05](05-boot-persistence.md),
[06](06-adblock-debloat.md), [08](08-homebrew.md).

## Lesson for the catalogue

Lane 4 on a **BRA/Ginga** unit needs the idle-status whitelist extended
(or Ginga stopped through the vendor lifecycle) before vendor-app
launches work. Trial/install/cold-boot/render/navigation can all pass
while every vendor launch is refused — **test an actual app launch from
the home before calling Lane 4 verified on a new region**.