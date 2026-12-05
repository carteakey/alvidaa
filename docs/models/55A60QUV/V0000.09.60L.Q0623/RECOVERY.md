# Recovery — 55A6NV after factory reset

**Purpose:** Restore Lane 1 (external Alvidaa Home) after a factory reset of the TV.

> **Applies to `55A6NV` (platform model `55A60QUV`) on `MTK9603`, VIDAA `U09.60`,
> firmware `V0000.09.60L.Q0623`.** This guide assumes that pairing (MQTT certificate
> and credentials) was completed previously. If pairing has expired, run
> the pairing procedure first.

**✅ Watcher (updated 2026-11-29):** The Home button returns to Alvidaa after
a full power cycle—including on the **first** press after boot, without
opening the app first. The earlier failure was not the identity gate: the file
`/APPS/websdk/Appinfo.json` was missing, so the tile did not exist and the
boot-time app list did not contain `vidaa-home`. The installer now creates the
registry entry when it is missing. See
[02-registry-recovery.md](./findings/02-registry-recovery.md),
[03-post-reboot-verification.md](./findings/03-post-reboot-verification.md) and
[04-second-power-cycle.md](./findings/04-second-power-cycle.md).

## Post-reset state

After a factory reset, the TV returns to its original state:
- ❌ Installed Alvidaa Home (`vidaa-home` tile) removed
- ❌ Watcher configuration disabled
- ✅ MQTT pairing may still be active (tokens may be valid for 30 days)
- ✅ External server may still be running

## Check pairing status

### Option 1: Try connecting to the TV (fastest)

On your laptop (where the server runs):

```bash
cd /home/profgabriel/alvidaa
python3 -I server/vidaa_server.py 192.168.15.30 8765
```

Check the output:
- **If you see "connected to TV at 192.168.15.30:36669 (token auth)"** → Pairing is still valid
- **If you see "MQTT rejected (rc=134...)"** → Token expired; pairing must be repeated
- **If you see "TV not reachable"** → TV is offline or its IP changed

### Option 2: Check tokens

```bash
cat server/keys/tokens.json | python3 -m json.tool
```

If the file is empty or does not exist, pairing must be repeated.

## Procedure A: Pairing is still valid

If pairing is active, simply reinstall the launcher:

### Step 1: Check the server configuration

```bash
cat server/config.json | python3 -m json.tool
```

`serverUrl` must point to the laptop’s correct LAN IP address.

### Step 2: Install Alvidaa Home

1. Make sure the server is running:
   ```bash
   cd /home/profgabriel/alvidaa
   python3 -I server/vidaa_server.py 192.168.15.30 8765
   ```

2. On the TV, open the browser and go to:
   ```
   http://192.168.15.99:8765/install-alvidaa-home.html
   ```
   (192.168.15.99 = laptop server IP)

3. Click "Add Home" (not "Remove")

4. The TV should display `status: 200`. If the registry entry already exists, the response is
   `{"alreadyInstalled":true}` and nothing is rewritten; it is safe to click.

5. Restart the TV (Settings → System → Restart, or unplug it) to
   refresh the app list. The list is built at boot; standby is not sufficient.

### Step 3: Verify the installation

After restarting, check:
- The main screen should show the tile **"Home"**
- Select and open it → The page with the clock and app tiles should appear

If the tile does not appear, check whether the registry entry survived boot:

```
http://192.168.15.99:8765/diag-appinfo-read.html?run=1
```

The response should show `/APPS/websdk/Appinfo.json` with `ids: ["vidaa-home"]`.
If it returns `ENOENT`, run the installer again (it creates the file).

### Step 4: Configure the Home watcher

In Alvidaa Home:
1. Click the gear icon (⚙️)
2. Adjust `homeDelay` if needed (default: 0)
3. Ensure `watcher.enabled: true`

The watcher should log:

```
state: app name='home' appId='vidaa-home'
watcher: VIDAA home detected -> {'ok': True, 'launched': 'Home', 'url': 'http://<server>:8765/'}
```

The first line is the watcher **input** (one per `statetype` transition); the
second is the decision. If only the first appears, the bounce was blocked (cooldown,
`paused`, or app missing from the app list).

`launched: 'Home (custom)'` is the URL fallback (used before the first boot
in which the app list recognizes the tile); it also works.

> **When turning the TV back on:** the watcher only acts while the MQTT session is alive. The client now
> reconnects in 1–5 s (`reconnect_delay_set`), so the Home button responds soon
> after the UI starts. Before this fix, paho’s default backoff could reach
> 120 s—in that interval the Home button did nothing until the app was opened manually.

### Step 5: Check that the server is running

On the laptop, check that the server is still running. For 24/7 operation:
```bash
# View logs
journalctl --user -u alvidaa -f  # if installed as a service

# Or use start-visible.sh
./server/start-visible.sh
```

## How to find the TV’s Wi-Fi MAC address

**Before pairing:** Go to Settings → Network → Network Status → Wi-Fi MAC

The MAC address format is `XX:XX:XX:XX:XX:XX` (or 12 hexadecimal characters without colons). `pair.py` accepts both formats.

> **Important:** Some firmware versions require the MAC address in **uppercase** and **XX:XX:XX:XX:XX:XX format** (with colons). `pair.py` automatically tries both formats.

## Procedure B: Pairing has expired

If pairing has expired (rc=134 or 135), pair the TV again:

### Step 1: Remove old tokens

```bash
rm -f server/keys/tokens.json
```

### Step 2: Get the TV’s Wi-Fi MAC address

On the TV, go to:
**Settings → Network → Network Status → Wi-Fi MAC**

Copy the TV MAC address (for example, `<tv-wifi-mac>`).

### Step 3: Run `pair.py`

```bash
cd /home/profgabriel/alvidaa/server
TV_MAC='<tv-wifi-mac>' python3 -I pair.py 192.168.15.30
```

Where:
- `TV_MAC` is the TV’s Wi-Fi MAC address
- `192.168.15.30` is the TV’s IP address on the LAN

A four-digit PIN will appear on the TV. Enter it in the terminal when prompted.

### Step 4: Verify pairing

`tokens.json` should be created and contain data. Test it:

```bash
python3 -I server/vidaa_server.py 192.168.15.30 8765
```

It should display: "connected to TV ... (token auth)"

### Step 5: Install Alvidaa Home (see Procedure A)

Follow Procedure A, Step 2.

## Teardown (uninstallation)

To remove Alvidaa Home:

1. On the TV, open the browser and go to:
   ```
   http://192.168.15.99:8765/remove-alvidaa-home.html
   ```

2. Click "Remove"

3. Delete the Alvidaa Home tile from the TV (Settings → Apps → Alvidaa Home → Uninstall)

4. Stop the server on the laptop (Ctrl+C)

## Common issues

| Issue | Cause | Solution |
|---|---|---|
| "MQTT rejected rc=134" | Token expired | Repeat pairing |
| "MQTT rejected rc=135" | Invalid certificate | Use the correct certificate |
| "install: ok" but the tile does not appear | App list was not refreshed | Restart the TV (full power cycle) |
| WebSocket does not connect | Firewall or antivirus is blocking it | Allow port 8765 |
| Home does not return to Alvidaa | Watcher is disabled or tile is missing from the app list | See Step 4; check `watcher.enabled` |
| Home does nothing after a power cycle until Alvidaa is opened once | Server MQTT session is still reconnecting (old backoff up to 120 s) | Use the server with `reconnect_delay_set(1, 5)`; check the log for `state: app …` and then `watcher: … launched: 'Home'` |
| Installation returns `ENOENT` | Registry entry is missing and installer is outdated | Update the installer (it creates the file) |

## Relevant files

| Path | Purpose |
|---|---|
| `server/config.json` | Server configuration (`serverUrl`, watcher) |
| `server/keys/tokens.json` | Pairing credentials (do not commit) |
| `server/keys/vidaa_cert.pem` | Client certificate |
| `server/keys/vidaa_key.pem` | Client private key |
| `launcher/install-alvidaa-home.html` | Installation page |
| `launcher/remove-alvidaa-home.html` | Removal page |

## Next steps

After Lane 1 is working:
- Test navigation between apps
- Verify the watcher: pressing Home on the remote should return to Alvidaa
  (confirmed on 2026-11-26 and 2026-11-29, including the first press after boot)
- Consider moving to 24/7 operation (run as a systemd service)
- Investigate what removed the registry entry on 2026-11-25 (it survived two boots)
- Update `docs/models/55A60QUV/V0000.09.60L.Q0623/findings/00-project-progress.md`