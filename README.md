# alvidaa 👋

**A custom home screen and root research for Hisense VIDAA TVs.** Put your apps,
HDMI inputs and clock on the home screen without sponsored tiles or
recommendations — or explore documented root paths, firmware findings and
Homebrew tooling for 2024+ VIDAA sets.

![alvidaa running on a Hisense VIDAA TV with a fjord backdrop, input cards and clock](docs/img/launcher-home.png)

[Compatibility Explorer](https://carteakey.github.io/alvidaa/docs/compatibility.html) ·
[Interactive demo](https://carteakey.github.io/alvidaa/docs/demo.html) ·
[Latest release](https://github.com/carteakey/alvidaa/releases/latest) ·
[Documentation](https://carteakey.github.io/alvidaa/) ·
[Security](SECURITY.md)

<a id="start-here"></a>

## Tested models

The community has reported **<!-- COUNT:BUILDS -->57<!-- /COUNT:BUILDS --> firmware builds**
and written **<!-- COUNT:GUIDES -->53<!-- /COUNT:GUIDES --> model and firmware guides**.

Find your **exact model and firmware** in the [compatibility table](docs/research/TESTED-MODELS.md).
Check the column for the launcher you want. A successful temporary trial
doesn't establish that a permanent install works.

For a read-only check, run `python3 -m http.server 8765 --directory launcher`
from the repository root on your trusted LAN. Open
`http://<computer-ip>:8765/fingerprint-full.html` in the TV browser.
Stop the temporary server with Ctrl+C when finished. Other diagnostic pages
can write to the TV.

<a id="quickstart--the-launcher"></a>

<a id="two-primary-launcher-lanes"></a>

## Getting started

Choose the **External Launcher** if you're keeping the TV on stock firmware.
If you already have a supported rooted TV, the **Native Launcher** can run
entirely on the TV.

| | External Launcher | Native Launcher |
|---|---|---|
| Root required | No | Yes |
| Runs on | Pi, NAS or PC plus the TV browser | TV itself using DirectFB |
| What to expect | Keep the host awake. Stock Home can appear briefly. | Check the model's recovery procedure and OTA trade-off first. |
| Setup | [Set up the External Launcher](docs/launcher/EXTERNAL-LAUNCHER.md) | [Set up the Native Launcher](docs/launcher/NATIVE-LAUNCHER.md) |

Both options use the TV's existing streaming apps. Ads inside those apps are
unaffected. This project targets VIDAA TVs and doesn't support Android TV
or Google TV.

<a id="repo-map"></a>

## Explore

- [Homebrew Channel](tools/homebrew/README.md) — browse app packages and learn how to install them.
- [Launcher architecture](docs/launcher/LANES.md) — compare the two launchers, Legacy Native Home and the optional On-TV Bridge.
- [Developer and documentation index](docs/README.md) — find source directories, the emulator and technical references.
- [Project story](docs/project/STORY.md) — how the project started and how AI coding sessions helped build it.

<a id="root"></a>

## Root research and safety

Alongside the launchers, this repository hosts root research for 2024+ VIDAA
firmware across MediaTek and Novatek boards — no hardware mods, no flashed
system partitions, and verified boot stays locked and green.

- [Model and firmware guides](docs/models/README.md) — per-model root findings, chipsets and recovery notes.
- [Exploit and method catalog](docs/research/EXPLOITS.md) — documented root chains and capabilities across firmware generations.
- [Security notes](SECURITY.md) and [publication policy](docs/DISCLOSURE.md) — own-TV-only rules, OTA trade-offs and what gets published.

Use alvidaa only on a TV you own and on a trusted local network. Keep a
recovery plan before making persistent changes, and keep credentials in
`server/keys/`.

<a id="maintainers"></a>
<a id="contributors"></a>

<a id="credits--safety"></a>

## Community

**[Report your TV by pull request](CONTRIBUTING.md)** with docs and JSON only.
Please reserve issues for bugs and feature requests.

### Built with alvidaa

Community research and third-party projects built on top of alvidaa:

- **[vidaa-tv-spyware](https://github.com/gwerneckp/vidaa-tv-spyware)** by [@gwerneckp](https://github.com/gwerneckp) — deep dive into Hisense VIDAA background telemetry (`HamService` / Nexxen audio ACR fingerprinting across HDMI & TV inputs, mic pipeline, usage logs) and how to turn each one off.
- **[hisense-vidaa-clean-home](https://github.com/nineodernein/hisense-vidaa-clean-home)** by [@nineodernein](https://github.com/nineodernein) — custom VIDAA home screen with a native app dock, animated wallpapers, and focused DNS ad blocking (with firmware checks and rollback).
- **[vidaa-glass](https://github.com/Piioni/vidaa-glass)** by [@Piioni](https://github.com/Piioni) — glass-dock native launcher (built on Free My TV) with rotating wallpapers, live input signal dots, and automatic HDMI switching when a console powers on.
- **[vidaa-hdhr](https://github.com/rtype-cpu/vidaa-hdhr)**, **[vidaa-retro](https://github.com/rtype-cpu/vidaa-retro)**, & **[sdl2-vidaa](https://github.com/rtype-cpu/sdl2-vidaa)** by [@rtype-cpu](https://github.com/rtype-cpu) — HDHomeRun Live TV, native retro gaming, and SDL2 video/audio drivers for rooted VIDAA TVs.
- **[vidaa-clean-home-plus](https://github.com/rawnav/vidaa-clean-home-plus)** by [@rawnav](https://github.com/rawnav) — ad-free home screen with cross-app continue-watching and a typing phone remote.
- **[alpenglow](https://github.com/LaurinTrp/alpenglow)** by [@LaurinTrp](https://github.com/LaurinTrp) — native, no-flash clean home for Hisense VIDAA (58A5LE) whose mountain wallpaper shifts sunrise→midday→sunset→night; favourites dock, hold-to-edit, remote-button remaps, idle screensaver, and a gateless install that keeps the App Store and Disney+ working.

Built something open-source on alvidaa? Open a PR to add it here.

See [maintainers, contributors and prior work](CONTRIBUTORS.md) for the people
and projects behind alvidaa. Released under the [MIT license](LICENSE).
