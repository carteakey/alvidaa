# Moonlight feasibility on Hisense 55A60QUV

## Latest update — Blacknut and DirectFB probe (20 November 2026)

The user's Blacknut reference was checked against the TV's local launcher catalog and the public Blacknut GitHub organization:

- The TV's `/APPS/hisenseUI_applications/UI/launcher/gameAppsData` lists Blacknut as game tile `2205`, with an empty `packageName`, `packaged: 0`, `openMode: "99"`, and URL `https://app.blacknut.com?device=tv`. This is a VIDAA catalog web app, not a locally installed native package.
- Blacknut's own [VIDAA installation page](https://www.blacknut.com/en/download/vidaaos) describes account setup, installing the app from the TV, logging in, connecting a Bluetooth controller, and choosing a game. Its public [service page](https://www.blacknut.com/en/support/blacknut-cloud-gaming) describes Blacknut as online game streaming and says the service can also run directly in Chrome/Safari. These are service-level descriptions, not proof of which codec, transport, browser API, or decode path this VIDAA app uses.
- No Blacknut package name or app directory was found in `/APPS/pkgs`, `/APPS/pkgs/opkgmeta/status`, or the searched `/APPS`, `/basic/webui`, `/vendor`, and `/mtd_apexe` paths. This does not rule out dynamically served web assets or downloaded runtime cache.
- Opening the public launcher URL returns a JavaScript application shell. The exact browser-side streaming, decoder, and VIDAA input integration have not yet been inspected on the TV. To trace the live path, launch Blacknut from the TV catalog, then capture the active process, browser URL, loaded media capability and network metadata while respecting account/session data.
- The public [Blacknut GitHub organization repositories](https://github.com/orgs/blacknut/repositories) list 31 public repositories, but none is the TV client or a Moonlight-like game-streaming client. The historical [`webrtc-builds`](https://github.com/blacknut/webrtc-builds) repo is automated WebRTC library build scripts, not a client implementation. It may offer background on an old build dependency, but does not reveal Blacknut's current TV playback path.

Latest read-only DirectFB probe results:

- A standalone DirectFB 1.4.2 probe with the browser's UID/groups/capabilities and DirectFB arguments passed `DirectFBInit`, `DirectFBCreate`, and `DeviceInformation`.
- `CreateInputEventBuffer(DICAPS_ALL)` crashed in the SDL DirectFB backend. Disabling SDL's Linux-input path alone still crashed because that branch creates an axes-only event buffer. A temporary diagnostic-only local SDL change that skipped DirectFB input setup eliminated this crash; SDL then returned “The video driver did not add any displays.” The local diagnostic change was confined to scratch build files and was not installed on the TV.
- A minimal DirectFB probe with valid enumeration callback data returned zero screens. Global display-layer enumeration found none, and `GetDisplayLayer(DLID_PRIMARY)` returned invalid argument. No window, surface, or frame was created.
- Interpretation: the vendor browser/compositor's DirectFB context is not reproduced by a plain process using the browser identity and environment alone. SDL's generic DirectFB path cannot discover a display in this process context. The earlier probe's `/dev/fb0`/`fb1` attempts still do not prove that generic `fbdev` was selected.
- Temporary probes were removed from `/APPS`; no app/package metadata was changed. Existing Doom operation status files were left alone. No Moonlight package was installed.

**Next step:** open Blacknut on the TV so its live browser/renderer and stream path can be inspected. Then resume Moonlight feasibility at the VIDAA app/browser integration boundary; do not retry the crashing SDL event-buffer path or install a Moonlight package before reproducing the vendor display/session setup.

### Browser-first Moonlight option (20 November 2026)

The user asked whether the notebook can host Moonlight for the TV to view through its browser. This is feasible to investigate as a first stage without installing a native package on VIDAA:

- The official Moonlight FAQ says the official project does not provide a pure web client, because browsers do not expose the raw TCP/UDP sockets used by the GameStream protocol.
- The community project [Moonlight Web](https://github.com/MrCreativ3001/moonlight-web-stream) provides an unofficial bridge: Sunshine remains on the gaming host; its web server forwards Sunshine traffic to a browser using WebRTC. The README supports running Sunshine and this web server on one host, then opening the web app in another browser on the LAN.
- This matches a browser-first prototype: notebook runs Sunshine plus Moonlight Web; VIDAA browser opens the notebook's web UI. It avoids the unresolved native DirectFB surface and package registration path on the TV. The notebook currently identifies as BigLinux/Manjaro x86_64 with Intel UHD Graphics 620. Sunshine documents Intel VAAPI-compatible hardware encoding for Linux, but the local driver/encoder support has not been checked. Sunshine is not currently installed.
- Moonlight Web documents that Gamepad API, Keyboard Lock and its WebSocket/WebCodecs fallback require a secure browser context. Therefore HTTPS/trusted certificate and VIDAA browser compatibility are key checks; video may work before controller input does. WebRTC, H.264/WebCodecs decode and Bluetooth gamepad input on this exact VIDAA browser are untested.
- This is a third-party project, not the official Moonlight web client. It is a reasonable low-risk first experiment but not a confirmed working solution yet. Do not expose its web interface beyond the home LAN.

**Next step:** prepare the host side on the notebook, then serve the browser client on the local network and open it on the TV for a short compatibility test. Keep Moonlight distinct from the finished Doom setup.

## Current finding — 20 November 2026

VIDAA's browser and compositor use DirectFB 1.4 with the TV's Mali GLES stack, but the standalone probes so far cannot enumerate a screen or display layer. This confirms the vendor display stack, not a usable standalone Moonlight path. `/dev/dri` is absent and direct framebuffer mapping failed. It remains unproven whether an independently packaged app can submit a surface through the VIDAA-managed display context.

Read-only inspection through the existing SSH connection found:

- The running VIDAA browser is launched with `--dfb:cursor` and `--hw-gles`.
- Its process maps DirectFB 1.4, the MStar GLES2/MI drivers, and `/vendor/lib/libmali.so`; `/dev/mali0` and DirectFB fusion shared memory are active. The TV also runs `DFBGPUCompose`.
- After the user opened Browser on 20 November, a fresh process inspection confirmed both `browser` and `DFBGPUCompose` active. Browser runs as UID/GID 313 with its VIDAA supplementary groups and capabilities; it opens `/dev/fusion0`, `/dev/mali0`, `/dev/fb0` and `/dev/fb1`. `DFBGPUCompose` runs as UID/GID 3038 (`dfb`) and opens the same four device nodes. Both map the vendor `devmem` system plugin, MStar GLES/MI drivers, DirectFB 1.4, Fusion and Mali.
- Browser environment includes `DFBHOME=/mtd_apexe/board/etc/mp` and `DFBLIBS=/mtd_apexe/board/lib/dfb/directfb-1.7-5`, but those paths do not exist even under the browser's `/proc/<pid>/root`. Its effective mapped libraries/plugins instead come from `/basic/lib/directfb/directfb-1.4-0`. The TV's `/config/directfbrc` exists and selects `system=devmem`; browser has `--dfb:cursor` and `--hw-gles` arguments, with no `DFBARGS` variable. The unexplained path mismatch means the environment names alone do not tell us which source the vendor application actually uses.
- The browser and Dropbear processes both report SELinux label `user_u:object_r:hs_system`. Their Unix identities differ: browser UID 313 has many supplementary groups, while Dropbear runs as UID 0 with no supplementary groups. Device access by an app launched through VIDAA still needs to be verified.
- DirectFB runtime libraries and MStar plugins exist under `/basic/lib/directfb`. No SDL2 runtime library or DirectFB development headers were found in the searched system paths.
- `/dev/fb0` and `/dev/fb1` remain unmappable from the diagnostic context; `/dev/dri` is absent.

SDL2's DirectFB backend can be built against the vendor runtime, but currently fails before finding a display in a standalone process; it is not yet a usable porting route. Moonlight Embedded's SDL path decodes through FFmpeg in software. Even if the VIDAA display context is solved, high resolution performance is unknown; hardware decode would still need a MediaTek V4L2 integration.

An upstream Moonlight Embedded pull request proposed V4L2 Request decoding with DRM PRIME output. It was closed without merging and requires KMS/DRM and libdrm; this TV has no `/dev/dri`, so that change does not supply the missing display path here.

**Next milestone:** determine how VIDAA's `DFBGPUCompose` and native apps share the vendor DirectFB session, and whether there is a supported way for a custom app to submit a surface to it. Do not install Moonlight until this display path is established.

### VIDAA installer review and safe probe build — 20 November 2026

Read-only SSH inspection of the active `AppUpgrade.js` and `PackageInstall.js` confirmed:

- The normal AppUpgrade route checks the IPK signature before calling the installer.
- `AppUpgrade.debugInstall()` takes a different path: it records package state and calls `opkgInstall(..., '--force-downgrade')` without calling the signature or integrity check. The public `debugInstall` API also requires a USB event. Do not use this as a neutral install test.
- `PackageInstall._opkgInstall()` sends Superwatch command `82`, then updates opkg/package metadata and uses shared `/tmp/ipk_install_*` status/result files. The corresponding removal path uses command `83` and `/tmp/ipk_uninstall_*` files.
- Current `/APPS/pkgs/appinfo.json` contains only the stock browser and YouTube entries; the installed Doom package has `AppId 900` in opkg metadata but no native app entry. A temporary app-manager probe therefore needs a separate, carefully reversible app registration as well as its IPK.
- The read-only state check found old, non-empty `/tmp/ipk_install_status` and `/tmp/ipk_uninstall_status` files dated 19 November 2026, with completed-step markers for `tv.vidaa.app.alvidaa.doom`. They were left untouched. An app-manager install would reuse the same generic temporary paths, so do not start one until their ownership and role in the prior completed operation have been reconciled.

SDL2 2.33.0 has been cross-built for ARM hard-float with its DirectFB backend. A review of SDL's DirectFB window code found that `SDL_WINDOW_HIDDEN` was not applied until after the backend created an opaque window. The local SDL source was patched to set opacity to zero immediately after window creation when the hidden flag is present, before renderer/texture initialization; the patched backend compiled successfully.

The first TV run exposed a header mismatch (compiled against DirectFB 1.4.17 while the TV has 1.4.2), so it stopped at initialization and the temporary binary was removed. The SDL build was then rebuilt against 1.4.2 headers, verified from two independent source mirrors with identical SHA-256. The corrected one-shot probe was transferred to `/APPS`, launched with the browser's UID, full supplementary groups, capability set and DirectFB environment, then removed. SDL loaded the TV's MStar GLES driver, but this run initialized generic `fbdev` (`/dev/fb0` and `/dev/fb1`) and crashed before SDL returned from video initialization. It created no SDL window and presented no frame. No app registration or package-manager command was used.

Read-only inspection confirms `/vendor/tvconfig/directfbrc` (also visible as `/config/directfbrc`) selects `system=devmem`; its plugin exists at `/basic/lib/directfb/directfb-1.4-0/systems/libdirectfb_devmem.so`. The config contains MStar memory offset and length keys, but their values were not recorded. DirectFB 1.4.2's generic `devmem` implementation opens `/dev/mem` read/write and maps physical memory, so that setup was not used for the probe. Static strings from the TV's DirectFB library include `/config/directfbrc`, which is present on the TV; thus this build appears to use the vendor config location. The upstream [DirectFB configuration documentation](https://github.com/DirectFB/directfb/blob/master/docs/directfbrc.5.in) describes a build-time system config path, `$HOME/.directfbrc`, per-executable variants and `DFBARGS`; it does not document `DFBHOME`. The probe nevertheless reached generic `fbdev` and crashed; why the configured `devmem` path did not remain active is unresolved (a failed `devmem` initialization followed by fallback is one possibility, not confirmed). A previous process snapshot showed `DFBGPUCompose` mapping the vendor plugin, MStar GLES/MI drivers, `libmali.so` and Fusion shared memory. On the latest SSH inspection, no `DFBGPUCompose` or browser process appeared in `ps`; `/basic/DFBGPUCompose` was not readable from that session. Reproducing the vendor display path safely remains unproven.

The old `/tmp/ipk_install_status` and `/tmp/ipk_uninstall_status` files remained unchanged and still identify completed Doom operations. The probe file is absent, no Moonlight package directory or AppId 901 appconfig was created, and `/APPS/pkgs/appinfo.json` remains unchanged. Doom remains a separate, already-installed feature.

**Correction after live capture (20 November):** Browser and `DFBGPUCompose` both open `/dev/fb0` and `/dev/fb1` while mapping the vendor `devmem` plugin. Therefore the previous statement that the probe reached generic `fbdev` was too strong: the probe attempted to open those devices and crashed before returning from DirectFB init, but that observation does not identify which DirectFB system was selected. Why the probe failed while the vendor processes work remains unresolved. No new probe or app install was run during this inspection.

No Moonlight or SDL package has been installed. Temporary, one-shot SDL/DirectFB and minimal DirectFB display-enumeration probes were run and removed; they created no window or frame and changed no app/package metadata. The TV's pre-existing Doom installation and operation-status files were left alone.

## Device and Qt findings

- Model/firmware: Hisense `55A60QUV`, `V0000.09.60L.Q0623`; CPU `armv7l`; Linux `5.15.189`.
- `/dev/video1` (`mtk-vcodec-dec`) advertises multi-planar H.264 and HEVC formats. Streaming decode has not been tested.
- The system has `opkg`, not `apt` or `dpkg`; no Qt GUI library was found in the searched paths. The generic Debian/Armbian Moonlight Qt package is not a direct install for VIDAA.
- The Qt wiki's standard DRI path is unavailable without `/dev/dri`. Its `linuxfb` fallback is unlikely to work because framebuffer mmap returns `EPERM` and `/dev/fb0` read returns `ENODEV`. DirectFB/Mali is a separate possible route for a custom client, not a fix for the generic Qt package.
- SELinux is enforcing.

## Repository roles

- [Moonlight Embedded](https://github.com/moonlight-stream/moonlight-embedded) is a complete client for embedded Linux, with Raspberry Pi, CuBox-i, and ODROID given as examples. Its current [CMake configuration](https://github.com/moonlight-stream/moonlight-embedded/blob/master/CMakeLists.txt) includes SDL/FFmpeg, X11, and hardware integrations for Broadcom OMX, Freescale, Amlogic, Rockchip, and MMAL; it does not show a ready-made MediaTek V4L2 backend.
- [Moonlight common-c](https://github.com/moonlight-stream/moonlight-common-c) is the shared GameStream protocol/client core, not a standalone app or renderer. A client using it must still provide video decoding and presentation, audio, input, and VIDAA integration. It requires the bundled ENet submodule version due to API/ABI changes.
- The Moonlight Embedded [SDL video implementation](https://github.com/moonlight-stream/moonlight-embedded/blob/master/src/video/sdl.c) uses FFmpeg decoding and SDL for its window/renderer. The official [SDL2 source](https://github.com/libsdl-org/SDL/blob/SDL2/src/video/SDL_video.c) retains the DirectFB video driver.
- The [V4L2 Request + DRM PRIME pull request #932](https://github.com/moonlight-stream/moonlight-embedded/pull/932) was closed on 13 November 2026 without merging. Its proposal requires KMS/DRM and libdrm.
- The starting Qt reference is the [Moonlight ARM SBC wiki](https://github.com/moonlight-stream/moonlight-docs/wiki/Installing-Moonlight-Qt-on-ARM%E2%80%90based-Single-Board-Computers), with build requirements in the [Moonlight Qt repository](https://github.com/moonlight-stream/moonlight-qt).
