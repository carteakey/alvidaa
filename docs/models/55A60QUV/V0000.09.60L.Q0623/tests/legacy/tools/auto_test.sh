#!/bin/bash
# Auto test script - execute immediately

TV_HOST="192.168.15.30"
SERVER_HOST="192.168.15.99"
SERVER_PORT="8765"

echo "=========================================="
echo "AUTO TEST - 55A60QUV V0000.09.60L.Q0623"
echo "=========================================="

# Test 1: Server Lane 1 online
echo "[1] Testing Lane 1 server..."
if curl -s --connect-timeout 5 "http://$SERVER_HOST:$SERVER_PORT/api/state" >/dev/null 2>&1; then
    echo "    ✓ Lane 1 server online"
else
    echo "    ✗ Lane 1 server OFFLINE"
fi

# Test 2: SSH port open
echo "[2] Checking SSH port 2222..."
if nc -z -w3 $TV_HOST 2222 2>/dev/null; then
    echo "    ⚠️ Port 2222 is OPEN - SSH root may exist"
else
    echo "    ✓ Port 2222 closed - no SSH root active"
fi

# Test 3: Key files
echo "[3] Checking key files..."
[ -f "server/keys/tv_root_ed25519" ] && echo "    ✓ tv_root_ed25519 exists" || echo "    ✗ tv_root_ed25519 missing"
[ -f "launcher/alvidaa-doom.ipk" ] && echo "    ✓ IPK exists" || echo "    ✗ IPK missing"

echo "=========================================="
echo "NEXT: Manually test SSH if port is open"
echo "=========================================="