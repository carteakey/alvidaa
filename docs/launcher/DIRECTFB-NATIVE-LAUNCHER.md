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
| Native TV settings parity, runtime capability probing & stock Settings escape hatch | Implemented, ARMv7 cross-compiled, host-tested & read-only RPC-verified on 55A7KAU; live mutating writes & physical Home-key return pending |
| Compressed on-disk assets (`FRA2`) & Lane 3 ↔ Lane 4 UX parity | Implemented & host-tested (`5.97 MiB` standard install; gallery backdrops, 16 studio PNGs, input hide/reorder/boot-input, 12h clock, OLED idle clock, plus App Groups CRUD backported to Lane 3) |
| Multi-model profile registry (`models.json`) & dual `lmq`/`kmq` + `lomodelrpc`/`kimodelrpc` ABI | Implemented, ARMv7 cross-compiled & offline-tested (`mtk9602-hisenseui` verified; `mtk9655-systemui` run on 100U7SAU `V02.09.50U.Q0311` by a contributor with his field patch, which is now integrated as profile switches; the committed form is untested there, see [the 100U7SAU Lane 4 finding](../models/100U7SAU/V02.09.50U.Q0311/findings/01-lane4-directfb-launcher.md)) |

Related research included in this PR:

- [Native app launch contracts](../models/55A7KAU/V0000.09.09O.P1015/findings/142-native-app-launch-research.md)
- [Native versions of web apps (feasibility)](../models/55A7KAU/V0000.09.09O.P1015/findings/143-native-versions-of-web-apps.md)
- [Roadmap & future wants](../../backends/directfb-launcher/FUTURE-WANTS.md)

## Running on a rooted 55A7KAU (supervised, reversible)

The cross-build and TV runner scripts live in `backends/directfb-launcher/tv-runner/`:

```sh
# One-time: install host tools (Debian/Ubuntu/WSL: build-essential librsvg2-bin
# plus golang or python3-pil), then download the Bootlin ARMv7 toolchain
# (GCC 8.4, glibc 2.30) and build static zlib/FreeType + HarfBuzz + Boost 1.68:
python3 backends/directfb-launcher/tv-runner/setup-arm-runtime.py \
  --output firmware/55a7kau-09.09o/arm-runtime

# Cross-build the ARMv7 binaries (writes to gitignored firmware/directfb-launcher/;
# uses the bundled clean-room DirectFB ABI header in backends/directfb-launcher/dfb_abi):
python3 backends/directfb-launcher/tv-runner/build-fmtv.py \
  --native-ui \
  --arm-runtime firmware/55a7kau-09.09o/arm-runtime

python3 backends/directfb-launcher/tv-runner/build-fmtv.py \
  --supervisor \
  --arm-runtime firmware/55a7kau-09.09o/arm-runtime

# Prepare standalone assets (Node-free Python script; works on Linux and WSL1):
python3 backends/directfb-launcher/tv-runner/prepare-assets.py \
  --output firmware/directfb-launcher/assets

# Run an interactive physical-remote session (restores stock hisenseUI when stopped):
python3 backends/directfb-launcher/tv-runner/run-fmtv.py \
  --execute --interactive \
  --candidate firmware/directfb-launcher/alvidaa-candidate \
  --host <tv-ip> --port <ssh-port> --key server/keys/tv_root_ed25519
```

On SELinux-enforcing MTK9655 models (e.g. 100U7SAU `V02.09.50U.Q0311`), execution
from `/dev/shm` (`shm_device`) and `/var/local` (`hs_varlocal_file`) is denied;
binaries and the bind-mounted `startgui.sh` override must live under `/APPS`
(`hs_apps_file`). The `mtk9655-systemui` profile in `models.json` configures
both `installDir` (`/APPS/alvidaa/directfb`) and `runtimeDir`
(`/APPS/alvidaa/directfb/runtime`) automatically (overrideable via
`--runtime-dir` for ephemeral `/APPS` tests).

No vendor binaries, vendor headers, keys, or firmware dumps are included in the
repository (`dfb_abi/include/directfb.h` is a clean-room MIT C ABI declaration).
All safety/recovery rules apply: no writes to read-only partitions,
no factory resets, explicit stock `hisenseUI` restoration on exit. Where the
stock UI cannot be restarted in place (MTK9655 SystemUI), the profile opts in to
`restoreStrategy: "reboot"` for deliberate, marker-guarded restores only.
It is refused for `mtk9602-hisenseui`. UI/parent loss or a stop signal may be
standby; verified cleanup never turns that ambiguity into a reboot. A dark
screen or unverified rollback needs manual recovery. `trial`, `disable` and
`uninstall` on a reboot profile require `--allow-reboot`; uninstall defers the
power cycle until after verified hook restoration and file removal. See the
[teardown precautions](../../backends/directfb-launcher/README.md).

## Path to becoming the rooted default (graduation criteria)

Lanes 1 (unrooted external server) and 3 (multi-model rooted Native Home in
`tools/launcher-host/`) remain the recommended defaults today. Offline
engineering for Lane 4 graduation is complete; remaining blockers are
hardware-only validation:

1. **Done offline — Compressed on-disk assets (`FRA2`):** zlib-compressed
   `.rgba` rasters drop the standard `install-standalone.py plan` footprint
   from ~47.4 MiB to **5.97 MiB** on flash.
2. **Done offline — Native TV settings + stock Settings escape hatch:**
   Everyday Picture/Sound/HDMI-CEC/Accessibility/System/Parental controls,
   Wi-Fi/Ethernet, Bluetooth, picture/sound resets, and Australian DVB-T tuning
   run natively with runtime capability probing (`native_settings_capabilities.hpp`),
   backed by *"Open stock TV Settings (temporary)"* with physical Home-key return.
3. **Done offline — Lane 3 ↔ Lane 4 UX parity:** Gallery backdrops, 16 studio
   hardware/door PNGs, input hiding/reordering, explicit boot input, 12h clock,
   and OLED drifting idle clock are in `alvidaa/shell.cpp`, and Lane 4's in-UI
   App Groups CRUD editor (`alvidaa_groups`) is backported to `native-alvidaa.js`.
4. **Done offline — Model-profile registry & dual IPC/RPC ABI:**
   `backends/directfb-launcher/models.json`, `supervisor/model_profile.hpp`,
   `native_model_abi.hpp` (runtime `lmq`/`kmq` + `lomodelrpc`/`kimodelrpc`
   selection + dynamic graphics device group discovery), and
   `install-standalone.py --model-profile` remove 55A7KAU hardcoding.
5. **Remaining (hardware-only):**
   - **Live 55A7KAU verification:** Group 2 remote hotkeys/CEC toast, Group 3
     `alvidaa-supervisor` + reversible boot-time install (including forced
     fallback drill and cold boot), mutating native settings writes, and
     physical Home-key return from stock Settings (see [TODO.md](../../TODO.md)).
   - **Second SoC/engine validation (MTK9655 / MTK9618 `SystemUI`):** a
     contributor ran Lane 4 on 100U7SAU `V02.09.50U.Q0311` with a field patch
     (takeover, GPU, remote, catalogue, Netflix/YouTube launch and Home return).
     The integrated form, the reboot restore and the boot hook still need a run
     there; MTK9618 is untested.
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
