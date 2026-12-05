#!/bin/bash
# Watcher para monitorar logs do vidaa_server.py
# Uso: bash tools/watcher.sh [--follow | --mqtt | --status]

TV_HOST="192.168.15.30"
TV_PORT="8765"
SERVER_DIR="/home/profgabriel/alvidaa/server"
VENV_PYTHON="$SERVER_DIR/venv/bin/python"
SERVER_SCRIPT="$SERVER_DIR/vidaa_server.py"

case "${1:-}" in
    --follow)
        echo "=== WATCHER: Logs em tempo real do vidaa_server.py ==="
        echo "Pressione Ctrl+C para sair"
        echo ""
        # Inicia o servidor em modo verbose e segue logs
        $VENV_PYTHON $SERVER_SCRIPT $TV_HOST $TV_PORT 2>&1 | while IFS= read -r line; do
            echo "[$(date '+%H:%M:%S')] $line"
        done
        ;;
    --status)
        echo "=== STATUS DO SERVIDOR ALVIDAA ==="
        echo "Data: $(date)"
        echo ""

        # Verifica se o processo está rodando
        if pgrep -f "vidaa_server.py.*$TV_HOST.*$TV_PORT" > /dev/null; then
            pid=$(pgrep -f "vidaa_server.py.*$TV_HOST.*$TV_PORT")
            echo "✓ Servidor RODANDO (PID: $pid)"
        else
            echo "✗ Servidor NÃO está rodando"
        fi

        echo ""
        echo "=== VERIFICAÇÃO DE PORTAS ==="

        # Verifica porta HTTP
        if nc -z -w2 $TV_HOST $TV_PORT 2>/dev/null; then
            echo "✓ Porta HTTP $TV_PORT (vidaa_server) ABERTA"
        else
            echo "✗ Porta HTTP $TV_PORT (vidaa_server) FECHADA"
        fi

        # Verifica porta MQTT (bridge na TV)
        if nc -z -w2 $TV_HOST 36669 2>/dev/null; then
            echo "✓ Porta MQTT 36669 (TV bridge) ABERTA"
        else
            echo "✗ Porta MQTT 36669 (TV bridge) FECHADA"
        fi

        echo ""
        echo "=== VERIFICAÇÃO DE ARQUIVOS ==="

        # Verifica arquivos críticos
        [ -f "$SERVER_DIR/keys/vidaa_cert.pem" ] && echo "✓ vidaa_cert.pem existe" || echo "✗ vidaa_cert.pem não encontrado"
        [ -f "$SERVER_DIR/keys/vidaa_key.pem" ] && echo "✓ vidaa_key.pem existe" || echo "✗ vidaa_key.pem não encontrado"

        echo ""
        echo "=== CONEXÕES ATIVAS ==="
        netstat -tn 2>/dev/null | grep -E "($TV_PORT|36669)" || ss -tn 2>/dev/null | grep -E "($TV_PORT|36669)" || echo "Nenhuma conexão ativa detectada"
        ;;
    --mqtt)
        echo "=== MONITORAMENTO MQTT ==="
        echo "Aguardando mensagens MQTT (Ctrl+C para sair)..."
        echo ""
        # Tentativa de monitorar conexões MQTT via tcpdump ou nc
        timeout 60s nc -l -p 36669 2>/dev/null &
        echo "Servidor MQTT mock iniciado em porta 36669"
        wait
        ;;
    *)
        echo "Uso: $0 {--follow|--status|--mqtt}"
        echo ""
        echo "Opções:"
        echo "  --follow   Mostra logs em tempo real do servidor"
        echo "  --status   Exibe status atual do serviço"
        echo "  --mqtt     Monitoramento básico de MQTT (mock)"
        exit 1
        ;;
esac