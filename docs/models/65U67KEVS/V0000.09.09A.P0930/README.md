# 65U67KEVS / V0000.09.09A.P0930 — root via the stock `otaTest.sh` hook, ambilight over WLED verified (MTK9602, EU/ESP)

**Status:** verified on the contributor's own unit on 2026-12-31: browser
file-bridge reads and writes, root at every boot through the stock
`rc.local` → `/var/local/otaTest.sh` hook (cold boot), and the **ambilight
pipeline over WLED DRGB** working end-to-end from the TV itself. RemoteNow
pairing was not exercised. SSDP `transport_protocol` was not read (see Open
items). A software reboot (`/bin/reboot`) was attempted later and left the
unit powered off without coming back on in this session, so persistence was
re-verified on cold boot only.

> **Applies to `65U67KEVS` (MediaTek MTK9602, armv7l, region EU_A/ESP) running
> `V0000.09.09A.P0930`** (kernel `4.19.79+` built 2025-09-30, VIDAA OS U09.09,
> UI engine `hisenseUI`). This is the same `09.09x.P0930` build family as the
> [43A6K](../../43A6K/V0000.09.09C.P0930/README.md) (`09.09C`),
> [43E7HQ](../../43E7HQ/V0000.09.09G.P0930/README.md) (`09.09G`) and
> [75A61GEVS](../../75A61GEVS/V0000.09.09A.P0930/README.md) (`09.09A`); the
> chain below is the 43A6K one, replayed unchanged on another board of the
> family. No other model was tested.

> **Contributed by [@antoniocifu](https://github.com/antoniocifu).** Own
> device, LAN-local, done with an AI coding session following
> [AGENTS.md](../../../../AGENTS.md) and the 43A6K / 43E7HQ / 75A61GEVS guides.

## What the chain rests on

Same family as the 43A6K / 43E7HQ / 75A61GEVS. Nothing here is new as a
method; what is new is that the `09.09A` letter of the build keeps every
property open on this unit.

1. **The browser file bridge escapes its base with `../`.** `fileRead` /
   `fileWrite` (mode 6, `writedata`) from an ordinary page opened in the stock
   TV Browser resolve against `/APPS/` and accept `../`. Reads of
   `/etc/rc.d/rc.local`, `/proc/*` and `/sys/fs/selinux/enforce` succeed;
   text writes under `/var/local` succeed and read back byte-identical.
2. **The stock `rc.local` still executes `/var/local/otaTest.sh` as root.** The
   "OTA auto test" block (`chmod +x` then run in background) is present and
   uncommented on this build, so one text file under `/var/local` becomes root
   code at the next boot.
3. **SELinux is not enforcing.** `/sys/fs/selinux/enforce` reads `0`.
4. **Root persists across a cold boot (brief mains pull (~10 s)).** After the hook
   ran at boot and planted the key-only SSH listener, the same listener was
   re-established and `id` returned `uid=0(root)` after the unit was unplugged briefly (~10 s) and plugged back in. A subsequent software reboot left the
   unit powered off without coming back on in this session, so persistence was
   re-verified on cold boot only.

## What was measured

| Claim | Evidence | Source |
| --- | --- | --- |
| Firmware `V0000.09.09A.P0930`, chip `MTK9602`, model `65U67KEVS` | verified | `Hisense_GetFirmWareVersion()`, `Hisense_GetChipSetName()`, `Hisense_GetModelName()` from the read-only bridge probe |
| Browser Chromium 111 (`Linux armv7l`) | verified | page user agent |
| `../` traversal, read | verified | `fileRead` of `../etc/rc.d/rc.local`, `../proc/version`, `../etc/passwd` from a TV Browser page |
| `../` traversal, write under `/var/local` | verified | write → read-back → byte-identical match of the hook file |
| `rc.local` runs `/var/local/otaTest.sh` as uid 0, early | verified | hook log: executed at uptime ≈ 6 s (system clock still at 2000-01-01) |
| Root persists across cold boot | verified | root shell reachable again after a brief mains pull (~10 s); `uid=0(root)` |
| SELinux not enforcing | verified | `enforce` = `0` |
| Ambilight capture of composed video+OSD at ~20 fps, streamed from the TV to a WLED receiver | verified | HUI capture (type 16, VIDEO_OSD) 160×90 RGB24 piped into the renderer and streamed over UDP to a WLED receiver; owner confirmed the strip follows on-screen video |
| SSDP `transport_protocol` | untested | not read this session |

## Traps on this build (recorded the same day)

1. **The vendor screenshot tool is not a lane.** `/usr/local/bin/screenshot
   <dir> <name> <type>` produced one good capture and then stopped writing
   any file (exit 0, nothing on disk, even after a 15 s wait and retries
   across types 0–4). This matches the sibling docs' warning that the PNG lane
   tops out at a fraction of a frame per second — on this unit it also broke
   outright after first use. Use the direct HUI capture path instead.
2. **The Linux framebuffers only see the OSD.** `/dev/fb1` carries the UI/OSD
   layer; fullscreen video never appears in it (an fb-based ambilight reads
   black during video). Video must come from the vendor capture pipeline
   (`HUI_ScreenCapture`, capture type 16 = composed video+OSD).
3. **A stock dropbear rejects root here.** `/etc/passwd` gives root the shell
   `/usr/local/scripts/rootlogin.sh`, which is not in `/etc/shells`, so a
   vanilla dropbear refuses the login ("User 'root' has invalid shell") and
   exits before auth. The same check also rejects a key placed under a
   world-writable directory. Both checks live in the dropbear source and are
   what the sibling models' patched static builds skip.
4. **System BusyBox is not on `PATH`.** A root shell over SSH starts with a
   minimal `/bin/sh` and no `od`, `nohup`, `tail` etc. in `PATH`; the staged
   BusyBox under `/var/local` must be called by absolute path (this matches
   the 43E7HQ trap list).
5. **Network is not up when `rc.local` runs the hook.** `ifconfig` reports
   `lo` ready long before the LAN interface settles; the hook must wait on
   a fixed delay or probe the network itself (a bare `/dev/tcp` connect in
   a subshell also leaks/closes its descriptor — open it in the main shell).

## Ambilight over WLED (verified on this unit)

The full ambilight pipeline was verified working from the TV itself: the HUI
capture (type 16, VIDEO_OSD) streams 160×90 RGB24 at ~20 fps into the
`tools/ambilight` renderer, which emits WLED DRGB over UDP to a WLED receiver
driving a frame around the screen; strip start corner and direction were
mapped with a rotation plus a mirror of the renderer's clockwise order. Real
video follows on the strip — YouTube included. DRM-protected playback staying
dark is the vendor capture pipeline's documented behaviour (see the repo's
screen-capture research); it was not probed on this unit.

Per-setup tuning (strip geometry, brightness curve) stays out of this report
and belongs to the ambilight tooling discussion.

No lane-3 or lane-4 launcher work has been done on this unit yet.

## Caveats and honesty

- `transport_protocol` is **not confirmed** on this unit; the SSDP descriptors
  were not read this session.
- `Hisense_GetOSVersion` was not re-read; the MTK9602 P0930 family reports
  U09.09.
- The root chain was verified on one cold boot plus several operational boots; a long-term (weeks) persistence soak was not done.
