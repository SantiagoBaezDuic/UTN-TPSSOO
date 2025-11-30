#!/usr/bin/env bash
set -u
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
CONFIG_DIR="$ROOT/configs"
QC_DIR="$ROOT/query_control"

# -------- configs de la prueba 1 --------
MASTER_CFG_FIFO="$CONFIG_DIR/master11.config"
STORAGE_CFG_FIFO="$CONFIG_DIR/storage11.config"

MASTER_CFG_AGING="$CONFIG_DIR/master12.config"
STORAGE_CFG_AGING="$CONFIG_DIR/storage12.config"

WORKER1_CFG="$CONFIG_DIR/worker11.config"
WORKER2_CFG="$CONFIG_DIR/worker12.config"

MASTER_PID=""
STORAGE_PID=""
WORKER1_PID=""
WORKER2_PID=""

# ----------------- helpers infra -----------------

start_infra() {
    local master_cfg="$1"
    local storage_cfg="$2"

    echo "[INFRA] Iniciando master y storage..."
    cd "$ROOT/storage"
    ./bin/storage "$storage_cfg" &
    STORAGE_PID=$!

    cd "$ROOT/master"
    ./bin/master "$master_cfg" &
    MASTER_PID=$!

    # 👇 Esto imita el tiempo que vos esperás a mano
    echo "[INFRA] Esperando que master/storage terminen de levantar..."
    sleep 3

    echo "[INFRA] Iniciando 2 workers..."
    cd "$ROOT/worker"

    echo "  - worker1 -> $(basename "$WORKER1_CFG")"
    ./bin/worker "$WORKER1_CFG" &
    WORKER1_PID=$!

    echo "  - worker2 -> $(basename "$WORKER2_CFG")"
    ./bin/worker "$WORKER2_CFG" &
    WORKER2_PID=$!

    echo "[INFRA] Infraestructura levantada."
}

stop_infra() {
    echo "[INFRA] Bajando master, storage y workers..."

    for pid in "$WORKER1_PID" "$WORKER2_PID" "$MASTER_PID" "$STORAGE_PID"; do
        if [[ -n "${pid}" ]]; then
            kill "${pid}" 2>/dev/null || true
        fi
    done

    echo "[INFRA] Módulos detenidos (o ya habían terminado)."
}

run_fifo_phase() {
    echo "========== FASE 1: FIFO =========="

    start_infra "$MASTER_CFG_FIFO" "$STORAGE_CFG_FIFO"

    echo "[QUERIES FIFO] Ejecutando 4 Query Control en orden..."

    cd "$QC_DIR"

    echo "  - FIFO_1 (PRIO=4)"
    ./bin/query_control query_control.config "FIFO_1" 4 &
    sleep 0.1
    
    echo "  - FIFO_2 (PRIO=3)"
    ./bin/query_control query_control.config "FIFO_2" 3 &
    sleep 0.1
    
    echo "  - FIFO_3 (PRIO=5)"
    ./bin/query_control query_control.config "FIFO_3" 5 &
    sleep 0.1
    
    echo "  - FIFO_4 (PRIO=1)"
    ./bin/query_control query_control.config "FIFO_4" 1
    
    echo "[QUERIES FIFO] Las 4 queries FIFO terminaron."

    stop_infra
}

run_aging_phase() {
    echo "========== FASE 2: AGING =========="

    start_infra "$MASTER_CFG_AGING" "$STORAGE_CFG_AGING"

    echo "[QUERIES AGING] Ejecutando 4 Query Control en orden..."

    cd "$QC_DIR"

    echo "  - AGING_1 (PRIO=4)"
    ./bin/query_control query_control.config "AGING_1" 4 &
    sleep 0.1
    
    echo "  - AGING_2 (PRIO=3)"
    ./bin/query_control query_control.config "AGING_2" 3 &
    sleep 0.1
    
    echo "  - AGING_3 (PRIO=5)"
    ./bin/query_control query_control.config "AGING_3" 5 &
    sleep 0.1
    
    echo "  - AGING_4 (PRIO=1)"
    ./bin/query_control query_control.config "AGING_4" 1

    echo "[QUERIES AGING] Las 4 queries AGING terminaron."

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
echo "===== PRUEBA PLANIFICACIÓN - TEST 1 ====="
run_fifo_phase
run_aging_phase
echo "===== FIN DE LA PRUEBA PLANIFICACIÓN ====="
