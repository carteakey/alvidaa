# Launcher lanes & two-lane direction

alvidaa is consolidating around a **Two-Lane Direction** — two primary launcher
lanes covering unrooted and rooted TVs, while the two earlier browser/DOM lanes
move to legacy/compatibility status:

1. **Primary Lane A — No-Root (Lane 1: External Bridge):** Permanent warranty-
   and OTA-safe default for unrooted TVs (`server/vidaa_server.py` + `launcher/`).
2. **Primary Lane B — Rooted Native (Lane 4: DirectFB C++/GLES3 + `app.json` Sideloading):**
   The flagship rooted launcher going forward (`backends/directfb-launcher/`),
   stopping stock `hisenseUI` / `SystemUI` completely and unifying native app
   launches with the [VIDAA Homebrew Channel](../../tools/homebrew/README.md)
   and `sdl2-vidaa` (Discussion #162). Live-verified on `55A7KAU` (`09.09O.P1015`,
   MTK9602), `50A51HUV` (`09.01O.P0813`, MTK9602), and `100U7SAU`
   (`V02.09.50U.Q0311`, MTK9655).
3. **Legacy / Maintenance Status for Lanes 2 & 3:**
   - **Lane 2 (On-TV browser watcher bounce):** **Retired as a launcher lane.**
     `bridge/` stays maintained strictly as an optional on-TV loopback
     MQTT/HTTP daemon and Homebrew host (`DEPLOY` details in
     [BRIDGE_DEPLOY.md](BRIDGE_DEPLOY.md)).
   - **Lane 3 (Native Home inside `hisenseUI` / `SystemUI`):** Placed in
     **Maintenance / Compatibility Fallback** (`tools/launcher-host/`). It
     stays functional and documented for SoCs where Lane 4 is not yet
     hardware-verified (`MTK9618`, Novatek `NT72690`, HiSilicon) and for owners
     who specifically want Vue/DOM variants (`Free My TV`, `deskbox-home`,
     `native-alvidaa`), with explicit archiving criteria once multi-SoC
     validation completes.

Owned by the launcher lane; the root plumbing underneath Lane 2 is recorded
in [docs/models/50A51HUV/09.01O.P0813/findings/](../models/50A51HUV/09.01O.P0813/findings/)
and [LAUNCHER_V2.md](LAUNCHER_V2.md).

## At a glance

| Dimension | Primary Lane A — Lane 1 (Unrooted) | Primary Lane B — Lane 4 (Rooted Flagship) | Compatibility Fallback — Lane 3 (Rooted Vue/DOM) | Legacy Daemon — Lane 2 (`bridge/`) |
|---|---|---|---|---|
| **Status** | **Primary default (no root)** | **Primary flagship (rooted)** | **Maintenance / Compatibility Fallback** | **Retired as launcher** (daemon + Homebrew host only) |
| **TV prerequisites** | Paired cert + tokens only | Root + DirectFB/Fusion + GLES3 (`models.json`) | Root + writable `hisenseUI` / `SystemUI` bundle | Root hook (`/var/local/otaTest.sh`) |
| **Runtime host** | Pi / Mac / PC (`server/vidaa_server.py`) | On-TV C++ supervisor + UID 311 `alvidaa-ui` (`backends/directfb-launcher/`) | Stock `hisenseUI` / `SystemUI` `/Launcher` route swap (`tools/launcher-host/`) | On-TV Go daemon (`bridge/` → `alvidaa-bridge`) |
| **IPC / MQTT link** | LAN TLS to `tv:36669`, paired identity | Native `lmq`/`kmq` + `lomodelrpc`/`kimodelrpc` | Vendor Vue SDK adapter inside stock shell | Loopback `127.0.0.1:36669` |
| **Screen takeover** | Installed "Home" web app → browser loads `http://<server>:8770` | Stops stock UI; GLES3 DirectFB UI + `app.json` native sideloading | Replaces `route[0].component` for `/Launcher` in stock bundle | *(Retired)* formerly watcher-bounced `http://127.0.0.1:8770` |
| **External dependency** | Server box must stay up | None — standalone appliance | None — standalone appliance | None — optional on-TV daemon |
| **Reversibility** | Uninstall web app / stop server | `uninstall` / `disable` + stock UI restore / `restoreStrategy` | `native-install.cjs rollback` restores pinned stock bundle | `hook.off` kill-switch; pristine `.alvidaa-bak` |

## Primary Lane A — Lane 1: external server (unrooted)

- `server/vidaa_server.py` (port 8770 prod, 8765 dev) does everything: MQTT/TLS
  bridge to RemoteNow (token auth + auto-refresh), HTTP static + WebSocket,
  `/icon/*` proxy, config-driven allowlist, and the home watcher.
- The TV gets one installed web app ("Home") whose URL points at the server.
  When the watcher sees the VIDAA home state it (re)launches that app, so the
  browser lands on the launcher page. The ~1s stock-home flash before the
  bounce is inherent to this lane.
- `server/config.json` drives it; **`watcher.enabled: true` is what makes the
  home bounce work**. Config keys: `only`, `hidden`, `rename`, `shortcuts`,
  `watcher` (`app`, `interval`, `cooldown`).
- This lane is what the pairing flow (`server/pair.py`) exists for, and what
  `docs/DEPLOY.md` describes end to end.

## Primary Lane B — Lane 4: DirectFB C++/GLES3 native launcher (rooted flagship)

Lane 4 ([DIRECTFB-NATIVE-LAUNCHER.md](DIRECTFB-NATIVE-LAUNCHER.md),
`backends/directfb-launcher/`) is the flagship rooted architecture going forward:

- **Zero browser/DOM overhead:** Stops `hisenseUI` / `SystemUI` and runs a
  standalone C++ root supervisor (`alvidaa-supervisor`) plus unprivileged UID 311
  UI (`alvidaa-ui`) directly over DirectFB/Fusion + Mali GLES3 (`~17 ms` warm
  focus frames on MTK9602, compressed `FRA2` on-disk assets).
- **Multi-SoC hardware coverage:** Live-verified on **55A7KAU**
  (`V0000.09.09O.P1015`, MTK9602), **50A51HUV** (`09.01O.P0813`, MTK9602,
  NA/SA), and **100U7SAU** (`V02.09.50U.Q0311`, MTK9655 `SystemUI` via
  `auto-systemui` `trial`).
- **Native `app.json` sideloading & Homebrew unification:** Launches ARMv7
  native binaries (`runAs: "ui"` with DirectFB + ALSA permissions, or `"root"`)
  as `native_<id>` tiles directly from the Apps grid, unifying with the
  [VIDAA Homebrew Channel](../../tools/homebrew/README.md) (`tools/homebrew/`)
  and `sdl2-vidaa` (Discussion #162).
- **Reversibility:** `trial` runs bounded in RAM with watchdog recovery to stock
  UI; persistent installs support `disable`/`enable`/`uninstall` with verified
  file/mount restoration (and marker-guarded reboot restore where stock
  `SystemUI` cannot restart in place).

## Maintenance / Compatibility Fallback — Lane 3: Native Home inside `hisenseUI` / `SystemUI`

Lane 3 ([IMPLEMENTATIONS.md](../../tools/launcher-host/IMPLEMENTATIONS.md),
[VARIANTS.md](../../tools/launcher-host/VARIANTS.md)) swaps `route[0].component`
for `/Launcher` inside the writable vendor `hisenseUI` / `SystemUI` bundle. It
is in **Maintenance / Compatibility Fallback** rather than active flagship
expansion:

- **Where it stays essential today:**
  - SoCs where Lane 4 is not yet hardware-verified: **MTK9618**, **Novatek
    `NT72690`**, and **HiSilicon** models.
  - Owners who prefer Vue/DOM variants inside the stock shell (**`Free My TV`**,
    **`deskbox-home`**, or **`native-alvidaa`**).
- **Explicit archiving criteria:** `tools/launcher-host/` will move to archived
  status only once:
  1. Lane 4 passes persistent boot-hook verification on **MTK9655** (`100U7SAU`) — enforcing-SELinux `runAs: "ui"` `app.json` sideloading (`doom` + `gzdoom`) is already live-verified by `@rtype-cpu` in Discussion #103; and
  2. **MTK9618** and non-MTK SoCs (**Novatek `NT72690`**, **HiSilicon**) have
     either completed Lane 4 hardware verification or been formally classified as
     requiring Lane 3 permanently.

## Legacy / Daemon-Only — Lane 2: native on-TV (`bridge/`, retired as launcher)

**Status:** **Retired as a launcher lane.** Do not add new browser-watcher bounce
launcher features here. `bridge/` (`alvidaa-bridge`) remains maintained strictly
as an optional **on-TV loopback MQTT/HTTP daemon and Homebrew host** (serving
`/status.html`, `/homebrew.html`, and local MQTT/HTTP endpoints).

Historical boot-chain and browser-bounce notes are preserved below for existing
setups and `bridge/` maintenance:

Boot chain (hook v14 in repo — template `tools/otaTest-hook.sh` and installers
`launcher/hookinstall.html` / `launcher/hookinstall-e7qtuk.html`; all under
`/var/local/`): network wait → `tvtools`
(static busybox/dropbear) → dropbear on :2222 → **`alvidaa-bridge`**
(`bridge/`, static armv7 Go, `tools/build-bridge.sh`): HTTP static + WS hub
+ MQTT TLS client + icon cache, config at `/var/local/alvidaa/config.json`,
keys at `/var/local/alvidaa/keys/`, assets at `/var/local/alvidaa/launcher/`,
log at `/var/local/alvidaa/bridge.log`. Full API parity with the Python
server (`/api/health`, `/api/state`, `/api/launch`, `/api/source`, `/api/open`).

The screen path is the **browser** (odin), not the home engine: this Cobalt
build ships no `HTMLCanvasElement` at all (findings 12 §7), so canvas
overlays inside `hisenseUI` are impossible on this model. The shell
(`/APPS/channelA/hisenseUI/index.html`) must stay **pristine** (pristine
copy kept in `index.html.alvidaa-bak`) — any injected script there runs in
every web context and, once dead, darkens home and all apps until reboot.
`tools/deploy-overlay.sh` remains as a recovery/retired tool.

Takeover works like Lane 1, hosted entirely on the TV: the installed web
app ("Home", appId `vidaa-home`, registered in `/APPS/websdk/Appinfo.json`)
points at `http://127.0.0.1:8770/`; the bridge's watcher (enabled) sees
`statetype == remote_launcher` and launches that app, so odin lands on the
launcher. `bridge/state.go launchHome` prefers the loopback URL explicitly,
so a stale external-server entry carrying the same port can never win.
Note the TV framework caches its app list across installs — an
`INSTALL AS APP` re-point only takes effect after a reboot.

`watcher.enabled: true` in `/var/local/alvidaa/config.json` is **required**
in this lane. The 2026-11-04 "gray screen" incident was the old Pi-pointed
entry winning the launch after the external server died; the loopback-pref
matcher plus a re-pointed web app is the fix.

## Shared asset: `launcher/alvidaa-remote.js` (Lane 1 & legacy Lane 2)

One script powers the canvas launcher page in Lane 1 (and legacy Lane 2 setups).
A change for on-TV `bridge/` users must land in **two** places to take effect:

1. repo `launcher/alvidaa-remote.js` (source of truth, commit + push),
2. `/var/local/alvidaa/launcher/alvidaa-remote.js` (on-TV bridge assets).

Nothing goes into the `hisenseUI` shell anymore (see findings 12 §7). And
because the Cobalt compiled-JS cache is stale-by-URL, any script change on
the TV needs `rm -rf /var/local/hisenseUI/cobalt_home/*` + reboot — even
though the launcher itself renders in odin, the home engine also compiles
what it loads.

Bridge constraint: **XHR is banned** in any home-engine page (Cobalt deadlocks
after a CORS preflight — findings 12 §3); all control data flows over the
WebSocket. Keep the WS retry loop (`≤8s`, forever) intact — the bridge comes
up well after the home engine loads at boot, so the overlay must out-wait it.

## Maintenance rules

- **One MQTT session per credential set** (both lanes — client_id is baked
  into the `his$…` auth). Never run the Python server and the on-TV bridge
  with the same identity at the same time.
- Never edit TV files in place on the device; always fetch → patch → push →
  md5-verify (`tools/deploy-overlay.sh` remains as a recovery/retired tool;
  nothing goes into the `hisenseUI` shell — see
  [findings 12 §7](../models/50A51HUV/09.01O.P0813/findings/12-overlay-and-cobalt-runtime.md)).
- Reboots go through `/var/local/tvtools/busybox reboot -f` (findings 12 §4).
- On boot, `hisenseUI` loads at t≈5s; hook v12 starts the bridge early
  (~t≈15s, before the LAN wait — loopback MQTT needs no network). The
  framework's app list populates when the UI stack is ready, so the first
  Home press after a cold boot may precede the first successful bounce;
  the watcher (1s poll) bounces from then on. VIDAA resumes the last
  active input on boot, so the auto-bounce only fires once you actually
  enter home.
