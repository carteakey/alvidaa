# Lane 2: root SSH on 55A6NV / 55A60QUV

**Status:** CONFIRMED live on the owner's TV, 2026-11-29. **Scope:** Hisense
55A6NV (reported platform model `55A60QUV`), MTK9603, VIDAA 9.0,
`V0000.09.60L.Q0623`, ARMv7 userland. Do not apply this runbook to a different
firmware or model without rechecking each assumption.

## Result

The Lane 1 FaaS fetcher runs as uid 314 and can stage a standard IPK. The TV's
Superwatch operation 82 then installs it; the package `postinst` runs as root.
The IPK places a statically built ARMv7 Dropbear and the notebook's **public**
key under `/APPS/.alvidaa-lane2ssh`, then starts key-only root SSH on TCP 2222.
On this run, the root shell returned `Uid: 0 0 0 0` from
`/proc/self/status`. The firewall status limited new TCP 2222 connections to
the notebook at `192.168.15.99`.

At initial installation, the daemon had no boot hook and root SSH was
available for the current boot only. A persistent re-arm hook was added and
verified after a cold boot on 2026-11-30; see
[finding 08](./08-boot-persistent-root-ssh.md).
The private client key remains on the notebook at
`server/keys/tv_root_ed25519`; the package contains its matching public key.

## Follow-up SSH connection

On 2026-11-29, the owner connected directly from the notebook to TV
`192.168.15.30:2222` using `server/keys/tv_root_ed25519`. SSH presented host
key fingerprint `SHA256:M5LWKzonhU4FTb7JYA1xmtZvirXEsQ0cKuE7oOte66w`; after
the stale `known_hosts` entry was removed, the owner accepted the new key and
reached the root shell. The shell banner reported
`t-apollo-dev-2102-linux-83-001-243-001-309-U96-IR-mtk16587-12`. The owner
confirmed the system information screen still reports
`V0000.09.60L.Q0623` (see [firmware fingerprint](./01-firmware-fingerprint.md)).

`id` is not installed in that shell (`-sh: id: command not found`), but
`cat /proc/self/status` showed `Uid: 0 0 0 0` and `Gid: 0 0 0 0`. A connection
attempt to notebook IP `192.168.15.99:2222` was refused, as expected: `.99` is
the permitted client address, while `.30` is the TV host. The host-key change
was accepted by the owner; its cause was not independently established.

## Evidence and failure analysis

- `/var/local` is mounted `rw,nosuid,nodev,noexec`; `chmod +x` cannot make the
  known direct `rc.local` launch of `/var/local/otaTest.sh` work. The hook was
  absent. Do not use this path for this firmware.
- The browser `fileWrite` / “INSTALL AS APP” route is denied by `appconfig`
  (`503 client request permission check error`). The Lane 1 fetcher works as
  uid 314, but is not itself root.
- Superwatch operation 82 is the working privilege boundary. Older records
  showed root `postinst` execution followed by failure because a binary was
  placed on `noexec` `/var/local`; the corrected package runs from `/APPS`.
- First package attempt was malformed: one gzip tar instead of a Debian IPK.
  `opkg` rejected it before `postinst` (`Failed to extract control.tar.*`).
  The working archive is `ar` with exactly `debian-binary`, `control.tar.gz`,
  and `data.tar.gz`.
- The malformed attempt left `/tmp/ipk_install_status` with only
  `[tv.vidaa.app.alvidaa.ssh]step:opkg_install`. The installer now clears this
  exact status only if it is older than two minutes and there is no
  `/tmp/ipk_install_result`; any other collision stops the install for review.
- After the successful operation, `/tmp/ipk_install_result` existed but was
  empty (0 bytes), while the status file said `step:finish`. The installer
  reported Dropbear running, the port was listening, and SSH returned uid 0.
  Treat an empty result file as inconclusive; use the full verification below.
- The TV does not have `id` in the SSH command PATH. Use shell built-ins to
  read `/proc/self/status`; `server/tv` also supplies a usable PATH for ordinary
  commands, but does not add missing applets.
- Opkg leaves the three package data files under
  `/APPS/pkgs/APPS/.alvidaa-lane2ssh` after this successful install; the
  `postinst` copies them to `/APPS/.alvidaa-lane2ssh`. The preflight now treats
  that extraction directory as an existing-install collision on a later run.
  Do not delete or overwrite it as a retry shortcut.

## Reproduction scope and teardown

This finding records the observed package-install boundary and the successful
root SSH result as of 2026-11-29. Build and installer artifacts are not
included in this model report. Current boot-persistence status and rollback
steps are in [finding 08](./08-boot-persistent-root-ssh.md). The root SSH
confirmation and system fingerprint are recorded above and in
[finding 01](./01-firmware-fingerprint.md).
