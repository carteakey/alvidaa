# Free My TV (`fmtv-exec`)

Standalone dependency-free C++11 Lane 4 executable launcher rendered via the
`fmtv-pipe` thin scene-pipe protocol, inspired by `@JacksonDCollins` et al.'s
`free-my-tv-native.js`.

## Navigation & Layout Model

- **Calm Editorial Clock & Date Hero:** Monumental centered clock and date with
  a single quiet focus/live status pill underneath.
- **Curated Horizontal Shelf:** Combines TV inputs and apps in a clean
  6-card sliding horizontal shelf with minimal chrome.
- **Live Light / Dark / OLED-Black Palette Toggle:** Pressing `DOWN` enters the
  utility bar (`Palette`, `Stock Settings`, `Switch Launcher`). Activating
  `Palette` cycles `Dark` → `Light` → `OLED Black` live and persists
  `fmtv_palette` via `settings.set`.

## Build & Package

```sh
# Host test build (writes to gitignored firmware/directfb-launcher/launchers/)
python3 backends/directfb-launcher/launchers/build-launchers.py --target host --only fmtv-exec

# ARMv7 TV build (runs runtime_compat/check_cxx_abi.py)
python3 backends/directfb-launcher/launchers/build-launchers.py \
  --target armv7 --arm-runtime firmware/arm-runtime --only fmtv-exec
```

## Installing via Homebrew

```sh
python3 tools/homebrew/homebrew.py install fmtv-exec \
  --artifact firmware/directfb-launcher/launchers/fmtv-exec --execute
```
