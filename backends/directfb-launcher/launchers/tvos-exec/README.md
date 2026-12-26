# tvOS Home (`tvos-exec`)

Standalone dependency-free C++11 Lane 4 executable launcher rendered via the
`fmtv-pipe` thin scene-pipe protocol, inspired by `@SGNight`'s `native-tvos.js`.

## Navigation & Layout Model

- **Top Quick Actions & Clock:** Quick `Switch Launcher` and `Settings` pills
  with live signal/app count and tvOS date + light clock.
- **Hero Showcase & Inputs Shelf:** Up/Down switches between quick actions,
  the horizontal Inputs shelf, and the direct All-Apps grid. Focused cards
  scale outward with a crisp luminous border and ambient accent glow.
- **Direct Scrollable All-Apps Grid:** All installed apps sit directly on Home
  in a scrollable 5-column grid (no separate Apps drawer required). Pressing
  `UP` from row 0 returns smoothly to the Inputs shelf.

## Build & Package

```sh
# Host test build (writes to gitignored firmware/directfb-launcher/launchers/)
python3 backends/directfb-launcher/launchers/build-launchers.py --target host --only tvos-exec

# ARMv7 TV build (runs runtime_compat/check_cxx_abi.py)
python3 backends/directfb-launcher/launchers/build-launchers.py \
  --target armv7 --arm-runtime firmware/arm-runtime --only tvos-exec
```

## Installing via Homebrew

```sh
python3 tools/homebrew/homebrew.py install tvos-exec \
  --artifact firmware/directfb-launcher/launchers/tvos-exec --execute
```
