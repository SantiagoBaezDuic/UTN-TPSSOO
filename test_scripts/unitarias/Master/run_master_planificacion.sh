#!/usr/bin/env bash
set -u
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
CONFIG_DIR="$ROOT/configs"

# configs de la prueba 1
MASTER_CFG_FIFO="$CONFIG_DIR/master11.config"
MASTER_CFG_AGING="$CONFIG_DIR/master12.config"

MASTER_PID=""

# PUERTO_MASTER opcional por argumento (default 9001)
PORT_MASTER="${1:-9001}"

update_master_port() {
    local cfg="$1"
    sed -i -E "s/^PUERTO_ESCUCHA=.*/PUERTO_ESCUCHA=$PORT_MASTER/" "$cfg"
}

start_master() {
    local cfg="$1"
    echo "[MASTER] Usando config: $(basename "$cfg") (PUERTO_ESCUCHA=$PORT_MASTER)"
    cd "$ROOT/master"
    ./bin/master "$cfg" &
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

echo "===== MASTER - PRUEBA 1 (PUERTO=$PORT_MASTER) ====="

echo "[MASTER] Ajustando puerto en master11/master12..."
update_master_port "$MASTER_CFG_FIFO"
update_master_port "$MASTER_CFG_AGING"

echo "[MASTER] FASE FIFO (master11.config)"
start_master "$MASTER_CFG_FIFO"
read -rp "[MASTER] Cuando terminen las FIFO y te avisen los otros, presioná ENTER para pasar a AGING... " _
stop_master

echo "[MASTER] FASE AGING (master12.config)"
start_master "$MASTER_CFG_AGING"
read -rp "[MASTER] Cuando finalice toda la prueba, presioná ENTER para bajar master... " _
stop_master

echo "===== MASTER - FIN PRUEBA 1 ====="
