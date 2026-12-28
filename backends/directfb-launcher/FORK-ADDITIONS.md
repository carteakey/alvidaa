# Fork additions — native DirectFB home on top of upstream

This branch is **upstream `alvidaa` + the native DirectFB home**. It merges the
latest upstream (themes, launcher-switcher, native-settings, supervisor work) and
re-applies every feature the native home adds, so one branch carries both.

Everything here is offline-tested C++/FMTV2 code (emulator + parity harness), not
device-qualified firmware parity. LAN-local, own-TV-only — the repo ground rules in
[AGENTS.md](../../AGENTS.md) still hold.

## Rendering model (how the merge was reconciled)

Upstream reworked the home into a pluggable `themes::ThemeSpec` system with five
themes (Alvidaa Classic, tvOS Home, Deskbox, Free My TV, Minimal Flat). The native
home is a single full-featured renderer. The merge keeps both:

| Active theme | Home renderer | Favorites / tiles |
| --- | --- | --- |
| **Alvidaa** (default) | native `drawHome` — the full native home | Favorites row + tile long-press menus |
| tvOS / Deskbox / Free My TV / Minimal | upstream themed home | — (favorites via Home settings) |

In every theme the **weather / Wi-Fi / Bluetooth widget overlay** draws on top, and
navigation is native's throughout: three-door Shortcuts (Apps · TV settings · Home
settings), a dedicated Favorites page, and the tile long-press model.

## What this fork adds on top of upstream

- **Weather forecast widget** — Open-Meteo, self-contained (sockets + `dlopen`
  libcurl, no vendor runtime); clock + current conditions + three-day forecast.
  Opt-in in Home settings, with an optional private-LAN server override for testing
  (`weather.hpp`).
- **Connectivity indicators** — Wi-Fi / Ethernet / Bluetooth status, driven from the
  native-settings adapter (`bluetooth_status.hpp`, `tv.networkStatus()`).
- **Favorites page** — a dedicated, reorderable page of pinned apps (not capped to
  the upstream shortcut-row limit), reached with Up from the input dock.
- **Tile long-press menus** — hold OK on an input or favorite to rearrange it, hide
  an input, set/clear the default boot input, or set/clear the default boot app.
- **Default boot app** — launch a chosen app on power-up (cancellable with any key),
  alongside upstream's default-boot-input.
- **Gamepad navigation** — supervisor-side gamepad input (`supervisor/gamepad.hpp`).
- **Native on-screen keyboard** — for input rename, group names, and the weather
  server address (numeric pad); the on-TV browser path adds a full keyboard.
- **App icons** and the day/night Nordic Fjord backdrop variant.

## What is kept from upstream

The five themes and the theme switcher, the executable **launcher-switcher**, the
**Native TV settings** toggle (stock vs. built-in settings UI), the supervisor's
Ginga idle handling, and all other upstream supervisor/bridge/docs changes.

## Build & verify

- Emulator build: `emulator/build.cjs` (`alvidaa:true`). The merged `shell.cpp` is
  large; `-O2` compilation runs ~50 s, which can exceed the emulator's default
  per-file timeout on slower hosts.
- Parity harness: `python3 -m unittest test_native_parity`. All home / weather /
  themes / favorites / tiles / settings assertions pass. Two checks fail only in a
  minimal sandbox and pass in real CI: the Lane-3 asset-size bound (depends on the
  real image compressor) and one native-app-log text-render assertion.
