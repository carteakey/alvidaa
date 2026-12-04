# Custom DirectFB launcher

A small native C launcher for the Hisense 55A7KAU / P1015 profile. It uses the
TV's existing DirectFB/Fusion services, a 1920×1080 ARGB window on layer 1,
and bitmap labels. It needs no desktop environment, browser renderer or font
service of its own. It is not replacement firmware or a media decoder.

**Status (candidate023):** runs as a supervised host-started replacement session
(`run-fmtv.py`) with stock `hisenseUI` stopped and restored on the same boot.
Verified on the 55A7KAU: Dock/Apps grid navigation, scalar settings (Volume
write/persist/restore), HDMI1/2/3 switching with physical Home return, web-app
launch and return (Plex, 9Now, and a 4-step input/app journey), and native-app
launch and return (YouTube, Netflix, Prime Video via injected trials). Physical
remote/panel verification inside native apps, hot keys, and boot-time install
remain open. Nothing is installed on the TV.
See the [port ledger](../../docs/models/55A7KAU/V0000.09.09O.P1015/findings/141-directfb-port-ledger.md),
[native-apps TV results](../../docs/models/55A7KAU/V0000.09.09O.P1015/findings/144-native-apps-on-tv.md),
[web-app native feasibility](../../docs/models/55A7KAU/V0000.09.09O.P1015/findings/143-native-versions-of-web-apps.md),
and [future wants](FUTURE-WANTS.md).

The intended flow is **DirectFB launcher → selected app → DirectFB launcher**.
It must not open the vendor Home screen as an intermediate step or use that
screen's appearance as a return signal.

**Architecture:** this app replaces `hisenseUI` instead of coexisting with it
as another Home UI. Input, settings, source switching, and app control work
while stock `hisenseUI` is stopped (see [the overview](../../docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md)).

**License:** original sources in this directory are **MIT** (matching the
repository root [LICENSE](../../LICENSE)). Third-party notices are preserved
verbatim: [alvidaa/vendor/picojson.h](alvidaa/vendor/picojson.h) (BSD-2-Clause),
[alvidaa/reference/LICENSE](alvidaa/reference/LICENSE) and [fmtv/LICENSE](fmtv/LICENSE)
(MIT), and [runtime_compat/cxa_call_terminate.cpp](runtime_compat/cxa_call_terminate.cpp)
(adapted from GCC 15.3 `libsupc++`, `GPL-3.0-or-later WITH GCC-exception-3.1`;
see [runtime_compat/COPYING3](runtime_compat/COPYING3) and
[runtime_compat/COPYING.RUNTIME](runtime_compat/COPYING.RUNTIME)).
Vendor libraries retain their own licences and are not redistributed here.

## Local software TV (runnable example)

No TV connection, root access, or vendor headers are required:

```sh
# Run the C++ DirectFB alvidaa UI in a browser-viewed software DirectFB host:
node backends/directfb-launcher/emulator/cli.cjs --alvidaa

# Or run the headless launcher -> Plex stand-in -> launcher demo:
node backends/directfb-launcher/emulator/demo.cjs
```

Open **http://127.0.0.1:8778**. The [offline emulator](emulator/README.md) runs
the real C/C++ renderer and shared `native_session.hpp` controller against a
software DirectFB adapter with simulated native services and an explicitly
labelled Plex stand-in. It does not prove ARM/firmware compatibility or real
playback.

## Running on a rooted 55A7KAU (supervised, non-persistent)

The cross-build and supervised TV trial scripts live in `tv-runner/`:

- `tv-runner/build-fmtv.py --native-ui --arm-runtime <dir>`:
  cross-builds the ARMv7 binary using the bundled clean-room `dfb_abi` DirectFB
  C ABI header (override with `--vendor-headers <dir>` if needed) and runs the
  `runtime_compat/check_cxx_abi.py` ABI gate (pass `--tv-libstdcxx <path>` on
  non-55A7KAU models). Outputs land under gitignored `firmware/directfb-launcher/`.
- `tv-runner/prepare-assets.py --output <dir>`:
  Node-free Python asset builder (requires `rsvg-convert` plus `go` or
  `python3-pil`; works on Linux and WSL1 hosts where Linux `node` cannot run).
- `tv-runner/run-fmtv.py --execute --interactive --candidate <dir> --host <tv-ip> --port <ssh-port>`:
  stages the binary into TV tmpfs, temporarily stops stock `hisenseUI`, runs
  the DirectFB launcher, and restores stock `hisenseUI` on the same boot when
  stopped. Nothing is installed permanently on the TV.

## Implementation

- `alvidaa/`: C++ `alvidaa` UI (`shell.cpp`, `presentation.cpp`, `c_api.cpp`),
  build-time asset converter (`assets.cjs`), and catalog importer (`catalog.cjs`).
- `native_replacement.cpp`: UID-311 registration/lifecycle entry. Keeps only
  the groups of the root-owned graphics nodes it finds (`/dev/fusion0`,
  `/dev/fb0`, `/dev/mali0`; only `mtk9655-systemui` also accepts the validated
  `iommu_mtkd` GID 3037 and single-link `fusion.0` GID 3010)
  with zero effective capabilities, and connects `alvidaa/` to the TV's model, settings, source,
  and app services.
- `fmtv/raster.c`, `fmtv/gl_raster.c`, `fmtv/present.c`, `fmtv/upload.cjs`,
  `fmtv/image/main.go`: FreeType/HarfBuzz text shaping and FMTV2 scene front-end,
  runtime-`dlopen` GLES3 direct-to-window GPU renderer (host pbuffer under
  `-DFMTV_HOST_PBUFFER`), DirectFB surface presenter, bounded bundle uploader,
  and Go RGBA image decoder.
- `native_app_interface.hpp`, `native_model_service.hpp`, `native_settings_*.hpp`,
  `native_source_*.hpp`, `native_browser_profile.hpp`: recovered P1015 ABI,
  model-service transport, settings controller/RPC, source switcher, and
  browser/native app launch payloads.
- `native_session.hpp`, `native_session_protocol.hpp`: shared C++ handoff
  controller and bounded service protocol, used by both the host emulator and
  the ARM native entry.
- `native_service.cjs`, `native_app_message.cjs`, `native_app_profile.cjs`,
  `native_plex_profile.cjs`, `native_catalog.cjs`, `native_artwork.cjs`:
  default-deny broker for browser apps, native apps (YouTube, Netflix, Prime
  Video), catalog/artwork publishing, and observed Exit/Home key handling.
- `model.c`, `draw.c`, `window.c`, `process_gate.c`: shared DirectFB window
  loop, seccomp fork/exec gate, and the minimal 6-tile fallback used by
  `emulator/demo.cjs` and `--legacy`.
- `emulator/`: host-only software DirectFB shim (`display.c`, `session.cpp`,
  `cli.cjs`, `demo.cjs`) using GLES3 pbuffer rendering (`-DFMTV_HOST_PBUFFER`)
  for running and testing the launcher with no TV.
- `tv-runner/`: parameterized ARMv7 cross-build (`build-fmtv.py`) and
  supervised reversible TV runner (`run-fmtv.py`, `takeover.cjs`,
  `restore-stock.cjs`, trial scripts).
- `runtime_compat/`: optional GCC 15+ `libsupc++` termination shim and
  pre-deployment ELF C++ ABI gate (`check_cxx_abi.py`).

## Safety and resource policy

No persistent boot/autostart changes, image mounts, or layer reconfiguration are
part of this implementation. `tv-runner/run-fmtv.py` stages into TV tmpfs,
temporarily stops stock `hisenseUI`, and explicitly restores stock `hisenseUI`
on the same boot via `secure_exec` when stopped. Persistent reserves are
65 MiB on `/APPS` and 32 MiB on `/var/local`. **No reboot-based test resets**,
including watchdog fallbacks, on any profile that can restart stock in place
(`mtk9602-hisenseui`). The one exception is opt-in per profile:
`mtk9655-systemui` explicitly selects `restoreStrategy: "reboot"` because
stock SystemUI cannot restart in place. Only an intentional stop-file, stock
Settings handoff or explicit restore can request a reboot, after verified
unmount, the original script hash (when a takeover occurred), unchanged lower
services and a persistent marker. A concurrent restore or same-boot request
cannot issue a second reboot. An unreadable/corrupt marker blocks takeover;
a prior failure marker keeps the next boot on stock. Inspect the state before
using `enable --clear-fallback`. MTK9602 always restores in place.

A UI exit, timeout, supervisor/watchdog loss or stop signal cannot distinguish
standby from a crash. These do **not** trigger an automatic reboot. If stock
stays dark, disable autostart and power-cycle manually. An untrusted rollback
path, unknown mount owner or hash mismatch also requires manual recovery;
do not force an unmount or execute the unverified script. Do not enable the
MTK9655 boot hook before owner-supervised standby/power-off testing.

On reboot profiles `trial`, `disable` and `uninstall` require `--allow-reboot`.
Uninstall inhibits reboot first, disables boot, verifies/restores the original
hook, and requests deferred restore. It deletes files only after rollback is
verified; `manualPowerCycleRequired: true` means removal finished and the
owner must power-cycle to bring back stock. On refusal keep the disabled files
and backup, reconcile the reported identity and retry. For an older install
without a hook-target receipt, repeat the original `--hook-script` or `--ipk-path`.
Vendor libraries,
headers, and private build products are never committed.

Side-loaded web tiles (rows with a non-numeric `Id` in `/APPS/websdk/Appinfo.json`)
are listed and launched as `tile_<Id>` only when the profile's `sideLoadedTiles`
is `local` (`file:///` pages and http(s) to loopback, RFC 1918 or link-local IPv4
literals). There is no open-web mode. Only MTK9655 accepts the additional
311:713 Appinfo.json owner; MTK9602 still requires 314:713.
The default is `off`. At most 32 tiles; bad, duplicate or out-of-policy rows are
refused and counted in the `native-catalog` log row.

## Offline verification

From the repository root:

```sh
node --test backends/directfb-launcher/emulator/emulator.test.cjs \
  backends/directfb-launcher/native_*.test.cjs \
  backends/directfb-launcher/fmtv_upload.test.cjs \
  backends/directfb-launcher/tv-runner/*.test.cjs
python3 -m unittest -v backends/directfb-launcher/test_fmtv_gl_raster.py
python3 -m unittest discover -s backends/directfb-launcher -p 'test_native_*.py'
python3 -m unittest discover -s backends/directfb-launcher/tv-runner -p 'test_*.py'
python3 backends/directfb-launcher/runtime_compat/test_runtime_compat.py
```

## Teardown and remaining verification

Owner cancellation requests supervised cleanup; wait for the final receipt.
A recovery-blocked result is not permission to delete its lock. Reconciliation
requires fresh evidence and a durable record; it cannot retroactively make a
failed trial successful. Inactive RAM stages disappear on normal TV restart.

See the [port ledger](../../docs/models/55A7KAU/V0000.09.09O.P1015/findings/141-directfb-port-ledger.md)
and [native-apps results](../../docs/models/55A7KAU/V0000.09.09O.P1015/findings/144-native-apps-on-tv.md)
for the current verified scope and open risks.
