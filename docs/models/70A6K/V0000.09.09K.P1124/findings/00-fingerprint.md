# 00 — Fingerprint (handoff received 2026-12-22)

Identity collected on the owned unit with `launcher/fingerprint-full.html`
in the prior session; recorded here at the start of the root lane.

## Bridge identity

| Field | Observed value |
| --- | --- |
| Retail model | 70A6K |
| `Hisense_GetModelName()` | `70A51HSV` |
| `Hisense_GetChipSetName()` | `MTK9602` |
| `Hisense_GetOSVersion()` | `U09.09` |
| `Hisense_GetFirmWareVersion()` | `V0000.09.09K.P1124` |
| Browser | Chromium 111.0.0.0, Linux armv7l, "odin" |

Not yet collected: SSDP descriptor (`transport_protocol`, region digit),
DevKit platform string, kernel version, build date. The inventory row
keeps `?` for these until measured.

## Host environment (WSL2)

- WSL2 in NAT mode, internal IP `172.31.136.242` (hostname `Helios16`).
- Port 8765 forwarded via Windows `netsh` portproxy + firewall rule
  ("WSL alvidaa 8765"); serving `launcher/` to the TV was confirmed in the
  prior session.
- TV LAN address: `192.168.1.63` (owner-provided).
- Teardown of the forward (PowerShell Admin):
  `netsh interface portproxy delete v4tov4 listenaddress=0.0.0.0 listenport=8765;
  Remove-NetFirewallRule -DisplayName "WSL alvidaa 8765"`

## Position in the catalogue

- Firmware `V0000.09.09K.P1124` and internal model `70A51HSV` were not in
  `docs/research/inventory.json`; the row was scaffolded on 2026-12-22
  (`scripts/report.py`, all capabilities `untested`).
- Closest build: **50C350LS / V0000.09.09M.P1124** (same P1124, MTK9602,
  U09.09, Brazil) — root verified 2026-11-11 via the superwatch FaaS
  family, install command `53`. Deltas measured there that must be
  re-verified on this unit, not assumed:
  - fetcher lives under `CHA/services/fetcher/index.js` (a service, not a
    function); the `functions/fetch/sw2.js` shim is absent from the factory
    image and must be placed through the file bridge;
  - `/etc/rc.local`, `/var/local/otaTest.sh` and `jsservice.system` do not
    exist;
  - no `id`/`busybox` binaries — uid-0 proof must come from
    `/proc/self/status` over SSH or from file-ownership semantics.
- The 43A6K (P0930) `rc.local → otaTest.sh` hook route is expected to be
  absent here; the planned lane is the 09.09 superwatch chain
  ([55A7KAU findings/02](../../../55A7KAU/V0000.09.09O.P1015/findings/02-root-ssh.md)).

## State at handoff

- No pairing yet (`server/keys/` absent; sidee to be cloned at
  `/tmp/sidee-check`).
- OTA **not yet frozen** — freezing is the first step before any write.
- No write of any kind has been made to this TV by this project.