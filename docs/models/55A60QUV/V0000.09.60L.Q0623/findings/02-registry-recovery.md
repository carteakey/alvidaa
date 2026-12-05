# 02 — Web registry was missing; installer could not create it

**Observed:** 2026-11-26
**Device:** `55A6NV` / platform `55A60QUV`, MTK9603, `V0000.09.60L.Q0623`

## What was measured

A read-only FaaS module (the same `basic/fetcher` lane the installer uses)
was staged through [diag-appinfo-read.html](../tests/diagnostics/launcher/diag-appinfo-read.html)
and returned:

| Path | Result |
| --- | --- |
| `/APPS/websdk/Appinfo.json` | `ENOENT` — the web-app registry did not exist |
| `/APPS/websdk/` | `["hasgamehub.json"]` only |
| `/APPS/websdk` metadata | uid 314, gid 902, mode 775 |
| `/APPS/pkgs/appinfo.json` | 580 B, uid 314, gid 314, mode 644, no `AppInfo` array |

The MQTT `applist` returned 45 apps with no `Home` entry, and the watcher
fell back to `{'launched': 'TV Browser', 'url': 'browser'}`. The Home tile
and the watcher bounce were both gone because the registry file itself had
been removed. The directory mtime records a later modification, but the TV
clock is not trustworthy enough to date the deletion.

## Why reinstall was harder

[install-alvidaa-home.js](../../../../../launcher/install-alvidaa-home.js)
required the target to already exist and to match the factory metadata
(`uid 314, gid 902, mode 664`). With the file missing it returned
`{"error": "ENOENT"}` and wrote nothing.

The FaaS lane itself was still open: `basic/fetcher` started, `fetchFile`
staged the module (`ret: true`, `"download finished"`), and the module ran
as uid 314.

## Fix and reinstall

- The installer now treats `ENOENT` as factory state and creates
  `{"AppInfo": []}`. It records but no longer enforces gid/mode (the
  fetcher runs gid 314, the factory file was gid 902) and chmods the result
  to 664. Ownership by uid 314 is still enforced when the file exists.
- The remover treats `ENOENT` as `alreadyRemoved` and chmods after write.
- Reinstalled through `/install-alvidaa-home.html?install=confirm`:
  registry 425 B, uid 314, gid 314, mode 664, one entry
  `vidaa-home` → `http://<server>:8765/`.
- A second run returned `alreadyInstalled: true` (no write).

The install page now reports its result to `/api/probe`; the old
`AlvidaaConfig.reportUrl` (`/report`) returned 404 and silently discarded
the record.

## Watcher

`launch_home()` now falls back to the configured `serverUrl` when no
matching applist entry exists, and launches it with `{"urlType": "1"}` (the
`/api/open` shape). The bare "TV Browser" fallback is no longer the first
stop.

## Still open

- The MQTT applist is built at boot: it still had 45 apps immediately after
  the reinstall. A full power cycle (Settings → System → Restart, or mains
  off/on) is required for the registry entry to be ingested; standby is not
  enough.
- Persistence across that power cycle is the next measurement. If the
  firmware removes unknown entries from `/APPS/websdk` at boot, the tile
  will need a different persistence lane.
