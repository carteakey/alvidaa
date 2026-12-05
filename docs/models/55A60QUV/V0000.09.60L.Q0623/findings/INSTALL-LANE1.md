# Lane 1 Installation — External Alvidaa Home setup (2026-11-25)

**Purpose:** Document the complete process of reinstalling Alvidaa Home after a factory reset.

## Prerequisites

Before starting, ensure you have:
- Notebook with Alvidaa server code
- TV turned on and connected to LAN
- WiFi MAC address of the TV (Settings → Network → Network Status → Wi-Fi MAC)

## Step-by-step Procedure

### 1. Verify TV IP address

Check the TV's IP on your router or:
**TV Settings → Network → Network Status → IP Address**

Expected: `192.168.15.30` (update if different)

### 2. Start the Alvidaa server

Open a terminal on your notebook:

```bash
cd /home/profgabriel/alvidaa
python3 -I server/vidaa_server.py 192.168.15.30 8765
```

Where:
- `192.168.15.30` = TV IP address (`TV_HOST`)
- `8765` = server port

Expected output:
```
connected to TV at 192.168.15.30:36669 (token auth)
launcher at http://<this-host>:8765/  (WS at /ws) — watcher running
```

### 3. Install Alvidaa Home on the TV

1. On the TV, open the **Browser** app
2. Navigate to: `http://192.168.15.99:8765/install-alvidaa-home.html`
   - `192.168.15.99` = IP of the notebook (SERVER_HOST)
3. Click **"Add Home"** button
4. TV should show result with `status: 200`

### 4. Reboot the TV

After installation:
1. Go to **Settings → System → Restart**
2. Or power cycle the TV

This step is required to refresh the app list and register the new "Home" tile.

### 5. Verify installation

After reboot:
1. From the main launcher, you should see a **Home** tile
2. Select and open it
3. The Alvidaa Home page should load with:
   - Clock
   - App tiles
   - Settings gear icon

### 6. Configure Home watcher (optional but recommended)

In Alvidaa Home:
1. Click the gear icon (⚙️)
2. Set **Home button delay** to 0 (default)
3. Ensure `watcher.enabled` is active (should be by default)

The watcher ensures that pressing the physical Home button on the remote returns to Alvidaa Home. Expected server log after pressing Home:

```
watcher: VIDAA home detected -> {'ok': True, 'launched': 'Home', 'url': 'http://<server>:8765/'}
```

`launched: 'Home (custom)'` is the URL fallback used before the app list has ingested the tile; it also works.

## Important Files

| File | Purpose |
|------|---------|
| `server/config.json` | Server configuration (serverUrl, watcher settings) |
| `server/keys/tokens.json` | MQTT pairing credentials (auto-generated) |
| `launcher/install-alvidaa-home.html` | Installation page |
| `launcher/remove-alvidaa-home.html` | Removal page |

## Common Issues

| Symptom | Cause | Solution |
|---------|-------|----------|
| "Installation did not complete" | Server not running or wrong IP | Verify server is running with correct TV_IP |
| "TypeError: Failed to fetch" | Bug in `reportUrl` generation | Ensure `vidaa_server.py` uses `PORT` not hardcoded `8766` |
| Tile not appearing after install | App list not refreshed | Reboot TV |
| WebSocket connection fails | MQTT rejected (rc=134/135) | Run `pair.py` first |

## Teardown (Removal)

To remove Alvidaa Home:

1. On TV Browser: `http://192.168.15.99:8765/remove-alvidaa-home.html`
2. Click "Remove"
3. Settings → Apps → Alvidaa Home → Uninstall
4. Stop the server with Ctrl+C

## Network Diagram

```
                    LAN Network (192.168.15.x)
                    ┌─────────────────────────────────┐
                    │                                 │
                    ▼                                 ▼
              ┌───────────┐                     ┌───────────┐
              │   TV      │                     │ Notebook  │
              │ 192.168.15.30                  │ 192.168.15.99
              │ - VIDAA   │◄──MQTT/TLS──┐     │ - vidaa_server.py
              │ - Browser │             │     │ - Port 8765 (HTTP)
              │ - Apps    │             │     │ - Port 36669 (MQTT)
              └───────────┘             │     └───────────┘
                                        │           │
                                        │           │
                                        └───────────┘
                                           Alvidaa Home tile
                                           points to:
                                           http://192.168.15.99:8765/
```

## Verification Checklist

- [x] Pair tokens.json created (`server/keys/tokens.json` exists)
- [x] Server running with correct TV_HOST
- [x] Install page accessible in TV browser
- [x] Installation returned status 200
- [x] TV rebooted after installation
- [x] "Home" tile appears in launcher
- [x] Alvidaa Home opens and displays correctly
- [x] Home watcher tested (press Home button on remote) — returns to Alvidaa (2026-11-26)
- [ ] "INSTALL AS APP" status verification pending

## Known issues

### "INSTALL AS APP" fails with "client request permission check error, please check appconfig"

This error is a firmware **identity gate** that prevents apps from modifying system configuration. Alvidaa Home installs as a tile, but installation as a native app (replacing VIDAA Home) is blocked.

**Workaround/Note:** Use Alvidaa as a separate app, not as the native Home app. The "Home" tile points to the server URL and works normally.

### Watcher failure (resolved 2026-11-26): the registry file was missing

The 2026-11-25 log showed:

```
watcher: VIDAA home detected -> {'ok': False, 'error': 'launcher app not found in applist'}
```

The cause was **not** the identity gate. A read-only FaaS probe found
`/APPS/websdk/Appinfo.json` missing (`ENOENT`); with no registry file there was
no `vidaa-home` entry, so the boot-time app list had nothing to match.

Fix: the installer now creates `{"AppInfo": []}` when the file is absent, and
`launch_home()` falls back to the configured `serverUrl` with `urlType: "1"`
when no app-list entry matches. After recreating the registry and a real power
cycle the app list went 45 → 46 apps and the watcher logged
`launched: 'Home'`. See
[02-registry-recovery.md](./02-registry-recovery.md) and
[03-post-reboot-verification.md](./03-post-reboot-verification.md).

### "Home does nothing after boot until Alvidaa is opened once" (resolved 2026-11-29)

The watcher only acts while its MQTT session is up, and paho's default
reconnect backoff climbs to 120 s. After a mains cycle the server could still be
reconnecting while the TV UI was already up, so the first Home presses went
unanswered; opening Alvidaa by hand coincided with the reconnect. The server now
sets `reconnect_delay_set(min_delay=1, max_delay=5)` and logs one line per
`statetype` transition (`state: app name='home' appId='vidaa-home'`), so the
watcher's input and decision are both visible. A second mains cycle reproduced
the full chain with the Home press made **first**, before any app launch. See
[04-second-power-cycle.md](./04-second-power-cycle.md).

### App icons returning 404 (fixed)

The `/icon/{appId}` proxy returned 404 for every app on 2026-11-25. On
2026-11-26 the log shows `GET /icon/... 200` for the app list; the icon cache
now populates.

### Root/DOOM not available (web Doom works)

SSH on port 2222 with key `tv_root_ed25519` times out — no root on this
firmware/model. The web Doom tile (`/doomweb/`) runs; only the native
framebuffer path is blocked. The watcher no longer raises a traceback when
root SSH is unreachable.

## References

- [Launcher architecture](../../../../launcher/LANES.md)
- [Alvidaa Home install guide](../../../../launcher/ALVIDAA-HOME-INSTALL.md)
- [Server migration guide](../../../../launcher/ALVIDAA-HOME-SERVER-MIGRATION.md)