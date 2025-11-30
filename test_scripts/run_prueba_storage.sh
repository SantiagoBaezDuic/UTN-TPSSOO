#!/usr/bin/env bash
set -u
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
CONFIG_DIR="$ROOT/configs"
QC_DIR="$ROOT/query_control"

MASTER_CFG="$CONFIG_DIR/master4.config"
STORAGE_CFG="$CONFIG_DIR/storage4.config"
WORKER_CFG="$CONFIG_DIR/worker4.config"

MASTER_PID=""
STORAGE_PID=""
WORKER_PID=""

# ---------- helpers infraestructura ----------

start_infra() {
    echo "[INFRA] Iniciando master y storage..."

    # MASTER
    echo "  - master  -> $(basename "$MASTER_CFG")"
    cd "$ROOT/master"
    ./bin/master "$MASTER_CFG" &
    MASTER_PID=$!

    # STORAGE
    echo "  - storage -> $(basename "$STORAGE_CFG")"
    cd "$ROOT/storage"
    ./bin/storage "$STORAGE_CFG" &
    STORAGE_PID=$!

    echo "[INFRA] Esperando que master/storage levanten..."
    sleep 3

    # WORKER
    echo "[INFRA] Iniciando worker..."
    echo "  - worker  -> $(basename "$WORKER_CFG")"
    cd "$ROOT/worker"
    ./bin/worker "$WORKER_CFG" &
    WORKER_PID=$!

    echo "[INFRA] Infraestructura levantada (master+storage+worker)."
}

stop_infra() {
    echo "[INFRA] Bajando master, storage y worker..."

    for pid in "$WORKER_PID" "$MASTER_PID" "$STORAGE_PID"; do
        if [[ -n "${pid}" ]]; then
            kill "${pid}" 2>/dev/null || true
        fi
    done

    echo "[INFRA] Módulos detenidos (o ya habían terminado)."
}

run_queries_storage_iniciales() {
    echo "[QUERIES] Ejecutando 4 Query Control de STORAGE en orden..."

    cd "$QC_DIR"
    # pequeño delay por las dudas
    sleep 1

    echo "  1) STORAGE_1 (PRIO=0)"
    ./bin/query_control query_control.config "STORAGE_1" 0 &

    echo "  2) STORAGE_2 (PRIO=2)"
    ./bin/query_control query_control.config "STORAGE_2" 2 &

    echo "  3) STORAGE_3 (PRIO=4)"
    ./bin/query_control query_control.config "STORAGE_3" 4 &

    echo "  4) STORAGE_4 (PRIO=6)"
    ./bin/query_control query_control.config "STORAGE_4" 6

    echo "[QUERIES] Las 4 queries STORAGE_1..4 terminaron."
}

run_query_storage_5() {
    cd "$QC_DIR"

    # 🔧 Cambiá esta prioridad si en el enunciado te piden otra
    local PRIO_STORAGE_5=0

    echo "[FS] Ahora deberías validar manualmente el estado del FS."
    read -rp "Cuando termines de revisar el FS, presioná ENTER para ejecutar STORAGE_5... "

    echo "[QUERIES] Ejecutando STORAGE_5 (PRIO=${PRIO_STORAGE_5})..."
    ./bin/query_control query_control.config "STORAGE_5" "${PRIO_STORAGE_5}"

    echo "[QUERIES] STORAGE_5 finalizó. Volvé a validar el estado del FS."
}

kill_processes_before_start() {
    echo "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill master 2>/dev/null
    pkill worker 2>/dev/null
    pkill storage 2>/dev/null
    pkill query_control 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

# ---------------- main ----------------

kill_processes_before_start
echo "===== PRUEBA 4 - STORAGE ====="
start_infra
run_queries_storage_iniciales
run_query_storage_5
stop_infra
echo "===== FIN PRUEBA 4 - STORAGE ====="
