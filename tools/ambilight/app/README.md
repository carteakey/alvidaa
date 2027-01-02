# Ambilight app for the TV (43A5FE)

One root service on the TV captures the screen, applies the settings and drives
the LEDs: a **USB board** over serial (`output: "serial"`) or a **WLED strip**
over UDP DRGB (`output: "wled"` + `wledIp`/`wledPort`, port 21324 by
convention) — set from the settings page ("Lights output", "WLED address") or
in `config.json`. An **Ambilight** tile opens its settings page, which
works with the arrow keys, OK and the number keys.

Settings: on/off, TV picture, music or a fixed colour, brightness, saturation,
smoothness, LEDs per side, each side on or off, start corner, direction and a
side test. A side that is off keeps its LEDs in the count, so the other sides
do not shift. Set a side to 0 when no LEDs are glued there. Changes apply at once
and are saved in `config.json` next to the app.

## Music

"Show: Music" makes the strip react to the sound the TV is playing:

- **Picture + beat**: colours of the picture, brighter on the beat. Without a
  picture (protected video) it uses the fixed colour.
- **Pulse**: the fixed colour on the beat.
- **Spectrum**: bass at the bottom, treble at the top.
- **Disco**: blocks of random colour around the TV. On each beat they flash, turn
  by one block and one block changes colour. Every 8 beats all colours change and
  the direction reverses.

`audio-levels` reads the mixed sound and passes on only 16 loudness values, 47
times per second. No sound is stored or sent. It adapts to the volume. The service learns
the tempo (70 to 140 beats per minute) and predicts each beat, since a light that
reacts is always late. Without a clear beat it flashes on bass hits instead.
"Light timing" moves the flashes earlier or later. Silence
leaves a faint glow, and without any sound data the strip goes dark. It runs only
in this mode. Never stop it with `kill -9`: the driver has two capture slots and
does not free one by itself. See the
[audio finding](../../../docs/models/50A51HUV/09.01O.P0813/findings/16-ambilight-capture-research.md#audio-capture-through-mi_acap-43a5fe-2026-12-23).

## Board firmware

The app needs a board that accepts any LED count up to its maximum. Build once
with a high maximum and full range, since the app controls brightness:

```sh
ALVIDAA_LED_COUNT=300 ALVIDAA_COLOR_ORDER=NEO_RGB ALVIDAA_BRIGHTNESS=255 \
  AMBILIGHT_BUILD_DIR="$PWD/firmware/ambilight/flex300" tools/ambilight/build-arduino.sh
```

The older sketch accepts one exact count; the app then says that the board
refuses this number of LEDs. App brightness 50% on this firmware equals the
older firmware's 128/255.

## Install and remove

Requires the DirectFB launcher, the boot hook, BusyBox in `/var/local/tvtools`
and the [CH341 driver](../../usb-serial-ch341/README.md). `tools/ambilight/build.sh`
builds `hui-capabilities` and `audio-levels`; the launcher icon `firmware/ambilight/app_tile_ambilight.rgba`
is a 256x256 FRA2 conversion of `icon.svg` (`encode_fra_from_rgba` in
`tools/homebrew/native_app_pkg.py`).

```sh
TV_HOST=<ip> tools/ambilight/app/install.sh build      # tests, then the ARM binary
TV_HOST=<ip> tools/ambilight/app/install.sh install    # files, autostart, tile
TV_HOST=<ip> tools/ambilight/app/install.sh status
TV_HOST=<ip> tools/ambilight/app/install.sh uninstall
```

Install adds a marked block to `/var/local/otaTest.sh` and one row to
`Appinfo.json`, with backups of both. `touch /APPS/tiles/ambilight/disabled`
skips the next autostart. Log: `/tmp/alvidaa-ambilight.log`.

## How it behaves

- The page and API listen on `0.0.0.0:8871` by default (LAN-reachable — the point of the phone settings UI). `tv-deploy.sh` starts the app with `--addr $BIND:8871` where `$BIND` is read from `config.bind` next to the settings file; bind to `127.0.0.1` keeps the page loopback-only. Only literal-IP/`localhost` Host headers are accepted (DNS-rebinding protection); the "LAN access" row in Setup toggles this and rebinds at once (the supervisor restarts the app).
- The "LAN access" toggle only applies under the tv-deploy.sh supervisor (run.sh reads config.bind and restarts the app). The launcher-tile service (service/run) always binds 127.0.0.1; use the SSH port-forward.
- Capture runs only while the lights follow the picture and a board is connected
  or the page is open. The vendor availability check stays in force: protected
  video gives no picture and the strip goes dark.
- The service runs as root for the capture library and the serial port.

## Status

Music mode was installed on the 43A5FE on 2026-12-23. All three styles followed
live sound for a few seconds each with the board connected, and the sound reader
stopped cleanly afterwards. Still to check: HDMI, protected apps, mute and volume,
and long sessions. Disco was installed later that day. On the TV it was only seen
during silence (faint glow); the beat was checked on a PC with a made-up rhythm.
The previous version is kept on the TV as
`ambilight-app.bak-pre-music` and `config.json.bak-pre-music`; restore both
together, since the older app rejects the "music" setting.


Installed on the 43A5FE on 2026-12-21. Seen there: supervised start, board
connected, 90 LEDs following YouTube at 20 frames per second, about 4% of one
core for the service (capture not measured separately). Settings page checked in
desktop Chromium only. Still to check on the TV: the tile and remote keys,
autostart after a power cycle, and waking from real suspend (more than five
minutes off).

The LEDs go dark with the TV screen. The service follows the "Switch backlight
off/on" lines in the vendor log `/var/log/log.txt`; checked with one power cycle.
