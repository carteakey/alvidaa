# 04 — Second power cycle: the tile survives, and the Home button answers on the first press

**Observed:** 2026-11-29
**Device:** `55A6NV` / platform `55A60QUV`, MTK9603, `V0000.09.60L.Q0623`

This note closes the "second power cycle" item left open by
[03-post-reboot-verification.md](./03-post-reboot-verification.md). It also
records the server-side change that explains the owner's earlier report:
**after a cold boot, pressing Home did nothing until the Alvidaa tile had been
opened once.**

## What the owner did

1. Powered the TV off at the mains, waited, powered it back on.
2. Let the UI come up.
3. Pressed **Home** on the remote **without opening Alvidaa first** — the exact
   shape that used to fail.
4. The Alvidaa Home page opened.

The `Home` tile was visible on the launcher before the button was pressed.

## What the server logged

```
state: app name='home' appId='vidaa-home'
watcher: VIDAA home detected -> {'ok': True, 'launched': 'Home', 'url': 'http://192.168.15.99:8765/'}
192.168.15.30 host=192.168.15.99:8765 "GET / HTTP/1.1" 200 -
```

Read together, the three lines say:

| Line | What it proves |
|---|---|
| `state: app … appId='vidaa-home'` | the TV reports the installed web app as the active app state — the watcher's input was real, not a stale cache |
| `launched: 'Home'` | the bounce came from the **applist entry** path, not the `serverUrl` fallback (`Home (custom)`); so the registry was ingested at this boot |
| `GET / 200` | the TV browser actually fetched the launcher page |

A read-only check on the host the same day confirmed the server side was in the
expected shape: `/api/state` → `{"ok": true, "state": "app"}`, `/api/watcher` →
`{"ok": true, "delay": 0, "paused": false}`.

## The registry survived a second boot

This cycle is behavioural evidence, not a byte read: no `fileRead` module was
run this time. But the applist match (`launched: 'Home'`, not the fallback)
cannot happen unless `/APPS/websdk/Appinfo.json` existed and carried the
`vidaa-home` entry when the TV built its app list. Combined with the byte-level
read after the first cycle, persistence is now observed across **two** cold
boots.

## Why the first Home press used to fail

The watcher only acts while its MQTT session is up:

```python
if self.connected.is_set():
    if w.get("enabled", True) and not w.get("paused", False):
        self.call("ui_service", "gettvstate")
```

`paho` defaults to an exponential reconnect backoff that climbs to **120 s**.
The TV is off for minutes during a mains cycle, so the client could land a
minute or two after the UI was already up. In that window the watcher was
silent: the Home press went to the stock home screen and nothing answered it.
Opening Alvidaa by hand happened to coincide with the reconnect, which made the
button look like it "started working after the app was opened".

Two server changes fix and expose that:

| Change | Effect |
|---|---|
| `reconnect_delay_set(min_delay=1, max_delay=5)` | after the TV returns, the session is back within a few seconds — before the owner reaches for the remote |
| one log line per `statetype` transition | the watcher's only input is now visible; a boot state we never see is as diagnosable as one we reject |

The second change is why this note can quote `state: app name='home'` at all.
Neither change touches the TV.

## Result

The launcher lane is verified end-to-end across two cold boots:

1. registry written through the FaaS `fetchFile` lane (uid 314), survives boot;
2. tile ingested into the boot-time applist on both cycles;
3. Home button bounce works on the **first** press after boot, with no manual
   app launch;
4. the bounce is logged with both its input (`state:`) and its outcome
   (`watcher:`).

## Still open

- What removed the registry on 2026-11-25 is still unexplained. Two surviving
  boots make an ordinary boot-time cleanup less likely, not more.
- Build date remains unconfirmed.
- Root lane on this unit is still untested; the direct page `fileWrite` gate is
  unchanged at 503.
