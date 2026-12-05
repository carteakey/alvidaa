# Diagnosing Lane 1 vs. Lane 2

## Current status

### Identified problem
- **Server running on**: TV (192.168.15.30) ← WRONG for Lane 1
- **Config points to**: This PC (192.168.15.99) ← correct IP
- **TV can**: Load pages, but cannot complete communication

### Expected architecture (Lane 1)

```
TV (192.168.15.30)        ←→        PC (192.168.15.99)
  |                                                  |
  |  Browser loads Home App →                       |
  |  Home App tries to reach server →               |
  |                                                  |
  |  http://192.168.15.99:8765/api/state  ← FAIL    |
  |      (port 8765 is on the TV, not the PC)        |
```

### Correct architecture (Lane 1)

```
TV (192.168.15.30)        ←→        PC (192.168.15.99)
  |                    MQTT                           |
  |  Browser → Home App → http://192.168.15.99:8765  |
  |          → /api/open?url=...                    |
  |          → /api/recon                            |
```

## Required fixes

### 1. Stop the server on the TV
```bash
# On the TV (via SSH or a terminal on the PC):
pkill -f "vidaa_server.py"
```

### 2. Start the server on the PC (.99)
```bash
# Ensure .host points to .99
echo "192.168.15.99" > /home/profgabriel/alvidaa/server/.host

# Start the server
cd /home/profgabriel/alvidaa/server
./venv/bin/python vidaa_server.py 192.168.15.99 8765
# OR
./start-visible.sh
```

### 3. Check `config.json`
```json
{
  "serverUrl": "http://192.168.15.99:8765",  // ✓ Correct
  ...
}
```

## How to verify that Lane 1 is working

1. TV loads Home App → redirects to `http://192.168.15.99:8765`
2. Browser displays the launcher page
3. The "INSTALL AS APP" and "INSTALL ROOT HOOK" buttons appear
4. `/api/state` responds on port 8765 of the PC

## How to verify Lane 2 (if root is installed)

If Hook v13 was installed:
1. TV points to `http://127.0.0.1:8770/`
2. The on-TV bridge is running
3. SSH on port 2222 works

## Next steps

1. **Check which lane is active**:
```bash
curl -s http://127.0.0.1:8770/api/state  # Lane 2 (on the TV)
curl -s http://192.168.15.99:8765/api/state  # Lane 1 (on the PC)
```

2. **For Lane 1**: The server must run on the PC (.99)
3. **For Lane 2**: The bridge must run on the TV (.30)
