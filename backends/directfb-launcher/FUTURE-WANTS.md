# DirectFB launcher: future wants

Things the owner wants eventually. None is scheduled and none blocks the
current port. Add new entries at the bottom with the date.

## Replace the Node (`phoenix`) root helper with a small C++ one (2026-11-18; implemented offline 2026-12-02)

Implemented in `backends/directfb-launcher/supervisor/` (`sha256.hpp`,
`hex_json.hpp`, `app_profile.hpp`, `catalog.hpp`, `broker.hpp`,
`process_guard.hpp`, `supervisor_main.cpp`) and built via
`backends/directfb-launcher/tv-runner/build-fmtv.py --supervisor`:

- **Root C++ supervisor (`alvidaa-supervisor`, ~240 KiB ARMv7 PIE)** replaces
  the entire on-TV Node (`phoenix`) stack (`takeover.cjs`, `restore-stock.cjs`,
  `native_service.cjs`, `native_catalog.cjs`, `native_app_profile.cjs`,
  `native_app_message.cjs`, `native_plex_profile.cjs`, `fmtv-guard.sh`) with
  zero Node, OpenSSL, or vendor graphics library dependencies.
- **UID 311 UI binary (`alvidaa-ui`)** keeps its exact unprivileged security
  boundary and FD `3/4/6/7/8/9/10` pipe contract, so `/opt/webengine/configs/<id>_config.json`
  (UID 313) stays served by the root supervisor and host-side `*-trial.cjs`
  harnesses remain intact.
- Cross-compiled for ARMv7 (`check_cxx_abi.py`: compatible, `GLIBC <= 2.28`)
  and verified offline via `test_supervisor_broker.py` and
  `test_supervisor_lifecycle.py`. Live TV verification on 55A7KAU is queued in
  `TODO.md` (deferred per owner request). See
  `docs/models/55A7KAU/V0000.09.09O.P1015/findings/149-group3-cpp-supervisor-and-boot-install.md`.

## Permanent boot-time install (2026-11-18; implemented offline 2026-12-02)

Implemented in `backends/directfb-launcher/tv-runner/install-standalone.py`,
`alvidaa-directfb-boot.sh`, and `alvidaa-directfb-hook.sh`:

- Enforces `tools/launcher-host/never-touch.json` on every target TV path;
  stages only under `/var/local/alvidaa/directfb/`, supports reversible
  shell-hook or IPK `postinst` patching with SHA-256-verified byte-for-byte
  rollback on `uninstall`, and includes `disable`/`enable`/`status` commands.
- `alvidaa-supervisor` enforces a startup `first-frame` deadline, an
  independent forked fallback watchdog (recovering even on supervisor
  `SIGKILL`), and a `boot_id`-scoped `fallback.json` marker so a failure falls
  back cleanly to stock `hisenseUI` without boot-looping.
- Verified offline (`test_install_standalone.py`, `test_supervisor_lifecycle.py`).
  Live TV staging, fallback drill, and cold-boot verification are queued in
  `TODO.md` (deferred per owner request).

## Hardware-accelerated rendering (2026-11-18; implemented 2026-12-02)

Implemented in `fmtv/gl_raster.c` + `fmtv/raster.c`, and the old CPU software
rasterizer has been removed completely. The launcher loads `libEGL`/`libGLESv2`
via `dlopen` and renders straight onto the DirectFB window's EGL surface using
six tiny branchless zero-`discard` GLES3 shaders, 9-slice anti-aliased rounded
rectangles, `GL_BLEND` disabled on opaque quads, a 1 px clamp-padded RGBA image
atlas, a batched R8 glyph atlas, and in-process `glProgramBinary` caching across
suspends. Host emulator and tests render to a GLES3 pbuffer under
`-DFMTV_HOST_PBUFFER`. On the 55A7KAU TV, `glFinish()` wait averages 8.51 ms,
warm Apps-grid focus moves average 17.05 ms median (down from ~700 ms originally
and ~65.7 ms on the optimized CPU path), and reopen startup after suspend is
3.1–3.4 ms. See
`docs/models/55A7KAU/V0000.09.09O.P1015/findings/145-gpu-renderer-on-tv.md`.

## Evaluate a QML (Qt Quick) front end (2026-11-18)

Define the UI in QML instead of the hand-written layout, focus and drawing
code (`alvidaa/shell.cpp`, `alvidaa/presentation.cpp`, `fmtv/raster.c`). Qt
Quick renders through OpenGL ES on the Mali GPU, so this is also the most
direct route to the hardware-rendering want above, with animation, scrolling
and text layout included. The C++ underneath (model service, settings adapter,
source and app launch) stays and is exposed to QML as backend objects.

History: Qt 6.12 was cross-built for this TV and KDE Plasma Bigscreen ran on
it through KWin with a custom DirectFB backend (earlier KWin research). That whole
desktop stack was too heavy (about 62 GiB build tree, runtime images mounted
from TV storage) and was archived outside the repo on 2026-11-13.
A plain single-window QML app was never evaluated.

Known costs, none measured on this TV yet:

- Roughly 30-50 MB of Qt libraries and tens of MB more RAM (estimate from
  Qt's usual footprint), against today's 2.5 MB binary.
- A private `libstdc++` shipped alongside: the TV's is too old for Qt 6
  (same mismatch as finding 130).
- The runtime wants to live on TV flash, not be uploaded to RAM per session,
  which ties this to the boot-time install want.
- A Qt platform plugin for this TV's DirectFB window and EGL, under the same
  constraints the current binary obeys, plus remote-key mapping. The KWin
  work solved this inside KWin; how much is reusable is unknown.
- A rewrite of the shell and of the trial harness's injected-input hooks.

First step is a two- to three-day spike: one QML screen with the dock and
apps grid, running on the TV, with startup time, memory and frame time
measured. Decide after that. Do it after the current UI bugs are closed; the
logic underneath is the same either way.

## Compressed on-disk assets (~47.4 MiB -> <8 MiB on `/var/local`) (2026-12-02)

`install-standalone.py plan` currently stages ~47.4 MiB on `/var/local`,
dominated by pre-expanded raw `.rgba` wallpaper (`1920x1080x4` ~= 8.3 MiB) and
icon rasters. On 337 MiB `/var/local` partitions (where YouTube's cache alone
takes ~21 MiB), keeping a 32 MiB free-space reserve gets tight quickly.

Target: store static backdrops and device/door art as compressed PNG/JPEG on
flash and decode on load (or into `/dev/shm` tmpfs) so persistent flash usage
drops under ~8 MiB.

## Model-profile abstraction & second SoC/engine validation (MTK9618 / MTK9655) (2026-12-02)

`backends/directfb-launcher/` currently pins 55A7KAU (`V0000.09.09O.P1015`,
MTK9602 / `hisenseUI`) constants directly in C++ (`secure_exec` SHA-256, stock
JS SHA-256s, UIDs `311`/`313`, GIDs `3010`/`3013`/`3016`, `/opt/hisenseUI/*`,
`application-config-eu-au.ini` hotkeys). Most rooted units in
`docs/research/inventory.json` run MTK9618 or MTK9655 with `SystemUI`
(`/APPS/pkgs/tv.vidaa.app.operationui/...`, UID/GID `305:909`, mixed armhf and
aarch64 userlands).

Target: factor build/model constants into a `models.json`-style profile and
validate whether DirectFB/Fusion/Mali contracts transfer to MTK9618 or MTK9655
before promoting Lane 4 as the default rooted launcher.

## Temporary stock TV Settings escape hatch (2026-12-02)

Because `hisenseUI` is stopped, Network/Wi-Fi, Bluetooth, Channel tuning,
Parental/PIN, System/Language, Dolby Atmos, and `hisenseUI`-hosted apps are
unavailable or read-only natively. Adding a supervisor-mediated *"Open stock TV
Settings (temporary)"* action (restore `hisenseUI` on demand, return to Lane 4
when done or on next Home/stop) makes daily driving practical without SSH.

## Lane 3 (`native-alvidaa.js`) UI & preference parity (2026-12-02)

`alvidaa/shell.cpp` forked from `native-alvidaa.js` commit `28e771c8`.
`alvidaa_clock_12h` and OLED burn-in-safe drifting idle clock have landed;
remaining items to bring Lane 4 to full feature parity with Lane 3:

- Curated gallery backdrops (`Nordic Fjord`, `Obsidian Waves`, `Minimal Dark`)
  plus in-UI `alvidaa_wallpaper` switcher.
- 16 studio hardware & door PNGs (`tools/launcher-host/input-art/png/*`)
  replacing the older 8 monochrome SVGs.
- Input management preferences: `alvidaa_hidden_inputs`, `alvidaa_input_order`,
  and explicit default boot input (`alvidaa_boot_input`).
- Retire legacy on-TV Node (`phoenix`) supervisor scripts (`takeover.cjs`,
  `native_service.cjs`, etc.) once Group 3 (`alvidaa-supervisor`) is
  hardware-verified on 55A7KAU and trials migrate over.
