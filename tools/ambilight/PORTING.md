# Porting ambilight to a new Hisense VIDAA TV

Checklist for moving the ambilight pipeline (`tools/ambilight`) to a TV that is
not one of the already-verified models. Every step below was exercised on the
MTK9602 family (65U67KEVS `V0000.09.09A.P0930`, 43A5FE M7332) unless marked
otherwise; the rest is inference from the vendor capture research
[docs/research/11-screen-capture.md](../../docs/research/11-screen-capture.md)
and the model READMEs.

The pipeline has three movable parts:

1. **capture** — `hui-capture.c` probes and streams RGB24 from the vendor
   `libHui.so` display pipeline (`--auto` tries types 16 composed, 1 video,
   3 OSD).
2. **renderer** — `alvidaa-ambilight` (from `ambilight.c`) turns 160×90 frames
   into per-edge LED colours, with `--offset/--reverse/--gamma` for layout
   calibration. Destination `IP PORT` sends WLED DRGB UDP.
3. **app** — `app/` (Go) serves the remote-friendly settings page on
   `127.0.0.1:8871` and can drive the strip itself (WLED DRGB from
   `config.json`, or a USB serial board).

## 1. Capability probe (before anything else)

With root SSH up (`ssh -p 2222 root@TV`):

```sh
# does the vendor capture library exist, and which types are available?
TV /usr/local/bin/hui-capture --available
# composed video+OSD is type 16; try them all if 16 is refused
TV ./hui-capture --type 16 --one-frame --size 160x90
```

- `libHui.so` must be in `LD_LIBRARY_PATH` or one of the searched vendor paths
  (`/vendor/lib`, `/vendor/lib/utopia`, `/basic/lib`, `/usr/local/lib`, …).
  The TV app sets `LD_LIBRARY_PATH` in `captureLibraries` (`app/main.go`).
- `--auto` probes 16 → 1 → 3 and keeps the first whose
  `HUI_ScreenCaptureAvaliable()` returns 0. If the bitmask says the type is
  missing, the vendor build does not offer it.
- **Alpha check is enforced**: a frame with zero non-zero alpha samples is
  rejected (`capture returned no valid alpha samples`). Some vendor lanes
  return fully transparent buffers when the display is idle — retry with a
  busy screen (UI or video) before concluding the type is broken.
- `--size WxH` defaults to 160x90 RGB24 which the renderer and the app expect.
  Other sizes are allowed (the renderer takes `--raw W H`), but keep the app's
  `frameW/frameH` constants in `app/leds.go` in sync — or the sampling regions
  will be wrong.
- **exit 3** after a good run means "one capture failed after a good run"; the
  app restarts the capture process on exit 3 immediately, other codes wait
  one second (`app/engine.go keepRunning`).

## 2. Colour lane: swap

`hui-capture.c` assumes BGRA→RGB with R in the high byte
(`pixels[4px+2]` red). If the strip colours look inverted (red shows blue),
add `--bgr`. Verify with a known-colour test card on screen: pure red screen
should sample `255 0 0`. The framebuffer ambilight on 65U67KEVS needed exactly
this check (`fbcap` fourth argument `swap`).

## 3. glibc version of the TV

`build.sh` builds the renderer **static musl** (standalone) and the capture
probe **dynamic glibc 2.31** because it must `dlopen` the vendor's glibc DSOs.
If the TV is older than glibc 2.31, retarget:

```sh
zig cc -O2 -target arm-linux-gnueabihf.2.17 ... hui-capture.c -ldl
```

Check the TV's glibc with `TV /lib/libc.so.6` (or `cat /proc/version` and the
build date in `/etc/version`). A static probe does not work: `dlopen` of the
vendor DSOs resolves the TV's libc at runtime regardless.

## 4. BusyBox PATH trap

The root shell is a minimal `/bin/sh`; **system BusyBox is not on PATH** —
call `/var/local/tvtools/busybox` by absolute path everywhere (deploy script
`--busybox`, run.sh). `md5sum`, `base64`, `sed` may not exist in PATH either;
use the staged BusyBox by absolute path inside remote commands.

## 5. rc.local network trap

`rc.local` runs `/var/local/otaTest.sh` before the LAN interface settles
(`lo` is up long before the LAN). The hook must not depend on the network at
boot; the ambilight block only starts the local supervisor, which retries
on its own. Verified trap on 65U67KEVS: a bare `/dev/tcp` connect in a
subshell leaks its descriptor — open it in the main shell if you must probe.

## 6. Which capture lane the model offers

- **HUI direct** (`libHui.so` `HUI_ScreenCapture`): the fast lane, ~20 fps at
  160×90 on MTK9602 (type 16 composed). Preferred.
- **screenshot tool** `/usr/local/bin/screenshot`: queue-limited, ~0.3–0.45
  fps, broke outright after first use on 65U67KEVS — **not a lane**.
- **framebuffer** `/dev/fbN`: only the OSD layer; fullscreen video never
  appears (`fb1` UI-only on 65U67KEVS). An fb-based ambilight reads black
  during video. Only useful when libHui is absent.
- **M7332 `hui-capabilities.c`**: the older probe for the 43A5FE lane; keep
  it when the new board is that family, otherwise `hui-capture.c` covers it
  (`--available` argv is compatible).

## 7. Layout calibration

`--test-sides` lights top red / right green / bottom blue / left yellow with
LED 1 white (renderer), or the settings page "Side test" (app). Then:

1. Count LEDs per side; set TOP RIGHT BOTTOM LEFT.
2. Find the DI end: rotate with `--offset N` (renderer) or corner+direction
   (app: `corner` tl/tr/br/bl × `clockwise`) until the white LED 1 sits at the
   physical data-in end.
3. If the order runs the wrong way around, `--reverse` (renderer) or flip
   `clockwise` (app).
4. `--gamma G` (renderer) for the brightness curve; the app has brightness/
   smoothing in settings.
5. Hyperion-style `offset`+`reverse` from an old config collapse into one
   rotation plus a mirror in the renderer; the app can only rotate by corner
   (coarse). Use renderer mode when the strip start does not sit at a corner.

## 8. Deploy

```sh
tools/ambilight/tv-deploy.sh --tv <IP> --dest <WLED-IP> TOP RIGHT BOTTOM LEFT
# renderer mode with calibration flags:
tools/ambilight/tv-deploy.sh --run-mode renderer --offset 67 --reverse --gamma 1.5 ... 
# app mode (settings page over SSH port-forward):
ssh -p 2222 -L 8871:127.0.0.1:8871 root@<TV>
```

`tv-deploy.sh` uploads binaries base64 over SSH (no SFTP) with md5 read-back,
plants the `BEGIN/END ALVIDAA_AMBILIGHT` block in `/var/local/otaTest.sh` with
a backup, and starts the supervisor. Kill-switch: `$APP_DIR/disabled` (the
install directory of the deploy).

## 9. Verifying on the TV

- `hui-capture --auto --stream 100` prints `frames=... fps=...` on stderr with
  stats; every frame must have alpha samples or it exits non-zero.
- UDP listener on the host is blocked by UFW for incoming UDP from LAN: verify
  with a docker port forward (`-p 21324:21324/udp`) or loopback on the TV with
  `busybox nc -u -l -p 21324 > /var/local/cap.bin` while the renderer pipes to
  `127.0.0.1`.
- The settings page listens on `0.0.0.0:8871` by default (LAN-reachable). `tv-deploy.sh` starts it with `--addr $BIND:8871` where `$BIND` comes from `config.bind` next to the settings file; bind to `127.0.0.1` keeps the page loopback-only. Only literal-IP/`localhost` Host headers are accepted, so DNS-rebinding cannot reach it. The "LAN access" Setup row toggles this and rebinds immediately (the supervisor restarts the app).
