#!/usr/bin/env bash
set -u
set -o pipefail

if [[ $# -ne 4 ]]; then
    echo "Uso: $0 MASTER_IP MASTER_PORT STORAGE_IP STORAGE_PORT"
    exit 1
fi

MASTER_IP="$1"
MASTER_PORT="$2"
STORAGE_IP="$3"
STORAGE_PORT="$4"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
CONFIG_DIR="$ROOT/configs"
QC_DIR="$ROOT/query_control"

MASTER_CFG="$CONFIG_DIR/master2.config"    # solo info
STORAGE_CFG="$CONFIG_DIR/storage2.config"  # solo info

WORKER_CFG_1="$CONFIG_DIR/worker21.config"   # algoritmo original
WORKER_CFG_2="$CONFIG_DIR/worker22.config"   # algoritmo LRU
QC_CFG="$CONFIG_DIR/query_control.config"

WORKER_PID=""

# ---------- helpers config ----------

update_qc_config() {
    echo "[CONFIG] Actualizando query_control.config (MASTER ${MASTER_IP}:${MASTER_PORT})"
    sed -i -E \
        -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
        -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
        "$QC_CFG"
}

update_worker_config() {
    local cfg="$1"
    echo "[CONFIG] Actualizando $(basename "$cfg")"
    sed -i -E \
        -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
        -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
        -e "s/^IP_STORAGE=.*/IP_STORAGE=$STORAGE_IP/" \
        -e "s/^PUERTO_STORAGE=.*/PUERTO_STORAGE=$STORAGE_PORT/" \
        "$cfg"
}

# ---------- helpers infra ----------

start_worker() {
    local cfg="$1"
    echo "[INFRA] Iniciando worker con $(basename "$cfg")..."
    cd "$ROOT/worker"
    ./bin/worker "$cfg" &
    WORKER_PID=$!
    echo "[INFRA] Worker levantado (PID=$WORKER_PID)"
    sleep 1
}

stop_worker() {
    read -rp "Cuando termien tocar ENTER" _
    echo "[INFRA] Bajando worker..."
    if [[ -n "${WORKER_PID:-}" ]]; then
        kill "$WORKER_PID" 2>/dev/null || true
    fi
    echo "[INFRA] Worker detenido."
}

# ---------- fases ----------

fase_memoria_worker_1() {
    echo "========== FASE 1: MEMORIA_WORKER (worker21, algoritmo original) =========="
    echo "[INFO] Asegurate de que en las otras PCs estén corriendo:"
    echo "       - master2.config (PUERTO_ESCUCHA=$MASTER_PORT)"
    echo "       - storage2.config (PUERTO_ESCUCHA=$STORAGE_PORT)"
    read -rp "Cuando master y storage estén listos, presioná ENTER para continuar... " _

    update_qc_config
    update_worker_config "$WORKER_CFG_1"
    start_worker "$WORKER_CFG_1"

    echo "[QUERY] Ejecutando MEMORIA_WORKER con prioridad 0..."
    cd "$QC_DIR"
    sleep 1
    ./bin/query_control query_control.config "MEMORIA_WORKER" 0
    echo "[QUERY] MEMORIA_WORKER finalizó."

    stop_worker
}

fase_memoria_worker_2() {
    echo "========== FASE 2: MEMORIA_WORKER_2 (worker22, algoritmo LRU) =========="
    echo "[INFO] Master y Storage siguen siendo los mismos (mismas configs)."

    update_qc_config
    update_worker_config "$WORKER_CFG_2"
    start_worker "$WORKER_CFG_2"

    echo "[QUERY] Ejecutando MEMORIA_WORKER_2 con prioridad 0..."
    cd "$QC_DIR"
    sleep 1
    ./bin/query_control query_control.config "MEMORIA_WORKER_2" 0
    echo "[QUERY] MEMORIA_WORKER_2 finalizó."

    stop_worker
}

kill_processes_before_start() {
    echo "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill worker 2>/dev/null
    pkill query_control 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

# ----------------- main -----------------

kill_processes_before_start

echo "===== PRUEBA 2 - WORKERS + QUERY CONTROL ====="
echo "[INFO] MASTER:  ${MASTER_IP}:${MASTER_PORT}"
echo "[INFO] STORAGE: ${STORAGE_IP}:${STORAGE_PORT}"

fase_memoria_worker_1
fase_memoria_worker_2

echo "===== FIN PRUEBA 2 - WORKERS + QUERY CONTROL ====="
echo "Revisá que el comportamiento de reemplazo coincida con worker21 (original) y worker22 (LRU)."
