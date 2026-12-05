# Verifying Traversal (`../`) — 55A60QUV V0000.09.60L.Q0623

## The issue

The `INSTALL ROOT HOOK` button on `recon.html` **always appears** in red (`#301`, `#f88`). Its text does not change automatically—you **must click** the button and observe the result.

## How to verify correctly

### Option 1: Use the original page

Open this URL on the TV:
- `http://192.168.15.99:8765/recon.html`

Click **INSTALL ROOT HOOK** and **observe the message**.

**Possible results:**

| Message | Meaning |
|----------|---------|
| `ROOT HOOK INSTALLED` | Traversal works! |
| `hook read blocked: ...` | Traversal is blocked |
| `FAILED ...` | Write error |
| `otaTest.sh EXISTS (foreign)` | A hook already exists |

### Option 2: Use the dedicated test page

Open this URL on the TV:
- `http://192.168.15.99:8765/docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/traversal_status.html`

Click the button and check the status.

## What each result means

### If traversal WORKS
- You can read `../etc/passwd`
- You can write to `../var/local/`
- The button installs the hook and displays "ROOT HOOK INSTALLED"

### If traversal is BLOCKED
- Message: "hook read blocked: [error]"
- Nothing is written; the TV remains unchanged

## Files created

| File | Purpose |
|------|---------|
| `docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/traversal_status.html` | Dedicated traversal test |
| `docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/traversal_test.html` | Additional read/write test |
| `docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/quick_test.sh` | Status script (updated) |
| `docs/models/55A60QUV/V0000.09.60L.Q0623/tests/diagnostics/tools/watcher.sh` | Real-time log monitor |
| `docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/traversal_investigator.py` | Sequential investigation script |
| `docs/models/55A60QUV/V0000.09.60L.Q0623/tests/diagnostics/launcher/diag-traversal-investigator.html` | Dedicated page for advanced tests |
| `docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/steps_root_55a60quv.md` | Sequential test documentation |

## Next steps

```bash
cd /home/profgabriel/alvidaa

# 1. Open on the TV:
# http://192.168.15.99:8765/docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/traversal_status.html

# 2. Check the result:
#    ✓ If "TRAVERSAL WORKS!" → continue
#    ✗ If "TRAVERSAL BLOCKED" → stop

# 3. If it works:
#    ./docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/create_tvtools.sh
#    python3 -m http.server 4444 --bind 192.168.15.99
#    Do not run the legacy hook installer; it is intentionally excluded.
```

## Minimal risk

If traversal is blocked, **nothing happens**. The TV remains unchanged. A blocked traversal attempt cannot cause damage.
