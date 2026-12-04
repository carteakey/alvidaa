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

## Compressed on-disk assets (~47.4 MiB -> <8 MiB on `/var/local`) (2026-12-02; implemented 2026-12-03)

Implemented via `FRA2` zlib-compressed `.rgba` rasters (`fmtv/image/main.go --compress`,
bounded `uncompress()` in `fmtv/raster.c`, `alvidaa/assets.cjs`, and skipping host-only
`image-asset` in `install-standalone.py`). Decoding happens directly into `fmtv`'s bounded
LRU image cache on load without unpacking everything into `/dev/shm`.

- All `.rgba` assets combined (both 1080p gallery backdrops, all 16 studio hardware/door
  PNGs, and legacy SVGs) measure **2.47 MiB** on disk.
- Standard `install-standalone.py plan` footprint (excluding the optional 16.4 MiB CJK
  font) drops to **5.97 MiB** total on `/var/local`.

## Model-profile abstraction & second SoC/engine validation (MTK9618 / MTK9655) (2026-12-02; abstraction implemented offline 2026-12-03)

Implemented offline across `native_model_abi.hpp`, `models.json`, `supervisor/model_profile.hpp`,
`supervisor/process_guard.hpp`, `supervisor/app_profile.hpp`, `supervisor/supervisor_main.cpp`,
`tv-runner/alvidaa-directfb-boot.sh`, and `tv-runner/install-standalone.py`:

- **Dual IPC/RPC runtime ABI (`native_model_abi.hpp`):** Dynamically resolves either
  `libcsp-lmq-r2tcp.so` / `lomodelrpc` (`MTK9602` / `hisenseUI`) or `libcsp-kmq-r2tcp.so` /
  `kimodelrpc` (`MTK9655` / `SystemUI`, all 24 mangled symbols confirmed verbatim against
  live 100U7SAU `V02.09.50U.Q0311` ELF `.dynsym` dumps in Discussion #103), selectable
  via `ALVIDAA_IPC_QUEUE` / `ALVIDAA_MODEL_RPC` (`auto`, `lmq`/`kmq`,
  `lomodelrpc`/`kimodelrpc`). Also discovers supplementary graphics device GIDs
  dynamically from `/dev/fusion0`, `/dev/fb0`, and `/dev/mali0` instead of hardcoding
  `3010`/`3013`/`3016`.
- **Multi-model registry (`models.json`):** Stores per-profile `installDir`,
  `ipcQueue`, `modelRpc`, `procName`, `stockUiExes`, `lowerExes`, UIDs/GIDs,
  `secure_exec` SHA-256 pinning, browser firmware pins, hotkey config path, optional
  validated `ldLibraryPath` + `extraEnv` (with denylist rejecting `LD_*`/`ALVIDAA_*`),
  and app paths. Ships `mtk9602-hisenseui` (verified) plus provisional `mtk9655-systemui`
  (`/APPS/alvidaa/directfb`, `SystemUI`, `kmq`/`kimodelrpc`, 100U7SAU `LD_LIBRARY_PATH`
  + `UI_IGNORE_DFB_WAIT=true` + `KMQR2_UDPHOST=127.0.0.1:12321`) and `mtk9618-systemui`
  (`auto`/`auto`).
- **Supervisor & installer wiring:** `alvidaa-supervisor --profile` loads and validates
  a staged `model-profile.json` (or `models.json --profile-id`), propagates
  `ALVIDAA_IPC_QUEUE`/`ALVIDAA_MODEL_RPC`/`ALVIDAA_PROC_NAME`, `LD_LIBRARY_PATH`, and
  validated `extraEnv` to the UID-311 UI child, and `install-standalone.py --model-profile`
  defaults `--install-dir` from the profile, stages `model-profile.json`, renders the boot
  hook fragment for the chosen `installDir`, and enforces `/APPS` recursive-delete guards.
- **Remaining (hardware-only):** Live hardware execution on MTK9655 (100U7SAU) or
  MTK9618 (`SystemUI`) before promoting Lane 4 as the rooted default.

## Native TV settings parity (2026-12-03)

Expanded `native_settings_contracts.hpp`, `native_settings_capabilities.hpp`,
`native_settings_rpc.hpp`, `native_settings_adapter.hpp`,
`native_settings_controller.hpp`, and `native_replacement.cpp` so everyday TV settings
run natively without launching stock `hisenseUI`:

- **Single-step & reviewed scalars:** Picture (`PictureMode`, `Backlight`, `Brightness`,
  `Contrast`, `Sharpness`, `Colour`, `Tint`, `ColourTemperature`, `AspectRatio`,
  `AdaptiveContrast`, `NoiseReduction`, `DigitalNoiseReduction`, `ColourSpace`, `Gamma`,
  `HdmiFormat`, `HdmiDynamicRange`, `UltraSmoothMotion`, `ClearMotion`, `LocalDimming`,
  `LowBlueLight`, `Overscan`, `GameMode`, `InstantGameResponse`), Sound (`Volume`, `Mute`,
  `AudioOutput`, `SoundMode`, `Balance`, `HeadphoneVolume`, `LipSync`, `DigitalAudioOut`,
  `DigitalAudioDelay`, `DolbyAtmos`, `WallMountSound`, `SurroundSound`, `DialogClarity`,
  `BassBoost`, `TruVolume`, `HdmiEarc`), all four HDMI-CEC toggles, Accessibility
  (`Subtitles`, `SubtitleEnabled`, `SubtitleLanguage`, `AudioDescriptionMix`,
  `AudioDescriptionVolume`, `HighContrast`, `VoiceGuide`, `VoiceRate`, `VoicePitch`,
  `VoiceVolume`), System/time/language (`OsdLanguage`, `TimeFormat`, `DateFormat`,
  `TimeZone`, `TimeZoneSync`, `DaylightSaving`, `SleepTimer`, `AutoSleep`,
  `NoSignalAutoStandby`, `FastPowerOn`, `PowerOnMode`, `PowerIndicator`, `MenuTimeout`,
  `ScreenSaverTime`, `AudioOnly`), and Parental scalars (`ParentalAge`, `BlockUnrated`,
  `AgeRelated`).
- **Read-only summaries:** `NetworkStatus` (`Wi-Fi (<SSID>)` / `Ethernet` + link state),
  `NetworkAddress`, `ParentalLock` (read-only lock status while PIN unlock stays
  unqualified so the user cannot lock themselves out), and `About`
  (`production.type | chip.type | software.show.version`).
- **Multi-step workflows:** `InputLocks` (with cancel rollback), `NetworkScan` (with
  `vint32` encrypted/signal vector reads and active-scan cancel stop), `WiredDhcp`,
  `WiredStatic`, `WirelessMode`, `WifiConnect` (masked passphrase with RAII wipe),
  `Bluetooth` (`Enable`/`Disable`, bounded discovery + `search.stop`, `Select` with live
  6-digit `PairDialog` + `pairChoice`, and `Delete`), `ResetPicture` / `ResetSound`
  (confirmation-gated reset workflows with post-reset category cache invalidation), and
  Australian DVB-T `ManualTune` / `AutoTune` (wall-clock `SourceAdmission` barrier,
  live scan progress polling, and `stop` -> `AwaitScanStopped` -> `finish` + manual flag
  cleanup on completion, cancel, or timeout).
- **Runtime capability probing & multi-model filtering (`native_settings_capabilities.hpp`):**
  All model-dependent settings and enum choices are gated at runtime against live
  `kilby.sl2.*` key existence, hardware capability flags (`video.local.dimming.supported`,
  `video.overscan.supported`, `video.filmmaker.mode.supported`, `video.pc.mode.support.flag`,
  `video.imax.mode.support.flag`, `video.dolby.iq.mode.support.flag`,
  `video.dolby.dark.ui.hide.flag`, `video.gamma.supported`, `video.low.blue.light.flag`,
  `video.hdmi.range.isavailable`, `video.smooth.motion.supported` bitmask,
  `video.motion.clearness.supported`, `sound.dts.cert.ver`, `sound.dolby.cert.version`,
  `sound.headphone.supported`, `sound.wallmount.supported`, `cec.earc.support`,
  `app.setting.tts.support`, `system.current.dtv.standard`, `channel.search.tuner.support`,
  `vint32.network.networking.capability`, `vstr.bluetooth.support`), dynamic language/UTC
  offset/parental-age tables, and reported `[min, max]` bounds. `NativeSettingsAdapter`
  runs an eager capability sweep on ownership grant (`eagerCapabilityDiscovery=true`) and
  `Controller` dynamically hides unsupported settings while keeping focus clamped.
- **Intentionally gated / prohibited boundaries preserved:**
  - `SoftwareUpdate` and `FactoryReset` stay strictly `Kind::Prohibited`.
  - `PinConfirm` / `ChangePin` stay hidden (`supported() == false`) because stock `4074.js`
    reads `kilby.sl2.str.parental.lock.pin` locally and `pin.request.confirm` lacks an
    auth-verdict schema without violating the no-stored-PIN-read safety boundary.
  - `ChannelEdit` / `ChannelAttributeSet` stay hidden (`supported() == false`) pending
    recovery of the `lomodelrpc::AccessTableImpl::createIterator` ABI and live verification
    of mixed-type `StepType::StringThenIntegers` `Argument` marshaling.
- Verified via host unit tests (`test_native_settings*.py`, 97/97 launcher + 36/36
  tv-runner tests), ARMv7 cross-build (`check_cxx_abi.py`: compatible, `GLIBC <= 2.28`),
  and a read-only live RPC & capability verification of every contract on 55A7KAU
  (`V0000.09.09O.P1015`). Live mutating writes (Wi-Fi connect, Ethernet switching,
  Bluetooth pairing, picture/sound resets, DVB-T tuning), plus second-model hardware
  validation (e.g., MTK9618/MTK9655), remain to be verified in person.

## Temporary stock TV Settings escape hatch (2026-12-02; implemented 2026-12-03)

Retained as an optional fallback for remaining manufacturer-only or unqualified items
(Parental PIN unlock/change, Channel list/favourites editing, advanced calibration,
`hisenseUI`-hosted apps) while everyday settings, resets, and Australian DVB-T tuning
are handled natively above.

Implemented across `alvidaa/shell.cpp`, `native_replacement.cpp`, and
`supervisor/supervisor_main.cpp`:

- Appends **"Open stock TV Settings (temporary)"** as row 9 of `TV settings`
  (preserving native categories `0..8`), gated behind physical-gesture, owned
  Drawing, and settings-quiescence barriers (`Action::Settings`, `"stock-settings"`).
- `alvidaa-ui` emits `{"stage":"stock-settings-request"}` on FD 3 and exits cleanly;
  `alvidaa-supervisor` unmounts the `startgui.sh` override, restores stock `hisenseUI`
  without writing a `fallback.json` boot-loop marker, and disarms its watchdog while
  stock UI owns the TV.
- While stock `hisenseUI` is active, `alvidaa-supervisor` watches read-only (never
  `EVIOCGRAB`) for physical `KEY_HOME`/`KEY_HOMEPAGE` (after a 1.5s grace period),
  `--return-file`, or `SIGUSR1` to re-takeover Lane 4, or exits cleanly on stop-file/signal.
- Verified via offline unit and end-to-end lifecycle tests (`test_native_parity.py`,
  `test_supervisor_lifecycle.py`) and ARMv7 cross-build + ephemeral live TV boot smoke
  test; physical-remote navigation + Home-key return on-TV remains to be confirmed in person.

## Lane 3 (`native-alvidaa.js`) UI & preference parity (2026-12-02; UI parity implemented 2026-12-03)

`alvidaa/shell.cpp` forked from `native-alvidaa.js` commit `28e771c8`. Implemented:

- `alvidaa_clock_12h` and OLED burn-in-safe drifting idle clock.
- Curated gallery backdrops (`Nordic Fjord`, `Obsidian Waves`, `Minimal Dark`)
  plus in-UI `alvidaa_wallpaper` switcher with bottom-weighted vignette.
- 16 studio hardware & door PNGs (`tools/launcher-host/input-art/png/*`)
  rendered full-color on Dock and Shortcuts cards.
- Input management preferences: `alvidaa_hidden_inputs` (with keep-at-least-one
  guard), `alvidaa_input_order` (with `SettingsInputOrder` reorder subpage),
  and explicit default boot input (`alvidaa_boot_input`, with `BOOT` badge and
  3s cancellable boot auto-switch).
- Backported Lane 4's in-UI **App groups** (`alvidaa_groups`) CRUD editor
  (create/rename via OSK with 80-byte UTF-8 cap, add/remove members with
  32-group / 128-member caps and stale-entry cleanup, delete confirmation, and
  live dock/row projection) into Lane 3 (`tools/launcher-host/native-alvidaa.js`),
  covered by `tools/launcher-host/native-alvidaa.test.cjs`.

Remaining:

- Retire legacy on-TV Node (`phoenix`) supervisor scripts (`takeover.cjs`,
  `native_service.cjs`, etc.) once trial harnesses migrate to `alvidaa-supervisor`.
