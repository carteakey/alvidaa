# DirectFB native launcher (Lane 4 — experimental `hisenseUI` replacement)

**Status:** Experimental **Lane 4** backend — merged to `main` as an opt-in
standalone native engine while Lanes 1 (unrooted) and 3 (multi-model rooted
Native Home) remain the current defaults. Verified in supervised host-started
sessions on **55A7KAU (`V0000.09.09O.P1015`, MTK9602 / ARMv7)**; Group 2 remote
hotkeys/CEC toast and Group 3 C++ supervisor + reversible boot installer are
implemented and offline-tested, with live 55A7KAU verification queued in
[TODO.md](../../TODO.md).

## Why a DirectFB backend?

Lanes 1–3 keep stock `hisenseUI` (or Cobalt) running as the UI host. This
prototype explores a **direct C/C++ DirectFB launcher** that runs as UID 311
with `hisenseUI` stopped, talking straight to the TV's existing DirectFB/Fusion
graphics layer and native model/APM services — no browser, no DOM, no Vue
runtime.

It implements the `alvidaa` Home layout (inputs dock, second view, 7-column
Apps grid, Home settings, scalar TV settings) in C++ (`backends/directfb-launcher/alvidaa/`)
using the same visual design as `tools/launcher-host/native-alvidaa.js`.

![DirectFB native alvidaa launcher dock rendered by the C/C++ software TV emulator](../img/directfb-launcher-dock.png)

## Try the runnable example locally (no TV required)

Requirements on Linux:
- **Minimal demo (`demo.cjs` / `cli.cjs --legacy`):** Node.js 20+, `cc` (C11), `c++` (C++11).
- **Full native alvidaa UI (`cli.cjs`):** add `pkg-config`, `freetype2` and `harfbuzz` dev headers, `go` (1.23+, stdlib only), and `rsvg-convert` (`librsvg`).
  - Debian/Ubuntu: `sudo apt install build-essential pkg-config libfreetype-dev libharfbuzz-dev golang librsvg2-bin`
  - Arch: `sudo pacman -S base-devel pkgconf freetype2 harfbuzz go librsvg`
  - Fonts: the pinned `Inter` font is already in the repo; Noto Devanagari/Thai and CJK fallback fonts are optional and picked up automatically if installed.

```sh
# 1. Headless end-to-end launcher -> app stand-in -> launcher cycle (Node + C/C++ only):
node backends/directfb-launcher/emulator/demo.cjs

# 2. Interactive browser-viewed software TV running the C++ alvidaa DirectFB UI:
node backends/directfb-launcher/emulator/cli.cjs
# Open http://127.0.0.1:8778

# 3. Emulator regression suite (19 tests):
node --test backends/directfb-launcher/emulator/emulator.test.cjs
```

The emulator runs the real C/C++ renderer and shared `native_session.hpp`
controller against a software DirectFB shim (`emulator/display.c`) with
simulated P1015 services and an explicitly labelled Plex stand-in.

## What works on the 55A7KAU (`candidate023`)

Full evidence and open risks live in the
[DirectFB port ledger](../models/55A7KAU/V0000.09.09O.P1015/findings/141-directfb-port-ledger.md)
and [native-apps TV results](../models/55A7KAU/V0000.09.09O.P1015/findings/144-native-apps-on-tv.md).

| Area | Status on 55A7KAU |
| --- | --- |
| Dock, second view, 7-column Apps grid, navigation | Verified (TV trials + physical-remote owner sessions) |
| Scalar TV settings (Volume write/persist/restore) | Verified on TV; other scalar controls share the same path |
| HDMI1/2/3 switching + physical Home return | Verified (TV trials + owner session) |
| Web apps (Plex, 9Now, 4-step input/app journey) | Verified (TV trials + owner session) |
| Native apps (YouTube, Netflix, Prime Video) | Verified via TV state trials (panel view + physical Home/Back inside native apps untested) |
| Refused launches (Vudu, TV Browser, system pages) | Keeps launcher open with notice |
| GPU rendering (GLES3-only, drawn straight onto the window; no CPU fallback) | Verified on TV (navigation with/without `glFinish`, HDMI3 source switch, Plex launch/exit + multi-program `glProgramBinary` reopen; `finish_avg=8.51 ms`, `avg_ms=39.0 ms` async / `52.9 ms` finished, warm Apps focus median `17.05 ms`; see [finding 145](../models/55A7KAU/V0000.09.09O.P1015/findings/145-gpu-renderer-on-tv.md)) |
| Physical-input "No signal" card & Picture/Sound choice settings | Verified on 55A7KAU ([finding 147](../models/55A7KAU/V0000.09.09O.P1015/findings/147-group2-no-signal-and-settings.md)) |
| Remote hot keys & CEC volume toast | Implemented & host-tested ([finding 148](../models/55A7KAU/V0000.09.09O.P1015/findings/148-group2-remote-hotkeys.md)); live 55A7KAU verification pending |
| Standalone C++ supervisor & reversible boot-time install | Implemented, ARMv7 cross-compiled & offline-tested ([finding 149](../models/55A7KAU/V0000.09.09O.P1015/findings/149-group3-cpp-supervisor-and-boot-install.md)); live 55A7KAU staging & cold-boot verification pending |
| `alvidaa_clock_12h` toggle & OLED drifting idle clock | Implemented & host-tested (`test_native_parity.py`); live TV check pending |

Related research included in this PR:

- [Native app launch contracts](../models/55A7KAU/V0000.09.09O.P1015/findings/142-native-app-launch-research.md)
- [Native versions of web apps (feasibility)](../models/55A7KAU/V0000.09.09O.P1015/findings/143-native-versions-of-web-apps.md)
- [Roadmap & future wants](../../backends/directfb-launcher/FUTURE-WANTS.md)

## Running on a rooted 55A7KAU (supervised, reversible)

The cross-build and TV runner scripts live in `backends/directfb-launcher/tv-runner/`:

```sh
# One-time: download the Bootlin ARMv7 toolchain (GCC 8.4, glibc 2.30) and build
# static zlib/FreeType plus HarfBuzz and Boost 1.68 headers (about 500 MB, gitignored):
python3 backends/directfb-launcher/tv-runner/setup-arm-runtime.py \
  --output firmware/55a7kau-09.09o/arm-runtime

# Cross-build the ARMv7 binary (writes to gitignored firmware/directfb-launcher/):
python3 backends/directfb-launcher/tv-runner/build-fmtv.py \
  --native-ui \
  --arm-runtime firmware/55a7kau-09.09o/arm-runtime \
  --vendor-headers /path/to/private-vendor-directfb-headers

# Run an interactive physical-remote session (restores stock hisenseUI when stopped):
python3 backends/directfb-launcher/tv-runner/run-fmtv.py \
  --execute --interactive \
  --candidate firmware/directfb-launcher/alvidaa-candidate \
  --host <tv-ip> --port <ssh-port> --key server/keys/tv_root_ed25519
```

No vendor binaries, vendor headers, keys, or firmware dumps are included in the
repository. All safety/recovery rules apply: no writes to read-only partitions,
no reboot-based resets, explicit stock `hisenseUI` restoration on exit.

## Path to becoming the rooted default (graduation criteria)

Lanes 1 (unrooted external server) and 3 (multi-model rooted Native Home in
`tools/launcher-host/`) remain the recommended defaults today. Before promoting
Lane 4 to the default for rooted TVs, five concrete milestones need to land:

1. **Live 55A7KAU hardware verification** of Group 2 hotkeys/CEC toast and
   Group 3 C++ supervisor + reversible boot-time install (including a forced
   fallback drill and cold boot; see [TODO.md](../../TODO.md)).
2. **Compressed on-disk assets:** `install-standalone.py plan` currently stages
   ~47.4 MiB on `/var/local` (dominated by uncompressed `.rgba` wallpaper/icons).
   Storing PNG/JPEG on flash and decoding on load or into `/dev/shm` should drop
   persistent storage below ~8 MiB.
3. **Model-profile abstraction & second SoC/engine validation:** Move 55A7KAU
   P1015 constants (`secure_exec` SHA-256, stock JS SHA-256s, UIDs/GIDs,
   paths, hotkey map) into a `models.json`-style profile and validate on a
   second SoC family — specifically **MTK9618 or MTK9655 (`SystemUI`)**, which
   covers the majority of rooted models in [inventory.json](../research/inventory.json).
4. **Stock TV Settings escape hatch:** Add a one-click *"Open stock TV Settings
   (temporary)"* handoff (or native workflows) so daily-driver users can change
   Wi-Fi, Bluetooth, Channels, or PIN settings without SSH.
5. **Lane 3 ↔ Lane 4 UX parity:**
   - **Port from Lane 3 (`native-alvidaa.js`) → Lane 4:** curated gallery
     backdrops (`Nordic Fjord`, `Obsidian Waves`, `Minimal Dark`) +
     `alvidaa_wallpaper` switcher, 16 studio hardware/door PNGs
     (`tools/launcher-host/input-art/png/`), input hiding (`alvidaa_hidden_inputs`),
     input reordering (`alvidaa_input_order`), and explicit default boot input
     (`alvidaa_boot_input`). (`alvidaa_clock_12h` and OLED drifting idle clock
     are included in this pass.)
   - **Port from Lane 4 → Lane 3 (`native-alvidaa.js`):** the in-UI App Groups
     editor (`alvidaa_groups` create/rename/membership/delete), which already
     shares the same preference schema.
   - **Retire legacy on-TV Node (`phoenix`) supervisor scripts** once Group 3
     is hardware-verified and trials migrate to `alvidaa-supervisor`.

## Where collaboration would help most

1. **Rendering performance & GPU path:** The launcher is **GLES3 GPU-only**
   (`backends/directfb-launcher/fmtv/gl_raster.c` + `fmtv/raster.c`; the old CPU
   software rasterizer has been removed). On the TV it loads `libEGL`/`libGLESv2`
   with `dlopen` and draws every changed frame in full straight into the EGL
   window back buffer using six tiny branchless zero-`discard` shaders, 9-slice
   anti-aliased rounded rectangles, `GL_BLEND` disabled on opaque quads, a 1 px
   clamp-padded RGBA image atlas, a batched R8 glyph atlas, and in-process
   `glProgramBinary` caching across suspends (unchanged frames skip the draw and
   swap; host emulator and tests render to a GLES3 pbuffer under
   `-DFMTV_HOST_PBUFFER`, never compiled into the TV binary). On the 55A7KAU
   across navigation (with and without `glFinish`), HDMI3 source switch, and
   Plex launch/exit: `glFinish()` wait averaged **8.51 ms** (down from ~75–80 ms
   on the earlier parity uber-shader), average changed frame time is **39.0 ms**
   async / **52.9 ms** finished (down from ~700 ms originally and ~65.7 ms on
   the optimized CPU path), warm Apps-grid focus moves run at **17.05 ms**
   median (**14.34 ms** min), and `glProgramBinary` drops reopen startup from
   ~90 ms to **3.1–3.4 ms** (see
   [finding 145](../models/55A7KAU/V0000.09.09O.P1015/findings/145-gpu-renderer-on-tv.md)
   and [FUTURE-WANTS.md](../../backends/directfb-launcher/FUTURE-WANTS.md)).
2. **Replacing the Node (`phoenix`) supervisor** with a tiny C++ root helper
   while keeping the UI binary unprivileged (UID 311).
3. **Testing on other SoCs / VIDAA versions** (MTK9618, MTK9655, HiSilicon) to
   see which DirectFB/Fusion groups and model-service contracts transfer.
4. **Physical-remote validation** inside native apps (YouTube, Netflix, Prime
   Video) and remote hot keys (Netflix, Source, Menu, Power).

## Licensing note

Original sources under `backends/directfb-launcher/` are **MIT** (matching this
repository's root [LICENSE](../../LICENSE)). The optional GCC 15+ cross-build
compatibility shim (`backends/directfb-launcher/runtime_compat/cxa_call_terminate.cpp`)
is adapted from GCC `libsupc++` and retains its original FSF
`GPL-3.0-or-later WITH GCC-exception-3.1` license alongside `COPYING3` and
`COPYING.RUNTIME`.
