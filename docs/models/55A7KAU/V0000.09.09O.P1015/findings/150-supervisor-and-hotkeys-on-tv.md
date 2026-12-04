# C++ supervisor and remote hot keys on the TV (2026-12-04)

Two unattended runs of `install-standalone.py trial` on the 55A7KAU
(`mtk9602-hisenseui` profile). The trial stages the C++ supervisor, the UI
binary and the assets in `/dev/shm/alvidaa-trial`, runs
`alvidaa-supervisor --run` for a bounded time, stops it with the stop file and
removes the stage. No Node (`phoenix`) process is involved.

## Results

| Check | Result |
| --- | --- |
| Takeover, first frame, stop-file restore (30 s trial) | pass: supervisor exit 0, stock `hisenseUI` running, override unmounted, stage removed |
| Catalogue and APM hot-key INI staged for the UI | pass (`native-catalog` available, `hotkey-config` 24065 bytes) |
| Settings key (Linux code 139, symbol `0xF012`) | opens TV settings (capture) |
| Source key (code 79, `0xF068`) | selects the next input; the launcher hid itself and the input's video showed (capture) |
| YouTube key (code 642, `0xF082`) | launches YouTube; Exit returned to the launcher (`native-return`, rule `launcher`, settle 1.6 s) |
| Deezer key (code 736, not installed) | no capture obtained; result unknown |

Keys were injected on the IR input node. Linux key codes for the dedicated
buttons come from the capture session `fmtv-20261202T100325Z`.

## Trap: `readlink` is missing on this TV

`alvidaa-directfb-boot.sh` used `readlink` to check the baseline processes.
The TV's BusyBox has no `readlink`; the script now falls back to parsing
`ls -ld`.

## Trap: unattended trials interrupt whoever is watching

Both runs took the screen while someone was playing on the PlayStation 5
input. The launcher's own dock, the Settings page and YouTube were drawn over
their game. Nothing in the trial tooling checks whether the TV is in use.
Before any unattended trial, take a capture first and stop if the screen shows
live content.

## Not run

- Kill drill (SIGKILL the supervisor, watchdog restores stock) and the
  same-boot fallback guard on this build. An earlier session ran them, but its
  output was not kept.
- `install` (disabled), `status`, `uninstall` on the TV, and the cold-boot
  test, which needs the boot hook enabled and a reboot.
- Mutating settings writes, Bluetooth, Wi-Fi, tuning.
- Volume keys and the CEC toast.
