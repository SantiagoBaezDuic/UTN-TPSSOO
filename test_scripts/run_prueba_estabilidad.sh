#!/usr/bin/env bash
set -u
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
CONFIG_DIR="$ROOT/configs"
QC_DIR="$ROOT/query_control"

# 🔧 Número de prueba (5 -> master5.config, storage5.config, worker51.config..worker56.config)
TEST_NUM=5

# PIDs que necesitamos controlar
WORKER1_PID=""
WORKER2_PID=""
QUERY_PIDS=()

# ----------------- helpers -----------------

random_sleep_30_60() {
    local secs=$((30 + RANDOM % 31))  # 30..60
    echo "[INFO] Durmiendo ${secs}s ($1)..."
    sleep "$secs"
}

start_master_storage() {
    echo "  - storage -> storage${TEST_NUM}.config"
    cd "$ROOT/storage"
    ./bin/storage "$CONFIG_DIR/storage${TEST_NUM}.config" &
    STORAGE_PID=$!

    echo "  - master -> master${TEST_NUM}.config"
    cd "$ROOT/master"
    ./bin/master "$CONFIG_DIR/master${TEST_NUM}.config" &
    MASTER_PID=$!

    echo "[INFRA] Esperando a que master/storage levanten..."
    sleep 3   # NECESARIO PARA EVITAR CAIDAS DE WORKER
}

start_storage_master_workers12() {
    echo "[STEP 1] Iniciando master, storage, worker1 y worker2 (prueba $TEST_NUM)..."

    start_master_storage

    # WORKERS 1 y 2
    cd "$ROOT/worker"
    echo "  - worker1 -> worker${TEST_NUM}1.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}1.config" &
    WORKER1_PID=$!

    echo "  - worker2 -> worker${TEST_NUM}2.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}2.config" &
    WORKER2_PID=$!

    echo "[OK] storage, master, worker1 y worker2 levantados."
}

start_workers_34() {
    echo "[STEP 3] Iniciando worker3 y worker4..."

    cd "$ROOT/worker"

    echo "  - worker3 -> worker${TEST_NUM}3.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}3.config" &

    echo "  - worker4 -> worker${TEST_NUM}4.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}4.config" &

    echo "[OK] worker3 y worker4 levantados."
}

stop_workers_12() {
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
    echo "[STEP 5] Iniciando worker5 y worker6..."

    cd "$ROOT/worker"

    echo "  - worker5 -> worker${TEST_NUM}5.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}5.config" &

    echo "  - worker6 -> worker${TEST_NUM}6.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}6.config" &

    echo "[OK] worker5 y worker6 levantados."
}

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
            sleep 0.05    # para no saturar todo junto
        done
    done

    echo "[OK] 100 queries lanzadas."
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

    pkill master 2>/dev/null
    pkill worker 2>/dev/null
    pkill storage 2>/dev/null
    pkill query_control 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

# ----------------- main -----------------

kill_processes_before_start

echo "===== PRUEBA DE ESTABILIDAD GENERAL (TEST $TEST_NUM) ====="

start_storage_master_workers12
launch_aging_queries

random_sleep_30_60 "antes de iniciar worker3 y worker4"
start_workers_34

random_sleep_30_60 "antes de finalizar worker1 y worker2"
stop_workers_12

random_sleep_30_60 "antes de iniciar worker5 y worker6"
start_workers_56

wait_for_queries

echo "===== FIN DE LA PRUEBA ====="
echo "Recordá verificar waits activos y memory leaks."
