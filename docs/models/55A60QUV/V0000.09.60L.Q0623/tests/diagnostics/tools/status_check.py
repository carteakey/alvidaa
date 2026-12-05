#!/usr/bin/env python3
"""
Status check script for 55A60QUV root investigation
Verifica o estado atual da TV antes de tentar instalar o hook
"""
import socket
import sys
import json
from urllib.request import urlopen, Request
from urllib.error import URLError

TV_HOST = "192.168.15.99"
TV_PORT = 8765

def test_port(host, port, timeout=5):
    """Test if a port is open"""
    try:
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        sock.settimeout(timeout)
        result = sock.connect_ex((host, port))
        sock.close()
        return result == 0
    except:
        return False

def http_get(url, timeout=5):
    """Simple HTTP GET"""
    try:
        req = Request(url)
        with urlopen(req, timeout=timeout) as response:
            return response.read().decode('utf-8', errors='ignore')[:500]
    except URLError as e:
        return f"ERROR: {e}"
    except Exception as e:
        return f"ERROR: {e}"

def main():
    print("=" * 60)
    print("STATUS CHECK - 55A60QUV V0000.09.60L.Q0623")
    print("=" * 60)

    # Test 1: TV online (usar /api/state como health check)
    print(f"\n[1] TV Online (porta {TV_PORT})...")
    if test_port(TV_HOST, TV_PORT):
        print(f"    ✓ TV responde em {TV_HOST}:{TV_PORT}")
        health = http_get(f"http://{TV_HOST}:{TV_PORT}/api/state")
        print(f"    Resposta: {health[:100]}")
    else:
        print(f"    ✗ TV NÃO responde em {TV_HOST}:{TV_PORT}")
        print("    PARAR AQUI - TV offline")
        return 1

    # Test 2: SSH root
    print(f"\n[2] SSH Root (porta 2222)...")
    if test_port(TV_HOST, 2222):
        print(f"    ⚠️ Porta 2222 ABERTA - SSH root pode existir!")
        print(f"    Tente: ssh -p 2222 -i server/keys/tv_root_ed25519 root@{TV_HOST}")
    else:
        print(f"    ✓ Porta 2222 fechada - sem SSH root ativo")

    # Test 4: Traversal test
    print(f"\n[4] Teste de traversal (../)...")
    passwd = http_get(f"http://{TV_HOST}:{TV_PORT}/api/open?url=file://../etc/passwd")
    if "root:" in passwd:
        print(f"    ✓ Traversal FUNCIONA - pode ler /etc/passwd")
    elif "ERROR" in passwd:
        print(f"    ✗ Erro na requisição: {passwd}")
    else:
        print(f"    ? Resposta inesperada: {passwd[:200]}")

    # Test 5: Server files
    print(f"\n[5] Arquivos do servidor...")
    import os
    server_keys = "server/keys"
    if os.path.exists(server_keys):
        print(f"    ✓ {server_keys}/ existe")
        if os.path.exists(f"{server_keys}/vidaa_cert.pem"):
            print(f"    ✓ vidaa_cert.pem existe")
        if os.path.exists(f"{server_keys}/vidaa_key.pem"):
            print(f"    ✓ vidaa_key.pem existe")
        if os.path.exists(f"{server_keys}/tv_root_ed25519"):
            print(f"    ✓ tv_root_ed25519 existe")
    else:
        print(f"    ✗ {server_keys}/ NÃO existe")

    print(f"\n{'=' * 60}")
    print("RESUMO:")
    print("-" * 60)
    print("Se traversal FUNCIONA e porta 2222 está fechada:")
    print("  → Pode tentar instalar o hook")
    print("")
    print("Se traversal NÃO FUNCIONA:")
    print("  → Parar aqui, risco mínimo")
    print("")
    print("Se porta 2222 está ABERTA:")
    print("  → Root já existe! Conectar via SSH")
    print("=" * 60)

    return 0

if __name__ == "__main__":
    sys.exit(main())