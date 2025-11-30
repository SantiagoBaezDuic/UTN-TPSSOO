#!/usr/bin/env bash
set -u
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
CONFIG_DIR="$ROOT/configs"
QC_DIR="$ROOT/query_control"

# -------- configs de la prueba 2 --------
MASTER_CFG="$CONFIG_DIR/master2.config"
STORAGE_CFG="$CONFIG_DIR/storage2.config"

WORKER_CFG_1="$CONFIG_DIR/worker21.config"   # algoritmo de reemplazo original
WORKER_CFG_2="$CONFIG_DIR/worker22.config"   # algoritmo LRU

MASTER_PID=""
STORAGE_PID=""
WORKER_PID=""

# ----------------- helpers infra -----------------

start_infra() {
    local worker_cfg="$1"

    echo "[INFRA] Iniciando master y storage..."

    # STORAGE
    echo "  - storage -> $(basename "$STORAGE_CFG")"
    cd "$ROOT/storage"
    ./bin/storage "$STORAGE_CFG" &
    STORAGE_PID=$!

    # MASTER
    echo "  - master  -> $(basename "$MASTER_CFG")"
    cd "$ROOT/master"
    ./bin/master "$MASTER_CFG" &
    MASTER_PID=$!

    # Esperar a que master & storage terminen de inicializar sockets/estructuras
    echo "[INFRA] Esperando que master/storage levanten..."
    sleep 3

    # WORKER
    echo "[INFRA] Iniciando worker..."
    echo "  - worker -> $(basename "$worker_cfg")"
    cd "$ROOT/worker"
    ./bin/worker "$worker_cfg" &
    WORKER_PID=$!

    echo "[INFRA] Worker levantado (PID=$WORKER_PID)"
    echo "[INFRA] Infraestructura lista."
}

stop_infra() {
    echo "[INFRA] Bajando master, storage y worker..."

    for pid in "$WORKER_PID" "$MASTER_PID" "$STORAGE_PID"; do
        if [[ -n "${pid}" ]]; then
            kill "${pid}" 2>/dev/null || true
        fi
    done

    echo "[INFRA] Módulos detenidos."
}

# ----------------- fases de la prueba -----------------

fase_memoria_worker_1() {
    echo "========== FASE 1: MEMORIA_WORKER (worker21, algoritmo original) =========="

    start_infra "$WORKER_CFG_1"

    echo "[QUERY] Ejecutando MEMORIA_WORKER con prioridad 0..."
    cd "$QC_DIR"
    sleep 1   # pequeño delay para evitar race con inicio del worker
    ./bin/query_control query_control.config "MEMORIA_WORKER" 0

    echo "[QUERY] MEMORIA_WORKER finalizó."
    stop_infra
}

fase_memoria_worker_2() {
    echo "========== FASE 2: MEMORIA_WORKER_2 (worker22, algoritmo LRU) =========="

    start_infra "$WORKER_CFG_2"

    echo "[QUERY] Ejecutando MEMORIA_WORKER_2 con prioridad 0..."
    cd "$QC_DIR"
    sleep 1   # pequeño delay
    ./bin/query_control query_control.config "MEMORIA_WORKER_2" 0

    echo "[QUERY] MEMORIA_WORKER_2 finalizó."
    stop_infra
}

kill_processes_before_start() {
    echo "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill master 2>/dev/null
    pkill worker 2>/dev/null
    pkill storage 2>/dev/null
    pkill query_control 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

# ----------------- main -----------------

kill_processes_before_start
echo "===== PRUEBA 2 - MEMORIA WORKER ====="
fase_memoria_worker_1
fase_memoria_worker_2
echo "===== FIN PRUEBA 2 - MEMORIA WORKER ====="
echo "Revisá que el algoritmo usado corresponda a worker21/worker22."
