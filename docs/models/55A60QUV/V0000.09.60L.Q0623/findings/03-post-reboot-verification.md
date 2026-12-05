# 03 — Post-power-cycle verification: tile, Home bounce, Doom

**Observed:** 2026-11-26
**Device:** `55A6NV` / platform `55A60QUV`, MTK9603, `V0000.09.60L.Q0623`

The owner power-cycled the TV after the registry was recreated
([02-registry-recovery.md](./02-registry-recovery.md)). This note records what
was measured afterwards, all of it read-only or owner-driven.

## Registry survived the boot

A second read-only FaaS module run (same `basic/fetcher` lane, uid 314)
returned the registry unchanged:

| Field | Before cycle | After cycle |
| --- | --- | --- |
| `/APPS/websdk/Appinfo.json` | 425 B, uid 314, gid 314, mode 664 | 425 B, uid 314, gid 314, mode 664 |
| mtime | `2026-11-26T19:04:24Z` | `2026-11-26T19:04:24Z` (unchanged) |
| entries | 1 (`vidaa-home`) | 1 (`vidaa-home`) |
| `/APPS/websdk/` | `Appinfo.json`, `Appinfo.json.alvidaa-home.bak`, `hasgamehub.json` | same |

The sibling `hasgamehub.json` was rewritten during boot (mtime moved
`13:41:02Z` → `13:41:06Z`, TV clock), while `Appinfo.json` was left untouched.
So the firmware does **not** clean `/APPS/websdk` at boot — it rewrites only
its own file. The registry and the `.alvidaa-home.bak` backup both persist.

## The tile entered the applist

The MQTT applist is built at boot. Immediately after the reinstall it still
returned 45 apps; after the power cycle:

```
state: app  installed: True  apps: 46
home: [('Home', '/icon/vidaa-home'), ('V Home', '/icon/2562')]
```

The count moved 45 → 46 and the new entry is `Home` with the server icon,
confirming that the registry file is ingested at boot — standby is not enough.
This reproduces the 55E7QTUK result (`findings/01-launcher-install.md`) on a
`09.60L` build.

## The Home button bounces to Alvidaa

The watcher matched the applist entry instead of falling back:

```
watcher: VIDAA home detected -> {'ok': True, 'launched': 'Home', 'url': 'http://192.168.15.99:8765/'}
```

That is the applist path (`launched: 'Home'`), not the `serverUrl` fallback
(`launched: 'Home (custom)'`). The owner confirmed the Home button returns to
Alvidaa Home. Early log lines after the server restart show
`RuntimeError: Message publish failed` because the watcher fired before the
MQTT session reconnected; those are ordering noise, not a TV-side failure.

## Doom

The web tile runs on this firmware. `server/probe-report.json` recorded a
fresh boot of the web build after the cycle:

```
{"kind": "doom-web-ready", "wasm": true, "wad": "doom1.wad", "at": "2026-11-26T19:16:26Z"}
```

Only the `timidity.cfg` MIDI warning follows, which is expected (no MIDI bank
shipped with the tile). The native framebuffer path is still blocked on this
SoC — `/api/doom/start` keeps returning the `Use /doomweb/` redirect.

## SSDP now answers

An `M-SEARCH` that previously produced no descriptor returned a MediaRenderer
description at `http://<tv>:18400/MediaServer/rendererdevicedesc.xml`:

```
region=13
transport_protocol=3290
platform=1
brand=his
vidaa_support=1
```

So `transport_protocol` is `3290` for this unit, not unknown. The earlier
silence was environmental (query/response timing), not a firmware change.

## Result

The launcher lane is verified end-to-end on this exact firmware:

1. registry write through the FaaS `fetchFile` lane (uid 314);
2. tile ingested into the boot-time MQTT applist after a real power cycle;
3. Home button bounce to the Alvidaa URL;
4. Doom web tile.

The direct page `fileWrite` / "INSTALL AS APP" gate is unchanged (503
`client request permission check error, please check appconfig`). The FaaS lane
is the working write primitive, not a bypass of that gate.

## Still open

- ~~A second power cycle after the successful one.~~ Run on 2026-11-29; see
  [04-second-power-cycle.md](./04-second-power-cycle.md).
- What removed the registry on 2026-11-25 remains unexplained. The new file is
  owned by uid 314 / gid 314, whereas the directory is gid 902; a factory-reset
  or a vendor cleanup step is the likely cause, but it was not captured.
- Root lane on this unit is still untested.
