#!/usr/bin/env bash
set -u
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
CONFIG_DIR="$ROOT/configs"

MASTER_CFG="$CONFIG_DIR/master5.config"
MASTER_PID=""

# PUERTO_MASTER opcional por argumento (default 9001)
PORT_MASTER="${1:-9001}"

update_master_port() {
    sed -i -E "s/^PUERTO_ESCUCHA=.*/PUERTO_ESCUCHA=$PORT_MASTER/" "$MASTER_CFG"
}

start_master() {
    echo "[MASTER] Usando $(basename "$MASTER_CFG") (PUERTO_ESCUCHA=$PORT_MASTER)"
    cd "$ROOT/master"
    ./bin/master "$MASTER_CFG" &
    MASTER_PID=$!
}

stop_master() {
    if [[ -n "${MASTER_PID:-}" ]]; then
        echo "[MASTER] Bajando master (PID=$MASTER_PID)..."
        kill "$MASTER_PID" 2>/dev/null || true
    fi
}

kill_processes_before_start() {
    echo "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill master 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

# ----------------- main -----------------

kill_processes_before_start

echo "===== PRUEBA 5 - MASTER (PUERTO=$PORT_MASTER) ====="

echo "[MASTER] Ajustando puerto en master5.config..."
update_master_port

start_master
read -rp "[MASTER] Cuando en la PC de workers te confirmen que terminó la prueba de estabilidad, presioná ENTER para bajar master... " _
stop_master

echo "===== FIN PRUEBA 5 - MASTER ====="
