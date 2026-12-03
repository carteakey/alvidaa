# 55U8KQ V0000.09.62C.Q0924 — modding notes

## What the install left on the TV (verified 2026-12-03, over root SSH)

Everything is on the writable app area. The read-only root filesystem and
`/OAD` staging were not written, and the TV booted normally twice with these
changes in place.

| Item | Where | Notes |
| --- | --- | --- |
| SSH daemon, key generator, BusyBox, host key, pid file, logs | `/APPS/.re_sshd/` | root-owned; `backup/serviceList.json.pristine` is the stock service list |
| Installer package | `/APPS/installer.ipk` | 288,004 bytes, uid 314; what the re-arm installs |
| FaaS helper | `/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/functions/fetch/sw2.js` | 1,316 bytes, uid 314; the superwatch client the pages trigger |
| Service | `/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services/re_sshd/` | `index.js` and `package.json`, 314:314, mode `0640` |
| Service list | `…/jsservice.basic/CHA/services/serviceList.json` | one `re_sshd` entry appended to the four stock entries |
| Package database | `/APPS/pkgs/opkgmeta/status` | `re.installer` 1.0.0, `mtk9618` |
| Extract leftovers | `/APPS/pkgs/APPS/.re_sshd/` | one `authorized_keys` file stays after the `postinst` moves the binaries out |
| Shell whitelist | `/APPS/shell` | contains `/bin/bash` |
| ptmx nodes | `/dev/ptmx`, `/dev/pts/ptmx` | mode `666`; the stock modes were not recorded on this unit |
| Firewall | `FIREWALL_IN_EULAON` | one IPv4 `ACCEPT` for tcp/8008 at the top of the captured prefix; the listing was cut off, and the IPv6 listener has no recorded `ip6tables` result |

## Runtime notes

- The session PATH is `/usr/sbin:/usr/bin:/sbin:/bin`. `id`, `wc`,
  `sha256sum`, `uname`, `timeout`, `tr` and `tail` are not in it. Read
  `/proc/self/status` for uid and capabilities, and bring a static BusyBox.
- There is no `scp` and no `sftp`. Copy with `cat` over SSH.
- `iptables` is `/usr/local/bin/iptables`, not on the session PATH.
- `/var/local` is mounted `noexec`; the root filesystem is read-only squashfs.
- `/sbin/reboot` reboots. BusyBox's `reboot` applet does nothing.
- The kernel hostname is `SmartTV-` followed by twelve hex digits, so
  `uname -a` and the root prompt identify the unit. Redact them before posting.

Details and the firewall listing are in
[findings/03](findings/03-pages-and-runtime.md).

## Re-arm

The service re-arms at every boot by itself. Without a reboot, send
uninstall (83) and then install (82) for the staged package from a page in
the TV browser, as the install did; the `postinst` stops the old daemon,
starts a new one, and removes its own firewall rule before adding it. That
is installer behavior; the captured listing does not show whether a later
rule for 8008 exists. Either page can be
opened by an already-paired Home Assistant
([findings/03](findings/03-pages-and-runtime.md)).

## OTA

`/OAD/AppUpgradeSwitch.json` already has `upgradeFlag: "0"`. The firmware's
domain map names `ota-tv.vidaahub.com` and lists a DNS-over-HTTPS server for
`vidaahub.com`, so a block on the LAN resolver alone may not be enough. The
owner keeps a freeze on the router; it was not verified by an update check.
See [findings/04](findings/04-ota-and-resolver.md).

## Teardown

**Not run on this unit.** The order matters: take the service out first, so
nothing re-arms after the next boot, and stop the daemon last, because that
ends the SSH session.

1. **Restore the stock service list.** Copy
   `/APPS/.re_sshd/backup/serviceList.json.pristine` over
   `/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/services/serviceList.json` and
   remove the `re_sshd` service directory next to it. Keep the restored file
   owned by uid 314, group 314, mode `0640`, as the pristine copy is.
2. **Uninstall the package.** Send superwatch 83 for `re.installer`, the same
   way the re-arm page does.
3. **Delete the files.** `/APPS/pkgs/APPS/.re_sshd/`, `/APPS/installer.ipk`,
   the FaaS helper, `/APPS/shell`.
4. **Remove the firewall rule.**
   `/usr/local/bin/iptables -D FIREWALL_IN_EULAON -p tcp -m tcp --dport 8008 -j ACCEPT`.
5. **Restore the ptmx modes.** They were not recorded on this unit before the
   install changed them. The 55U61KEVS teardown for this build restores
   `/dev/ptmx` to `660` and `/dev/pts/ptmx` to `000`.
6. **Remove `/APPS/.re_sshd/`** and stop the daemon. The SSH session ends.
7. **Reboot** with `/sbin/reboot`. Afterwards the service list should have
   four entries and `re.installer` should be gone from the package database.
   The install's IPv4 rule for tcp/8008 should be gone. Closure of the port,
   including the IPv6 listener, was not checked on this unit.
