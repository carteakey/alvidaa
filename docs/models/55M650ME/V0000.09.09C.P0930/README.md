# 55M650ME — V0000.09.09C.P0930 (VIDAA U09.09) — fingerprint + write proof

![The 55M650ME running the alvidaa native Home: the wallpaper across the whole screen, the network pill with the address painted out, the clock, and the app row along the bottom](img/tvos-desktop.jpg)

**Status (2026-12-08, later the same day):** fingerprint, bridge read/write
primitives, the **root chain**, the **firmware dump** and the **resolver
change** are all **verified on the owner's own unit**. The staged hook ran as
uid 0 after a power cycle, the whole eMMC (42 partitions, 3.61 GiB) was
dumped and hashed, the **ad/telemetry file edits are applied**, a **DNS
filter now runs on the TV**, and the **repo's own launcher is installed as
the TV's main launcher** (install → rollback → install all verified). See
finding 06 (*root daemon dns lane and native home*).

> **The findings are not published.** They are kept in the working
> tree under `findings/` and are referenced below by number and title.

> **Applies to `55M650ME` (Toshiba, brand `TOSHIBA`) running
> `V0000.09.09C.P0930`, VIDAA `U09.09`, SoC **MTK9602** (armv7l), kernel
> `4.19.79+` built 2025-09-30.** The firmware string is identical to the
> [43A6K](../../43A6K/V0000.09.09C.P0930/README.md) — same `09.09x.P0930`
> build family — but a different model, so the two rows are kept apart by
> the inventory id qualifier.

Owner-confirmed measurements live in
finding 01 (*fingerprint and write proof*) and
finding 04 (*mounts partitions and lanes*).
The root-method triage — the cited exploit-db entry, the public VIDAA
exploit survey, and the per-method verdict for this unit — is in
finding 03 (*root method triage*).

The **firmware map**, the ad/telemetry surface and the launcher-install lane
are in
finding 05 (*firmware map and debloat*),
with the machine-readable partition table in
[firmware-map.json](firmware-map.json).

What was **built, applied and verified** on this unit afterwards — the DNS
filter that runs on the TV, the debloat in place, the root daemon's
adb-shaped command lane, the SSH-free host transport, and the native Home
install with its rollback cycle — is in
finding 06 (*root daemon dns lane and native home*).

The **tvOS Home variant** — the new lane-3 component built and installed on
this unit, the two defects the switch script had (one of them an install
lockout, one a black Home after a rollback), what the Cobalt engine can
actually do in CSS, and this build's key map and network contract — is in
finding 10 (*tvos home variant and switch defects*).

The **single firmware image** — the 42-partition dump assembled into one
file at the device's true offsets, the contiguous layout behind it, and the
owner-run restore lane that puts a partition back — is in
finding 11 (*single image and restore lane*).

The **wider tier and what it costs** — that the hagezi `pro` tier
(230 791 hosts) answers at the **same 0.750 ms of CPU per query** as
`light` (the lookup is a label walk, so the list size does not enter
it), that the tier costs 9.4 MB of RSS and 730 ms of parse instead,
and that the parse no longer stops the resolver (it happened under the
write lock: a DNS query waited **1.297 s** for it; now it is built
outside the lock) — is in
finding 22 (*the pro tier and what it costs*).

The **VIDAA vendor list** — that the blocklist made for VIDAA (the
ipanalytics Hisense-VIDAA-DNS-Clean-TV-Blocklist, 148 hosts) is
**inert on this TV** (the TV's own map holds no `hismarttv.com` at all,
and the resolver logs name none of its hosts), that it is merged anyway
as a **second pinned layer** because it is the only public list that
knows the `hismarttv.com` family the EU/EM/NA models use, that **two
of its hosts are services** on other models by this repo's own findings
and are subtracted, and that the mirrors of the TV's own services (the
store, the accounts, the voice, the launcher, the messaging) are
protected as well — is in
finding 23 (*the vidaa list and what it changes*).

The **DNS manager, audited** — that a blocked host got `::` for AAAA
while the host-side lane and the redirect path answered NODATA, that a
redirect file written *after* the daemon started was never read (and a
command-line redirect died with the first reload), that any peer on the
LAN could answer a query, that the query threads were unbounded, and
that the host-side lane never re-read the policy it shares with the TV —
what was fixed and what was left alone — is in
finding 24 (*the dns manager audited*).

The **clock and the timezone** — that the TV's home screen showed the wall
clock an hour ahead of the workstation's because the factory timezone file is
the **Myanmar-market** one (BURT, UTC+06:30) and not because the clock was
wrong (the UTC clock was exact to the second), that **NTP cannot fix an
offset** but keeps the clock honest all the same, and that the zone is now
**detected from the TV's own public IP** (the keyless `ipapi.is` answer is a
flat JSON with one `timezone` field, and the TV's own zoneinfo file is put in
place) with a daily lookup budget so the API is never leaned on — is in
finding 26 (*the clock and the timezone*).
The **Home's clock** — that the Home screen was an hour out even after the
system zone was right, because it read the **vendor SDK's** clock, which
answers with the TV's **market** zone (Myanmar, +06:30) stamped as if it
were UTC, while the engine's own Date follows the system zone; that busybox's
`ntpd -q` returns *without* setting the clock, so the sync runs the form that
does, detached and capped; and how the Home's source is bundled, swapped and
measured — is in
finding 27 (*the home clock was the market clock*).
The **TV at idle** — what the vendor's services and our own daemons cost,
the two leftover app processes that were eating more CPU than the engine
and the 152MB they held, the services that are not to be touched, and the
load average that means nothing on this SoC — is in
finding 17 (*what runs on this tv and what can be taken away*).

## What the chain rests on

1. **The stock TV Browser exposes a file bridge that escapes `/APPS/` with
   `../`.** `HiUtils_createRequest("fileRead"/"fileWrite", {mode: 6})`
   from an ordinary page reaches `/etc`, `/proc`, `/sys` and
   `/var/local`. **Verified** on this unit: `../proc/version` returns the
   real kernel string, `../etc/rc.d/rc.local` returns 4189 bytes, and
   `../var/local/<scratch>` was written and read back byte-identical.
2. **The write primitive works under `/var/local`.** **Verified**: write →
   read-back → byte-identical compare → teardown-to-empty → re-verify. The
   bridge does **not** create parent directories, so a write must target a
   directory that already exists (`../var/local/` does; a made-up
   subdirectory does not).
3. **The stock `rc.local` executes `/var/local/otaTest.sh` as root.**
   **Verified and exercised**: the hook was staged through the bridge, the
   owner power-cycled the set, and it ran as uid 0 at ~45 s of uptime
   (`Uid: 0 0 0 0`, `CapEff: 0000003fffffffff`, `Seccomp: 0`).
   It opens three channels: a reverse `/bin/sh` over bash `/dev/tcp`, a
   file-bridge command slot, and the **vidaa-su** daemon on TCP 2323
   (LAN-scoped, static armv7 musl Rust, 439 660 bytes).
4. **SELinux is not enforcing.** **Verified**: `../sys/fs/selinux/enforce`
   reads `0`, and the bridge process context is
   `user_u:object_r:unconfined_process`.

Preconditions 1-4 are the same set the 43A6K / 43E7HQ chains rest on, all
four measure true here, and the chain has **now run on this unit**.

## What was measured

| Claim | Evidence | Source |
| --- | --- | --- |
| Firmware `V0000.09.09C.P0930`, VIDAA `U09.09`, MTK9602, model `55M650ME`, brand `TOSHIBA` | verified | `Hisense_Get*` from the read-only fingerprint page |
| `../` traversal, read | verified | `fileRead` of `../etc/rc.d/rc.local`, `../proc/version` |
| `../` traversal, **write** under `/var/local` | verified | write → read-back → compare → teardown; see findings §4 |
| `fileWrite` does **not** create parent directories | verified | first probe: `ENOENT` on `/APPS/../var/local/<new-dir>/<file>` |
| `rc.local` runs `/var/local/otaTest.sh` as uid 0 | **verified** — hook staged, owner power cycle, uid 0 at ~45 s uptime | TV report `recon-20261208-140321.json`; over the channel: `Uid: 0 0 0 0` |
| SELinux not enforcing | verified | `enforce` = `0`, context `unconfined_process` |
| No `fileDelete` / `fileRename` | verified | bridge API exposes only read/write; a scratch file can be emptied, not unlinked |
| RemoteNow pairing | **not tested** | mTLS enforced at the TLS layer; the genuine `CN=VidaaAppAndroidV01` cert is not in `server/keys/`. Not needed for the file-bridge lane |
| SSDP `transport_protocol` | **not read** | this unit's `dd.xml` carries no such field |
| `/var/local` mount flags | **verified** | `rw,seclabel,relatime` — **no `noexec`**, so the stock hook exec works (findings 04) |
| eMMC partition table | **verified** | `mmcblk0` = 3866624 blocks (~3.69 GiB), 42 partitions `mmcblk0p1`…`p42` + 6 `dm-*` (findings 04) |
| Partition → mount map | **verified** | 19 of 42 partitions mounted; `/` = `mmcblk0p20` (squashfs), `/APPS` = `p41`, `/var/local` = `p39`, `/OAD` = `p42` (findings 05) |
| Superwatch socket / root `ipk_install.sh` / `/var/local/etc` | **verified present** | `ENXIO` (socket), script readable with a `#!/bin/bash` shebang, dir exists — fallback lanes + rootless DNS write (findings 04) |
| Root at boot | **achieved** | hook v8 staged at `/var/local/otaTest.sh`; runs as uid 0 every boot; it calls the two services' own boot files (`vidaa-su-service.sh`, `vidaa-adblocker-service.sh`) |
| Firmware dump | **done** | 42 partitions, 3 873 572 352 bytes (3.61 GiB), sha256 per image, 183 s |

## Teardown

| Residue | Teardown |
| --- | --- |
| Root hook | empty `/var/local/otaTest.sh`; a non-empty `/var/local/hook.off` disarms it without editing the script |
| su daemon | kill the pid in `/var/local/vidaa-su.pid`; delete `/var/local/vidaa-su` |
| Resolver | rewrite `/var/local/etc/resolv.conf` to the vendor default |
| iptables | `iptables -D OUTPUT …` for the four REJECT rules |
| Domain map | restore `/var/local/alvidaa/backup/domain_list.json.orig` |
| Native Home | `MODE=rollback` in `switch-home-55m650me.sh` restores the stock `app.js` and **clears** the JS cache — the engine regenerates it. Restoring the pristine cache instead left the vendor Home black (findings 10 §3) |
| Bridge scratch | none left — the 0-byte probe file was deleted from a root shell during the cutover (findings 25) |
| The dump | nothing on the TV — it was a read |
| The single image | `firmware/55m650me/55m650me-V0000.09.09C.P0930.img` (gitignored) — delete freely, but it is the only copy of this unit's firmware and it carries the device identity |

## Next steps

1. **Debloat the writable layers** — the map and the log service
   (finding 05 (*firmware map and debloat*) §4). The firmware images themselves are
   never written: dm-verity would fail and the boot would break.
2. **The native Home is installed** — over the root channel, not SSH:
   this unit has no OpenSSH, so the install runs through the su transport
   (`native-install.cjs … --transport su --no-watcher`). The **tvOS**
   variant is the one on the TV; see findings 10. The first run still needs
   `--force` — a variant pairing is only listed as verified after a real
   install/rollback cycle.
3. **Decide the OTA posture** before touching any UI bundle, per the
   repo rule that OTA endpoints are frozen first.

The per-lane verdicts, the traps inherited from the sibling build, and the
teardown path are in
finding 03 (*root method triage*).

## Launcher scope

The **RemoteNow pairing** lane is not tested on this unit: it needs the
genuine VIDAA app certificate, which is absent from `server/keys/` — see
findings §7.

The **native Home** lane needs no pairing and is **installed on this unit**:
`tools/launcher-host/models.json` has a `55m650me` profile with the pinned
stock bundle hashes, `tools/launcher-host/switch-home-55m650me.sh` is the
switch script for this build, and the candidates build against the pinned
stock bundle. This unit has **no OpenSSH**, so the transport is the root
channel (`--transport su`); see findings 05 §5 and findings 10.

**The switch script has to be pushed by hand after any edit.** The TV's copy
is only refreshed by `bootstrap`, so a repo-side fix does not reach the TV
until it is pushed — that is how the install lockout in findings 10 §2
survived the first fix attempt.
