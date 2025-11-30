#!/usr/bin/env bash
set -u
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
CONFIG_DIR="$ROOT/configs"

STORAGE_CFG_FIFO="$CONFIG_DIR/storage11.config"
STORAGE_CFG_AGING="$CONFIG_DIR/storage12.config"

STORAGE_PID=""

# PUERTO_STORAGE opcional por argumento (default 9002)
PORT_STORAGE="${1:-9002}"

update_storage_port() {
    local cfg="$1"
    sed -i -E "s/^PUERTO_ESCUCHA=.*/PUERTO_ESCUCHA=$PORT_STORAGE/" "$cfg"
}

start_storage() {
    local cfg="$1"
    echo "[STORAGE] Usando config: $(basename "$cfg") (PUERTO_ESCUCHA=$PORT_STORAGE)"
    cd "$ROOT/storage"
    ./bin/storage "$cfg" &
    STORAGE_PID=$!
}

stop_storage() {
    if [[ -n "${STORAGE_PID:-}" ]]; then
        echo "[STORAGE] Bajando storage (PID=$STORAGE_PID)..."
        kill "$STORAGE_PID" 2>/dev/null || true
    fi
}

kill_processes_before_start() {
    echo "[CLEANUP] Matando procesos previos de storage"

    pkill storage 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

# -------------- main --------------

kill_processes_before_start

echo "===== STORAGE - PRUEBA 1 (PUERTO=$PORT_STORAGE) ====="

echo "[STORAGE] Ajustando puerto en storage11/storage12..."
update_storage_port "$STORAGE_CFG_FIFO"
update_storage_port "$STORAGE_CFG_AGING"

echo "[STORAGE] FASE FIFO (storage11.config)"
start_storage "$STORAGE_CFG_FIFO"
read -rp "[STORAGE] Cuando terminen las FIFO y te avisen los otros, presioná ENTER para pasar a AGING... " _
stop_storage

echo "[STORAGE] FASE AGING (storage12.config)"
start_storage "$STORAGE_CFG_AGING"
read -rp "[STORAGE] Cuando finalice toda la prueba, presioná ENTER para bajar storage... " _
stop_storage

echo "===== STORAGE - FIN PRUEBA 1 ====="
