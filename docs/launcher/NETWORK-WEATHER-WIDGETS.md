# Network status badge + weather widget — feasibility report

**Status:** host implementation complete; hardware verification pending (2026-12-19)
**Scope:** the DirectFB native launcher (Lane 4, `backends/directfb-launcher/`)
**Related:** [DIRECTFB-NATIVE-LAUNCHER.md](DIRECTFB-NATIVE-LAUNCHER.md),
[FUTURE-WANTS.md](../../backends/directfb-launcher/FUTURE-WANTS.md),
[LANES.md](LANES.md)

Owner ask: a network connection-type icon in the top-right corner of the home
screen (Wi-Fi glyph when Wi-Fi is connected, Ethernet glyph when RJ45 is
connected) and a weather forecast in the right section, pulled from the
internet with auto-discovered region.

## TL;DR

| Feature | Difficulty | New TV-side components | Verdict |
|---|---|---|---|
| Network icon (top-right) | **Easy** — all hard parts already exist | None | Strongly feasible, ~100–200 lines C++ |
| Weather widget (right section) | **Medium** — needs one new LAN fetch lane | None (uses the existing LAN server) | Feasible; the one genuinely new piece is a minimal HTTP GET in the native binary |

Both are pure additions inside the launcher binary + one server endpoint →
fully reversible per the design law (rollback = restore the previous binary,
same as every Lane 4 update). No firmware, OTA, or never-touch surface is
involved.

---

## 1. Network connection icon — "easy, mostly plumbing"

### What already exists (the expensive parts)

- **Live network state is already readable in-process.**
  `NativeSettingsRpc::readNetworkState()`
  (`backends/directfb-launcher/native_settings_rpc.hpp:777`) reads four keys
  off the TV's model RPC:
  - `kilby.sl2.i32.network.enum.networking` → **1 = Ethernet, 2 = Wi-Fi**
  - `kilby.sl2.i32.network.enum.link` → **0 = Connected**, 1 = Configuring,
    2 = Connecting, 3 = Login failed, **4 = No internet**, 5 = Not connected,
    6 = Error, 7 = WPS error, 8 = Communicating, 9 = Config error
  - `kilby.sl2.str.network.ip-address` and `kilby.sl2.str.network.ssid`

  This is hardware-verified — it is what the read-only `NetworkStatus`
  settings contract (`"Wi-Fi (<SSID>): Connected"` / `"Ethernet: Connected"`)
  already renders on real units.
- **The RPC layer is alive for the whole launcher session.** `settings_rpc`
  is created with the model service at ownership grant
  (`backends/directfb-launcher/native_replacement.cpp:2166–2170`) and lives
  as long as the launcher owns the screen — exactly when the home view is up.
  A home-screen badge is therefore an in-process read, not a new TV
  component.
- **Models without the key degrade cleanly**: the existing capability gate
  (`supported()`, `native_settings_rpc.hpp:577`: `abi_.type(...)==1`) already
  hides the contract when a model lacks the RPC key → the badge just doesn't
  render there.
- **Draw surface**: `Shell` renders a 1920×1080 FMTV2 canvas (GLES3). The
  clock sits top-**left** (`backends/directfb-launcher/alvidaa/shell.cpp:325`,
  at 112,56); the top-**right** corner is empty today. `Canvas` has
  `rect`/`gradient`/`text`/`image` primitives.
- **Icon pipeline**: assets are staged `.rgba` files resolved at catalog
  refresh (`backends/directfb-launcher/alvidaa/app_icons.hpp`). The pack has
  no Wi-Fi/Ethernet glyphs yet — that is the only missing art (two tiny
  `.rgba` files via the existing `assets.cjs`/`make.py` pipeline, or drawn as
  rects).

### What needs building

1. A bounded injection callback on `Shell` — same pattern as the existing
   `deviceInputs(json)` / `notifyText()` ("fixed-contract, bounded callbacks"
   per `backends/directfb-launcher/alvidaa/shell.hpp:35`). Suggested:
   `networkStatus(json)` carrying `{type: wifi|eth|none, link: 0–9, ssid, ip}`.
2. `native_replacement.cpp` polls `readNetworkState()` every ~5–10 s on its
   existing tick/deadline architecture and injects it.
3. Shell draws the icon top-right, tinted by link state (green = Connected,
   amber = Configuring/Connecting, grey = Not connected, red = Login
   failed/Error), with an optional tiny "Wi-Fi (SSID)" text on focus.
4. Host tests in the existing `test_native_*.py` style.

**Caveats:** the read goes through the settings RPC gate, which is
ownership-aware — fine, since the badge only shows while the launcher owns
the UI. Link-state enum values can vary slightly per model, so gate on the
existing capability check and hide rather than guess.

**Estimate:** small — one evening of work including tests and two icon
assets.

---

## 2. Weather forecast with auto-discovered region — "medium, and the architecture decides itself"

Three repo constraints shape the design:

- **A. The native binary has no HTTP stack.** Clean-room C++, zero
  sockets/curl/TLS anywhere in `alvidaa/` or `supervisor/`. Cross-compiling a
  TLS stack against the TV's armv7 libstdc++ is possible but heavy and
  against the clean-room grain.
- **B. Ground rule: the TV must never see the open web** (DNS-blocked browser
  lane, AGENTS.md). The established pattern is **LAN-server proxy** — and the
  server *already fetches remote content*: `server/vidaa_server.py` has an
  iconcache lane (urllib, 8 s timeout, on-disk cache, per-key locks, lines
  ~395–420).
- **C. Good news: the weather art already ships.** The asset pack
  (`firmware/directfb-launcher/alvidaa-ui-app-icons/assets/`) contains a full
  glyph set: `symbol_sunny`, `symbol_partly_cloudy_day/night`, `symbol_cloud`,
  `symbol_rainy`, `symbol_thunderstorm`, `symbol_snowflake`, `symbol_foggy`,
  `symbol_clear_night`, `symbol_sunrise/sunset`. **Zero new art needed** —
  just map forecast condition codes → existing symbol keys. (The repo's own
  notes already anticipate this — "weather/picks render offline until the
  worker suite is ported" — so offline-render-from-cache is the expected
  behavior.)

### Recommended architecture

**Server side (easy, ~1–2 h):** new `/api/weather` on `vidaa_server.py`, a
direct copy of the iconcache pattern:

- Upstream: **Open-Meteo** — free, no API key, no signup; current conditions +
  daily forecast JSON.
- Cache the JSON ~15–30 min on disk (gitignored, like `iconcache/`) so
  launcher polls never hammer upstream.

**Region auto-discovery — three-tier fallback:**

1. **Geolocate the server's own outbound public IP** (the server runs on the
   home internet, so its WAN IP ≈ the owner's city/metro — genuine
   zero-config). Query a free IP-geolocation service once, cache ~24 h. Only
   lat/lon ever leaves the box — no MAC/serial/device codes, per SECURITY.md.
2. **TV-side country key** via the existing model RPC (the tuner-profile code
   already detects a country string,
   `native_settings_rpc.hpp:297` `detectTunerProfile`) — coarse,
   country-level, but needs no internet for detection.
3. **Manual override** in `alvidaa-prefs.json` (the TV-side prefs pipeline
   with `validatePrefs` already exists) — also the escape hatch if
   auto-detection lands in the wrong metro.

**TV side (the one new syscall surface, ~0.5–1 day):** a minimal
**plain-HTTP GET worker** in `native_replacement.cpp` (which already owns
threads, deadlines and the event loop):

- LAN IPv4-literal only, no DNS, no TLS — consistent with the existing
  `sideLoadedTiles: "local"` policy that restricts tile URLs to
  LAN/loopback literals.
- Worker thread with ~3 s timeout + refresh timer (~10 min); never blocks the
  render loop; result injected via the same bounded-callback pattern as
  section 1 above.
- Last-good JSON cached in the state dir → **renders from cache when the
  server or internet is down** (graceful "—" or hide).
- ~150–300 lines of careful C++; needs host tests like the existing suite.

**UI (easy, ~2–4 h):** the right section of the home layout has free margin
at 1920×1080 — a right-side card near the clock row or beside the INPUTS
dock: existing weather glyph + temperature + condition text, optionally a
3-day mini strip. Gate behind a pref (`alvidaa_show_weather`) following the
existing prefs conventions.

### Notes & risks

- **No conflict with the AccuWeather app (id 15)** — that is launching the
  vendor web app tile; this is an in-launcher widget. Both can coexist.
- **One-MQTT-server-per-TV rule untouched** — no new MQTT session anywhere.
- **Reversibility**: launcher binary rollback (staged `.bak-pre-*` pattern
  already in use on the 43A5FE) + deleting the server endpoint.
- **Document it**: the LAN-fetch lane would be new for the native binary, so
  it belongs in `docs/launcher/DIRECTFB-NATIVE-LAUNCHER.md` + a findings
  entry per repo discipline.
- **If this is ever wanted on the web launcher too** (`launcher/next` r5):
  even easier there — it already has a top-right status pill and can call
  `fetch('/api/weather')` plus `Hisense_GetNetworkInfo()` directly from the
  page. But for DirectFB, the plan above is the way.

### Bottom line

- **Network icon: do it first — it's nearly free.** The data path is
  hardware-verified and already in the binary; it is injection + draw + two
  icon assets.
- **Weather: very doable, ~1–2 days total**, with the LAN-server proxy as the
  only sane lane (and the weather glyphs already shipped). The auto-discovery
  via the server's WAN IP gives true zero-config region detection; the prefs
  override covers edge cases.

Suggested order when implementation is green-lit: network badge first (no new
network surface at all), then the `/api/weather` endpoint, then the native
fetch worker + widget.
## Implementation (2026-12-19)

The native Home settings now include **Weather forecast** (off by default).
When enabled, the launcher resolves the approximate city via its public IP
using [ipapi](https://ipapi.co/api/) and fetches current conditions and a
three-day forecast directly from [Open-Meteo](https://open-meteo.com/en/docs).
The native worker loads the TV's libcurl and verifies HTTPS certificates against
the public CA bundle packaged as `weather-ca.pem`. Requests are confined to
the two hard-coded HTTPS endpoints, with redirects and proxies disabled.

The **Weather server** row defaults to **Internet (automatic)**. An optional
LAN IPv4 address and HTTP port override is available for testing, including
the standalone `python3 server/weather.py --host <LAN-IP>` feed. Clearing the
address returns to internet mode. The server accepts an explicit location via
`ALVIDAA_WEATHER_LOCATION='51.5074,-0.1278,London'`.

The UI retains its last valid forecast on disk for up to 24 hours, marks older
conditions as cached, and refreshes about every ten minutes. Turning the widget
off stops future fetches. The two native HTTPS requests each have a five-second
timeout; LAN testing has a four-second end-to-end deadline.

The Nordic Fjord wallpaper follows the forecast's current daylight flag when
weather is enabled and the forecast is no more than 30 minutes old. With
weather disabled or unavailable, it switches at 07:00 and 19:00 local TV time.
The original twilight photograph is used at night and the matching sunny
fjord photograph during the day. The wallpaper also updates on the idle screen.

The network badge uses the existing serialized settings adapter's cached
`NetworkStatus` read, with a typed connection mode and the existing link enum.
The full enum includes connected via DHCP/static (10/11) and WPS errors (12–15).
Unsupported models hide the badge. The network and Bluetooth glyphs use
antialiased 256×256 transparent assets. Bluetooth counts unique live Bluetooth
HID addresses and connected audio profiles 4/5 from the vendor settings list.
Multiple interfaces and address formatting differences collapse to one device.
The Hisense VIDAA remote (HID vendor/product `000d:3838`) is excluded from
the count, including any duplicate vendor-list record for that address.
The forecast uses the packaged material weather symbols, with a translucent
panel aligned to the top-right of the clock row. Both widgets pan with Home.

Validation: the host parity tests cover the toggle, numeric endpoint editor,
forecast cache expiry and both connection types. The settings adapter suite,
mocked weather provider tests, localhost HTTP transport check and repository
checks passed. The native ARM candidate in
`firmware/directfb-launcher/alvidaa-ui-widgets/` passes the existing TV C++ ABI
check against the captured libstdc++ and requires GLIBC through 2.28.

Controller support uses the supervisor's read-only Linux joystick devices. The
D-pad and left stick control direction, A selects, B goes back, and Start goes
Home while the launcher owns the screen. App ownership disarms the launcher
controller input until neutral. This preserves application use of the controller.
