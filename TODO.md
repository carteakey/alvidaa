# TODO

Lightweight scratchpad for small loose ends not worth filing as an issue. Tracked bugs, roadmap items, and research tasks live in [GitHub Issues](https://github.com/carteakey/alvidaa/issues).

Rules that still apply: generated tables are never edited by hand (`./scripts/check.sh`), every TV state change needs a teardown path, and claims without a device observation stay labelled as unverified.

## Loose ends

- **VIDAA Homebrew Channel** (`tools/homebrew/` + `launcher/homebrew.html`):
  - Live TV trial of `homebrew.py install` / `status` / `uninstall` on `50A51HUV` (tile + `doom-fb`) and an SELinux-enforcing `--selinux` unit.
  - Prototype `alvidaa-ambilight` (`libcapture-screen` / `libHui` → downscaled RGB → HyperHDR/Hyperion/WLED over UDP; non-DRM sources only).
  - Package hardware-verified Moonlight ARMv7 build recipe alongside existing web tiles.
- **DirectFB launcher (Lane 4)** ([DIRECTFB-NATIVE-LAUNCHER.md](docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md) / [FUTURE-WANTS.md](backends/directfb-launcher/FUTURE-WANTS.md)):
  - Parental PIN unlock/change (`PinConfirm` / `ChangePin` + writable `ParentalLock`) — kept gated pending a safe auth-verdict path (stock Settings escape hatch covers it for now).
  - Live second-SoC hardware validation (`MTK9655` / `MTK9618` `SystemUI`): `auto-systemui` `trial` (`/APPS/alvidaa/directfb` staging, `SystemUI` takeover, GPU, remote, catalog, Netflix/YouTube + Home return, reboot restore) is live-verified on `100U7SAU` `V02.09.50U.Q0311`; persistent boot hook, native sideloading under enforcing SELinux, and `MTK9618` remain pending.
- **tvOS Home on `55M650ME`** (finding 10 (not published) §1.4l, §1.4m):
  - Device proof of the **uninstall**: the hold → the app's menu → `Uninstall` → the vendor's `invoke("removeOneAppByLauncher", {appId, url})` has not been watched end-to-end on the TV yet — until it is, it is host-verified only.
  - `inputkeyevent` cannot hold a key (the press and the release are ~150 ms apart whatever the count says), so any hold longer than that has to be exercised with the physical remote.
  - The **audited** build (§1.4m) **is** on the TV: it fixes the app menu locking the remote (the volume was swallowed while the menu was open), a failed uninstall that read as a success, and a toast that stayed on the screen until the next key. It also memoises the names, icons, colours and device art the render asks for on every frame, and drops the dead code.
  - The six defects of the Home UI audit (finding 35) were fixed on 2026-12-11 and the rebuilt bundle was switched live (`app.js` md5 `a5dfc3c3…`; the repo HEAD builds to `a1472e24…`, a comment move only). The Home was verified with a screen capture and the engine's own diagnostic record. Still to be exercised **with the physical remote**: the held-OK path (an auto-repeat that carries no repeat flag must not uninstall) and the app menu itself.
  - Audit finding 9 (the two lane-3 Home variants share their helpers by copy) is still open: moving them into `native-platform.js` is a cross-variant refactor with real regression risk, and it was left alone on purpose.
  - `tvos_hidden_apps` was removed (nothing ever wrote it). If the owner wants to hide an app, it wants a **Hide** item in the app's own menu — and then a pref to write.
