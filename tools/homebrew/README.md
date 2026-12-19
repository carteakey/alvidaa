# VIDAA Homebrew Channel (`tools/homebrew/`)

A lightweight, hash-verified, reversible app/tile/daemon catalog and CLI for rooted VIDAA TVs — designed around `alvidaa`'s ground rules rather than a heavy distro package manager.

## Design rules

- **Verified boot stays green.** Every destination path is checked against [tools/launcher-host/never-touch.json](../launcher-host/never-touch.json) before any read or write. Matches are hard refusals, never warnings.
- **One canonical writable layout across all TVs (`/APPS/alvidaa/`).** `/APPS` is writable ext4 without `noexec` and works under enforcing SELinux across tested MTK and Novatek SoCs:
  - `/APPS/alvidaa/homebrew/` — Homebrew receipts, teardown scripts, and standalone binaries/daemons (`--selinux` is retained as a no-op compatibility flag).
  - `/APPS/alvidaa/apps/<id>/` — read-only `app.json` native app bundles shared with Lane 4 (`install-standalone.py` and `homebrew.py` share [`native_app_pkg.py`](native_app_pkg.py)).
  - `/APPS/alvidaa/app-data/<id>/` — persistent writable `311:311` (`0700`) `HOME` / XDG data directory per native app; preserved across upgrades and uninstalls unless `--purge-data` is passed.
- **Dry-run by default.** `plan`, `install`, and `uninstall` touch nothing until `--execute` is passed.
- **Reversible by construction.**
  - Web tiles (`kind: "tile"`) take a once-only pristine backup of `/APPS/websdk/Appinfo.json` (`Appinfo.json.alvidaa-homebrew.pristine.bak`), verify JSON readback preserves every other app, and remove only their own entry on `uninstall`.
  - Lane 4 native apps (`kind: "native-app"`) validate `app.json`, check the ARM ELF header, convert icons to `FRA2` (including zero-dependency stdlib PNG support), verify SHA-256 on tarballs/downloads and on the staged executable, stage atomically into `/APPS/alvidaa/apps/<app_id>/`, create persistent `/APPS/alvidaa/app-data/<app_id>/`, and record a teardown script + JSON receipt.
  - Standalone binaries & daemons (`kind: "binary"` / `"daemon"`) require an explicit `--artifact` + `--sha256` digest, verify the SHA-256 before and after upload, write a standalone `teardown.sh`, and record a JSON receipt under `receipts/<id>.json`.
  - External apps (`kind: "external"`) are listed for discovery only. They have their own installer, linked as `install_url`; `plan`, `install` and `uninstall` refuse them and point there, without touching the TV.
- **Honest evidence labels.** Every catalog entry carries an evidence badge (`verified`, `community-reported`, `experimental`, `hypothesis`, `untested`) plus explicit limitations (for example, `alvidaa-ambilight` documents the DRM/SVP capture boundary and HDR PQ caveat up front).

## Quick start

```sh
# 1. Validate the catalog and never-touch.json guard
python3 tools/homebrew/homebrew.py validate

# 2. Browse available packages
python3 tools/homebrew/homebrew.py list
python3 tools/homebrew/homebrew.py info alvidaa-status

# 3. Preview (dry-run) installing a LAN tile
python3 tools/homebrew/homebrew.py plan jellyfin-web --url http://192.168.1.10:8096/

# 4. Install a tile onto a rooted TV
python3 tools/homebrew/homebrew.py install jellyfin-web \
  --url http://192.168.1.10:8096/ \
  --host 192.168.0.11 --port 2222 --key server/keys/tv_root_ed25519 --execute

# 5. Install a Lane 4 native-app bundle (directory, hash-pinned .tar.gz, or catalog release_url)
python3 tools/homebrew/homebrew.py install native-starter \
  --artifact /path/to/starter.tar.gz --sha256 <64-hex-sha256> \
  --host 192.168.0.11 --port 2222 --key server/keys/tv_root_ed25519 --execute

# 6. Install a hash-pinned ARMv7 binary or daemon
python3 tools/homebrew/homebrew.py install doom-fb \
  --artifact /path/to/doom_fb --sha256 <64-hex-sha256> \
  --host 192.168.0.11 --port 2222 --key server/keys/tv_root_ed25519 --execute

# 7. Check installed packages and drift
python3 tools/homebrew/homebrew.py status \
  --host 192.168.0.11 --port 2222 --key server/keys/tv_root_ed25519

# 8. Cleanly uninstall (native-app keeps app-data/<id> unless --purge-data is passed)
python3 tools/homebrew/homebrew.py uninstall native-starter \
  --host 192.168.0.11 --port 2222 --key server/keys/tv_root_ed25519 --execute
```

## On-TV pages

When running `server/vidaa_server.py`, two read-only remote-navigable TV pages are served automatically:

- **`/status.html`** — On-TV Status & Health dashboard (bridge/server, MQTT pairing, root SSH reachability, boot hook/watcher state, Homebrew catalog count, TV identity, plus shortcut to `/recon.html?debug`). Backed by read-only `GET /api/status`.
- **`/homebrew.html`** — Remote-first VIDAA Homebrew Channel browser (category tabs, evidence badges, requirements, limitations, teardown paths, and host install commands). Backed by read-only `GET /api/homebrew/catalog`.

## Offline testing

```sh
python3 -m unittest discover -s tools/homebrew -p 'test_*.py' -v
```

You can also exercise the full install → status → uninstall lifecycle locally against a temp directory using `--local-root /tmp/fake-tv`.
