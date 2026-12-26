# 01 — Pairing confirmed (2026-12-22)

Paired with the owned 70A6K (`192.168.1.63`) using **Sidee**
(github.com/Empi9245/Sidee, cloned at `/tmp/sidee-check`), not
`server/pair.py`. Session persisted at `~/.sidee/session.json` (mode 600,
never committed).

## Connection profile

```
auth: pairing connection static: rc=5   (refused)
auth: pairing connection modern: rc=0   (accepted)
```

The 2024 app-style `modern` credential profile is the working one on this
U09.09 build — same as the other U9 units in the catalogue. Sidee's own
embedded client certificate was used; nothing was extracted from an APK.
Brand: `his` (Hisense; the P1124 sister 50C350LS needed `tos` because it is
Toshiba-licensed — not the case here).

## PIN flow

- First trigger: TV displayed the PIN, but it expired before the operator
  could relay it (chat round-trip latency). **No wrong PIN was ever sent** —
  the client was still blocked at the input prompt, so nothing was
  published to `authenticationcode`.
- One retrigger (PIN rotates): operator read the new PIN from the TV and
  it was accepted on the first submission. `paired with 192.168.1.63`.
- Lesson for the next operator: have the PIN relay path ready before
  triggering; the display window is shorter than a cold chat round-trip.

## Live proof (read-only applist round-trip)

`python3 sidee.py list` returned the full launcher applist over the
RemoteNow MQTT channel (TCP 36669, MQTT-over-TLS). BRA-market tiles
present: GloboPlay, Claro tv+, Vivo TV, Zapping, Mercado Play — consistent
with the owner's region. `TV Browser` is app id **16** (`browser`), the
lever for loading recon/installer pages.

## Environment notes

- Host: WSL2 NAT (`172.31.136.242`); outbound to the TV works through NAT
  (36669 confirmed open before pairing; ICMP is disabled on this firmware —
  probe TCP, never ping).
- TV-side pages are served via Windows portproxy on the Windows LAN IP
  `192.168.1.210`: port 8765 (recon pages, `launcher/` docroot, POST
  `/api/recon` captured) and port 9000 (u7q installer server, `pub/`
  artifacts + POST `/recon` captures). Both verified 200 through the
  Windows IP before pairing.
- OTA frozen by the owner before this step: auto-update off in the TV
  menu + router-side DNS block of `ota-tv.vidaahub.com`. The on-unit
  `/OAD/AppUpgradeSwitch.json` read-back is pending (recon phase).
- One-MQTT-server discipline: no `vidaa_server.py` or Sidee GUI running;
  the CLI calls are the only broker client.

## State change

- `capabilities.pairing`: `untested` → `working` (Sidee, profile `modern`,
  applist round-trip 2026-12-22).