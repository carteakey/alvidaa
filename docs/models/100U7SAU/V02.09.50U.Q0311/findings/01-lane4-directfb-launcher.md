# Lane 4 DirectFB launcher on the 100U7SAU (2026-12)

**Contributed by [@rtype-cpu](https://github.com/rtype-cpu)** on his own TV
(`mtk9655-systemui` profile, commit `82ef165` plus his field patch). He ran each
fix on the TV, one run at a time, with a local diagnostic build that echoed the
UI's fds 1/2/3/8. His patch is integrated in the repository, partly as written
and partly re-implemented as general rules and profile switches. That
integrated form has **not** been run on this TV yet.

## Results (his runs, with his patch)

| Check | Result |
| --- | --- |
| Takeover, UI drawn on the GPU (`gpu=active gl=3.2`) | pass |
| Remote navigation | pass, once arrows were taken from APM `KeyArrive` (61440–61443); they never arrive as DirectFB window events |
| Apps list | 50 apps after skipping side-loaded rows instead of dropping the catalogue |
| Netflix, YouTube launch | pass, once the current-source record's third key was accepted |
| Home back to the launcher | pass, repeatedly (`native-exit-submitted` → `native-return`, rule `launcher`); YouTube also quits by itself on Back |
| Side-loaded web tiles (prototype) | 14 tiles listed and launched; a `file:///` page, native games started from a page (Doom, GZDoom) and a page handing its stream to the TV's player all returned |
| Restore of stock SystemUI without a reboot | **never works**, see below |
| Reboots | about 18 in one day, all recovered cleanly |

## Traps found on this firmware

- **System paths are symlinks.** `/opt` → `/mnt/tvroot/opt`,
  `/usr/local/bin/{systemserver,tvmain}` resolve under
  `/mnt/tvroot/usrlocal/bin`. `readlink /proc/PID/exe` and mountinfo report the
  real path, so string comparisons with the profile failed. The restore did not
  find its own bind mount, skipped the umount and then failed with "hash
  mismatch after unmount", leaving the override mounted.
- **Graphics nodes beyond fusion0/mali0.** `/dev/shm/shm_tmp/fusion.0` is
  `root:mi` (3010) 0660, separate from `/dev/fusion0` (`dfb`, 3038). Without
  it, `DirectFBCreate` fails with "Access to the resource is denied".
  `/dev/iommu_mtkd` is `root:iommu` (3037). Without it, `IDirectFBSurface_Lock4`
  fails with "Iova address can't get dmabuf-fd errno=Permission denied" and the
  UI aborts.
- **The current-source record has three keys**:
  `{"sessionId":"…_NotUpdateLastSource","sourceName":"dmp","sourceStatus":"switched"}`.
  The strict two-key decoder refused every launch.
- **`/APPS/websdk/Appinfo.json` is 311:713** here (SystemUI rewrites it at
  boot); on the 55A7KAU it is 314:713. It can hold side-loaded tiles with ids
  like `psx` and `hdhr`.
- **Idle states with SystemUI gone.** The TV keeps reporting
  `browser`/`background` and `AirPlayBridge`/`paused`, never `stopped`.
  `ai_manager`/`registered` was seen as the last status app.
- **Keys while an app runs.** Home arrives as `61445` with
  `102,63051,249` (flag 0x200 missing). Only presses arrive, each one twice,
  and never a release. Back is 61512 (linux 158) and OK is 61451. This remote
  has no Exit key.
- **Other apps write the single status record**: `ambilight`/`stopped`, and
  `DMP`/`started` while the current source is still our launch (a stream
  handed to the TV's player).
- **An app that closes itself** (`window.close()`, `exitByUser`) leaves the
  current source on our launch, because without the stock home screen nothing
  moves it.

## Stock SystemUI does not restart in place

This is not caused by the launcher:

- After SIGTERM to stock SystemUI with nothing of ours running, APM did not
  restart it within 40 s.
- `secure_exec` of `startgui.sh` as root on a clean system: SystemUI aborts
  with "Failed creating base context during opening of kernel driver".
- After our UI exits, cleanly or not, APM respawns SystemUI and it aborts at
  once in libcobalt (`SbSystemBreakIntoDebugger`). The supervisor then reported
  "unexpected stock GUI credentials".
- The bind mount was always removed cleanly, and a reboot always recovered.

The profile therefore uses `restoreStrategy: "reboot"`. An explicit restore, stop-file or stock
Settings handoff may request one reboot after verified unmount/hash, stable
lower services and a durable same-boot marker under `/APPS`. A busy rollback,
pending/corrupt marker, stop signal, untrusted path or failed unmount prevents
the reboot. A prior failure marker keeps the first subsequent boot on stock.
An unexpected UI exit or parent loss can mean standby even while lower services
are alive: the integrated guard attempts cleanup but does not reboot. The
owner may need to disable autostart and power-cycle if stock stays dark.
Uninstall defers reboot so it can verify rollback and remove the files first.

The supervisor also writes `diag-pre-takeover.json`, `diag-stock-stopped.json`
and `diag-restore.json` next to the marker. They record:

- the holders of `/dev/mali0`, `/dev/fusion0`, `/dev/fb0`, `/dev/iommu_mtkd`
  and `/dev/shm/shm_tmp/fusion.*`;
- the contents of `/dev/shm/shm_tmp`;
- the uid, gid and groups of each SystemUI respawn during an 8 s window;
- the tail of the UI's output.

That evidence should tell the two suspected causes apart:

- a group missing from the respawned SystemUI, or a device still held by a
  leftover process, which would be a fixable cause;
- a clean environment that still aborts, which would be a SystemUI teardown
  limitation.

## Not run

- The integrated code on this TV: symlink resolution, the model-record rule,
  `tile_<Id>` ids, the profile switches, the reboot restore and its cooldown,
  and the diagnostics.
- Standby/power-off with the launcher active; required before enabling the boot hook.
- The boot hook and cold boot.
- The Exit key, since the remote has none.
- The temporary stock TV Settings handoff, which now reboots into stock.
