#!/usr/bin/env python3
"""
Traversal Investigator - Testes sequenciais para 55A60QUV
Data: 2026-11-23
"""

import json
import time
from datetime import datetime

# Configuração
TV_HOST = "192.168.15.99"  # Computador que roda o server
SERVER_PORT = "8765"

def log(msg, level="INFO"):
    timestamp = datetime.now().strftime("%H:%M:%S")
    prefix = {"INFO": "ℹ", "OK": "✓", "WARN": "⚠", "ERR": "✗"}
    print(f"[{timestamp}] {prefix.get(level, 'ℹ')} {msg}")

def main():
    print("=" * 60)
    print("TRAVERSAL INVESTIGATOR - 55A60QUV V0000.09.60L.Q0623")
    print("=" * 60)
    log("Iniciando investigação de traversal", "INFO")

    # Test 1: Verificar se o server está online
    log("\n--- TESTE 1: Servidor online ---", "INFO")
    try:
        import urllib.request
        req = urllib.request.Request(f"http://{TV_HOST}:{SERVER_PORT}/api/state")
        with urllib.request.urlopen(req, timeout=5) as response:
            data = response.read().decode('utf-8', errors='ignore')[:200]
            log(f"Servidor responde: {data[:100]}", "OK")
    except Exception as e:
        log(f"Servidor offline ou erro: {e}", "ERR")
        return 1

    # Test 2: Verificar arquivos existentes
    log("\n--- TESTE 2: Arquivos do projeto ---", "INFO")

    files_to_check = [
        "server/keys/vidaa_cert.pem",
        "server/keys/vidaa_key.pem",
        "server/keys/tv_root_ed25519",
        "docs/models/55A60QUV/V0000.09.60L.Q0623/tests/diagnostics/launcher/diag-traversal-investigator.html"
    ]

    import os
    base_dir = "/home/profgabriel/alvidaa"
    for f in files_to_check:
        path = os.path.join(base_dir, f)
        if os.path.exists(path):
            log(f"{f} existe", "OK")
        else:
            log(f"{f} NÃO encontrado", "WARN")

    # Test 3: Verificar portas
    log("\n--- TESTE 3: Portas ---", "INFO")
    import socket

    def check_port(host, port):
        try:
            sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            sock.settimeout(3)
            result = sock.connect_ex((host, port))
            sock.close()
            return result == 0
        except:
            return False

    if check_port("localhost", 8765):
        log("Porta 8765 (vidaa_server local) ABERTA", "OK")
    else:
        log("Porta 8765 NÃO está aberta localmente", "WARN")

    if check_port(TV_HOST, 36669):
        log(f"Porta 36669 (TV bridge) ABERTA em {TV_HOST}", "OK")
    else:
        log(f"Porta 36669 NÃO está aberta em {TV_HOST}", "WARN")

    print("\n" + "=" * 60)
    print("PRÓXIMOS PASSOS:")
    print("=" * 60)
    print("1. Abra na TV: http://192.168.15.30:8765/docs/models/55A60QUV/V0000.09.60L.Q0623/tests/diagnostics/launcher/diag-traversal-investigator.html")
    print("2. Clique em 'RUN ALL TESTS'")
    print("3. Anote os resultados - especialmente caminhos de write")
    print("4. Se traversal write bloqueado, investigar alternative paths")
    print("=" * 60)

    return 0

if __name__ == "__main__":
    exit(main())