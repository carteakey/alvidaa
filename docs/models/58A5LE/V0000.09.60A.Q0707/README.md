# 58A5LE / V0000.09.60A.Q0707 — external launcher + persistent uid-0 root + SSH + native clean-home (MTK9603)

**Status:** measured on the unit, 2026-12-29/30. Pairing, the external launcher
lane, the fetcher write primitive, the FaaS exec primitive, the superwatch
install socket and **one-shot uid-0 code execution** were verified 2026-12-29.
**Updated 2026-12-30:** durable boot persistence, a reboot-surviving interactive
**root shell** (vendor-Node TCP shell on `:8008`), and **key-only dropbear SSH on
`:2222`** are now verified on this unit (see *Persistence research* and
*Persistent root shell + dropbear SSH* below). **Updated 2026-12-31:** the
native no-flash clean-home (**Lane 3**) that the root shell unblocked now runs
as the TV's home (see *Native clean-home* below). The one-shot-proof packages
were removed via the vendor uninstaller; the persistence kit writes only to
`/var/local` + `/APPS` and is fully reversible (kill-switch below).

> **Applies to `58A5LE` on `MTK9603`,
> VIDAA `U09.60`, firmware `V0000.09.60A.Q0707`.** This is the same firmware
> string documented for [`43A5LE`](../../43A5LE/V0000.09.60A.Q0707/README.md)
> (launcher only) and [`55U67LEVS`](../../55U67LEVS/V0000.09.60A.Q0707/README.md)
> (one-shot root). Region was not read (`Hisense_GetRegion()` not called); the
> set is an EU unit (German UI, HD+/MagentaTV/ARD/ZDF inventory).

> **Measured by the owner in an AI-driven session.** Research frame: own TV,
> LAN-local, verified boot (green) untouched, no `/OAD`, no writes to read-only
> mounts. The 2026-12-30 persistence uses **only** the vendor's own PFM
> boot-debug framework and writes solely to `/var/local` + `/APPS` (both
> writable); it is an explicit, fully reversible install (kill-switch below),
> not a firmware change.

## Device fingerprint

| Field | Value |
| --- | --- |
| Model | 58A5LE |
| SoC | MediaTek MTK9603 |
| VIDAA OS | U09.60 |
| Firmware | `V0000.09.60A.Q0707` |
| Browser | Chromium 111 (`Odin/111.5563.5.1`), `armv7l` |
| UA | `...Chrome/111.0.0.0 Odin/111.5563.5.1 Safari/537.36 Model/VIDAA-MTK9603 VIDAA/9.0(Hisense;Sm...` |

## Pairing — works

- Certificate: `res/El.p12` (2565 bytes, `CN=VidaaAppAndroidV01`) from the
  official `com.universal.remote.multi` APK **1.09.05.001.0**. (The sibling
  55U67LEVS used `res/raw/client_mobile_android.p12` from 1.09.06.003.1; either
  genuine 2024 keystore completes the TLS handshake on this build.)
- `server/pair.py`, `modern` profile, **colon-formatted uppercase MAC**, PIN
  from the TV. Access token valid 2 days, refresh 30 days.

## External launcher lane — works

- The external alvidaa server (RemoteNow MQTT on `36669`) drives the TV; the
  home page is served from a LAN host and opened in the TV's web runtime. A
  custom clean-home view runs and lists live apps/inputs via the bridge.
- **Launch shape that works:** the built-in **Browser (appId 16, storeType
  100)** with a `url` override, published to `ui_service/launchapp`. A custom
  `appId` (`vidaa-recon`) is silently ignored on this build, matching 43A5LE.
  Opening the home page through an unused installed web-app entry (e.g.
  `Public value`, appId 2081) delivers D-pad key events to the page instead of
  the browser's pointer mode.
- The home watcher relaunches the page when the TV reports
  `statetype == remote_launcher` (HOME press), with the ~1–2 s stock-home
  flash inherent to this lane (removed by the native lane — see *Native
  clean-home*).
- **Display:** the web runtime reports 1920×1080 at devicePixelRatio 1 — the
  page is drawn at 1080p and scaled to the 4K panel, so 4K page assets add no
  detail.

## Root chain — one-shot uid 0, verified

Same chain as the sibling 55U67LEVS, confirmed independently on this unit:

| Step | Evidence |
| --- | --- |
| Bridges present in the TV browser | `typeof vowOS === "object"`, `vowOS.service.syncExecute` a function, `HiUtils_createRequest` a function |
| `basic/fetcher` starts | `wss://localhost:9888` open + start accepted |
| Fetcher writes as uid 314 | `fetchFile` → `{ret:true,"download finished"}` into `/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/functions/fetch/` |
| FaaS exec | `POST /function/basic/fetch/<name>` ran a module as **uid 314, gid 314, groups include 616**, `execPath /APPS/pkgs/tv.vidaa.app.phoenix/CHA/bin/phoenix` |
| `/var/local` writable by uid 314 | write/read/unlink all `true` |
| superwatch socket | `/var/run/superwatch_socket` `mode 660 uid 0 gid 616`; reachable from uid 314 (gid 616 present); command `85` → reply `<sid>:0` |
| opkg accepts the package | control with numeric `AppId`, `AppName`, **`Architecture: all`**, and a non-empty `data.tar.gz`; superwatch command `82` → reply `<sid>:0`, `ipk_install_status` `step:finish` |
| **postinst as uid 0** | **`Uid: 0 0 0 0`, `CapEff: 000001ffffffffff`** written by the package postinst |
| Clean uninstall | vendor `/usr/local/scripts/ipk_uninstall.sh <sid> <pkg>` deregistered both test packages; `pkgAppInfo.json` left with no trace |

### Build/install notes measured on this unit

- There is **no `/etc/opkg.conf`** and no standard opkg status DB path; the
  install goes through `/usr/local/scripts/ipk_install.sh`, which calls a
  patched `opkg --force-reinstall install`. With no arch list configured,
  **`Architecture: all`** is accepted.
- The patched `opkg` requires `AppId` and `AppName` in the control file and a
  non-empty `data.tar.gz` (an empty data set fails with "Failed to extract
  data files"; a missing `AppId` fails `install_app_configs`).
- superwatch framing: 4-byte little-endian length + `<session>:<command>:<session>[;args…]`;
  reply `<session>:<rc>`. Command `82` installs (`ipk_path;pkg_name;options`),
  the uninstall wrapper `ipk_uninstall.sh` takes `<session_id> <pkg_name>`.
- `/tmp/ipk_install_result` / `_status` are chown 314:314, so the result is
  readable back from the FaaS worker (uid 314).

## Achieved / not attempted

- **Durable boot persistence** — **achieved 2026-12-30** via the PFM eval chain
  (below), self-healing across reboots.
- **Interactive root shell** — **achieved**: a vendor-Node TCP root shell on
  `:8008` and key-only **dropbear SSH on `:2222`**, both reboot-surviving.
- **Native Home replacement** inside the VIDAA runtime — **achieved 2026-12-30**
  (the no-flash Lane-3 clean-home, installed by a supervised bundle swap with a
  live-restart validation and one-command `rollback`; see *Native clean-home*
  below). This was the real brick-risk step, unblocked by the persistent root
  shell — but **installed gateless**: the persistence gate itself disables the
  App Store/Disney+, so root is kept only for the swap (see *Native clean-home*).
- EDID / factory writes — not attempted.

## Reversibility

Nothing persistent was written **by the one-shot root proof (2026-12-29)**. The
two proof packages were removed through the vendor's own uninstall path, every
staged file (IPKs, FaaS modules, proof and probe outputs) was deleted,
`pkgAppInfo.json` carries no entry, and the service's `functions/fetch/`
directory is back to its three stock files. The only residue is a handful of
lines in `/tmp` (tmpfs, cleared on reboot). The TV returned to normal operation
(external launcher + watcher).

The separate **2026-12-30 persistence kit** (below) *is* a standing install, but
it writes only to `/var/local/alvidaa`, `/APPS/.alvidaa_ssh` and the vendor PFM
gate, and is removed completely by a one-line kill-switch (see *Persistent root
shell + dropbear SSH*). Its failure mode is non-destructive: if the supervisor
ever does not come up, the gate self-wipes and the unit boots plain stock.

## Hardening / persistence surface (recon 2026-12-29, read-only)

Measured as uid 314 to assess whether one-shot root could be made persistent.
The result: this build is on the **hardened** end, and the proven easy hook is
closed.

| Fact | Value |
| --- | --- |
| `/var/local` mount | `ext4 rw,nosuid,nodev,**noexec**,seclabel` (p49) |
| `/APPS` mount | `ext4 rw,nosuid,nodev,seclabel` — **exec allowed** (p54) |
| `/config` mount | `ro,nosuid,nodev,noexec` (p25) |
| SELinux | **enforcing** (`/sys/fs/selinux/enforce` = `1`); page/worker context `user_u:object_r:hs_system` |
| exec test, `/var/local` | **blocked** — `bad interpreter: Permission denied` (noexec) |
| exec test, `/APPS` | **ran** (`RAN_APPS`); self-placed files take SELinux type `hs_apps_file`, which execs under enforcing (see SSH section) |
| `/etc/rc.local` | absent |
| `/etc/rc.d/rc.local` | present, but only sets up `/dev/shm` tmpfs dirs + loads SELinux policy; does **not** source anything from `/var/local` or `/APPS` |
| `/etc/init.d/rcS` | standard init (PFM, OTA flag, `mount -a`); on the read-only system partition |
| `/var/local/otaTest.sh` and `.bak` | absent (unit never hooked) |
| `autorun_root.sh` | starts stock services incl. `startgui.sh`; in `/usr/local/scripts` (not user-writable) |

**Consequence:** the `rc.local → /var/local/otaTest.sh` persistence used on
MTK9602 builds is **dead here** — `/var/local` is `noexec` and `rc.local`
never calls it. With **SELinux enforcing** (the sibling 43E7DS MTK9603 shows
the same noexec + enforcing combo blocking the browser-hook chain), the classic
persistence is not available on this build. **Update 2026-12-30:** a persistent
recipe *was* subsequently found — not via `rc.local` but by riding the vendor's
own PFM boot-debug `eval` (which runs as root in a SELinux-allowed domain) and
repairing its self-wipe from userspace; see the next two sections. `/APPS` is
writable **and** executable, which is what lets the SSH binary run under
enforcing.

## Persistence research — DebugPowerup / PFM eval chain (2026-12-30)

The one root-persistence surface that survives this build's hardening (noexec
`/var/local`, SELinux enforcing) is the vendor's own PFM boot-debug framework.
Confirmed by reading the unit's `start-kilby.sh` and `pfm-manager.sh`:

- `start-kilby.sh` runs as **root at every boot**. If `/var/local/DebugPowerup`
  exists it calls `pfmDebug`, which — when `/var/local/pfmParse/PFMCheck`
  exists — runs `bash /usr/local/scripts/pfm-manager.sh &` (backgrounded).
- `pfm-manager.sh` `getPFMCheck()` / `getPlatform()` do a literal
  **`eval "$line"`** over every line of `PFMCheck` and `Data/platform.txt`.
  This executes attacker-controlled shell **as root**, in the vendor's own
  (SELinux-allowed) domain, reading file *contents* (so `noexec` does not
  apply). On the `continue`/`pfmAutorun` path there is no `reboot`; when
  `runCount >= runMaxCount` it self-wipes (`rm -rf /var/local/pfmParse` + the
  `DebugPowerup` flag).

**One-shot boot root — verified.** A gate planted with `runCount=99`,
`runMaxCount=1` and a payload line ran at boot and wrote a root-owned proof:
`Uid: 0 0 0 0`, `CapEff: 000001ffffffffff`, at `/proc/uptime` **≈1.44 s**. The
gate then self-wiped; the TV booted normally. Fully reversible.

**Durable persistence — ACHIEVED 2026-12-30.** The earlier three obstacles
(reaped supervisor; false `/APPS` canary; the `exit 0`/self-wipe timing) were
each real; the fix came from the repo's sibling kit for `65A85QEVS` (mtk9618,
same `V0000.09.60A` family): **don't fight the self-wipe — embrace and repair
it.** The working design:

- **Config:** plant the gate (as uid 314 — no root install needed) with
  `runCount=99`, `runMaxCount=1`. This is the **only safe config**, confirmed
  from `pfm-manager.sh`: `runCount >= runMaxCount` takes the
  `rm -rf /var/local/pfmParse` + `DebugPowerup`-flag branch and then **`return`
  — no reboot**; any config with `runCount < runMaxCount` instead reaches
  `sleep 2; reboot PFM`, i.e. a **boot loop** (do *not* raise `runMaxCount` to
  dodge the wipe). `getPFMCheck`'s `eval` runs the payload **before** the wipe,
  so it executes every boot regardless.
- **Repair, don't prevent:** the payload backs the gate up to
  `/var/local/alvidaa/*.bak` and starts `svc.sh`, a supervisor that every 30 s
  keeps the shell(s) up, re-opens the firewall, and **re-plants the gate
  root-owned** for the next boot. A closed, self-healing loop; the vendor's
  self-wipe is simply undone within 30 s.
- **Obstacle 1 (reaped supervisor) — solved.** Correcting the earlier note:
  **busybox on this build has no `setsid` applet** (`busybox setsid` → not
  found). Detaching via the vendor **Node's `child_process.spawn(…, {detached:
  true})`** — a real `setsid(2)` from libuv — keeps the supervisor alive past
  the early-boot reap. (A tiny `detach.js` run under `phoenix` does this.)
- **Obstacle 2 (`/APPS` race) — avoided.** All kit files live in
  `/var/local/alvidaa` (persistent, early-mounted); nothing at plant time
  depends on `/APPS`.
- **Obstacle 3 (`exit 0`) — moot.** The design never relies on halting
  `pfm-manager`; it lets the wipe happen and repairs it.

**Verified across three reboots** (one cold power-cycle + two `/sbin/reboot`):
the payload ran as root at `/proc/uptime` ≈1.44 s each boot (`Uid: 0 0 0 0`,
`CapEff: 000001ffffffffff`), the supervisor survived, and the gate was re-armed
root-owned for the next boot.

**Safety:** `pfm-manager` is backgrounded (cannot hang boot) and the payload
backgrounds its own launches; the `runCount=99/runMaxCount=1` path never
reboots; the gate flag is removable by the uid-314 FaaS lane (so disarm needs
no shell); failure is non-destructive (no supervisor → gate self-wipes → stock
boot). Kill-switch in the next section.

## Persistent root shell + dropbear SSH (2026-12-30)

Two reboot-surviving root channels, both supervised by `svc.sh`:

- **Node root shell (`:8008`), no binary.** `rshell.js` is a ~15-line TCP
  server run under the vendor Node runtime
  (`/APPS/pkgs/tv.vidaa.app.phoenix/CHA/bin/phoenix`, Node 20.19.4, arm) that
  spawns `/bin/sh` per connection as **uid 0**. This build ships no
  `dropbear`/`sshd`/`nc`/`wget`/`curl`, so the vendor Node is the one
  privileged runtime that can both listen and spawn a shell. Connect with `nc`.
- **Dropbear SSH (`:2222`), real `ssh`.** Static ARMv7 **Dropbear 2022.83**,
  key-only, cross-built with the repo recipe (`build_dropbear_a7k.sh` +
  `fill_passwd`/shell-whitelist patches). Binaries, the ed25519 host key and
  `authorized_keys` live in **`/APPS/.alvidaa_ssh`** — it must be on an
  exec-allowed mount (`/var/local` is `noexec`). **Key SELinux result:**
  self-placed files under `/APPS` receive type **`hs_apps_file`**, which
  **execs fine under enforcing** — settling the open question left by the
  one-shot section. `root` login → the `fill_passwd` patch forces uid 0 with
  home `/APPS/.alvidaa_ssh/root_home` and shell `/APPS/.alvidaa_ssh/sh`
  (`. /etc/profile; exec /bin/bash` — the session gets the full vendor
  environment). The binary reached the TV via the vendor Node over HTTP from
  the LAN host (no `wget`/`curl` on the unit).
- **Firewall + OTA.** The vendor `INPUT` / `FIREWALL_IN_EULAON` chains DROP
  these ports and reset to vendor policy every boot, so the supervisor re-adds
  **host-restricted** `ACCEPT`s (the LAN host(s) only, not the whole LAN) every
  30 s, plus a `REJECT` to the firmware-upgrade CDN (`131.189.69.51`) to freeze
  OTA. `iptables` is RAM-only — hence the re-apply loop. `/OAD` is untouched.

**Kill-switch (fully reversible), from the root shell:**

```sh
pkill -f /var/local/alvidaa; pkill -f dropbear-root
rm -rf /var/local/alvidaa /var/local/pfmParse /APPS/.alvidaa_ssh
rm -f  /var/local/DebugPowerup
# then delete the iptables ACCEPT (8008/2222) and the OTA REJECT rules
```

The persistence + SSH kit above makes no firmware, bootloader, `/OAD` or
read-only-partition change; everything in it is userspace writes to `/var/local`
+ `/APPS` plus the vendor PFM debug gate. (The native clean-home below does swap
the vendor launcher's own UI bundle — a separate, reversible userspace change
with its own reversibility note.)

## Native clean-home (Lane 3) — achieved 2026-12-30

With the persistent root shell in place (the repo's rule: a verified,
reboot-surviving root channel **before** any UI takeover), the native Lane-3
clean-home — the brick-risk step previously "not attempted" — was built and now
runs as the TV's actual home, **without the ~1–2 s stock-home flash** of the
external lane.

- **Engine.** The stock home is a **Cobalt / SystemUI** app. The launcher is a
  single self-contained bundle (Vue shell + imperative DOM, assets inlined as
  data-URIs, no network) that replaces the stock `operationui` launcher `app.js`
  at `/APPS/pkgs/tv.vidaa.app.operationui/CHB/apps/launcher/js/app.js` (owner
  `305:909`, mode `0640`).
- **Install = supervised swap, not a reboot.** The switch captures the running
  SystemUI's vendor env from `/proc`, `SIGTERM`s it (never `kill -9` — that
  bricks DirectFB), swaps the bundle while it is down, then relaunches via
  `secure_exec … startgui.sh`. The candidate is validated by a **live restart
  before any reboot loads it**; recovery is a one-command **`rollback`** that
  restores the byte-verified stock `app.js` (md5 `45626039…`) + JS cache. The
  swap is independent of the root channels (the shells descend from PID 1, not
  SystemUI), so a bad bundle stays recoverable over SSH.
- **Result.** Boots straight into the native home (no flash) and survives
  reboots: a full clean-home with a favourite-app dock, live inputs/sources +
  connection status, a TV-settings / all-apps menu, time-of-day wallpapers, and
  an idle screensaver.

**Gateless in production — the persistence/apps trade-off (2026-12-31).** The PFM
debug-powerup gate, *while active*, **disables the VIDAA App Store and Disney+**
(and other cloud/DRM apps); everything else — Netflix, Prime, YouTube, ZDF,
Crunchyroll, inputs — keeps working. Proven by stripping the gate (no factory
reset) and watching the apps recover: it is the gate, not DNS / OTA / account /
firmware. Because the `app.js` swap is **durable without any running root** (a
writable `/APPS` file the TV doesn't revert on a normal boot), the real install
is **gateless** — root transiently to swap, then strip the gate
(`rm -rf /var/local/alvidaa /var/local/pfmParse; rm -f /var/local/DebugPowerup`)
and cold-boot so the apps come back. Persistent root and the cloud apps are
mutually exclusive here, so root is kept only for installing/updating. (After a
**factory reset** the active `operationui` channel reverts **CHB → CHA** — a
different stock bundle/hash; build on the current channel. UI updates reuse the
swap without needing stock via a `reswap` mode.)

**Cobalt/SystemUI findings (this build's engine), for the lane:** `display:grid`,
flex `gap`, the CSS `inset` shorthand and `box-sizing:border-box` are **not
honoured** (absolute-position grids and size by content); **JPEG/PNG data-URI**
backgrounds and `file://` PNG icons render but **SVG does not**;
`Element.remove()` is unreliable — **use `removeChild`**. Keys arrive as the
vendor `key-down`/`key-up` DOM events; standby↔resume fire Page-Visibility
`visibilitychange`.

**Reversibility.** The only change is the launcher `app.js` (one file in a
writable `/APPS` package); `rollback` restores the stock bundle + JS cache and
relaunches SystemUI. No firmware, bootloader, `/OAD` or read-only partition is
touched, and the stock md5 is verified before the swap and kept for restore.
