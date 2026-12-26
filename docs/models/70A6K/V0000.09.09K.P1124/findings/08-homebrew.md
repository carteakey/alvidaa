# 08 — Homebrew packages installed (2026-12-22)

`tools/homebrew/homebrew.py` over the root SSH lane (:8008). Catalog
validated (13 packages against schema + never-touch.json). Four
packages installed, each with sha256 verification, staged icon, JSON
receipt and a standalone teardown script under
`/APPS/alvidaa/homebrew/teardown/`.

| Package | Version | Evidence | Files / bytes | runAs | Notes |
| --- | --- | --- | --- | --- | --- |
| `native-starter` | 1.0.0 | **verified (MTK9602)** | 4 / 27 231 | ui | artifact = v4.0 release `native-app-starter-armv7.tar.gz`, sha `9da654bd…`; exec sha `f527bfc7…` |
| `vidaa-doom` | 0.1.6 | experimental (tested MTK9655) | 8 / 3 148 846 | ui | PrBoom; release_url auto-downloaded + pin verified |
| `vidaa-gzdoom` | 0.1.6 | experimental (tested MTK9655) | 33 / 24 787 600 | ui | GZDoom 4.14.2 on sdl2-vidaa |
| `vidaa-livetv-hdhr` | 0.2.0 | experimental (tested MTK9655) | 21 / 8 793 839 | root | needs an HDHomeRun tuner; hardware decoder/video plane |

`homebrew.py status`: all four **intact, no drift**.

## Honest limitations (catalog labels, reproduced here)

- **doom / gzdoom need game files (.wad)** — they exit immediately with
  a log line when none is present. No WADs are bundled (copyright);
  Freedoom (free) or owner-provided original WADs go into
  `/APPS/alvidaa/app-data/{doom,gzdoom}/`. Save-game loading is
  unconfirmed even on the reference unit.
- **livetv-hdhr needs an HDHomeRun** on the LAN; by default it asks
  Silicondust's guide service (sending the tuner's access code) — a
  setting keeps it to the broadcast. On v4.0, leaving it while the TV
  input is HDMI4 ends the launcher (fixed in main by #200; this unit
  runs the v4.0 bundle).
- The three experimental packages are **first runs on MTK9602** —
  reference evidence is MTK9655 (100U7SAU). Launch results on this unit
  are recorded in EVIDENCE.md as they are observed.

## Teardown

```sh
python3 tools/homebrew/homebrew.py uninstall <id> \
  --host 192.168.1.63 --port 8008 --key server/keys/tv_root_ed25519 --execute
```

Removes `/APPS/alvidaa/apps/<app_id>` + receipt; keeps
`/APPS/alvidaa/app-data/<app_id>` (saves/settings) unless `--purge-data`.