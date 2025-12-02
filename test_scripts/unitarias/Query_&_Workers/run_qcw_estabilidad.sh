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

TEST_NUM=5

# configs de workers y QC
WORKER_CFG_1="$CONFIG_DIR/worker51.config"
WORKER_CFG_2="$CONFIG_DIR/worker52.config"
WORKER_CFG_3="$CONFIG_DIR/worker53.config"
WORKER_CFG_4="$CONFIG_DIR/worker54.config"
WORKER_CFG_5="$CONFIG_DIR/worker55.config"
WORKER_CFG_6="$CONFIG_DIR/worker56.config"
QC_CFG="$CONFIG_DIR/query_control.config"

WORKER1_PID=""
WORKER2_PID=""
QUERY_PIDS=()

# ----------------- helpers config -----------------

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

update_all_worker_configs() {
    for cfg in "$WORKER_CFG_1" "$WORKER_CFG_2" "$WORKER_CFG_3" "$WORKER_CFG_4" "$WORKER_CFG_5" "$WORKER_CFG_6"; do
        update_worker_config "$cfg"
    done
}

# ----------------- helpers infra (solo workers) -----------------

start_workers_12() {
    echo "[STEP 1] Iniciando worker1 y worker2 (worker51/worker52)..."

    cd "$ROOT/worker"

    echo "  - worker1 -> $(basename "$WORKER_CFG_1")"
    ./bin/worker "$WORKER_CFG_1" &
    WORKER1_PID=$!

    echo "  - worker2 -> $(basename "$WORKER_CFG_2")"
    ./bin/worker "$WORKER_CFG_2" &
    WORKER2_PID=$!

    echo "[OK] worker1 y worker2 levantados."
}

start_workers_34() {
    echo "[STEP 3] Iniciando worker3 y worker4 (worker53/worker54)..."

    cd "$ROOT/worker"

    echo "  - worker3 -> $(basename "$WORKER_CFG_3")"
    ./bin/worker "$WORKER_CFG_3" &

    echo "  - worker4 -> $(basename "$WORKER_CFG_4")"
    ./bin/worker "$WORKER_CFG_4" &

    echo "[OK] worker3 y worker4 levantados."
}

stop_workers_12() {
    read -rp "Cuando termien tocar ENTER" _
    echo "[STEP 4] Finalizando worker1 y worker2..."

    if [[ -n "$WORKER1_PID" ]]; then
        kill "$WORKER1_PID" 2>/dev/null || echo "  - worker1 ya había terminado."
    fi
    if [[ -n "$WORKER2_PID" ]]; then
        kill "$WORKER2_PID" 2>/dev/null || echo "  - worker2 ya había terminado."
    fi

    echo "[OK] worker1 y worker2 finalizados."
}

start_workers_56() {
    echo "[STEP 5] Iniciando worker5 y worker6 (worker55/worker56)..."

    cd "$ROOT/worker"

    echo "  - worker5 -> $(basename "$WORKER_CFG_5")"
    ./bin/worker "$WORKER_CFG_5" &

    echo "  - worker6 -> $(basename "$WORKER_CFG_6")"
    ./bin/worker "$WORKER_CFG_6" &

    echo "[OK] worker5 y worker6 levantados."
}

random_sleep_30_60() {
    local secs=$((30 + RANDOM % 31))  # 30..60
    echo "[INFO] Durmiendo ${secs}s ($1)..."
    sleep "$secs"
}

# ----------------- queries -----------------

launch_aging_queries() {
    echo "[STEP 2] Lanzando 100 queries de AGING..."

    local CANT_POR_TIPO=25
    local PRIORIDAD=20
    local tipos=("AGING_1" "AGING_2" "AGING_3" "AGING_4")

    cd "$QC_DIR"

    for tipo in "${tipos[@]}"; do
        echo "  - ${CANT_POR_TIPO} instancias de ${tipo} (prio=$PRIORIDAD)"
        for ((i=1; i<=CANT_POR_TIPO; i++)); do
            ./bin/query_control query_control.config "$tipo" "$PRIORIDAD" &
            QUERY_PIDS+=($!)
            sleep 0.05
        done
    done

    echo "[OK] 100 queries lanzadas en paralelo."
}

wait_for_queries() {
    echo "[STEP 6] Esperando que terminen todas las queries..."

    for pid in "${QUERY_PIDS[@]}"; do
        wait "$pid"
    done

    echo "[OK] Todas las queries AGING terminaron correctamente."
}

kill_processes_before_start() {
    echo "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill worker 2>/dev/null
    pkill query_control 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

# ----------------- main -----------------

kill_processes_before_start

echo "===== PRUEBA DE ESTABILIDAD GENERAL (TEST $TEST_NUM) - WORKERS + QC ====="
echo "[INFO] MASTER:  ${MASTER_IP}:${MASTER_PORT}"
echo "[INFO] STORAGE: ${STORAGE_IP}:${STORAGE_PORT}"
echo "[INFO] Asegurate de que master5.config y storage5.config estén corriendo en las otras PCs."

read -rp "Cuando master y storage estén listos, presioná ENTER para continuar... " _

update_qc_config
update_all_worker_configs

start_workers_12
launch_aging_queries

random_sleep_30_60 "antes de iniciar worker3 y worker4"
start_workers_34

random_sleep_30_60 "antes de finalizar worker1 y worker2"
stop_workers_12

random_sleep_30_60 "antes de iniciar worker5 y worker6"
start_workers_56

wait_for_queries

echo "===== FIN PRUEBA 5 - WORKERS + QC ====="
echo "Recordá verificar waits activos y memory leaks en todos los módulos."
