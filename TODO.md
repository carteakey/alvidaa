# TODO

Lightweight scratchpad for small loose ends not worth filing as an issue. Tracked bugs, roadmap items, and research tasks live in [GitHub Issues](https://github.com/carteakey/alvidaa/issues).

Rules that still apply: generated tables are never edited by hand (`./scripts/check.sh`), every TV state change needs a teardown path, and claims without a device observation stay labelled as unverified.

## Two-Lane Consolidation & Open Work

- **DirectFB launcher — Primary Rooted Flagship (Lane 4)** ([LANES.md](docs/launcher/LANES.md) / [DIRECTFB-NATIVE-LAUNCHER.md](docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md) / [FUTURE-WANTS.md](backends/directfb-launcher/FUTURE-WANTS.md)):
  - **MTK9655 persistent boot hook gate (`100U7SAU` `V02.09.50U.Q0311`):** `auto-systemui` `trial` (`/APPS/alvidaa/directfb` staging, `SystemUI` takeover, GPU, remote, catalog, Netflix/YouTube + Home return, reboot restore), enforcing-SELinux `runAs: "ui"` native `app.json` sideloading (`doom` + `gzdoom`, `@rtype-cpu` in Discussion #103), and evdev starter input (PR #167) are live-verified; persistent boot hook installation remains pending.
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

- **The tvOS Home on `55M650ME`** — the audited build is on the TV; still to be
  exercised with the physical remote: the uninstall path and the app menu
  (`inputkeyevent` cannot hold a key, so a long hold needs the remote itself).
- **The 09.62 generation changed the app service's vocabulary** (`getAppList`,
  `getAppInfo`, `removeApp`, `CMDMETHOD.LAUNCHER_RECOMMEND`): the adapter asks
  the older key first and falls back, and the key that answered names the
  generation for the rest of the calls.
- **The model profile holds one firmware revision** (`models.json`,
  `switch-home-55m650me.sh` describe 09.62), so a unit still on 09.09 can no
  longer be built or installed from the profile.
- **The casting services are out** (owner, 2026-12-17): the screen casting sink
  stays killed; the AirPlay bridge is killed on every pass, and APM's copy is
  inert while the vendor's marker is there.
- **The home screen carries fewer apps after the 09.62 update** (12 tiles where
  it carried 17): the vendor's first-run wizard rebuilt the launcher's scene.

## The root lane (`vidaa-su`) — still open

- **The daemon died twice on 2026-12-16 with no trace in any log.** No SIGTERM,
  no panic, nothing in `dmesg` — a kill from outside that has not been found
  yet. Mitigated, not solved: the hardening loop restarts it within 30 s, and
  the deploy takes a post-mortem snapshot when it finds the daemon gone.
- **A panic in a lane thread takes that lane down for good.** The daemon has no
  thread supervisor, so the state file would still say "awake" while nothing is
  listening.
- **The deploy's pins are a manual step.** A change to the hardening loop or a
  service script needs `tools/alvidaa-tv/scripts/update-pins.sh` **and** a copy
  of the new file into `~/alvidaa-recovery`; miss either and the deploy prints
  "REFUSED: ... does not match the pin" and the TV keeps the old file.
