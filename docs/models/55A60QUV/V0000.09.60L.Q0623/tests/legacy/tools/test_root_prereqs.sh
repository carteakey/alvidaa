#!/bin/bash
# Testes sequenciais para verificar pré-requisitos do root
# TV: 55A60QUV / V0000.09.60L.Q0623
# IP: 192.168.15.99

set -euo pipefail

TV_HOST="${TV_HOST:-192.168.15.99}"
TV_PORT="${TV_PORT:-8770}"
SERVER_IP="192.168.0.85"  # IP esperado pelo hook

# Cores para saída
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

echo "=========================================="
echo "Testes de pré-requisitos para root"
echo "TV: $TV_HOST:$TV_PORT"
echo "=========================================="

# Teste 1: Verificar se o TV está online
echo -e "\n${YELLOW}[TESTE 1] Verificando se TV está online...${NC}"
if timeout 5 bash -c "echo >/dev/tcp/$TV_HOST/$TV_PORT" 2>/dev/null; then
    echo -e "${GREEN}✓ TV está online na porta $TV_PORT${NC}"
else
    echo -e "${RED}✗ TV não responde em $TV_HOST:$TV_PORT${NC}"
    echo "    Pare de aqui e verifique a conectividade"
    exit 1
fi

# Teste 2: Verificar se o TV já tem root (SSH na 2222)
echo -e "\n${YELLOW}[TESTE 2] Verificando SSH root existente...${NC}"
if timeout 5 bash -c "echo >/dev/tcp/$TV_HOST/2222" 2>/dev/null; then
    echo -e "${YELLOW}⚠ Porta 2222 está aberta - SSH root pode existir${NC}"
    echo "    Tente: ssh -p 2222 -i server/keys/tv_root_ed25519 root@$TV_HOST"
else
    echo -e "${GREEN}✓ Porta 2222 fechada - sem SSH root ativo${NC}"
fi

# Teste 3: Verificar se o file bridge funciona (sem auth)
echo -e "\n${YELLOW}[TESTE 3] Testando file bridge sem autenticação...${NC}"
TEST_FILE="/tmp/alvidaa_test_$(date +%s).txt"
TEST_CONTENT="test_$(date +%s)"

# Primeiro tenta listar diretório websdk
RESPONSE=$(curl -s "http://$TV_HOST:$TV_PORT/api/open?url=http://127.0.0.1:8770/" 2>/dev/null || echo "FAILED")

if [ "$RESPONSE" = "FAILED" ] || [ ${#RESPONSE} -lt 100 ]; then
    echo -e "${RED}✗ Cannot reach TV bridge HTTP${NC}"
else
    echo -e "${GREEN}✓ TV bridge HTTP acessível${NC}"
fi

# Teste 4: Verificar se o recon.html funciona
echo -e "\n${YELLOW}[TESTE 4] Verificando página recon...${NC}"
echo "Abra na TV: http://127.0.0.1:$TV_PORT/recon.html"
echo "    (ou http://$TV_HOST:$TV_PORT/recon.html se o bridge estiver no loopback)"
echo -e "${YELLOW}    Observe se o botão 'INSTALL ROOT HOOK' está ativo${NC}"

# Teste 5: Verificar se o hook.já existe
echo -e "\n${YELLOW}[TESTE 5] Verificando se hook já existe...${NC}"
echo "Abra na TV: http://127.0.0.1:$TV_PORT/recon.html"
echo "    Após o recon rodar, veja se há erro ao ler '../var/local/otaTest.sh'"
echo -e "${YELLOW}    Se retornar 'foreign-file-present', um hook já existe${NC}"

# Teste 6: Verificar estrutura do diretório /var/local
echo -e "\n${YELLOW}[TESTE 6] Informações sobre /var/local...${NC}"
echo "Se o hook já estiver instalado, verifique:"
echo "    1. /var/local/otaTest.sh existe?"
echo "    2. /var/local/tvtools.tar.gz foi baixado?"
echo "    3. SSH na porta 2222 responde?"

# Teste 7: Preparação do tvtools.tar.gz
echo -e "\n${YELLOW}[TESTE 7] Verificando necessidade de tvtools.tar.gz...${NC}"
echo "O hook v13 espera um arquivo em: http://$SERVER_IP:4444/tvtools.tar.gz"
echo "Conteúdo esperado:"
echo "    - busybox (executeável)"
echo "    - dropbear (executeável static arm)"
echo "    - dropbearkey"
echo ""
echo -e "${YELLOW}ATENÇÃO: Este arquivo NÃO está no repositório${NC}"
echo "Você precisa construí-lo separadamente."

# Teste 8: Verificar se já há um servidor alvidaa rodando
echo -e "\n${YELLOW}[TESTE 8] Verificando se servidor alvidaa está rodando...${NC}"
if [ -f server/vidaa_server.py ] || [ -f "server/vidaa_server.py" ]; then
    echo -e "${GREEN}✓ server/vidaa_server.py encontrado${NC}"
    # Verificar se está rodando
    if pgrep -f "vidaa_server.py" > /dev/null 2>&1 || pgrep -f "python.*vidaa" > /dev/null 2>&1; then
        echo -e "${GREEN}✓ Servidor alvidaa parece estar rodando${NC}"
    else
        echo -e "${YELLOW}? Servidor não está rodando (inicie com: ./venv/bin/python vidaa_server.py)${NC}"
    fi
else
    echo -e "${RED}✗ server/vidaa_server.py não encontrado${NC}"
fi

# Teste 9: Verificar arquivos de chave
echo -e "\n${YELLOW}[TESTE 9] Verificando arquivos de chave...${NC}"
if [ -d "server/keys" ]; then
    if [ -f "server/keys/vidaa_cert.pem" ] && [ -f "server/keys/vidaa_key.pem" ]; then
        echo -e "${GREEN}✓ Certificados de pairing encontrados${NC}"
    else
        echo -e "${RED}✗ Certificados de pairing não encontrados em server/keys/${NC}"
    fi
    if [ -f "server/keys/tv_root_ed25519" ]; then
        echo -e "${GREEN}✓ Chave SSH root (tv_root_ed25519) encontrada${NC}"
    else
        echo -e "${YELLOW}? Chave SSH root não encontrada - será gerada pelo hook${NC}"
    fi
else
    echo -e "${RED}✗ Diretório server/keys não encontrado${NC}"
fi

# Teste 10: Verificar IP do servidor
echo -e "\n${YELLOW}[TESTE 10] Verificando IP do servidor...${NC}"
echo "IP atual: $SERVER_IP"
echo -e "${YELLOW}ATENÇÃO: O hook hardcodeia 192.168.0.85:4444${NC}"
echo "Seu IP é 192.168.15.99 - você precisa:"
echo "    1. Alterar o IP no hook (não recomendado)"
echo "    2. Ou configurar seu notebook para usar 192.168.0.85"
echo "    3. Ou criar um túnel/port forward"

# Resumo
echo -e "\n=========================================="
echo "RESUMO DOS TESTES"
echo "=========================================="
echo -e "${YELLOW}Próximos passos:${NC}"
echo "1. Abra http://$TV_HOST:$TV_PORT/recon.html na TV"
echo "2. Veja se o botão 'INSTALL ROOT HOOK' está ativo"
echo "3. Se estiver, faça backup do que já existe"
echo "4. PREPARE O tvtools.tar.gz antes de prosseguir"
echo ""
echo -e "${RED}⚠ AVISO CRÍTICO:${NC}"
echo -e "O método foi testado em firmware 09.01O.P0813, não em 09.60L.Q0623"
echo -e "O ../ traversal pode estar bloqueado nesta versão."
echo ""
echo -e "${YELLOW}Para verificar se o traversal funciona:${NC}"
echo "Abra recon.html e observe os resultados das leituras de arquivos"

# Teste rápido de traversal via HTTP
echo -e "\n${YELLOW}[TESTE ADICIONAL] Tentando acesso via HTTP direto...${NC}"
curl -s --connect-timeout 5 "http://$TV_HOST:$TV_PORT/api/open?url=http://127.0.0.1:8770/recon.html" >/dev/null 2>&1 && \
    echo -e "${GREEN}✓ Conseguiu carregar recon.html${NC}" || \
    echo -e "${RED}✗ Falhou ao carregar recon.html${NC}"