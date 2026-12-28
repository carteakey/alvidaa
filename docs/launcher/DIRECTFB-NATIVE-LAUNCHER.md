# DirectFB native launcher (Lane 4 — Rooted Flagship `hisenseUI` / `SystemUI` replacement)

**Status:** **Primary Rooted Flagship (Lane 4)** under the
[Two-Lane Direction](LANES.md) alongside **Lane 1** (permanent no-root
external bridge), while **Lane 3** (`tools/launcher-host/`) stays in Maintenance /
Compatibility Fallback pending the remaining multi-SoC archiving gates. Live-verified
on **55A7KAU** (`V0000.09.09O.P1015`, MTK9602, AU — RAM trial, watchdog recovery,
cold boot, app launch/return, short and deep STR standby, uninstall, Group 2
remote hotkeys, native scalar/Bluetooth settings, and stock Settings escape hatch
+ Home return), **50A51HUV** (`09.01O.P0813`, MTK9602, NA/SA), and **100U7SAU**
(`V02.09.50U.Q0311`, MTK9655 `SystemUI` `trial`).

## Why a DirectFB backend?

Lanes 1–3 keep stock `hisenseUI` (or Cobalt) running as the UI host. This
prototype explores a **direct C/C++ DirectFB launcher** that runs as UID 311
with `hisenseUI` stopped, talking straight to the TV's existing DirectFB/Fusion
graphics layer and native model/APM services — no browser, no DOM, no Vue
runtime.

It implements the `alvidaa` Home layout (inputs dock, second view, 7-column
Apps grid, Home settings, scalar TV settings) in C++ (`backends/directfb-launcher/alvidaa/`)
using the same visual design as `tools/launcher-host/native-alvidaa.js`.
The Home header shows network type, the connected Bluetooth device count and
optionally the local three-day forecast. See [network and weather widgets](NETWORK-WEATHER-WIDGETS.md)
for direct internet weather, the settings toggle and controller navigation.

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

# 3. Emulator regression suite (20 tests):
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
| Remote hot keys, direct in-app hotkey switching & CEC volume toast | Verified on 55A7KAU (Source cycling, Settings toggle, YouTube launch/return, direct `YouTube → Prime Video` in-app hotkey switch via `app-switch`, uninstalled app toast, TV-speaker Volume/Mute, wake from unplugged HDMI; see [finding 148](../models/55A7KAU/V0000.09.09O.P1015/findings/148-group2-remote-hotkeys.md) and [finding 151](../models/55A7KAU/V0000.09.09O.P1015/findings/151-standalone-staging-requires-mktemp.md)) |
| Standalone C++ supervisor & reversible boot-time install | Verified on 55A7KAU (RAM trial, watchdog recovery, cold boot, app launch/return, short & deep STR standby, uninstall — see [finding 151](../models/55A7KAU/V0000.09.09O.P1015/findings/151-standalone-staging-requires-mktemp.md)) |
| Native TV settings parity, pro sub-menus, channel list, tuning profiles & stock Settings escape hatch | Verified on 55A7KAU (read-only RPC sweep, flicker-free scalar edits, Bluetooth discovery/confirm, Wi-Fi scan/cancel, `ResetPicture`, `ResetSound`, `Australian DVB-T` `ManualTune`, 7-band EQ, 20pt WB + Color Tuner, `InputRename` round-trip, live channel-table iterator read, and stock Settings handoff + Home return; non-AU tuning profiles and non-empty channel attribute edits host-tested; Ethernet switch / BT unpair skipped on this unit; Parental PIN stays strictly gated/refused) |
| Compressed on-disk assets (`FRA2`) & Lane 3 ↔ Lane 4 UX parity | Implemented & host-tested (`5.97 MiB` standard install; gallery backdrops, 16 studio PNGs, input hide/reorder/boot-input, favorites reorder, Apps ambient brand tinting, smooth scroll & focus animations, 12h clock, OLED idle clock, plus App Groups CRUD backported to Lane 3) |
| Multi-model profile registry (`models.json`) & dual `lmq`/`kmq` + `lomodelrpc`/`kimodelrpc` ABI | Verified on **55A7KAU** (`mtk9602-hisenseui`, `V0000.09.09O.P1015`), **50A51HUV** (`09.01O.P0813`, MTK9602 NA/SA — see [the 50A51HUV model guide](../models/50A51HUV/09.01O.P0813/README.md)), and **100U7SAU** (`V02.09.50U.Q0311`, `auto-systemui` / MTK9655 — live contributor sweep confirmed `trial` takeover, GPU, remote, catalog, Netflix/YouTube launch + Home return, STR/focus logging, and reboot restore; persistent boot hook and native sideloading under enforcing SELinux remain pending there, and MTK9618 / non-MTK SoCs are untested; see [the 100U7SAU Lane 4 finding](../models/100U7SAU/V02.09.50U.Q0311/findings/01-lane4-directfb-launcher.md)) |

Related research included in this PR:

- [Native app launch contracts](../models/55A7KAU/V0000.09.09O.P1015/findings/142-native-app-launch-research.md)
- [Native versions of web apps (feasibility)](../models/55A7KAU/V0000.09.09O.P1015/findings/143-native-versions-of-web-apps.md)
- [Roadmap & future wants](../../backends/directfb-launcher/FUTURE-WANTS.md)

## Running on a rooted VIDAA TV (supervised, reversible)

The cross-build and TV runner scripts live in `backends/directfb-launcher/tv-runner/`.
No local firmware dump or `models.json` entry is required: `build-fmtv.py` falls
back to an ARMv7 VIDAA ABI version-ceiling check (`GLIBCXX <= 3.4.22`,
`CXXABI <= 1.3.9`) whenever a local TV `libstdc++.so.6` dump is not present,
and `install-standalone.py` auto-probes the TV over SSH (stock `hisenseUI` vs
`SystemUI`, SELinux enforcing state, UIDs/GIDs, regional `/usr/local/etc/apm/application-config*.ini`,
`startgui.sh` library/env paths, and native `FS_IOC_GETFLAGS`/`FS_IOC_SETFLAGS`
folder protection fallback when `lsattr`/`chattr` are absent).

### Fast path: deploy or upgrade from a prebuilt ARMv7 bundle

If you downloaded `alvidaa-directfb-armv7.tar.gz` from the `directfb-bundle`
GitHub Actions workflow (or built one locally via `install-standalone.py package`),
no toolchain or build step is needed:

```sh
# Optional: run a bounded RAM trial first (auto-probes TV over SSH)
python3 backends/directfb-launcher/tv-runner/install-standalone.py trial \
  --bundle alvidaa-directfb-armv7.tar.gz --trial-seconds 60 --execute \
  --host <tv-ip> --port <ssh-port> --key server/keys/tv_root_ed25519 \
  --known-hosts ~/.ssh/known_hosts

# 1-command persistent install (auto-probes TV + auto-detects /APPS/installer.ipk boot hook)
python3 backends/directfb-launcher/tv-runner/install-standalone.py install \
  --bundle alvidaa-directfb-armv7.tar.gz --auto-hook --execute \
  --host <tv-ip> --port <ssh-port> --key server/keys/tv_root_ed25519 \
  --known-hosts ~/.ssh/known_hosts

# In-place upgrade later (preserves alvidaa-prefs.json, boot hook, backups, and enabled state)
python3 backends/directfb-launcher/tv-runner/install-standalone.py upgrade \
  --bundle alvidaa-directfb-armv7.tar.gz --execute \
  --host <tv-ip> --port <ssh-port> --key server/keys/tv_root_ed25519 \
  --known-hosts ~/.ssh/known_hosts
```

### SSH-free TVs using `vidaa-su` (`--transport su`)

On rooted TVs without Dropbear/OpenSSH (for example `55M650ME` or `65A6K`),
`install-standalone.py` supports `vidaa-su` directly via `--transport su`.
It prefers the command lane (`--su-cmd-port`, default `2324`) using
`vidaa-su --host <tv-ip> --cmd-port <port>` (`exec`/`execin`/`pull`/`push`/`status`)
and falls back to the shell lane (`--su-shell-port`, default `2323`) only when
the command lane fails strictly *before* transmitting the request (never
re-running a command after it has been sent). Set `--su-bin <path>` or
`VIDAA_SU_BIN` if `vidaa-su` is not on `PATH`:

```sh
# Check bundle readiness and live vidaa-su daemon status
python3 backends/directfb-launcher/tv-runner/install-standalone.py doctor \
  --bundle alvidaa-directfb-armv7.tar.gz --transport su \
  --host <tv-ip> --execute

# Run a bounded RAM trial over vidaa-su (no SSH key or known_hosts required)
python3 backends/directfb-launcher/tv-runner/install-standalone.py trial \
  --bundle alvidaa-directfb-armv7.tar.gz --transport su \
  --trial-seconds 60 --execute --host <tv-ip>
```

### Moving an older install to `/APPS/alvidaa`

Installs made before `/APPS/alvidaa/directfb` became the default live in
`/var/local/alvidaa/directfb`. While one is present and nothing is at the new
location, every command except `install` keeps using it and says so. Running
`install` moves it: the old install is uninstalled (stock UI and the original
boot hook restored), the new one is installed with the same boot hook, and
saved preferences and sideloaded apps are carried over. The move is refused,
with nothing changed, if it would leave less than 65 MiB free on the new
filesystem. An app that would leave
less than 65 MiB free on the new filesystem stays where it was and is listed
under `appsLeft`. Lane 4 then starts from
the new location on the next power cycle. If the install step fails, the TV is
left on stock and running `install` again picks up the saved preferences and
apps.

### Sideloading native ARMv7 apps (`app.json` & Homebrew unification)

Native ARMv7 binaries (or `#!` wrapper scripts) packaged with an `app.json`
manifest — unifying with the [VIDAA Homebrew Channel](../../tools/homebrew/README.md)
and `sdl2-vidaa` (Discussion #162) — install into the canonical
`/APPS/alvidaa/apps/<id>/` directory (shared across all tested SoCs;
`--install-dir` overrides derive `<parent-of-install-dir>/apps/<id>/` for
legacy `/var/local/alvidaa/directfb` installs) and launch directly from Lane 4
as `native_<id>` tiles. When selected, `alvidaa-ui` releases DirectFB/EGL
completely, the supervisor `execve`s the binary directly, captures stdout/stderr
to `<runtimeDir>/app-<id>.log`, and resumes Lane 4 when the process exits. Both
`install-standalone.py` (fast local dev sideloading) and
`tools/homebrew/homebrew.py` (catalog/remote download/SHA-256/receipts) share
the same [`tools/homebrew/native_app_pkg.py`](../../tools/homebrew/native_app_pkg.py)
implementation.

Minimal `app.json` (`schema: 1`):

```json
{
  "schema": 1,
  "id": "demo",
  "name": "Demo App",
  "exec": "bin/demo",
  "args": [],
  "libraryPaths": ["lib"],
  "env": {},
  "runAs": "ui",
  "homeKey": "sigterm",
  "icon": "icon.png"
}
```

- **`icon` (optional):** relative path inside the package to a PNG, JPEG, SVG,
  or pre-converted `FRA1`/`FRA2` `.rgba` file (≤ 4 MiB). During install,
  non-`FRA` icons are converted on the host (max 160×160, aspect-preserving)
  and staged as `icon.rgba`: standard 8-bit PNGs work with zero external
  dependencies (stdlib decoder, including on Windows), Pillow or `fmtv/image`
  handles other raster formats, and SVGs rasterize via `rsvg-convert`. The
  supervisor validates the `FRA1`/`FRA2` header, publishes it into
  `state/photo_<sha256>.rgba`, and sets `iconKey` on the `native_<id>` tile
  (falling back to a monogram tile when omitted, and cleaning up stale staged
  icons automatically on removal).
- **`runAs` and persistent writable `HOME` (`app-data`):** `"ui"` (default —
  drops to `uiUid`, e.g. `311`, with supplemental groups dynamically probed
  from `/dev/fusion0`, `/dev/fb0`, `/dev/mali0`, `/dev/iommu_mtkd`,
  `/dev/snd/*`, and `/dev/input/*`) or `"root"` (opt-in). Live-verified on
  55A7KAU under `runAs: "ui"` (UID `311`): DirectFB rendering, ALSA playback
  via `/vendor/lib/libasound.so.2` (`default` and `hw:0,*` at 48 kHz), and
  `/dev/input/event*` + `/dev/input/js*` permissions all work without needing
  `"root"`. `PWD` stays on the read-only root-owned app bundle
  (`/APPS/alvidaa/apps/<id>/`), while `HOME`, `XDG_CONFIG_HOME`,
  `XDG_DATA_HOME`, `XDG_CACHE_HOME`, and `ALVIDAA_APP_DATA` are pointed at a
  persistent `uiUid:uiGid` (`0700`) directory at `/APPS/alvidaa/app-data/<id>/`
  so configs and saves survive upgrades and reinstalls. Hidden dotfiles inside
  packages (e.g. `.config/gzdoom/`) are preserved during packaging while VCS
  and OS metadata (`.git`, `.DS_Store`, `__MACOSX`, `._*`) are skipped.
  *(Note for app authors: let `libdirectfb` open `/dev/fusion0` — a bare
  `open("/dev/fusion0")` + `close()` without `FUSION_ENTER` triggers an MTK
  `fusion_mtk` kernel Oops in `fusion_skirmish_return_all_from` and wedges
  DirectFB until reboot.)*
- **`homeKey`:** `"sigterm"` (default — only the remote `Home` key acts as a
  kill-switch, sending `SIGTERM` → `SIGKILL` after 2.5 s to the app's process
  group; `Back`/`Exit` and app hotkeys stay unhijacked; press `Home` twice on
  MTK9655 where `SystemUI` omits `KEYRELEASE` for `Home`) or `"ignore"`.
  *(Caveat: if a native app opens the IR `/dev/input/event*` device with
  `EVIOCGRAB`, the kernel routes events exclusively to the app and the
  supervisor's double-Home watcher will not see `KEY_HOMEPAGE`. Prefer reading
  without `EVIOCGRAB`, or provide an in-app exit shortcut plus clean `SIGTERM`
  handling when exclusive grab is required.)*
- **Error toasts on return:** if the app fails to spawn, exits non-zero, or
  dies to an unexpected signal (not `Home`-killed), `alvidaa-supervisor` passes
  a status token (`spawn-failed[:errno]`, `exit:<code>`, `signal:<sig>`) on
  `native-app-return` and `alvidaa-ui` shows an actionable toast pointing to
  `app-<id>.log`.
- **Rearrange favorites:** hold OK for about 650 ms on a pinned Home tile,
  choose Rearrange, then move it with Left/Right. Each move saves the favorite
  order, including across pages. OK or Back exits rearrangement. A short OK
  still opens that app on key release. The menu also offers Remove from
  favorites and Set as default boot app (or Clear default boot app when it
  is already selected). Removing a favorite leaves it available in Apps.
- **Input tile options:** hold OK on any input tile to rearrange visible
  inputs, hide the selected input or set/clear its default boot selection.
  Left/Right moves the selected input; OK or Back finishes. Hidden inputs
  can be shown again in Home settings → Inputs. At least one input stays
  visible. The default boot app takes priority over the default boot input.
- **Default boot app:** Home settings → Default boot app cycles through
  visible, launchable apps in alphabetical order with Left/Right or OK.
  Off restores the existing default-input and auto-switch behavior. The
  selected app opens after a three-second cancellable countdown when the
  launcher starts on a new kernel boot or receives a standby-wake notification
  while it owns Home. The startup attempt is recorded before the countdown,
  so a launcher restart during the same boot cannot repeat it. Returning from
  an app or pressing Home does not re-arm the countdown.
- **In-UI management:** when one or more sideloaded apps are installed,
  **Home settings → Sideloaded apps** lists them; selecting an app opens its
  management screen showing `id`, `runAs`, and `homeKey` metadata, **View last
  log** (scrollable read-only tail of `<runtimeDir>/app-<id>.log` published
  atomically by the supervisor), and **Remove `<name>`** (confirmed with a
  prompt; removes the package directory via the root supervisor, immediately
  refreshes the catalog, and cleans up staged tile icons). The same launch,
  log-viewer, and removal flow works offline in the host software TV emulator
  (`node backends/directfb-launcher/emulator/cli.cjs`).
- **Starter SDK & DirectFB slave tips (verified with Freedoom and
  `native-app-starter` on 55A7KAU under `runAs: "ui"`):** start from the
  clean-room C11 example in
  [`backends/directfb-launcher/examples/native-app-starter/`](../../backends/directfb-launcher/examples/native-app-starter/README.md)
  (with `build.py` cross-builder and pre-rendered `icon.png` packaging). It
  demonstrates `dlopen("libdirectfb-1.4.so.0")` (already on `LD_LIBRARY_PATH`
  via `/vendor/lib/directfb`), `DirectFBInit`, options `session=0`,
  `force-slave`, `no-init-layer`, and `no-sighandler`, `DirectFBCreate`, a
  1920×1080 `DSPF_ARGB` window on layer `1` (`GetDisplayLayer(1)`), remote
  keys, and optional ALSA chime playback via `dlopen("libasound.so.2")`.
  Clean-room headers live in `backends/directfb-launcher/dfb_abi/include/directfb.h`.
- **CLI:** install from a directory or `.tar.gz`, list, or remove (automatically
  handles `+i` immutability on the parent anchor when creating `apps/` or
  `app-data/` for the first time; `remove-app` preserves `/APPS/alvidaa/app-data/<id>`
  unless `--purge-data` is passed):

```sh
python3 backends/directfb-launcher/tv-runner/install-standalone.py install-app ./my-app \
  --host <tv-ip> --port <ssh-port> --key server/keys/tv_root_ed25519 \
  --known-hosts ~/.ssh/known_hosts --execute

python3 backends/directfb-launcher/tv-runner/install-standalone.py list-apps \
  --host <tv-ip> --port <ssh-port> --key server/keys/tv_root_ed25519 \
  --known-hosts ~/.ssh/known_hosts --execute

python3 backends/directfb-launcher/tv-runner/install-standalone.py remove-app demo \
  --host <tv-ip> --port <ssh-port> --key server/keys/tv_root_ed25519 \
  --known-hosts ~/.ssh/known_hosts --execute
```

### Building from source

```sh
# One-time: install host tools (Debian/Ubuntu/WSL: build-essential librsvg2-bin
# plus golang or python3-pil), then download the Bootlin ARMv7 toolchain
# (GCC 8.4, glibc 2.30) and build static zlib/FreeType + HarfBuzz + Boost 1.68:
python3 backends/directfb-launcher/tv-runner/setup-arm-runtime.py \
  --output firmware/arm-runtime

# Cross-build the ARMv7 binaries (writes to gitignored firmware/directfb-launcher/
# alvidaa-candidate and alvidaa-supervisor-candidate; uses bundled clean-room
# DirectFB ABI header in backends/directfb-launcher/dfb_abi):
python3 backends/directfb-launcher/tv-runner/build-fmtv.py \
  --native-ui \
  --arm-runtime firmware/arm-runtime

python3 backends/directfb-launcher/tv-runner/build-fmtv.py \
  --supervisor \
  --arm-runtime firmware/arm-runtime

# Prepare standalone assets (Node-free Python script; works on Linux and WSL1):
python3 backends/directfb-launcher/tv-runner/prepare-assets.py \
  --output firmware/directfb-launcher/assets

# Optional: package a portable SHA-256-verified ARMv7 release bundle:
python3 backends/directfb-launcher/tv-runner/install-standalone.py package \
  --output firmware/directfb-launcher/alvidaa-directfb-armv7.tar.gz

# Check readiness, then run a bounded physical-remote session (auto-probes TV over SSH;
# add --allow-reboot on SystemUI / SELinux-enforcing TVs whose stock UI cannot restart in place):
python3 backends/directfb-launcher/tv-runner/install-standalone.py doctor
python3 backends/directfb-launcher/tv-runner/install-standalone.py trial \
  --trial-seconds 120 --execute \
  --host <tv-ip> --port <ssh-port> --key server/keys/tv_root_ed25519 \
  --known-hosts ~/.ssh/known_hosts
```

On SELinux-enforcing models (e.g. MTK9655 / 100U7SAU `V02.09.50U.Q0311`), execution
from `/dev/shm` (`shm_device`) and `/var/local` (`hs_varlocal_file`) is denied;
binaries and the bind-mounted `startgui.sh` override must live under `/APPS`
(`hs_apps_file`). Live auto-probing checks `/sys/fs/selinux/enforce` and selects
`/APPS/alvidaa/directfb` + `/APPS/alvidaa/directfb/runtime` automatically (and
explicit `--model-profile <id>` overrides remain available for `models.json`
entries).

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

## Two-Lane Consolidation & Lane 3 archiving gates

Under the [Two-Lane Direction](LANES.md), **Lane 1** (unrooted external server)
and **Lane 4** (DirectFB C++/GLES3 + `app.json` sideloading, unifying with
[VIDAA Homebrew Channel](../../tools/homebrew/README.md) & `sdl2-vidaa` per
Discussion #162) are the two flagship launcher lanes. **Lane 2** (`bridge/`) is
retired as a launcher lane (maintained strictly as an optional on-TV daemon and
Homebrew host), and **Lane 3** (`tools/launcher-host/`) is in **Maintenance /
Compatibility Fallback** until the remaining hardware-only SoC archiving gates
below are closed:

1. **Done offline — Compressed on-disk assets (`FRA2`):** zlib-compressed
   `.rgba` rasters drop the standard `install-standalone.py plan` footprint
   from ~47.4 MiB to **5.97 MiB** on flash.
2. **Verified on MTK9602 (`55A7KAU` & `50A51HUV`) — Native TV settings (`55A7KAU`) & core launcher UX (`55A7KAU` + `50A51HUV`):**
   - **55A7KAU** (`V0000.09.09O.P1015`, AU): Everyday Picture/Sound/HDMI-CEC/Accessibility/System/Parental controls,
     5/7-band audio EQ, 2/10/20-point white balance + Color Tuner, custom
     `InputRename`, `ChannelEdit` table iterator, Wi-Fi/Ethernet, Bluetooth,
     picture/sound resets, and international broadcast tuning profiles
     (DVB-T/C/S, ATSC, ISDB-T) run natively with runtime capability probing
     (`native_settings_capabilities.hpp`), backed by *"Open stock TV Settings
     (temporary)"* with physical Home-key return (Parental PIN stays strictly
     gated/refused).
   - **50A51HUV** (`09.01O.P0813`, NA/SA): `auto-hisenseui` probe, RAM trials,
     staged dock rendering, physical HDMI switching (`HDMI 3`), app launch,
     incoming AirPlay pairing PIN display, and `Native Starter` catalog staging
     are live-verified (see [finding 14](../models/50A51HUV/09.01O.P0813/findings/14-lane4-directfb-launcher.md)); native TV settings, pro sub-menus,
     the stock Settings escape hatch, post-`a7ff394` AirPlay disconnect/settle
     paths, STR standby/resume, and interactive native app execution remain
     unverified on `50A51HUV`.
3. **Done offline — Lane 3 ↔ Lane 4 UX parity:** Gallery backdrops, 16 studio
   hardware/door PNGs, input hiding/reordering, explicit boot input, 12h clock,
   and OLED drifting idle clock are in `alvidaa/shell.cpp`, and Lane 4's in-UI
   App Groups CRUD editor (`alvidaa_groups`) is backported to `native-alvidaa.js`.
4. **Done offline — Model-profile registry & dual IPC/RPC ABI:**
   `backends/directfb-launcher/models.json`, `supervisor/model_profile.hpp`,
   `native_model_abi.hpp` (runtime `lmq`/`kmq` + `lomodelrpc`/`kimodelrpc`
   selection + dynamic graphics device group discovery), and
   `install-standalone.py --model-profile` remove 55A7KAU hardcoding.
5. **Remaining hardware-only SoC archiving & edge gates:**
   - **MTK9655 persistent boot hook (`100U7SAU` `V02.09.50U.Q0311`):**
     `trial` takeover, GPU, remote, catalogue, Netflix/YouTube launch + Home
     return, STR/focus logging, reboot restore, enforcing-SELinux
     `runAs: "ui"` native `app.json` sideloading (`doom` + `gzdoom`, verified by
     `@rtype-cpu` in Discussion #103), and evdev starter input (PR #167) are
     live-verified on `100U7SAU`; persistent boot hook installation remains the
     MTK9655 archiving gate.
   - **MTK9618 & non-MTK SoC assessment (Lane 3 archiving gate):** hardware
     assessment on **MTK9618** (`SystemUI`), **Novatek `NT72690`**, and
     **HiSilicon** sets (either Lane 4 hardware verification or formal
     classification where Lane 3 stays permanent fallback) is required before
     archiving `tools/launcher-host/`.
   - **Remaining hardware edges:** Ethernet switch / Bluetooth unpair (skipped
     on 55A7KAU), non-Australian broadcast tuning profiles, non-empty
     channel-attribute writes on a TV with tuned channels, and Parental PIN
     unlock/change (`PinConfirm` / `ChangePin`) (see [TODO.md](../../TODO.md)).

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
2. **Testing on other SoCs / VIDAA versions** (MTK9618, MTK9655, HiSilicon) to
   see which DirectFB/Fusion groups and model-service contracts transfer.
3. **Physical-remote validation** inside native apps (YouTube, Netflix, Prime
   Video) and remote hot keys (Netflix, Source, Menu, Power).

## Licensing note

Original sources under `backends/directfb-launcher/` are **MIT** (matching this
repository's root [LICENSE](../../LICENSE)). The optional GCC 15+ cross-build
compatibility shim (`backends/directfb-launcher/runtime_compat/cxa_call_terminate.cpp`)
is adapted from GCC `libsupc++` and retains its original FSF
`GPL-3.0-or-later WITH GCC-exception-3.1` license alongside `COPYING3` and
`COPYING.RUNTIME`.
