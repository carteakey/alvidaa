# launcher/

What lives here, what is live, and what is a one-off.

The bridge serves this directory as the web root of the TV
(`/var/local/alvidaa/launcher/` → `http://127.0.0.1:8770/`), so **every file
path here is a URL**. Moving a file changes the address the TV has stored in
its app registry, which is why the layout is flat and the names are stable.

## Live

| File | URL | What it is |
| --- | --- | --- |
| `index.html` | `/` on the on-TV Go bridge | **The launcher.** Single canvas, 1920×1080, clock + inputs dock at the bottom, one Apps tile that opens the app list as an overlay. |
| `next/app.html` | `/` on the external Python server (default `"next"`) | The two-row launcher page, with a remote-navigable settings gear beside the status indicator. |
| `next/minimal.html` | `/next/minimal.html` (or `/` via `"homeView": "minimal"`) | Flat matte-dark, low-allocation launcher (zero blur/gradients, offline fonts, D-pad `renderFocus()`, local usage sorting). |
| [`arcglass/index.html`](../docs/launcher/arcglass/README.md) | `/arcglass/` (or `/` via `"homeView": "arcglass"`) | Optional wallpaper-backed six-app dock, All Apps and frosted Sources chooser. |
| `settings.html` | `/settings.html` | External Python-server settings page for the Home watcher delay, pause/resume controls, and **Custom web apps** (add, edit, and remove `shortcuts` tiles through `/api/shortcuts`), navigable with the TV remote. Not supported by the on-TV Go bridge. |
| `custom-apps.js` | `/custom-apps.js` | Validation and tile-ordering rules for the custom web app manager, shared by `settings.html` and `launcher/alvidaa-home.test.cjs` (UMD: `window.AlvidaaCustomApps` / `module.exports`). |
| `status.html` | `/status.html` | **On-TV Status & Health.** Read-only remote-navigable dashboard polling `/api/status` (with `/api/debug` fallback): bridge, MQTT pairing, root SSH, hook/watcher, Homebrew count, TV identity, plus shortcut to `/recon.html?debug`. |
| `homebrew.html` | `/homebrew.html` | **VIDAA Homebrew Channel.** Remote-navigable on-TV catalog browser backed by `/api/homebrew/catalog` (`tools/homebrew/catalog.json`): category filters, evidence badges, teardown notes, and host install commands. |
| `debug.html` | `/debug.html` | **Root Status.** Fetches `/api/debug` every 10s: bridge version, MQTT identity, hook version and kill-switch, disk, TV model/firmware. Bound to the launcher's Root Status tile. |
| `recon.html` | `/recon.html` | **Onboarding probe.** The read-only recon page that fingerprints a new model. `TESTED-MODELS.md` points at it, and it is installed as a TV app on the reference unit. |
| `alvidaa-remote.js` | `/alvidaa-remote.js` | The in-engine overlay script (Lane 2, legacy). Kept because the hisenseUI overlay path still references it. |
| `bg/`, `icons/`, `icon.png` | | Wallpapers, app-icon assets, launcher icon. |
| `hookinstall.html`, `hookcheck.html` | | Installer and verifier for the boot hook. Entry points, not diagnostics. |

## Staging

`next/` holds candidate pages served at `/next/…` for review. The external
Python server routes `/` via an allowlisted `"homeView"` key in `server/config.json`
(`"next"` default → `next/app.html`, `"minimal"` → `next/minimal.html`,
`"canvas"` → `index.html`, `"arcglass"` → `arcglass/index.html`; unknown values
fall back to `"next"`). The on-TV Go bridge continues to serve `index.html`.

## Probes

`probes/` holds one-off diagnostic pages: package-manager routes, superwatch
and switch-service probes, per-model recon variants, network checks. They are
kept because they document how a result was obtained, and they are **not**
linked from the launcher. If you are adding a diagnostic, put it here.

## Dead ends, and how dead

Two things people will try. Both stopped somewhere specific, and the stopping
point is recorded so the next attempt starts further along than zero. Neither is
proven impossible.

**Live input preview — no path found from a page.** Hisense's own source menu
shows a thumbnail of what is on each HDMI port, so the capability exists on the
device. That rendering is in the native video pipeline, not the web layer, and
the vendor launcher bundle carries no `preview`, `thumbnail` or `snapshot` API.
What has *not* been audited: the `tvinfo` surface, the FaaS services, and `/proc`
for a thumbnail or capture device. So this is "we looked in the obvious place and
found nothing", not "there is no way". A static per-input logo is what ships.

**Audio capture — dead through ALSA on this model, measured.** `/proc/asound`
exposes one card (MStar-MAD) with five `mad_pcm` devices, each `playback 1 :
capture 1`. `hw:0,0` opens, `set_params` and `start` succeed, then every
`readi` returns EIO, and during playback all ten PCMs report `closed` — with
audio going to an optical/S-PDIF speaker and to the internal speakers, same
result. The conclusion is that `mad_pcm` is the decoder's internal interface,
not the output mix. See `findings/11-firmware-notes.md` §7.

One path is untested: odin declares `--alsa-output-device=…`, so audio played in
a **web page** might open a PCM where a native app does not. That would need a
deliberate exception to the browser DNS block to test.

## Launcher lanes

These are different architectures, not variants of one file. See
[docs/launcher/LANES.md](../docs/launcher/LANES.md) for the full Two-Lane
Direction.

| Lane | Where | State |
| --- | --- | --- |
| **External web launcher (Lane 1)** | `launcher/` + `server/vidaa_server.py` | **Primary no-root default** — served from a Pi/NAS/PC with selectable `homeView` (`next`, `minimal`, `canvas`, `arcglass`), watcher bounce, no root required |
| **DirectFB C++/GLES3 (Lane 4)** | `backends/directfb-launcher/` — see [DIRECTFB-NATIVE-LAUNCHER.md](../docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md) | **Primary rooted flagship** — standalone C++/GLES3 UI + `app.json` native sideloading; stops stock `hisenseUI`/`SystemUI` completely |
| **Native Vue/DOM (Lane 3)** | `tools/launcher-host/` — see [IMPLEMENTATIONS.md](../tools/launcher-host/IMPLEMENTATIONS.md) | **Compatibility fallback** — swaps `route[0].component` for `/Launcher` inside the writable vendor bundle (`Free My TV`, `deskbox-home`, `tvOS`, `native-alvidaa`) |
| **On-TV bridge (Lane 2)** | `bridge/` — see [BRIDGE_DEPLOY.md](../docs/launcher/BRIDGE_DEPLOY.md) | **Retired as launcher** — maintained strictly as an optional on-TV loopback MQTT/HTTP daemon and Homebrew host |

The rule that keeps this clean: **a new launcher architecture is a lane, not a
file.** Web views that share the external server's data path live here (under
`next/` or a dedicated folder like `arcglass/`, wired into `homeView`). Native
implementations belong in `backends/directfb-launcher/` (Lane 4) or
`tools/launcher-host/` (Lane 3 fallback).

## Deploying

1. Back up the live page: `cp index.html index.html.bak-<date>` on the TV.
2. Copy the new file over `index.html`.
3. **Cache trap:** odin's compiled-JS cache is stale-by-URL. A same-filename
   push can serve the *previous* compile, and a query-string change on the page
   URL does not bust it. Use a different filename, or clear the cache.
4. Reload with `/api/open?url=http://127.0.0.1:8770/` and verify.
5. Rollback is the `.bak` copy.

Review aids on the live page: `?debug` (screen console), `?apps` (open the app
list on load), `?pan=0`/`?pan=1` (pin the view), `?noauto` (disarm
auto-switch), `?540p` (fallback resolution).
