# Deskbox Console (`deskbox-exec`)

Standalone dependency-free C++11 Lane 4 executable launcher rendered via the
`fmtv-pipe` thin scene-pipe protocol, inspired by `@lhenr1que`'s
`deskbox-home.js`.

## Navigation & Layout Model

- **1768px Centered Console Stage:** All chrome aligns cleanly to a 1768px
  stage (`x = 76..1844`) on 1920×1080 with a unified top status bar (clock,
  live signal badge, `All Apps`, `Settings`, `Switch`).
- **11-App Horizontal Favorites Row:** Displays up to 11 favorite apps in a
  smooth sliding 6-card viewport with slot counter and trailing `All Apps`
  card.
- **4-Card Bottom Input Dock:** Full-stage 4-card input dock with live/standby
  badges, slot numbers, and horizontal paging when more than 4 inputs exist.
- **Toggleable Full-Library Overlay (`All Apps`):** Opening `All Apps` from the
  top bar or favorites row reveals a full-stage 5-column scrollable library
  grid; `BACK` returns cleanly to the Deskbox console stage.

## Build & Package

```sh
# Host test build (writes to gitignored firmware/directfb-launcher/launchers/)
python3 backends/directfb-launcher/launchers/build-launchers.py --target host --only deskbox-exec

# ARMv7 TV build (runs runtime_compat/check_cxx_abi.py)
python3 backends/directfb-launcher/launchers/build-launchers.py \
  --target armv7 --arm-runtime firmware/arm-runtime --only deskbox-exec
```

## Installing via Homebrew

```sh
python3 tools/homebrew/homebrew.py install deskbox-exec \
  --artifact firmware/directfb-launcher/launchers/deskbox-exec --execute
```
