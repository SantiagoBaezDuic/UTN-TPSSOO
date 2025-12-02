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

MASTER_CFG_FIFO="$CONFIG_DIR/master11.config"   # solo para info en pantalla
STORAGE_CFG_FIFO="$CONFIG_DIR/storage11.config"
MASTER_CFG_AGING="$CONFIG_DIR/master12.config"
STORAGE_CFG_AGING="$CONFIG_DIR/storage12.config"

WORKER1_CFG="$CONFIG_DIR/worker11.config"
WORKER2_CFG="$CONFIG_DIR/worker12.config"
QC_CFG="$CONFIG_DIR/query_control.config"

WORKER1_PID=""
WORKER2_PID=""

# ---------- helpers config ----------

update_qc_config() {
    echo "[CONFIG] Actualizando query_control.config (MASTER ${MASTER_IP}:${MASTER_PORT})"
    sed -i -E \
        -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
        -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
        "$QC_CFG"
}

update_worker_configs() {
    for cfg in "$WORKER1_CFG" "$WORKER2_CFG"; do
        echo "[CONFIG] Actualizando $(basename "$cfg")"
        sed -i -E \
            -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
            -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
            -e "s/^IP_STORAGE=.*/IP_STORAGE=$STORAGE_IP/" \
            -e "s/^PUERTO_STORAGE=.*/PUERTO_STORAGE=$STORAGE_PORT/" \
            "$cfg"
    done
}

# ---------- helpers infra ----------

start_workers() {
    echo "[INFRA] Iniciando 2 workers..."

    cd "$ROOT/worker"

    echo "  - worker1 -> $(basename "$WORKER1_CFG")"
    ./bin/worker "$WORKER1_CFG" &
    WORKER1_PID=$!

    echo "  - worker2 -> $(basename "$WORKER2_CFG")"
    ./bin/worker "$WORKER2_CFG" &
    WORKER2_PID=$!

    echo "[INFRA] Workers levantados. Esperando 1s..."
    sleep 1
}

stop_workers() {
    echo "[INFRA] Bajando workers..."

    for pid in "$WORKER1_PID" "$WORKER2_PID"; do
        if [[ -n "${pid}" ]]; then
            kill "$pid" 2>/dev/null || true
        fi
    done

    echo "[INFRA] Workers detenidos."
}

run_fifo_phase() {
    echo "========== FASE 1: FIFO =========="
    echo "[INFO] Asegurate de que en las otras PCs estén corriendo:"
    echo "       - master11.config (PUERTO_ESCUCHA=$MASTER_PORT)"
    echo "       - storage11.config (PUERTO_ESCUCHA=$STORAGE_PORT)"
    read -rp "Cuando master y storage estén listos, presioná ENTER para continuar... " _

    update_qc_config
    update_worker_configs
    start_workers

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
}

run_aging_phase() {
    echo "========== FASE 2: AGING =========="
    echo "[INFO] Ahora en las otras PCs deben levantar:"
    echo "       - master12.config (PUERTO_ESCUCHA=$MASTER_PORT)"
    echo "       - storage12.config (PUERTO_ESCUCHA=$STORAGE_PORT, FRESH_START=FALSE)"
    read -rp "Cuando master/storage estén listos para AGING, presioná ENTER... " _

    # Las IP/puertos no cambian, así que en general no hace falta tocar configs de nuevo,
    # pero por las dudas volvemos a ajustar:
    update_qc_config
    update_worker_configs
    start_workers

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
}

kill_processes_before_start() {
    echo "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill worker 2>/dev/null
    pkill query_control 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

finalizacion_querys(){
    read -rp "Cuando terminen todos, tocar ENTER" _
    echo "[QUERIES] Las 4 queries terminaron."
    stop_workers
}

# ----------------- main -----------------

kill_processes_before_start

echo "===== PRUEBA 1 - WORKERS + QUERY CONTROL ====="
echo "[INFO] MASTER:  ${MASTER_IP}:${MASTER_PORT}"
echo "[INFO] STORAGE: ${STORAGE_IP}:${STORAGE_PORT}"

run_fifo_phase
finalizacion_querys

run_aging_phase
finalizacion_querys

echo "===== FIN PRUEBA 1 - WORKERS + QUERY CONTROL ====="
