# alvidaa 👋

![alvidaa native launcher, live on a Hisense VIDAA TV — minimal dark-glass redesign with Nordic Fjord backdrop, studio device art, and clock, captured from the TV itself](docs/img/launcher-home.png)

**[Docs site](https://carteakey.github.io/alvidaa/)** · **[Latest release (`v4.0`)](https://github.com/carteakey/alvidaa/releases/tag/v4.0)** · **[Tested models (<!-- COUNT:BUILDS -->53<!-- /COUNT:BUILDS --> builds / <!-- COUNT:GUIDES -->50<!-- /COUNT:GUIDES --> guides)](#tested-models)** · **[Security & disclosure](SECURITY.md)** · **[Publication policy](docs/DISCLOSURE.md)**

Every Hisense **VIDAA** TV boots to sponsored tiles and recommendations — **alvidaa gives you the screen back** with a clock, live HDMI inputs, and your real apps. LAN-local, own-TV-only, and reversible (for VIDAA sets, not Android/Google TV).

Two projects in one repo:

1. **A clean home screen (no root required)** — replaces the home screen over a LAN bridge on stock TVs (or natively via the standalone DirectFB C++ launcher on rooted sets). Netflix, YouTube, 4K/HDR, Live TV, and Settings keep using the TV's licensed Widevine/PlayReady stack untouched. *(Does not filter in-app ads; network telemetry blocking is a separate router/DNS step.)*
2. **Root research for 2024+ VIDAA** — the first publicly documented root paths for modern VIDAA firmware across MediaTek and Novatek boards. No hardware mods, no flashed system partitions, verified boot stays locked and green.

No AI agent is needed to *use* alvidaa, though it was built with AI coding sessions: point an agent at [AGENTS.md](AGENTS.md), or read the prompt ladder in [HACK-YOUR-OWN.md](docs/project/HACK-YOUR-OWN.md).

---

## Start here

| If you want to… | Go to |
| --- | --- |
| **check your TV safely (100% read-only)** | Serve `launcher/` (`python3 -m http.server 8765`) and open `http://<pc-ip>:8765/fingerprint-full.html` in the TV browser — zero writes, zero pairing |
| **replace your home screen** — no root (Lane 1) or rooted (Lane 4) | [Getting started](#getting-started) |
| **root your TV** | [docs/models/](docs/models/) — match your model *and* firmware string, then read [SECURITY.md](SECURITY.md) |
| **see what works on which TV** | [Tested models](#tested-models) and [EXPLOITS.md](docs/research/EXPLOITS.md) |
| **contribute a report** | [TESTED-MODELS.md](docs/research/TESTED-MODELS.md) — PR (docs + JSON only), not issue |
| **understand what's published and why** | [SECURITY.md](SECURITY.md) and [DISCLOSURE.md](docs/DISCLOSURE.md) |

---

## Two primary launcher lanes

alvidaa centers on **two primary launcher lanes**: **Lane 1** (permanent no-root default over a LAN bridge) and **Lane 4** (flagship rooted DirectFB C++/GLES3 launcher + `app.json` sideloading, unifying with [VIDAA Homebrew Channel](tools/homebrew/README.md) & `sdl2-vidaa` per Discussion #162).

| Lane | Who it's for | How it works | Trade-off |
| --- | --- | --- | --- |
| **1. External bridge** *(No-Root default)* | Unrooted TVs; anyone keeping warranty & OTAs intact | Python/Go bridge on a Pi, NAS, or PC + TV browser watcher | Host box stays awake; stock Home flashes briefly on boot/wake |
| **4. DirectFB C++** *(Rooted flagship)* | Rooted TVs (`55A7KAU`, `50A51HUV` verified; `100U7SAU` `trial` verified) | Standalone C++/GLES3 UI + C++ supervisor (`backends/directfb-launcher/`) + `app.json` native apps | Requires exact model/firmware root & declining OTAs ([SECURITY.md](SECURITY.md)) |

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/lanes-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/lanes.svg">
  <img alt="alvidaa launcher architecture: two primary lanes — Lane 1 external bridge (no root default) and Lane 4 DirectFB C++ (rooted flagship), plus a compact footer noting legacy Lane 3 Native Home fallback and Lane 2 on-TV bridge daemon." src="docs/img/lanes.svg" width="100%">
</picture>

<details>
<summary>Legacy &amp; compatibility lanes (Lane 3 fallback · Lane 2 daemon-only)</summary>

| Lane | Status | Where it runs | Notes |
| --- | --- | --- | --- |
| **3. Native Home** | Compatibility fallback | Vue/DOM component inside vendor `operation-ui` | Maintained for SoCs not yet verified on Lane 4 (`MTK9618`, `NT72690`, HiSilicon) and Vue/DOM variants (`Free My TV`, `deskbox-home`, `native-alvidaa`) |
| **2. On-TV bridge** | Retired as launcher *(daemon-only)* | `alvidaa-bridge` on TV loopback (`127.0.0.1`) | Maintained strictly as an optional on-TV loopback MQTT/HTTP daemon and Homebrew host (`bridge/`) |

</details>

Details: [docs/launcher/LANES.md](docs/launcher/LANES.md), [launcher/README.md](launcher/README.md), [tools/launcher-host/IMPLEMENTATIONS.md](tools/launcher-host/IMPLEMENTATIONS.md), and [docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md](docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md).

---

<a id="quickstart--the-launcher"></a>
## Getting started

Setup depends on your TV's firmware and whether you're staying no-root or using root — check **[Tested models](#tested-models)** for your exact model and firmware string first.

### Lane 1 — No-Root (external LAN bridge)

**What you actually need before starting:**
1. An always-on LAN host (Pi, NAS, or PC) with Python 3 and `openssl`.
2. The 2024 client certificate (`res/raw/client_mobile_android.p12`) extracted from the official **VIDAA Smart TV Android APK** (not bundled in this repo — see [01-mqtt-bridge.md](docs/models/50A51HUV/09.01O.P0813/findings/01-mqtt-bridge.md)).
3. Your TV's LAN IP and Wi-Fi MAC (`TV_MAC`). **Note for `09.60+` firmware:** direct in-browser self-install is often gated (`503 appconfig`) — use the reversible external-server workflow in [ALVIDAA-HOME-INSTALL.md](docs/launcher/ALVIDAA-HOME-INSTALL.md) instead of step 4.

<details>
<summary>Lane 1 setup commands (cert extraction, pairing &amp; server)</summary>

```sh
# 0. Clone this repo on your host (Pi / NAS / PC)
git clone https://github.com/carteakey/alvidaa && cd alvidaa

# 1. Extract the 2024 client cert from res/raw/client_mobile_android.p12 (VIDAA Android APK)
mkdir -p server/keys
openssl pkcs12 -legacy -in client_mobile_android.p12 \
  -passin pass:186e990688070325a1c4b0ce275d2388 \
  -clcerts -nokeys -out server/keys/vidaa_cert.pem
openssl pkcs12 -legacy -in client_mobile_android.p12 \
  -passin pass:186e990688070325a1c4b0ce275d2388 \
  -nocerts -nodes -out server/keys/vidaa_key.pem

# 2. Pair (TV displays a 4-digit PIN; type it when prompted)
cd server && python3 -m venv venv && ./venv/bin/pip install paho-mqtt
TV_MAC=<tv-wifi-mac> ./venv/bin/python pair.py <tv-ip>

# 3. Serve (one server per TV — paired MQTT identity is exclusive)
./venv/bin/python vidaa_server.py <tv-ip> 8765

# 4. On the TV browser: open http://<server-ip>:8765/
#    -> "+ INSTALL AS APP" -> OK -> restart TV -> open "Home"
#    (If 09.60+ returns 503 appconfig, see docs/launcher/ALVIDAA-HOME-INSTALL.md)
```

Live config lives in `server/config.json` (hide preset apps, rename tiles, toggle the watcher, or enable `"autoSwitch": true`). For an always-on Pi/systemd service, see [DEPLOY.md](docs/launcher/DEPLOY.md).

</details>

### Lane 4 — Rooted flagship (DirectFB C++/GLES3)

**What you need:** Root SSH access on a verified TV (currently `MTK9602` / `MTK9655`; see [Root](#root) and [docs/models/](docs/models/)), plus the prebuilt **`alvidaa-directfb-armv7.tar.gz`** bundle from [GitHub Releases](https://github.com/carteakey/alvidaa/releases/latest) (no cross-compiler required).

<details>
<summary>Lane 4 commands (RAM trial first, then persistent install)</summary>

```sh
# 1. Verify bundle checksum & sanity-check offline
sha256sum -c alvidaa-directfb-armv7.tar.gz.sha256
python3 backends/directfb-launcher/tv-runner/install-standalone.py doctor \
  --bundle alvidaa-directfb-armv7.tar.gz

# 2. Safe 15s RAM trial first (zero persistent writes; port 2222 for otaTest, 8008 for re_sshd)
python3 backends/directfb-launcher/tv-runner/install-standalone.py trial \
  --bundle alvidaa-directfb-armv7.tar.gz \
  --host <tv-ip> --port <2222|8008> --key <ssh-key> --known-hosts <known_hosts> --execute

# 3. Persistent install (auto-migrates legacy /var/local installs to /APPS/alvidaa)
python3 backends/directfb-launcher/tv-runner/install-standalone.py install \
  --bundle alvidaa-directfb-armv7.tar.gz \
  --host <tv-ip> --port <2222|8008> --key <ssh-key> --known-hosts <known_hosts> --auto-hook --execute
```

See [DIRECTFB-NATIVE-LAUNCHER.md](docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md) for full install, sideloading (`install-app`), and rollback details.

</details>

- **Guides:** [DEPLOY.md](docs/launcher/DEPLOY.md) (Lane 1 Pi/systemd) · [ALVIDAA-HOME-INSTALL.md](docs/launcher/ALVIDAA-HOME-INSTALL.md) (`09.60+` self-install) · [DIRECTFB-NATIVE-LAUNCHER.md](docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md) (Lane 4) · [IMPLEMENTATIONS.md](tools/launcher-host/IMPLEMENTATIONS.md) (Lane 3 fallback) · [BRIDGE_DEPLOY.md](docs/launcher/BRIDGE_DEPLOY.md) (Lane 2 daemon)

---

## Root

Root is **model- and firmware-specific**: the chain that works on a `50A51HUV` (`MTK9602`) does nothing on a `100U7Q` (`MT9655`) or a `50A6Q` (`Novatek`). Start at [docs/models/](docs/models/), match your model *and* firmware string character by character, and read [SECURITY.md](SECURITY.md) before touching anything.

```text
Reference MTK9602 chain (50A51HUV / 09.01O.P0813):
cert-gated MQTT ─► browser file bridge ─► ../ escape ─► unauth local API
    ─► rc.local boot hook ─► root at every boot ─► key-only SSH
```

Newer `09.09` / `09.60` / `09.62` builds use different paths (such as `basic/fetcher` → `superwatch` → `opkg postinst` + `re_sshd` service autostart, or Novatek `PFMCheck`) — see [EXPLOITS.md](docs/research/EXPLOITS.md) for every documented class, evidence grade, and known dead end.

> [!NOTE]
> Use `launcher/fingerprint-full.html` for 100% read-only checks. `launcher/recon.html` includes write probes and a legacy hook action — inspect it before use.

---

## Repo map

| Path | What lives there |
| --- | --- |
| `launcher/`, `server/`, `bridge/` | No-root web launcher (Lane 1), Python MQTT server, and optional on-TV Go loopback daemon (`bridge/`) |
| `backends/directfb-launcher/` | Lane 4 (rooted flagship) standalone C++/GLES3 launcher, supervisor, `app.json` sideloading, and software-TV emulator |
| `tools/launcher-host/` | Lane 3 native Home fallback (`native-alvidaa`, `Free My TV`, `deskbox-home`, rollback & verification) |
| `tools/vidaa-su/` | On-TV root daemon for a TV with neither SSH nor adb — one static armv7 binary, daemon and client in one ([guide](tools/vidaa-su/README.md)) |
| `tools/homebrew/` | [VIDAA Homebrew Channel](tools/homebrew/README.md) — hash-verified app tiles, binaries & daemons (`homebrew.py`), unifying with Lane 4 `app.json` & `sdl2-vidaa` |
| `tools/vidaa-adblocker/` | On-TV static Rust DNS filter (`127.0.0.1:53`) + merged ad/telemetry blocklist tooling ([guide](tools/vidaa-adblocker/README.md)) |
| `docs/models/<Model>/<FW>/` | **<!-- COUNT:GUIDES -->50<!-- /COUNT:GUIDES --> model- and firmware-specific guides**, evidence, and modding notes |
| `docs/research/` | `inventory.json`, `exploits.json`, [TESTED-MODELS.md](docs/research/TESTED-MODELS.md), [EXPLOITS.md](docs/research/EXPLOITS.md), and the patched-firmware playbook |
| `docs/launcher/` | Deployment guides, lane architecture ([LANES.md](docs/launcher/LANES.md)), and Android launcher comparisons |
| `docs/project/` | [STORY.md](docs/project/STORY.md) and the AI prompt ladder ([HACK-YOUR-OWN.md](docs/project/HACK-YOUR-OWN.md)) |
| [docs/README.md](docs/README.md), [AGENTS.md](AGENTS.md), [TODO.md](TODO.md) | Full docs index, AI session briefing, and open roadmap |

---

## Tested models

Compact scan — model / firmware / launcher / root / reporter. The full table with SoC, region, browser, and capability notes lives in [TESTED-MODELS.md](docs/research/TESTED-MODELS.md); both regenerate from `docs/research/inventory.json`.

<!-- INVENTORY:START -->
| Model | Firmware | Launcher | Root | Tested by |
| --- | --- | --- | --- | --- |
| 50A51HUV | 09.01O.P0813 | working | achieved | [@carteakey](https://github.com/carteakey) |
| 55S7NEVS | 09.60X.Q0609 (2026-06) | untested | achieved | [u/possibly_matt](https://reddit.com/user/possibly_matt) |
| 55A60LEVS | 09.60V.Q0612 (2026-07 EU_A) | untested | blocked | [u/Affectionate-End-601](https://reddit.com/user/Affectionate-End-601) |
| 43A60LEVS | 09.60V.Q0612 (2026-07) | working | untested | [u/Wing-Tsit-Chong](https://reddit.com/user/Wing-Tsit-Chong), unit owner |
| ? | 09.60V.Q0612 (build date unconfirmed) | untested | untested | [u/____dls](https://reddit.com/user/____dls) |
| 65U8HAU | V0000.06.29X.P0813 (AU) | working | blocked | [@MewX](https://github.com/MewX) |
| 65U7H | V0000.06.29X.P0813 (IN) | untested | blocked | [u/pavanjadhaw](https://reddit.com/user/pavanjadhaw) |
| HE40E5600FFWTS | V0100.01.00A.N0410 | untested | achieved | [@oOHiyoriOo](https://github.com/oOHiyoriOo) |
| 100U7Q | V0000.09.60I.Q0813 | untested | achieved | [@oOHiyoriOo](https://github.com/oOHiyoriOo) |
| 75UR9S | V0000.09.60W.Q0624 | untested | achieved | [@EvzenP](https://github.com/EvzenP) |
| 43E7DS | 09.60W.Q0612 | working | achieved | [@ryjr2ddznn-lab](https://github.com/ryjr2ddznn-lab), [@mattiacolombomc](https://github.com/mattiacolombomc) |
| 50A6Q | V0000.09.61B.Q0721 | untested | achieved | [@aadnaane](https://github.com/aadnaane) |
| 55A7KAU | V0000.09.09O.P1015 | working | achieved | [@JacksonDCollins](https://github.com/JacksonDCollins) |
| 75U8QTUK | V0000.09.60I.Q0813 (UK) | working | achieved | [@kingpandacc](https://github.com/kingpandacc) |
| 43A5LE | V0000.09.60A.Q0707 | working | untested | [@antmagl](https://github.com/antmagl) |
| 43E7NQ | V0002.09.60A.Q0707 | working | untested | LO (unit owner) |
| 43A5FE | V0010.09.09A.P0930 | working | achieved | [@gitgost-sa2](https://github.com/gitgost-sa2) |
| 55E7QTUK | V0000.09.09D.P1001 (UK) | working | achieved | [@damiennnnn](https://github.com/damiennnnn) |
| 32A35HUV | V0000.09.01O.P0814 | working | achieved | [@EmoFa](https://github.com/EmoFa) |
| 50A7HAU | V0000.06.12X.N1212 | untested | untested | [@gonzule](https://github.com/gonzule) |
| 55E75LEVS | V0000.09.61B.Q0704 | working | achieved | [@mustafaGlobal](https://github.com/mustafaGlobal) |
| 55U61KEVS; 75E86GAVS | V0000.09.62C.Q0924 | working | achieved | [@miramaki](https://github.com/miramaki), [@jaypaulb](https://github.com/jaypaulb), [@JustSchwendi](https://github.com/JustSchwendi), [@phaltmea](https://github.com/phaltmea), [@am1re](https://github.com/am1re) |
| 43A6K | V0000.09.09C.P0930 | working | achieved | [@Hlushok](https://github.com/Hlushok) |
| 65C350LE | V0000.09.09H.P0930 | untested | untested | [@VaheSaroyan](https://github.com/VaheSaroyan) |
| 50U7DSE | V0000.09.62N.Q0923 | working | achieved | [@roelven](https://github.com/roelven) |
| VS1165UD1_0400 | V0000.06.10S.N1222 | untested | untested | [@PureBreadBagel](https://github.com/PureBreadBagel) |
| 65A85QEVS | V0000.09.60A.Q0602 | working | achieved | [@LastThylacine](https://github.com/LastThylacine) |
| 55U67LEVS | V0000.09.60A.Q0707 (55U67LEVS) | untested | achieved | [unit owner](https://github.com/carteakey/alvidaa) |
| 75U7KQ; 65E86GEVS; 65A67GEVS | V0000.09.09O.P0930 | working | achieved | [@noctonca](https://github.com/noctonca), [@aleskxyz](https://github.com/aleskxyz), [@FloGerber](https://github.com/FloGerber) |
| 65A70LAVT | V0000.09.60A.Q0707 (65A70LAVT) | untested | achieved | [u/sl3yr84](https://reddit.com/user/sl3yr84) |
| 55U65QEVS | V0000.09.60A.Q0602 (55U65QEVS) | working | achieved | [@gwerneckp](https://github.com/gwerneckp) |
| 65U7NQTUK | 09.61B.Q0704 | blocked | untested | [@ponciusz](https://github.com/ponciusz) |
| 65U70QEVS | V0000.09.60I.Q0804 | working | achieved | [@jasimancas](https://github.com/jasimancas) |
| 100U7SAU | V02.09.50U.Q0311 | working | achieved | [@rtype-cpu](https://github.com/rtype-cpu) |
| 55A6NV | V0000.09.60L.Q0623 | working | achieved | [@TioLen](https://github.com/TioLen) |
| 85U7SE | V0000.09.62M.Q0921 | untested | achieved | [@vsinh14](https://github.com/vsinh14) |
| 65UR9S | V0000.09.60V.Q0618 | untested | achieved | unit owner |
| 43E7HQ | V0000.09.09G.P0930 | untested | achieved | [@AlexBsrd](https://github.com/AlexBsrd) |
| 85U75LEVS | V0000.09.61B.Q0704 (EU_B) | untested | achieved | [@vitokornelio](https://github.com/vitokornelio) |
| 55U61KEVS | V0000.07.50T.N1222 | untested | achieved | [@davidfeldner](https://github.com/davidfeldner) |
| 55U77SL | V0000.09.60B.Q0516 | working | achieved | [@Malifer1](https://github.com/Malifer1) |
| VS1140FE2_0407 | V0000.09.09R.Q0107 | untested | achieved | [@jasimancas](https://github.com/jasimancas) |
| 43Q60QUV | V0000.09.60L.Q0623 (43Q60QUV) | working | achieved | [@lhenr1que](https://github.com/lhenr1que) |
| 43E70QEVS | V0000.09.60W.Q0612 (43E70QEVS) | working | untested | [@SayanthD](https://github.com/SayanthD) |
| 55U70QEVS | V0000.09.60I.Q0804 (55U70QEVS) | working | achieved | [@crazz](https://github.com/crazz) |
| 55A56FEVS | V0000.06.12K.N1213 | blocked | untested | [@Bakanda07](https://github.com/Bakanda07) |
| 32A4Q | V0008.09.60U.Q0609 | working | untested | [@SiMo3373](https://github.com/SiMo3373) |
| 55M650ME | V0000.09.09C.P0930 (55M650ME) | working | achieved | [@SGNight](https://github.com/SGNight) |
| 55M650ME | V0000.09.62Q.Q1012 | working | achieved | [@SGNight](https://github.com/SGNight) |
| 50A6GV | V0015.09.01X.P0819 | working | achieved | [@JavToscano](https://github.com/JavToscano) |
| 70A6K | V0000.09.09K.P1124 | blocked | achieved | [@GabrielRoc](https://github.com/GabrielRoc) |
| 50A53FEVS_0006 | V0000.09.09F.P0930 | working | untested | [@elshorbagy38](https://github.com/elshorbagy38) |
| 55S7SA | V0000.09.60E.Q0516 (55S7SA) | untested | achieved | [@Eisenfisch](https://github.com/Eisenfisch) |
<!-- INVENTORY:END -->

**Report yours by PR, not issue** — run `python3 scripts/report.py` (or add a row to [inventory.json](docs/research/inventory.json) and run `scripts/gen-inventory.py`). Model report PRs are **docs + JSON only** (`./scripts/check.sh` enforces this).

---

## Maintainers

| Maintainer | Focus |
| --- | --- |
| [@carteakey](https://github.com/carteakey) | Project creator, core launcher, bridge, releases |
| [@JacksonDCollins](https://github.com/JacksonDCollins) | Lane 4 (DirectFB C++/GLES3 launcher & supervisor), Lane 3 scaffold |
| [@rtype-cpu](https://github.com/rtype-cpu) | Lane 4 MTK9655 & native ARMv7 app sideloading (`sdl2-vidaa` / `native-app-starter`) |
| [@MaxonT](https://github.com/MaxonT) | Native Home (Lane 3) |

## Contributors

<p class="contrib">
<a href="https://github.com/carteakey" title="carteakey — the project, 50A51HUV / MTK9602"><img src="https://github.com/carteakey.png?size=96" width="48" height="48" alt="carteakey"></a>
<a href="https://github.com/oOHiyoriOo" title="oOHiyoriOo — HE40 and 100U7Q guides and tooling"><img src="https://github.com/oOHiyoriOo.png?size=96" width="48" height="48" alt="oOHiyoriOo"></a>
<a href="https://github.com/EvzenP" title="EvzenP — 75UR9S / V0000.09.60W.Q0624"><img src="https://github.com/EvzenP.png?size=96" width="48" height="48" alt="EvzenP"></a>
<a href="https://github.com/ryjr2ddznn-lab" title="ryjr2ddznn-lab — 43E7DS / 43Q60SEVS, MTK9603"><img src="https://github.com/ryjr2ddznn-lab.png?size=96" width="48" height="48" alt="ryjr2ddznn-lab"></a>
<a href="https://github.com/MewX" title="MewX — 65U8HAU / V0000.06.29X.P0813, MTK9900 (VIDAA U6)"><img src="https://github.com/MewX.png?size=96" width="48" height="48" alt="MewX"></a>
<a href="https://github.com/damiennnnn" title="damiennnnn — 55E7QTUK / V0000.09.09D.P1001, MTK9603"><img src="https://github.com/damiennnnn.png?size=96" width="48" height="48" alt="damiennnnn"></a>
<a href="https://github.com/JacksonDCollins" title="JacksonDCollins — Lane 3 scaffold, Free My TV native Home, Lane 4 DirectFB C++/GLES3 launcher, native TV settings & App Groups (55A7KAU)"><img src="https://github.com/JacksonDCollins.png?size=96" width="48" height="48" alt="JacksonDCollins"></a>
<a href="https://github.com/Kingpandacc" title="Kingpandacc — 75U8QTUK native DOM Home"><img src="https://github.com/Kingpandacc.png?size=96" width="48" height="48" alt="Kingpandacc"></a>
<a href="https://github.com/EmoFa" title="EmoFa — 32A35HUV / V0000.09.01O.P0814"><img src="https://github.com/EmoFa.png?size=96" width="48" height="48" alt="EmoFa"></a>
<a href="https://github.com/antmagl" title="antmagl — 43A5LE / V0000.09.60A.Q0707"><img src="https://github.com/antmagl.png?size=96" width="48" height="48" alt="antmagl"></a>
<a href="https://github.com/gonzule" title="gonzule — 50A7HAU / V0000.06.12X.N1212"><img src="https://github.com/gonzule.png?size=96" width="48" height="48" alt="gonzule"></a>
<a href="https://github.com/aadnaane" title="aadnaane — 50A6Q / V0000.09.61B.Q0721 (Novatek aarch64)"><img src="https://github.com/aadnaane.png?size=96" width="48" height="48" alt="aadnaane"></a>
<a href="https://github.com/roelven" title="roelven — 50U7DSE / V0000.09.62N.Q0923"><img src="https://github.com/roelven.png?size=96" width="48" height="48" alt="roelven"></a>
<a href="https://github.com/miramaki" title="miramaki — 55U61KEVS / V0000.09.62C.Q0924"><img src="https://github.com/miramaki.png?size=96" width="48" height="48" alt="miramaki"></a>
<a href="https://github.com/jaypaulb" title="jaypaulb — 75E86GAVS / V0000.09.62C.Q0924"><img src="https://github.com/jaypaulb.png?size=96" width="48" height="48" alt="jaypaulb"></a>
<a href="https://github.com/LastThylacine" title="LastThylacine — 65A85QEVS / V0000.09.60A.Q0602"><img src="https://github.com/LastThylacine.png?size=96" width="48" height="48" alt="LastThylacine"></a>
<a href="https://github.com/aleskxyz" title="aleskxyz — 75U7KQ / free-my-tv-09o"><img src="https://github.com/aleskxyz.png?size=96" width="48" height="48" alt="aleskxyz"></a>
<a href="https://github.com/rtype-cpu" title="rtype-cpu — 100U7SAU OperationUI 9.05.00 native Home & bridge"><img src="https://github.com/rtype-cpu.png?size=96" width="48" height="48" alt="rtype-cpu"></a>
<a href="https://github.com/TioLen" title="TioLen — reversible external-server Alvidaa Home workflow (55A6NV)"><img src="https://github.com/TioLen.png?size=96" width="48" height="48" alt="TioLen"></a>
<a href="https://github.com/jasimancas" title="jasimancas — 65U70QEVS aarch64 MT9655"><img src="https://github.com/jasimancas.png?size=96" width="48" height="48" alt="jasimancas"></a>
<a href="https://github.com/vsinh14" title="vsinh14 — 85U7SE / V0000.09.62M.Q0921"><img src="https://github.com/vsinh14.png?size=96" width="48" height="48" alt="vsinh14"></a>
<a href="https://github.com/vrunk11" title="vrunk11 — 65UR9S / V0000.09.60V.Q0618"><img src="https://github.com/vrunk11.png?size=96" width="48" height="48" alt="vrunk11"></a>
<a href="https://github.com/mustafaGlobal" title="mustafaGlobal — 55E75LEVS / V0000.09.61B.Q0704"><img src="https://github.com/mustafaGlobal.png?size=96" width="48" height="48" alt="mustafaGlobal"></a>
<a href="https://github.com/Hlushok" title="Hlushok — 43A6K / V0000.09.09C.P0930"><img src="https://github.com/Hlushok.png?size=96" width="48" height="48" alt="Hlushok"></a>
<a href="https://github.com/VaheSaroyan" title="VaheSaroyan — 65C350LE / V0000.09.09H.P0930"><img src="https://github.com/VaheSaroyan.png?size=96" width="48" height="48" alt="VaheSaroyan"></a>
<a href="https://github.com/PureBreadBagel" title="PureBreadBagel — VS1165UD1_0400 / V0000.06.10S.N1222"><img src="https://github.com/PureBreadBagel.png?size=96" width="48" height="48" alt="PureBreadBagel"></a>
<a href="https://github.com/noctonca" title="noctonca — 65E86GEVS / V0000.09.09O.P0930"><img src="https://github.com/noctonca.png?size=96" width="48" height="48" alt="noctonca"></a>
<a href="https://github.com/gwerneckp" title="gwerneckp — 55U65QEVS / V0000.09.60A.Q0602 & HamService ACR analysis"><img src="https://github.com/gwerneckp.png?size=96" width="48" height="48" alt="gwerneckp"></a>
<a href="https://github.com/guyiyu" title="guyiyu — native-alvidaa input hiding and dock reordering"><img src="https://github.com/guyiyu.png?size=96" width="48" height="48" alt="guyiyu"></a>
<a href="https://github.com/MaxonT" title="MaxonT — native-alvidaa saved favorites first-frame hold"><img src="https://github.com/MaxonT.png?size=96" width="48" height="48" alt="MaxonT"></a>
<a href="https://github.com/JustSchwendi" title="JustSchwendi — V0000.09.62C.Q0924 report"><img src="https://github.com/JustSchwendi.png?size=96" width="48" height="48" alt="JustSchwendi"></a>
<a href="https://github.com/sinimiini" title="sinimiini — 43A5FE local-launcher checks"><img src="https://github.com/sinimiini.png?size=96" width="48" height="48" alt="sinimiini"></a>
<a href="https://github.com/ponciusz" title="ponciusz — 65U7NQTUK / 09.61B.Q0704"><img src="https://github.com/ponciusz.png?size=96" width="48" height="48" alt="ponciusz"></a>
<a href="https://github.com/AlexBsrd" title="AlexBsrd — 43E7HQ / V0000.09.09G.P0930 & switch-home script"><img src="https://github.com/AlexBsrd.png?size=96" width="48" height="48" alt="AlexBsrd"></a>
<a href="https://github.com/vitokornelio" title="vitokornelio — 85U75LEVS / V0000.09.61B.Q0704"><img src="https://github.com/vitokornelio.png?size=96" width="48" height="48" alt="vitokornelio"></a>
<a href="https://github.com/FloGerber" title="FloGerber — 65A67GEVS / V0000.09.09O.P0930 report & model profile"><img src="https://github.com/FloGerber.png?size=96" width="48" height="48" alt="FloGerber"></a>
<a href="https://github.com/davidfeldner" title="davidfeldner — 55U61KEVS / V0000.07.50T.N1222"><img src="https://github.com/davidfeldner.png?size=96" width="48" height="48" alt="davidfeldner"></a>
<a href="https://github.com/phaltmea" title="phaltmea — 65U6KE / V0000.09.62C.Q0924"><img src="https://github.com/phaltmea.png?size=96" width="48" height="48" alt="phaltmea"></a>
<a href="https://github.com/Malifer1" title="Malifer1 — 55U77SL / V0000.09.60B.Q0516"><img src="https://github.com/Malifer1.png?size=96" width="48" height="48" alt="Malifer1"></a>
<a href="https://github.com/lobobg8-hub" title="lobobg8-hub — 50C350LS / V0000.09.09M.P1124"><img src="https://github.com/lobobg8-hub.png?size=96" width="48" height="48" alt="lobobg8-hub"></a>
<a href="https://github.com/mattiacolombomc" title="mattiacolombomc — 43Q60SEVS (ITA) array-path read, boot root & native Home"><img src="https://github.com/mattiacolombomc.png?size=96" width="48" height="48" alt="mattiacolombomc"></a>
<a href="https://github.com/am1re" title="am1re — 55U8KQ / V0000.09.62C.Q0924 & OTA/DoH findings"><img src="https://github.com/am1re.png?size=96" width="48" height="48" alt="am1re"></a>
<a href="https://github.com/msyahidin" title="msyahidin — README readability improvements & lanes SVG diagram"><img src="https://github.com/msyahidin.png?size=96" width="48" height="48" alt="msyahidin"></a>
<a href="https://github.com/lhenr1que" title="lhenr1que — 43Q60QUV / V0000.09.60L.Q0623 & deskbox-home Lane 3 native Home"><img src="https://github.com/lhenr1que.png?size=96" width="48" height="48" alt="lhenr1que"></a>
</p>

Special thanks to **[@JacksonDCollins](https://github.com/JacksonDCollins)** for designing the Lane 3 Native Home scaffold (`Free My TV`), building the standalone DirectFB C++/GLES3 launcher and C++ supervisor (Lane 4) with full native TV settings and multi-model ABI support, and backporting App Groups into Lane 3.

See the full live list on [GitHub Contributors](https://github.com/carteakey/alvidaa/graphs/contributors). Native Home architecture is thanks to **JacksonDCollins** and **Kingpandacc**; community reports from [u/pavanjadhaw](https://reddit.com/user/pavanjadhaw), [u/possibly_matt](https://reddit.com/user/possibly_matt), [u/LulzTigre](https://reddit.com/user/LulzTigre), [u/sl3yr84](https://reddit.com/user/sl3yr84), u/Affectionate-End-601, u/Wing-Tsit-Chong, u/____dls, u/uzueta, and anonymous contributor [@gitgost-sa2](https://github.com/gitgost-sa2).

---

## Credits & safety

- **Prior art:** Inspired by [dumbtv](https://github.com/humblemuzzu/dumbtv) and [CleanMyTV](https://github.com/wingedpanther/cleanmytv) on Android/Fire TV ([comparison](docs/launcher/EXISTING-LAUNCHERS.md)). Built on the shoulders of [Bananamafia's hisensehax](https://bananamafia.dev/post/hisensehax/), [d3nd3/Hisense-mqtt-keyfiles](https://github.com/d3nd3/Hisense-mqtt-keyfiles), [Krazy998/mqtt-hisensetv](https://github.com/Krazy998/mqtt-hisensetv), [stevene1919/hisense_vidaa](https://github.com/stevene1919/hisense_vidaa), and [Zfinix/vidaa-launcher](https://github.com/Zfinix/vidaa-launcher) (mechanism reference only — independent implementation).
- **How this was produced:** Built in AI coding sessions (primarily **DeepSeek 4.1 Flash** and **GLM 5.3 Flash**, plus other models along the way).
- **Safety:** No read-only system partitions are written; verified boot stays locked and green. Changes are designed to be reversible, and `server/keys/` is gitignored — never commit device credentials or tokens.
- **Disclosure:** See [SECURITY.md](SECURITY.md) for security notes and the OTA tradeoff; see [docs/DISCLOSURE.md](docs/DISCLOSURE.md) for contributor publication boundaries.
