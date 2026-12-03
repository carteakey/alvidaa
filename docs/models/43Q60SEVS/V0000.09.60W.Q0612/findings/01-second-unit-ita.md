# Second unit (EU_A / ITA): replication, root at boot, native Home

**2026-12-02 → 2026-12-03, owner's own TV, LAN-local.** A second `43Q60SEVS_02`
(retail `43E7DS`, serial type `43E7SE`) on the same `V0000.09.60W.Q0612` build,
country `ITA` instead of `DEU`. Everything below was measured on that unit.
Verified boot untouched, no write to a read-only mount, nothing under `/OAD`,
every change has a teardown that is listed at the end.

Docs only: no payload, IPK, installer page or binary is part of this report.

## 1. Replication of the documented chain

The three primitives in the [model guide](../README.md) reproduce unchanged on
the ITA unit:

| Step | Result on this unit |
|---|---|
| `basic/fetcher` `fetchFile` into `CHA/functions/fetch/` | `download finished`; `directory` is the full target path including the file name, and an existing file is overwritten without warning |
| `POST /function/basic/fetch/<name>` | HTTP 200, uid 314, gid 314, supplementary groups include 616, `process.arch` `arm` |
| `/var/run/superwatch_socket` | mode `660`, uid 0, gid 616; read-only command `85` answers `:0` |
| install `82` of a minimal IPK | `postinst` ran with `Uid 0 0 0 0`, `CapEff 000001ffffffffff` |
| uninstall `83` | `:0`; the package's `prerm` also runs as uid 0 |

A minimal IPK built with the control fields of the 100U7Q builder
(`Architecture: mtk9603`) was accepted as-is. `serviceList.json` lives at
`CHA/services/serviceList.json` (not `CHA/serviceList.json`), and
`current` is a symlink to `CHA`.

Two things that make cleanup simpler than the guide suggests:

- A FaaS module can `unlink` itself and other uid-314-owned files, so the
  function directory does have a delete path once a module is running.
- A `postinst` that sets `umask 000` leaves its output removable by uid 314,
  so a proof run can be fully undone without a root shell.

## 2. `fileRead` does leave `/APPS` — with an array path

The inventory row recorded `fileRead` as a strict `/APPS/` joiner. That holds
for a **string** path: `../proc/uptime` is rejected as `invalid path`. With the
path passed as a **one-element array** (`path: ["../proc/uptime"]`,
`HiUtils_createRequest("fileRead", …)`, mode 6) the read succeeds outside
`/APPS`, as uid 314. This is the same array-path behaviour already recorded
for the sibling `55U67LEVS / V0000.09.60A.Q0707`.

It is read-only and bounded by uid 314 file permissions, but it is enough to
map the unit before any write: boot scripts, `/proc/mounts`, `/etc/passwd`,
`/proc/<pid>/cmdline` of every process, `/proc/<pid>/environ` of same-uid
processes, opkg `info/*.list`, and the full source of
`tv.vidaa.jsservice.basic`. Reading the opkg file lists is the quickest way to
get the real package paths instead of guessing them.

The `rc.local` hook (`/var/local/otaTest.sh`) is present on this build but not
usable: `/var/local` is mounted `noexec` and SELinux is enforcing.

## 3. superwatch refuses uid 0

From a root shell, the same `83` / `82` messages answer **`:605`** and do
nothing. Sent by uid 314 (with group 616) they answer `:0`. Anything that
re-arms through superwatch therefore has to run as the phoenix user, not as
root. A root shell can still do it by dropping to uid 314 / gid 314 /
group 616 before connecting.

## 4. Root at boot without a click

The guide stops at "persistence as uid 314, root stays click-gated". Closing
the loop needs no new primitive:

1. the `serviceList.json` service (uid 314, started by the vendor service
   manager) waits a few seconds, then
2. sends `83` and `82` for an already-staged IPK over the superwatch socket,
3. whose `postinst` (uid 0) starts whatever the owner wants at every boot.

Measured across four supervised reboots: boot id changes, the service runs by
itself, `83` and `82` both answer `:0`, and the root-side work is done about
45 s after the reboot command, with no browser and no paired client.

Notes for anyone repeating this:

- The service manager awaits each auto-start service's `started` event
  **sequentially**. A service that overrides `start()` and never emits it
  stalls every later service and `phoenix_ready`. Do not override `start()`;
  do the work on a timer from the constructor. Loading the list and each
  service is wrapped in `try/catch` in `serviceManager.js`, so a broken entry
  is logged and skipped rather than fatal.
- The modified `serviceList.json` survived every reboot; no integrity check
  restored it. Pristine copies exist in three places, including the read-only
  vendor IPK under `/opt/pkgs/backup/`.
- A kill-switch file checked by the service before it does anything is cheap
  and worth having.
- Between power-on and the re-arm (~30–40 s) the stock processes run
  unmodified. Anything that must hold from the first second belongs on the
  network side, not on the TV.

## 5. Build notes

- **Dropbear 2022.83** (static ARMv7, the recipe from `tools/u7q`) runs under
  enforcing SELinux and binds `:8008`. It has no `-s` and no `-D` option;
  with the `fill_passwd` patch the keys are read from
  `<patched home>/.ssh/authorized_keys`, so `-D` is not needed.
- The `postinst` PATH has no `tail`; `which`, `tr`, `xargs`, `uniq` and
  `sha256sum` are missing as busybox applets too. `head`, `grep`, `awk`,
  `md5sum`, `find`, `tar` exist.
- Original PTY modes on this unit: `/dev/ptmx` `660 root:509`,
  `/dev/pts/ptmx` `000`.
- **SELinux limits root** (`hs_system` domain): creating a TUN device, a
  `netlink_netfilter` socket, or a `sock_file` under `/APPS` is denied. A
  userspace-networking VPN daemon with its control socket in `/tmp` works
  without touching the policy. `ip6tables` does not exist on this build.
- `iptables` is present; the vendor `INPUT` path ends in
  `FIREWALL_IN_EULAON`.

## 6. Native Home (lane 3) works with the 75U8QTUK port

`tv.vidaa.app.operationui` is installed under `CHB` here (not `CHA`); the
launcher bundle is `CHB/apps/launcher/js/app.js`, `305:909`, mode `0640`,
`323476` bytes, sha256
`5c9e0aeaa2eb5653cc8fda0fab7690ed0bacefd2f3801c8f61be9e99c41720d3`.

Every SDK contract in the
[75U8QTUK findings/09](../../../75U8QTUK/V0000.09.60I.Q0813/findings/09-native-home.md)
table matches this bundle, including the `740m` module id in the
`_V_M_.launcher` factory. `build-native-75u8qtuk.cjs` builds against it with
only the expected stock hash overridden, and
`native-platform-75u8qtuk.test.cjs` passes.

Installed and owner-verified with HAL screenshots: Home renders
(`Native · 51 apps · 9 inputs`), apps launch, Inputs and TV Settings open,
vendor icons paint, the swap survives reboots. Rollback is the stock `app.js`
plus a JS-cache reset and a reboot.

Things specific to this unit:

- **The compiled-JS cache matters.** An edited launcher file is ignored until
  `compiled_js` and `uncompiled_js` under
  `/var/local/hisenseUI/cobalt_home/.cache/cobalt/` are reset — two edits here
  appeared to "do nothing" for exactly that reason.
- A full reboot was used instead of killing `SystemUI`; `secure_exec` restart
  was not exercised on this unit.
- Input records from `all-inputs` carry `deviceName` (the HDMI-CEC name, e.g.
  a console's product name, present even while the device is off),
  `hasSignal` and `rename`. A Home can label and order inputs dynamically
  from those instead of hard-coding them.
- App records carry `url`; the antenna TV app and the vendor streaming
  channels app can be told apart by it (`live-tv` vs `vidaa-plus`).
- Digit keys never reach the launcher's key handler on the Home screen: the
  platform takes them as channel entry first.
- `storeType "99"` apps registered through `app-service` do appear as Home
  tiles and in `websdk/Appinfo.json`, unlike hand-written `appinfo.json`
  entries (the negative result in the guide's open follow-ups).

## 7. App packages update outside the firmware OTA

The launcher package on this unit is dated 2026-07-27 while the firmware build
is 2026-06-12, and it was installed on the day of first setup. `pkgmgr`
(`tv.vidaa.jsservice.system`) polls a hard-coded endpoint,
`upgrade-plc-tv.vidaahub.com/strategyApi/v1/checkUpgrade`, which is **not**
the `-eu` host in the domain list. An owner who freezes firmware OTA but
leaves this host reachable can still have `operationui` or
`jsservice.basic` replaced underneath a native Home or a `serviceList.json`
entry. On this unit it resolved to the same address as the OTA hosts.

## Teardown

In order: restore `serviceList.json` from the pristine copy and remove the
added service directory; restore stock `app.js` and reset the two JS-cache
directories; remove the bind mounts and firewall rules (or simply reboot,
they are volatile); uninstall the package with `83` (its `prerm` stops the
daemon and removes what `postinst` created); delete the staged IPK and the
helper module; reboot. Each step was written down before the corresponding
write, and the proof-package round trip (`82` → read → `83` → verify clean)
was exercised end to end.

Not verified on this unit: a single-command full teardown, `secure_exec`
UI restart, the `euladpp` and DevTools lanes.
