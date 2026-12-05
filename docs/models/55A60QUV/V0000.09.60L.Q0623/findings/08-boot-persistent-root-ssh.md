# Boot-persistent root SSH

**Date:** 2026-11-30. **Device:** Hisense 55A6NV / `55A60QUV`, MTK9603,
firmware `V0000.09.60L.Q0623`.

## Result

Key-only root SSH on TCP 2222 returned after a cold boot. The new boot ID was
`10217288-1d27-4b37-861e-4190094f64a2`; the SSH session again reported
`Uid: 0 0 0 0`. Dropbear logged a successful public-key login from the notebook
at `192.168.15.99`. The firewall's first two INPUT rules allow TCP 2222 only
from `192.168.15.99/32`, then drop other sources. One cold boot is verified;
additional cycles and VIDAA OTA behavior remain untested.

## Boot mechanism

`/etc/init.d/rcS` invokes `/etc/rc.d/rc.local` as root. On this firmware,
`rc.local` checks `/var/local/otaTest.sh`, runs `chmod +x`, and executes it in
the background. `/var/local` is mounted `rw,nosuid,nodev,noexec`, while `/APPS`
is executable. A controlled probe confirmed that direct execution through a
symlink at `/var/local/otaTest.sh` succeeds when the symlink points to an
executable script on `/APPS`.

The installed hook is:

```text
/var/local/otaTest.sh -> /APPS/.alvidaa-lane2ssh/boot-start-55a60quv.sh
```

The source kept locally on the notebook is
`server/boot-root-ssh-55a60quv.sh`. It requires the existing root-owned
Dropbear binary, host key and `authorized_keys`; it adds no binaries and does
not change the system partition. Its supervisor waits for the vendor firewall
chain, keeps the notebook-only ACCEPT and port DROP rules at the front of
INPUT, starts key-only Dropbear if port 2222 is not listening, and stops only
the Dropbear instance it started if the firewall becomes unavailable. The
notebook source IP is fixed in this script as `192.168.15.99`; if that changes,
update the allowlist before relying on remote access.

## Verification after boot

- The SSH client reconnected successfully on port 2222 after the boot ID
  changed; the session's UID was root.
- `/APPS/.alvidaa-lane2ssh/boot-start.log` recorded Dropbear starting and a
  successful public-key authentication from `192.168.15.99`.
- The supervisor process was alive, the IPv4 listener appeared in
  `/proc/net/tcp`, and the firewall rules were in the intended order.
- `verify-install.cjs` passed the native Home bundle (`f4f7e526d1ecbae14deb26e97352abb8`),
  live `SystemUI` and a content-bearing 1920x1080 screenshot after reboot. The
  only warning was the existing absent Alvidaa bridge config/watcher.
- Root SSH remains key-only. The private client key stays on the notebook. No
  test confirmed behavior if the notebook's IP changes or a firmware update
  replaces `rc.local` or the hook.

## Rollback

To disable future root SSH startup while preserving the current-boot SSH
listener, connect as root and run:

```sh
ls -l /var/local/otaTest.sh
# Continue only if it still targets the Alvidaa boot script below.
/bin/rm -f /var/local/otaTest.sh
if [ -s /tmp/alvidaa-root-ssh-boot.lock/pid ]; then
  kill "$(/bin/cat /tmp/alvidaa-root-ssh-boot.lock/pid)" 2>/dev/null || true
fi
/bin/rm -rf /tmp/alvidaa-root-ssh-boot.lock
/bin/rm -f /APPS/.alvidaa-lane2ssh/boot-start-55a60quv.sh
```

The current Dropbear listener and firewall rules remain until the next reboot;
after that reboot, the hook no longer starts root SSH. Do not remove
`/APPS/.alvidaa-lane2ssh` if the existing temporary root package is still
needed for recovery.
