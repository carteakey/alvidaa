# Modding notes — 50A6GV / V0015.09.01X.P0819

Operational summary of the root chain exercised on this unit. Everything
lived on writable partitions; verified boot was untouched throughout, and
the hook/tools were removed before returning the TV to normal use (see
Teardown).

## Boot hook (`/var/local/otaTest.sh`, hook v14 from `launcher/hookinstall.html`)

Runs from `rc.local` on every **real** boot — standby does not re-run it, so
the first activation needs a full power cycle (unplug or a hardware switch,
not a remote "restart"). Order: kill-switch check (`hook.off`) → early
alvidaa-bridge start loop (pidof-guarded) → network wait → `tvtools.tar.gz`
fetch over bash `/dev/tcp` (skipped if already present) → untar + chmod →
authorized_keys write → firewall holes for 2222/2323/8770 (re-applied every
15 s for the first 3 min, in case `iptables` state resets) → `telnetd` on
2323 → `dropbear` on 2222 → an immortal watchdog that respawns both and
re-checks the kill switch every 30 s.

## tvtools (built for this report, not reused from another model)

`/var/local/tvtools/`:

- **busybox** — built from upstream source (not a prebuilt/Debian binary),
  `zig cc -target arm-linux-musleabihf`, `CONFIG_STATIC=y`, `CONFIG_TELNETD=y`.
  Needed three local fixes to compile clean under this toolchain — see
  README.md divergence 2 (`CONFIG_TC` off, SHA-NI hwaccel off, `trylink`'s
  `--warn-common`/`-Map` flags stripped). Final binary: static ARM EABI5,
  ~1.3 MB unstripped(ish), `telnetd` applet present.
- **dropbear 2026.94** + **dropbearkey** — built via the same `zig cc`
  target as `tools/e7qtuk/dropbear-build.sh` (the script runs unmodified;
  the TV's 32-bit `armv7l` userland needs the `arm-linux-musleabihf` target,
  not `aarch64-linux-musl`). The three TV patches from `tools/a6q/` apply
  unchanged (shells check, pubkey perms, `get_user_shell` → `/bin/sh`).
  Port 2222, `-D /var/local/roothome -s` (key only, no password path).

## SSH key — do not reuse the sample in the repo

`launcher/hookinstall.html` as checked into the repo ships a **placeholder**
fetch host (`192.168.0.85:4444`) and a **sample SSH public key**
(`alvidaa-tv-root`). Both must be edited before running the installer:

1. Point the `exec 3<>/dev/tcp/…` line at a LAN host you control, serving
   `tvtools.tar.gz` on that port (a one-shot raw TCP send of the tarball
   bytes is enough — no HTTP needed).
2. Generate your own keypair (`ssh-keygen -t ed25519`) and replace the
   `echo '...' > authorized_keys` line's public key with yours.

Using the key already in the file would give whoever holds its private half
root SSH to your TV. This reporter generated a fresh keypair and kept the
private half under `server/keys/` (gitignored), never committed.

## Kill switch / teardown (exercised on this unit)

```
touch /var/local/hook.off && reboot        # stock behaviour, disarms the hook
rm -f /var/local/otaTest.sh
rm -rf /var/local/tvtools /var/local/roothome
# reboot — accepting the next OTA also reverts all of the above
```

## Gotchas (device-verified)

- Dropbear/telnetd sessions run with **no `PATH`** (same as every other
  09.01-generation unit in this repo) — `id`, `uname` fail with
  "command not found" until invoked via `/var/local/tvtools/busybox <applet>`
  or the repo's `server/tv` wrapper, which exports a working `PATH` first.
- Standby ≠ power cycle: the hook will not fire, and no amount of waiting
  helps, until the TV is actually power-cycled (unplug, or a hard
  off/on if the unit has one).
- Building busybox from source with `zig cc` is viable and avoids depending
  on a third-party prebuilt binary, but needs the three fixes above — none
  of them are TV-specific, they are purely toolchain/musl mismatches in
  upstream busybox's `tc` applet, SHA hardware-acceleration path, and
  `scripts/trylink`'s GNU-ld-specific flags.
