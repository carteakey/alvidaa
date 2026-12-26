# Modding notes — 55S7SA / V0000.09.60E.Q0516

Operational notes for the root chain on this unit. Everything lives on
writable partitions; verified boot is untouched throughout (see Teardown).

## Root lane (achieved + boot-persistent, 2026-12-26)

- Chain: the 09.60 MTK9618 family (`tools/ur9s` recipe adapted).
  Dropbear: static ARMv7 (musl), `zig cc -target arm-linux-musleabihf
  -mcpu=cortex_a7`, patches `common-session.c` `fill_passwd()` (unknown user →
  `re` 314:314; uid 0 → `/APPS/.re_sshd/root_home` + `/APPS/.re_sshd/sh`) and
  the same-length literal `/etc/shells` → `/APPS/shell`. The login wrapper
  sources `/etc/profile` and execs bash.
- IPK `Architecture: mtk9618`; control needs `Package`/`Version`/`Architecture`/
  `AppId`/`AppName`; `postinst` 0755. `opkg` unpacks `data.tar.gz` under
  `/APPS/pkgs`, so members land at `/APPS/pkgs/APPS/.re_sshd/…` — the postinst
  must move them into `/APPS/.re_sshd`.
- Boot persistence: `re_sshd` in `tv.vidaa.jsservice.basic/CHA/services/`
  (uid 314:314, mode 750 dir / 640 files) + one `serviceList.json` entry.
  Pristine `serviceList.json.pristine` kept next to it and in `/APPS/.re_sshd`
  (md5 `8ad68a4d…`). No hot reload — reboot is required.
- Re-arm: automatic at each boot via superwatch `83`/`82`. Manual fallback:
  the install/trigger page in the TV browser, or from the root shell:
  `/usr/local/bin/opkg --force-reinstall install /APPS/installer.ipk` — run it
  detached (`busybox setsid sh -c '…' < /dev/null > /dev/null 2>&1 &`), because
  the postinst restarts Dropbear and drops the SSH session. `opkg` prints a
  harmless `parse_from_stream_nomalloc: Missing new line…` warning and still
  reports `opkg install succcess`.

## Traps on this build

- `fetchFile` never `mkdir`s and the system package has no `functions/fetch`:
  write `sw2.js` only into `tv.vidaa.jsservice.basic/CHA/functions/fetch/`.
- Read the placed helper back before firing the superwatch trigger (the fetch
  helper can leave a truncated destination on a failed download).
- `postinst` PATH has no `id`/`uname`/`tail`: read `/proc/self/status` and use
  `/usr/local/bin/busybox`. The root SSH shell has a minimal PATH too (`stat`,
  `wc`, `tail`, `node` missing) — `busybox` there. `iptables` lives at
  `/usr/local/bin/iptables`, `opkg` at `/usr/local/bin/opkg`, `reboot` is
  `/sbin/reboot` (symlink to `halt`). SELinux permissive (`enforce=0`).
- Dropbear built with `DROPBEAR_SVR_PASSWORD_AUTH 0` rejects `-s`
  (`Invalid option`) and `-g`: start plain daemonizing
  (`-r hostkey -p 8008 -P pid`). `-E` is invalid in `--disable-syslog` builds.
- `/usr/local` is a symlink to `/mnt/tvroot/usrlocal`; every writable mount is
  `nosuid`, so setuid bits are ignored.
- macOS `ar` / `llvm-ar` produce containers `opkg` rejects (and silently drop
  non-Mach-O members from static libs during the build). Use a GNU-ar writer
  (`zig ar`, GNU binutils, or a small Python container writer).
- iptables rules are RAM-only; the postinst re-adds `ACCEPT dpt:8008`
  (deduplicated) in `FIREWALL_IN_EULAON` and `INPUT` on every boot.
- `re_sshd` runs as uid 314 and cannot append to a marker under root-owned
  `/APPS/.re_sshd`: read `/tmp/re_sshd_boot.log` for the boot trace.

## Teardown

1. Persistence off: `cp -p serviceList.json.pristine serviceList.json`,
   `rm -rf serviceList/…/re_sshd`, reboot.
2. Stop Dropbear (`kill $(cat /APPS/.re_sshd/dropbear.pid)`) and remove
   `/APPS/.re_sshd`, `/APPS/shell`, `/APPS/installer.ipk`,
   `…/functions/fetch/sw2.js`.
3. Firewall: delete the two `ACCEPT dpt:8008` rules (or reboot).
4. Unregister the package: `opkg remove re.installer` (or superwatch `83`).
