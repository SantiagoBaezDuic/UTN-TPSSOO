#!/usr/bin/env bash
set -u
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
CONFIG_DIR="$ROOT/configs"

STORAGE_CFG="$CONFIG_DIR/storage2.config"
STORAGE_PID=""

# PUERTO_STORAGE opcional por argumento (default 9002)
PORT_STORAGE="${1:-9002}"

update_storage_port() {
    sed -i -E "s/^PUERTO_ESCUCHA=.*/PUERTO_ESCUCHA=$PORT_STORAGE/" "$STORAGE_CFG"
}

start_storage() {
    echo "[STORAGE] Usando $(basename "$STORAGE_CFG") (PUERTO_ESCUCHA=$PORT_STORAGE)"
    cd "$ROOT/storage"
    ./bin/storage "$STORAGE_CFG" &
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

echo "===== PRUEBA 2 - STORAGE (PUERTO=$PORT_STORAGE) ====="

echo "[STORAGE] Ajustando puerto en storage2.config..."
update_storage_port

start_storage
read -rp "[STORAGE] Cuando terminen ambas fases (MEMORIA_WORKER y MEMORIA_WORKER_2), presioná ENTER para bajar storage... " _
stop_storage

echo "===== FIN PRUEBA 2 - STORAGE ====="
