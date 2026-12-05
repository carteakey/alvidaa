# Creating `tvtools.tar.gz` for Hook v13

## Requirements

The `otaTest.sh` hook downloads `tvtools.tar.gz` from `http://<ip>:4444/tvtools.tar.gz` and expects:

```
tvtools.tar.gz
├── busybox          (static ARM armv7 executable)
├── dropbear         (static ARM armv7 executable)
└── dropbearkey      (binary or script)
```

## Option 1: Use a TV that is already rooted (simplest)

If you have access to another 50A51HUV model or any rooted VIDAA TV:

```bash
# On the already-rooted TV:
ssh root@<other-tv-ip> "ls -la /var/local/tvtools/"

# Copy the binaries:
scp root@<other-tv-ip>:/var/local/tvtools/{busybox,dropbear,dropbearkey} /tmp/tvtools_build/

# Create the tar archive:
cd /tmp/tvtools_build
tar czf ~/tvtools.tar.gz busybox dropbear dropbearkey
```

## Option 2: Build from source

### busybox

```bash
# See documentation in tools/he40/ or tools/u7q/
# Typical build:
git clone https://github.com/micropython/unix-wrapper.git busybox-build
cd busybox-build
# Cross-compile for ARM armv7
```

### dropbear

```bash
# See: docs/models/50A51HUV/09.01O.P0813/README.md
# Typical build with zig cc:
git clone https://github.com/mkj/dropbear.git
cd dropbear
./configure --host=arm-linux-musleabihf --disable-zlib
make
```

## Option 3: Use stubs for testing (NOT REAL ROOT)

The `docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/create_tvtools.sh` script creates stubs for testing, but **does not provide real root access**.

For testing only:

```bash
chmod +x docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/create_tvtools.sh
./docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/create_tvtools.sh /tmp/tvtools_build ~/tvtools.tar.gz
```

The stubs only let the hook run up to the point where it attempts to execute the binaries.

---

## Complete procedure

```bash
# 1. Create tvtools stubs (or use real copies)
./docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/create_tvtools.sh

# 2. Start an HTTP server
cd /home/profgabriel/alvidaa
python3 -m http.server 4444 --bind 192.168.15.99

# 3. On the TV, open:
# http://192.168.15.99:8765/recon.html
# Check whether the "INSTALL ROOT HOOK" button is active

# 4. If active, open:
# The legacy hook installer is intentionally excluded; do not use that method.
# (or use recon.html and click the button)

# 5. After success, REBOOT the TV

# 6. Verify root access:
ssh -p 2222 -i server/keys/tv_root_ed25519 root@192.168.15.99
```

---

## Risks

| Situation | Probability | Action |
|-----------|-------------|--------|
| Traversal is blocked | HIGH | Nothing happens; the TV remains unchanged |
| Fetch fails | MEDIUM | Check the HTTP server |
| Root access works | LOW | The TV will have permanent root access |

⚠️ **This method was tested on firmware 09.01O.P0813, not 09.60L.Q0623.**
