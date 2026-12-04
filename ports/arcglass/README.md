# ArcGlass on the Hisense 50A6Q

This directory contains the firmware-specific launcher and its TV-local controller. It is the mode that handles physical HOME and INPUT, syncs tile moves back to VIDAA, and reopens ArcGlass after short standby. The [portable browser mode](../../docs/launcher/arcglass/README.md) is also available on an ordinary paired ALVIDAA server.

## Source map

| Path | Purpose |
| --- | --- |
| [Launcher](launcher/index.html) | Wallpaper-backed dock, installed apps, two-way tile moves, wallpaper preferences and source selection |
| [Go controller](control/panel_home.go) | One paired RemoteNow client for app launch, foreground state and guarded returns |
| [App ordering](control/app_order.go) | Checks the complete stock order, preserves hidden entries and metadata, and verifies the TV's acknowledged order |
| [Standby return](control/standby_return.go) | One reopen after a fresh standby and wake, with cancellation if another app or input takes focus |
| [Physical remote](native/key-router.c) and [session supervisor](native/device-home-session.cjs) | Scoped HOME and INPUT routing, stock watchdog, readiness and boot-aware status |
| [Boot journal](native/service.js) | Durable one-attempt claim and recovery after interruption |
| [Native renderer](native/home/renderer.c), [Home scene](native/home/scene.c) and [host components](native/stock-host) | C/OpenGL ES rendering, keyboard focus, source and wallpaper menus, retained-scene and embedded-host experiments |
| [Release manager](release/main.go) | Versioned artifact staging, inspection, selection, reconciliation and rollback |
| [Hardware results and research](../../docs/launcher/arcglass/RESEARCH.md) | Handset results, graphics experiments, negative findings, timing and release criteria |

## Build the current-boot package

From this directory, use Python 3, Go 1.21 or newer and Zig with the ARM Linux musl target.

```sh
python3 tools/prepare-device.py build/q0721
```

This builds the controller and physical remote helper for ARMv7, and assembles the UI, recovery supervisor, shortcut utility, thumbnails, precomputed frost and manifest. The default gallery uses the three upstream ALVIDAA backgrounds. To rebuild with a personal collection, pass `--wallpapers /path/to/photos` (requires Pillow). The optional `--artwork /path/to/icons` accepts the development launcher's local banner and store icons. Without custom artwork the launcher requests icons for installed app IDs from the TV.

## Current-boot operation and teardown

Hardware evidence covers the retail 50A6Q with firmware **V0000.09.61B.Q0721**. This mode requires an existing owner administrative session and the TV's private, previously paired ArcGlass credential directory. Its controller uses the firmware's existing Node-compatible runtime. The Linux helper was used for staging and initial startup. The TV ran the accepted session on its own after the helper was disconnected.

1. Transfer the built directory to an owner-controlled location accessible from the TV. Keep credentials in their established private location, separate from the package and web root. Stop any other client using the same paired identity.
2. In the **existing TV administrative session**, use the installed Node-compatible runtime in place of `node` below. Register the TV-local app tile and start the guard. Use a fresh receipt filename for each start.
3. Inspect `status` until the session reports a focused ArcGlass page, active pairing and an armed remote. To leave the session, press HOME on the ArcGlass dock for stock. To stop handling keys, stop the session and check the result.

```sh
node device-shortcut.cjs add
node device-session.cjs start /path/to/new-receipt.json "$ARCGLASS_PAIRING_DIR"
node device-session.cjs status /path/to/new-receipt.json
node device-session.cjs stop /path/to/new-receipt.json
node device-session.cjs status /path/to/new-receipt.json
```

Set `ARCGLASS_PAIRING_DIR` to the existing per-TV pairing directory before running the command. The original 50A6Q session used a private directory owned by the controller user (UID 65534), owner-only permissions, and one certificate, key and token file. The supervisor grants 30 seconds for pairing, foreground focus and a usable remote and restores stock controls on an unsuccessful start. A stop is asynchronous. Check for `mappingRestored: true` and the absence of the two ArcGlass listeners before updating or removing the release. A prior-boot receipt identifies history.

For an update, stop the active release, retain its package and receipt, build the new release in a different directory, and start with a new receipt. To roll back, stop the replacement and start the preceding package. To remove the tile, run `node device-shortcut.cjs remove` on the TV after stopping. The utility preserves other entries and writes a backup of the writable app catalogue before changing it. The tested development supervisor restored stock mappings. A fresh physical install, update and removal with the new public packaging is pending.

A separate `guarded-start RECEIPT PAIRING_DIRECTORY JOURNAL_DIRECTORY` command exercises the durable journal with the same session. It requires a private, root-owned journal directory. It records a pending attempt before opening ArcGlass and commits readiness only after the focused page and remote report ready. A later invocation honors an interrupted attempt. An OEM-supported power-on caller for this command remains an open hardware dependency.

## Reproduce the offline checks and graphics demos

The Go suites exercise the paired controller, credential handling, stale app visits, order conflicts and release rollback. The Node suite includes the remote, boot journal, Sources, WebGL lifecycle and stock fallback. The browser regression runs both launcher modes in an isolated Chrome profile with a local TV fixture.

```sh
go -C control test ./...
go -C release test ./...
node --expose-gc --test tests/*.test.cjs tests/*.test.mjs
python3 tools/check-launcher.py --chrome /path/to/chrome
```

The native graphics tools use macOS AppKit for asset preparation, Clang, public Khronos headers and Zig. The desktop and GPU shell demos use locally installed ANGLE. The checked-in C/GLES scene also builds as a browser WebAssembly/WebGL demo. The fixture suite and both demos can run with the public gallery and text labels.

```sh
python3 tools/prepare-native-sdk.py --headers-only
sh tools/prepare-native-home.sh
python3 tools/prepare-native-wallpapers.py --output build/native-wallpapers
sh tools/build-native-shell.sh
python3 -m unittest discover -s tests -p 'test_*.py'
python3 tools/build-desktop-demo.py
python3 tools/build-native-webgl-demo.py
```

The wallpaper preparation command expects a new output directory. These demos exercise ArcGlass-owned rendering and input. The hardware qualification data and the outstanding foreground and focus limitations are in the [research record](../../docs/launcher/arcglass/RESEARCH.md).
