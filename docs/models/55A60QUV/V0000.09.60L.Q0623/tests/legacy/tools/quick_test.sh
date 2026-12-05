#!/bin/bash
# Quick test for 55A60QUV root investigation
# Run manually: bash docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/quick_test.sh

TV_HOST="192.168.15.99"
TV_PORT="8765"

echo "=========================================="
echo "Quick Test - 55A60QUV V0000.09.60L.Q0623"
echo "=========================================="

# Test 1: TV online (usar /api/state como health check)
echo "[1] Testing TV connection..."
if curl -s --connect-timeout 5 "http://$TV_HOST:$TV_PORT/api/state" >/dev/null 2>&1; then
    echo "    ✓ TV is online"
else
    echo "    ✗ TV is NOT responding - STOP HERE"
    exit 1
fi

# Test 2: SSH root already exists
echo "[2] Checking if SSH root exists..."
if nc -z -w3 $TV_HOST 2222 2>/dev/null; then
    echo "    ⚠️ Port 2222 is OPEN - SSH root may already exist!"
    echo "    Try: ssh -p 2222 -i server/keys/tv_root_ed25519 root@$TV_HOST"
else
    echo "    ✓ Port 2222 closed - no SSH root active"
fi

# Test 3: Traversal test (via fileRead API)
echo "[3] Testing traversal (../)..."
# A abordagem correta é usar HiUtils_createRequest via recon.html
# O curl direto não funciona pois /api/open requer http url
echo "    Para testar traversal, abra na TV:"
echo "    http://$TV_HOST:$TV_PORT/docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/traversal_test.html"
echo "    (ou http://$TV_HOST:$TV_PORT/recon.html)"
echo "    O botão INSTALL ROOT HOOK só aparece se o traversal funcionar"

# Test 4: Key files
echo "[4] Checking key files..."
[ -f "server/keys/vidaa_cert.pem" ] && echo "    ✓ vidaa_cert.pem exists" || echo "    ✗ vidaa_cert.pem missing"
[ -f "server/keys/vidaa_key.pem" ] && echo "    ✓ vidaa_key.pem exists" || echo "    ✗ vidaa_key.pem missing"
[ -f "server/keys/tv_root_ed25519" ] && echo "    ✓ tv_root_ed25519 exists" || echo "    ? tv_root_ed25519 missing (will be generated)"

echo ""
echo "=========================================="
echo "NEXT STEPS:"
echo "=========================================="
echo "If traversal WORKS:"
echo "  1. Create tvtools.tar.gz (see docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/tools/create_tvtools.sh)"
echo "  2. Start HTTP server: python3 -m http.server 4444"
echo "  3. Visit: http://$TV_HOST:$TV_PORT/docs/models/55A60QUV/V0000.09.60L.Q0623/tests/legacy/launcher/hookinstall-55a60quv.html.disabled"
echo "  4. Click INSTALL ROOT HOOK"
echo "  5. Reboot TV"
echo ""
echo "If traversal BLOCKED:"
echo "  STOP HERE - root path is already patched"
echo "=========================================="