# Lane 2 after reset: permissions and execution restrictions

**Date:** 2026-11-29. **Device:** Hisense 55A6NV / platform model 55A60QUV,
MTK9603, VIDAA `V0000.09.60L.Q0623`. The TV had been reset and Lane 1
reinstalled.

## Confirmed measurements

- The FaaS function `basic/fetcher` runs as `uid=314`, `gid=314`. A temporary
  module successfully created, read, and removed `/var/local/.alvidaa-lane2-probe`;
  no test file remained.
- The same process read `/proc/mounts`. After reset, `/var/local` is mounted
  `rw,nosuid,nodev,noexec`; `/APPS` is `rw,nosuid,nodev` without `noexec`. The
  roots of both mounts show mode `777`; `/APPS/pkgs` belongs to uid 314 and has
  mode `751`.
- `/proc/cpuinfo` confirms ARMv7. `/usr/local/bin/busybox` is an ELF32 ARM
  EABI5 binary. `/bin/sh` points to `/openbox/bin/bash`; `/etc/shells` does not
  exist. The root entry in `/etc/passwd` uses the vendor shell
  `/usr/local/scripts/rootlogin.sh`.
- `/etc/init.d/rcS` invokes `/etc/rc.d/rc.local`. That script checks for
  `/var/local/otaTest.sh`, runs `chmod +x`, and then executes the file directly.
  The hook was absent (`ENOENT`) when inspected.
- Since `/var/local` is `noexec`, the current `rc.local` flow cannot execute a
  script directly from there, even after `chmod +x`. Proving that this
  directory is writable does not prove that Lane 2 is installed.
  **Follow-up (2026-11-30):** direct execution remains blocked, but executing
  through a symlink in `/var/local` whose target is on executable `/APPS` was
  tested successfully. The resulting root SSH boot hook is documented in
  [finding 08](./08-boot-persistent-root-ssh.md).
- Browser `fileWrite` is still rejected by `appconfig` (observed during
  installer v13). FaaS writes do not remove this gate: they run in another
  process without root privileges.
- The local package `launcher/outputs/alvidaa-doom.ipk` contains only the web
  game files; it has neither `dropbear` nor `dropbearkey`. It is not a source
  for those executables, even though older scripts expected them.
- Installer records from this project show that Superwatch operation 82
  reached `opkg` and ran `postinst` as root. The earlier `-1` reply came after
  that: `/tmp/ipk_install_result` records a `Permission denied` error when
  executing `/var/local/alvidaa-doom/dropbearkey`. This confirms that the
  privileged installation route works; the failure was caused by `noexec`.
- `PackageInstall.js`, read directly from the TV, confirms the call
  `sendMsgToSuperwatch(cmd, "82", sessionId)`. The observed framing is a
  4-byte little-endian header followed by
  `<sid>:82:<sid>;<ipk>;<package>;<options>`.
- The current Doom package is separate from the temporary SSH setup; it
  contains the WebAssembly game and does not provide the SSH components.

## Confirmed conclusion

`appconfig` blocks direct writes from the browser, but does not block package
installation through Superwatch. The FaaS function writes as `uid=314`, and
the known boot hook points to a `noexec` mount, so the traditional hook does
not work. On this unit, Superwatch operation 82 ran `postinst` as root and
installed static ARMv7 Dropbear under `/APPS`. A real SSH login confirmed
`Uid: 0 0 0 0` in `/proc/self/status`.

## Blockers and failures to avoid repeating

- The first IPK was created as a single `tar.gz`. `opkg` rejected it before
  running `postinst` (`Failed to extract control.tar.*`). The required Debian
  IPK format is an `ar` archive containing `debian-binary`, `control.tar.gz`,
  and `data.tar.gz`.
- That attempt left `/tmp/ipk_install_status` containing only
  `[tv.vidaa.app.alvidaa.ssh]step:opkg_install`. Preflight correctly stopped.
  After confirming that `/tmp/ipk_install_result` did not exist, the content
  exactly matched the failed attempt, and the file was more than two minutes
  old, the preflight module removed only that stale state.
- After the successful installation, `/tmp/ipk_install_result` was empty
  (0 bytes), while `/tmp/ipk_install_status` ended with `step:finish`. The
  installer status reported Dropbear active and the root login succeeded. Do
  not rely on an empty JSON result alone to declare success or failure; verify
  the service and an SSH session.
- The `id` binary is missing from this firmware's remote PATH. To verify
  privilege, read `Uid:` from `/proc/self/status` using shell built-ins or use
  the explicit BusyBox path.

## Hardware result

- Installation: 2026-11-29, with the TV on and running Lane 1.
- Superwatch replied `12:0`; final status was `step:finish`.
- `/APPS/.alvidaa-lane2ssh-status` confirmed
  `firewall=limited-to-192.168.15.99` and
  `dropbear=running; auth=public-key-only; port=2222`.
- The firewall rules were read directly: accept TCP port 2222 from
  `192.168.15.99/32` and drop other connections to that port. Opkg left the
  three data files under `/APPS/pkgs/APPS/.alvidaa-lane2ssh`; `postinst` copied
  the executables and public key to `/APPS/.alvidaa-lane2ssh`.
- Dropbear was listening on `0.0.0.0:2222` and `[::]:2222`; `postinst` recorded
  PID 22436. Process arguments confirmed `-s -g -j -k` (no password or
  forwarding).
- `TV_HOST=192.168.15.30 ./server/tv 'id'` authenticated and ran a command,
  but returned `id: command not found`. The equivalent shell-built-in check
  returned `Uid: 0 0 0 0` and `shell_uid=0`.
- The client's private key stayed on the notebook. The IPK contained only the
  public key; the host's private key was generated locally on the TV.
- At the time of these 2026-11-29 measurements, the daemon had no boot startup.
  Persistence was added and verified once on 2026-11-30; see
  [finding 08](./08-boot-persistent-root-ssh.md).

## Publication scope

This finding records measured firmware behavior and the resulting diagnosis.
It does not publish the temporary SSH package, installer, or build scripts.
