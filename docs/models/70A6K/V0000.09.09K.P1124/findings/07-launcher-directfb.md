# 07 — Lane 4 DirectFB launcher: trial → install → cold boot (2026-12-22)

The flagship rooted launcher (`backends/directfb-launcher/`, release
**v4.0** `alvidaa-directfb-armv7.tar.gz`, sha256 verified) installed on
this unit through `tv-runner/install-standalone.py` over the root SSH
lane (port 8008 — the installer's default).

## Doctor + auto-probe

`doctor --bundle … --host … --execute`: **overall ok True**. The live
auto-probe produced profile **`auto-hisenseui`**: proc `hisenseUI`,
installDir `/APPS/alvidaa/directfb`, runtimeDir `/dev/shm`,
restoreStrategy **in-place**, hotkeys
`/usr/local/etc/apm/application-config-na-sa.ini` (the BRA unit uses the
na-sa APM ini), 41 background apps in the hotkey config. No models.json
entry was needed. UI binary 2 430 996 B (sha `e569d69f…`), supervisor
506 544 B (sha `8484b46a…`), 82 assets, cxxAbi compatible, glibc ≤ 2.28.

## Trial (RAM, zero persistent writes)

`trial --trial-seconds 60`: **ok True**, `firstFrame: true` ~1.0 s after
start. Event sequence: watchdog-armed → stock-owner-stopped →
native-catalog available → hotkey-config → ownership-granted →
first-frame → trial-expired (60 s) → supervisor-exit with recovery
`{explicitStockLaunch, lowerUnchanged, overrideRemoved, sameBoot,
stockPid 4460}` all true. `cleanedUp: true`, `rebootExpected: false`.
Owner saw the alvidaa UI, then the set returned to the previous
foreground app (Netflix) and the stock home — the in-place restore
works on this build.

## Install — the hook lessons

1. **`--auto-hook` found nothing**: `detect_boot_hook()` only recognizes
   `/APPS/installer.ipk` whose postinst contains the canonical
   `IPK_ANCHOR` line (our `make_installer.py` postinst does not carry
   it), plus `/var/local/alvidaa/boot-hook.sh` and
   `/var/local/boot-hook.sh`. **`/var/local/otaTest.sh` is not in the
   candidate list** — on a hook-persisted unit like this one, pass
   `--hook-script /var/local/otaTest.sh` explicitly.
2. **`upgrade` does not take a hook** (only `install` builds the hook
   plan); re-running `install` over an existing dir fails on
   `mkdir`. The clean path was `uninstall` → fresh
   `install --hook-script /var/local/otaTest.sh`.
3. `--auto-hook` must not be combined with an explicit `--hook-script`
   (argument error).

Install result: **ok True, enabled True**. Manifest records
`hook {type: shell, target: /var/local/otaTest.sh, backup:
/APPS/alvidaa/directfb/backup/hook.orig, originalSha256 eccb4372…,
patchedSha256 c7d9595a…}` and two boot tweaks, each backed up with
sha256: `launcher-boot-curtain`
(`/APPS/channelA/operation-ui/apps/launcher/js/app.js`, owner 305:305)
and `boot-animation-maxtime`
(`/var/local/debug_animation_maxtime.conf`). Folder protection:
`/APPS/alvidaa` immutable. The hook fragment (BEGIN/END
`ALVIDAA_DIRECTFB_LAUNCHER_V1`, lines 104–109 of otaTest.sh) runs
`/APPS/alvidaa/directfb/boot.sh` when `enabled` exists and `disabled`
does not.

**Trap:** the `status` action hung >120 s on this unit — `do_status`
runs `alvidaa-supervisor --status` over SSH and blocks (no supervisor
IPC answer in that path). Use `ps` + the runtime files
(`runtime/supervisor.pid`, `enabled`, `disabled`) instead; recorded for
the tooling lane.

## Cold boot (owner pressed Power after `/bin/reboot` powered the set off)

New boot_id `0845e34d-0f83-494a-9ddd-b038805344c6`. At uptime ~43 s:
supervisor pid **1151** (PPid 1, the pid recorded in
`runtime/supervisor.pid`, start 767) with child **1536** (PPid 1151 —
normal fork, not a double launch), and `alvidaa-ui` running as `UhisUI`
with process title `{hisenseUI}` (`--replacement-fmtv-session`). The
stock `/opt/hisenseUI/bin/hisenseUI` is **not running**. **Owner
confirmed: the new alvidaa home is on screen and the remote navigates.**

## Teardown / control

```sh
# temporary stock UI (keeps install):
install-standalone.py disable --host … --execute
# back to alvidaa:
install-standalone.py enable  --host … --execute
# full removal (restores hook fragment + boot tweaks from the manifest backups):
install-standalone.py uninstall --host … --execute
```

`disable`/`uninstall` on this in-place profile restore the stock UI
without a reboot (the trial proved the in-place recovery path).