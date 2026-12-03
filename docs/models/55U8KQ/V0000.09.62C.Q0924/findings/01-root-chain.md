# 01 — Root chain replay (2026-12-03)

The chain recorded for
[55U61KEVS on this build](../../../55U61KEVS/V0000.09.62C.Q0924/findings/01-root-chain.md)
replayed without a new primitive. This file records what this unit answered.
The fingerprint was read from probe pages on 2026-11-28; the root run was on
2026-12-03.

## Fingerprint

| Field | Value | Where it was read |
| --- | --- | --- |
| Retail model | 55U8KQ | the set's own marking (owner) |
| Internal model, serial type | `55E86GEVS`, `55E8GE` | browser user agent `Model/VIDAA-MTK9618 VIDAA/9.0(Hisense;SmartTV;55E86GEVS;MTK9618/V0000.09.62C.Q0924;UHD;55E8GE;)`; `Hisense_GetDeviceInfo` `serialType` |
| Firmware | `V0000.09.62C.Q0924` | `Hisense_GetDeviceInfo` `softwareVersion`; `/APPS/ModelInfo.ini` `SwVersion`; Settings → Support → About |
| Build | `C.Q0924.9.61.00-a20260922t`, extended `X0003.W01.Y01.J01` | Settings → Support → About, read by the owner |
| VIDAA | `U09.62` | `vowOS.tvinfo.getOSVersion()` |
| SoC | MTK9618 | `Hisense_GetDeviceInfo` `chipsetName`; `/APPS/ModelInfo.ini` `SocModel`; `critical.ini` `ChipVersion` |
| Region, country | `EU_A`, `UKR` | `Hisense_GetDeviceInfo` `region`; `critical.ini` `CountryStrAcr`; `/OAD/AppUpgradeSwitch.json` `country` |
| Kernel | `Linux 5.4.302 #1 SMP PREEMPT Thu Sep 24 00:29:46 CST 2026 aarch64` | `uname -a` over root SSH |
| Binaries that ran | static ARMv7 EABI5 hard-float | dropbear, dropbearkey, and BusyBox run; an aarch64 build was not tried |
| Browser | Chromium 111, `Chrome/111.0.0.0 Odin/111.5563.5.1`, aarch64 user agent | TV browser, 2026-11-28 |
| `transport_protocol` | not read on this unit | — |

The retail name is the owner's. The binaries row records what the owner
built and ran. `transport_protocol` was not read. The remaining rows are
values the TV reported.

## Fetcher write (verified)

A page served from a plain HTTP server on the LAN starts `basic/fetcher` over
the local bridge socket and calls its `fetchFile` API with a URL, a target
directory and a permission value. Two writes were made:

- the FaaS helper into
  `/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/functions/fetch/`. The page tried
  the `basic` package path first; it was accepted, and the two `system`
  package candidates were never needed.
- the installer package to `/APPS/installer.ipk`.

The page server logged both replies on 2026-12-03 (06:44:55Z for the probe
run, 06:46:13–14Z for the install run): `sw2.js -> true "download finished"`
and `installer.ipk -> true "download finished"`.

Over root SSH the same day: the helper is 1,316 bytes and the package
288,004 bytes, both owned by uid 314 (`UhisPhoenix`), and the package's
sha256 equals the host build's (table below).

For reading back, `hiutils.fileRead` with mode 6 and a path relative to
`/APPS` returned the installer log. That is a read inside the mode base. `..`
traversal was not tried on this unit.

## Command ids (verified)

Before anything was installed, the probe page sent two requests that change
nothing: an install of a path that does not exist, and an uninstall of a
package that is not installed. Each reply is a 4-byte little-endian length
followed by text.

```
install (82), bogus path          060000003830313a2d31   6 bytes: 801:-1
uninstall (83), not installed     050000003830323a30     5 bytes: 802:0
```

82 reaches the package manager and fails on the missing file; 83 succeeds
trivially. The ids are 82 = install and 83 = uninstall, as on 55U61KEVS and
55E75LEVS.

The socket is reachable from the service uid: `/var/run/superwatch_socket`
is `srw-rw---- root superwatch`, `/etc/group` has `superwatch:x:616`, and the
persistence service's process (uid 314) lists 616 among its groups.

## postinst (verified)

The installer log, read from the TV 2.5 s after the install trigger
(06:46:33Z):

```
INSTALLER-MINIMAL
--- uid/caps ---
Uid:	0	0	0	0
Gid:	0	0	0	0
CapEff:	0000003fffffffff
```

The package database afterwards: `re.installer` 1.0.0, `Architecture:
mtk9618`, `Status: install user installed`.

## Root SSH (verified)

`ssh -p 8008` with the owner key gives `uid=0(root) gid=0(root)` and
`CapEff: 0000003fffffffff`. The session PATH is
`/usr/sbin:/usr/bin:/sbin:/bin`, and `/APPS/shell` holds `/bin/bash`. The
daemon's command line, read from `/proc`, is `dropbear-root -s -r <hostkey>
-p 8008 -P <pidfile>`: `-s` forbids password logins. The listener is on
`0.0.0.0:8008`.

## Build notes (host side)

The owner built the kit from upstream sources before touching the TV and
verified it in a separate pass before packaging it.

| Artifact | Size (bytes) | sha256 |
| --- | --- | --- |
| Dropbear 2022.83, `dropbear` | 329,464 | `5dcf2acd8df252656fafa17006cdbd2de536e4c1b97eb254fe1ee5acfb23fb02` |
| Dropbear 2022.83, `dropbearkey` | 193,808 | `57339d3feb8b783f8efce1258ca6ab529a00f5313a9499cde83c8d916ee188dc` |
| BusyBox 1.36.1, `defconfig` plus `CONFIG_STATIC=y` | 1,406,216 | `a95e9dbfbe078edc0620cf1f71bd3492dd7bdfcba5e313e0f06a82c6855220ff` |
| Installer IPK (re-checked on the TV) | 288,004 | `91dfcb0f25a36127d4e59acc61d802449a8551be83fb72ef7582a247613f240b` |

Configured with `--host=arm-linux-musleabihf --disable-zlib --disable-syslog
--disable-lastlog --disable-utmp --disable-wtmp --disable-utmpx
--disable-wtmpx CFLAGS="-Os -static" LDFLAGS="-static -no-pie"`. The patches
are the two the
[100U7Q guide](../../../100U7Q/V0000.09.60I.Q0813/README.md) documents: the
`fill_passwd()` fallback in `common-session.c`, and `/etc/shells` replaced by
`/APPS/shell` in the stripped binary. A full-tree diff against the pristine
tarball showed `common-session.c` as the only source difference.

For the next builder:

- **Toolchain.** Bootlin `armv7-eabihf--musl--stable-2024.05-1` (gcc 13.3.0,
  binutils 2.41). Debian's armhf GCC was tried first and stopped at
  `crypt() not available`, because its sysroot has no `libcrypt.a`.
- **Size is not a check.** It moves with the toolchain: 329,464 bytes here,
  433 KB for the zig/musl aarch64 build recorded on 65U70QEVS. Compare
  `readelf -A` output and the source diff instead.
- **`-s` works here.** `localoptions.h` was left at its defaults, so password
  auth is compiled in and `-s` is what turns it off at run time. The 75E86GAVS
  note in the inventory row describes the other variant, built with
  `DROPBEAR_SVR_PASSWORD_AUTH 0`, where the flag does not exist. Both end up
  key-only.
- **The `/etc/shells` patch offset is build-specific.** It was 305,648 in
  this build and is a different number in the 100U7Q record. Search for the
  string; do not reuse a recorded offset.
- **Configure lies about cross-compiling** when qemu's binfmt handler is
  active ("checking whether we are cross compiling... no"). The output is
  still 32-bit ARM; confirm it with `file` and `readelf`.

## A note on the published installer script

[`tools/u7q/scripts/make_installer.py`](../../../../../tools/u7q/scripts/make_installer.py)
generates a `postinst` whose bash-presence branch puts `echo` and `printf` on
one line with no separator between them. The output redirection belongs to
the `echo`, so `/bin/bash` is never appended to `/APPS/shell` as its own
entry. The [`ur9s` sibling script](../../../../../tools/ur9s/scripts/make_installer.py)
has the two as separate commands. This comes from reading the two scripts;
the `u7q` output was not run on this unit. The installer used here kept them
separate, and `/APPS/shell` contains exactly `/bin/bash`.

## Against the 55U61KEVS record

Unchanged: the command ids, the socket group, the `postinst` capabilities,
port 8008, and the order of the steps. Different: the timings and the install
reply (this unit timed out; that record's marker shows `install=[91:0]`; see
[02](02-boot-persistence.md)), how the pages were opened (see
[03](03-pages-and-runtime.md)), and the toolchain used for the binaries.
