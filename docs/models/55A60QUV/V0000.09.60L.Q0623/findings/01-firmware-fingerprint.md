# 01 — Firmware fingerprint

**Observed:** 2026-11-23
**Device:** Owner-reported rear label `55A6NV`; browser platform model `55A60QUV`.

## Read-only browser result

A temporary page opened through the existing paired server called only these
identity getters:

| Getter | Result |
| --- | --- |
| `Hisense_GetModelName()` | `55A60QUV` |
| `Hisense_GetFirmWareVersion()` | `V0000.09.60L.Q0623` |
| `Hisense_GetChipSetName()` | `MTK9603` |
| `Hisense_GetOSVersion()` | `U09.60` |
| `Hisense_GetCountryCode()` | `BRA` |
| `Hisense_GetRegion()` | `AM` |

The user-agent independently reports `55A60QUV`, `MTK9603`,
`V0000.09.60L.Q0623`, and Chromium `111.5563.5.1` (Odin, armv7l).

An earlier owner-reported transcription of the TV About screen differed from
the browser getter and user-agent. The owner rechecked the screen on 2026-11-29
and corrected that transcription; the confirmed values are listed below. The
browser getter and user-agent agree on `V0000.09.60L.Q0623`.

## Owner confirmation and root-shell check

**Rechecked:** 2026-11-29. The owner read the TV's system information screen and
confirmed the following values:

| TV field | Confirmed value |
| --- | --- |
| Software version | `V0000.09.60L.Q0623` |
| Extended version | `X0002.W01.Y01.J01` |
| Minor version | `L.Q0623.9.61.00-a20260727u` |
| RC version | `ERF2J38V1.05` |
| Model name | `55A6NV` |

This confirms the firmware used in this model guide. The shell's login banner
showed `t-apollo-dev-2102-linux-83-001-243-001-309-U96-IR-mtk16587-12`; this
is recorded as the system build string, not as a conflicting VIDAA software
version.

In the same session, `id` was unavailable (`-sh: id: command not found`), but
`cat /proc/self/status` reported `Uid: 0 0 0 0` and `Gid: 0 0 0 0`, confirming
that the SSH shell runs as root.

## Unknowns

- An SSDP `M-SEARCH` produced no descriptor response from the TV in this
  environment. SSDP region and `transport_protocol` remain `?`.
- The minor-version suffix `a20260727u` is recorded as shown; whether it is the
  firmware build date has not been independently verified.
- The fingerprint made no writes to the TV. The Recon app installer and root
  hook were not invoked.
