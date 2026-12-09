# TODO

Lightweight scratchpad for small loose ends not worth filing as an issue. Tracked bugs, roadmap items, and research tasks live in [GitHub Issues](https://github.com/carteakey/alvidaa/issues).

Rules that still apply: generated tables are never edited by hand (`./scripts/check.sh`), every TV state change needs a teardown path, and claims without a device observation stay labelled as unverified.

## Two-Lane Consolidation & Open Work

- **DirectFB launcher — Primary Rooted Flagship (Lane 4)** ([LANES.md](docs/launcher/LANES.md) / [DIRECTFB-NATIVE-LAUNCHER.md](docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md) / [FUTURE-WANTS.md](backends/directfb-launcher/FUTURE-WANTS.md)):
  - **MTK9655 persistent boot hook gate (`100U7SAU` `V02.09.50U.Q0311`):** `auto-systemui` `trial` (`/APPS/alvidaa/directfb` staging, `SystemUI` takeover, GPU, remote, catalog, Netflix/YouTube + Home return, reboot restore) and enforcing-SELinux `runAs: "ui"` native `app.json` sideloading (`doom` + `gzdoom`, `@rtype-cpu` in Discussion #103) are live-verified; persistent boot hook installation (plus MTK9655 starter input PR #167) remain pending.
  - **Multi-SoC Lane 3 archiving gates (`MTK9618` / Novatek `NT72690` / HiSilicon):** hardware validation on `MTK9618` (`SystemUI`) and non-MTK SoCs to determine where Lane 4 applies vs. where Lane 3 remains permanent compatibility fallback before archiving `tools/launcher-host/`.
  - **Remaining 55A7KAU hardware edges & features:**
    - Parental PIN unlock/change (`PinConfirm` / `ChangePin` + writable `ParentalLock`) — kept gated pending a safe auth-verdict path (stock Settings escape hatch covers it for now).
    - Ethernet switch / Bluetooth unpair, non-Australian broadcast tuning profiles, and non-empty channel-attribute writes on a TV with tuned channels.
- **VIDAA Homebrew Channel & `sdl2-vidaa` Unification** ([tools/homebrew/README.md](tools/homebrew/README.md), Discussion #162):
  - Unify `tools/homebrew/` packaging with Lane 4 `app.json` sideloading and `sdl2-vidaa` ARMv7 builds.
  - Live TV trial of `homebrew.py install` / `status` / `uninstall` on `50A51HUV` (tile + `doom-fb`) and an SELinux-enforcing `--selinux` unit.
  - Prototype `alvidaa-ambilight` (`libcapture-screen` / `libHui` → downscaled RGB → HyperHDR/Hyperion/WLED over UDP; non-DRM sources only).
  - Package hardware-verified Moonlight ARMv7 build recipe alongside existing web tiles.
- **Lane 1 (No-Root) & Legacy Lanes 2–3 Maintenance:**
  - Keep **Lane 1** (`server/vidaa_server.py` + `launcher/`) maintained as the permanent unrooted default.
  - Keep **Lane 2** (`bridge/`) scoped strictly to optional on-TV loopback MQTT/HTTP daemon and Homebrew host duties (retired as a launcher lane).
  - Keep **Lane 3** (`tools/launcher-host/`) in compatibility fallback (`Free My TV`, `deskbox-home`, `native-alvidaa`) until the multi-SoC Lane 4 archiving gates above close.
