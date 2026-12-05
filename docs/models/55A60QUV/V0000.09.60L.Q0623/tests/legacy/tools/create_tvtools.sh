#!/bin/bash
# Script para criar tvtools.tar.gz para o hook v13
# Este script CRIA arquivos de teste stubs - NÃO são binários funcionais

set -euo pipefail

OUT_DIR="${1:-/tmp/tvtools_build}"
OUT_TAR="${2:-$HOME/tvtools.tar.gz}"

echo "=== Criando tvtools.tar.gz (STUBS para teste) ==="
echo "Diretório: $OUT_DIR"
echo "Arquivo saída: $OUT_TAR"
echo ""

# Criar diretório
mkdir -p "$OUT_DIR"

# Criar stubs executáveis (não são binários reais, apenas para teste)
cat > "$OUT_DIR/busybox" << 'EOF'
#!/bin/sh
echo "STUB: busybox - this is a test stub"
echo "Actual busybox needed for real root"
EOF
chmod 755 "$OUT_DIR/busybox"

cat > "$OUT_DIR/dropbear" << 'EOF'
#!/bin/sh
echo "STUB: dropbear - this is a test stub"
echo "Actual dropbear needed for real root"
EOF
chmod 755 "$OUT_DIR/dropbear"

# Criar dropbearkey (stub)
cat > "$OUT_DIR/dropbearkey" << 'EOF'
#!/bin/sh
echo "STUB: dropbearkey - this is a test stub"
echo "Usage: dropbearkey -t ed25519 -f /path/to/key"
EOF
chmod 755 "$OUT_DIR/dropbearkey"

# Criar o tar.gz
cd "$OUT_DIR"
tar czf "$OUT_TAR" busybox dropbear dropbearkey

echo ""
echo "=== Criado: $OUT_TAR ==="
echo "TAMANHO: $(ls -lh $OUT_TAR | awk '{print $5}')"
echo ""
echo "⚠️  ESTES SÃO STUBS - NÃO SÃO BINÁRIOS FUNCIONAIS!"
echo "Para o root real, você precisa de:"
echo "  - busybox estático ARM armv7"
echo "  - dropbear estático ARM armv7"
echo "  - dropbearkey"
echo ""
echo "Para construir: veja models/50A51HUV/09.01O.P0813/README.md"