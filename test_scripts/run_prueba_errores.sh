#!/usr/bin/env bash
set -u
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
CONFIG_DIR="$ROOT/configs"
QC_DIR="$ROOT/query_control"

MASTER_CFG="$CONFIG_DIR/master3.config"
STORAGE_CFG="$CONFIG_DIR/storage3.config"
WORKER_CFG="$CONFIG_DIR/worker3.config"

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
    echo "  - worker -> $(basename "$WORKER_CFG")"
    cd "$ROOT/worker"
    ./bin/worker "$WORKER_CFG" &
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

    echo "[INFRA] Módulos detenidos (o ya habían terminado)."
}

run_queries_errores() {
    echo "[QUERIES] Ejecutando queries de errores con prioridad 1..."

    cd "$QC_DIR"
    sleep 1   # pequeño delay para evitar race

    echo "  1) ESCRITURA_ARCHIVO_COMMITED"
    ./bin/query_control query_control.config "ESCRITURA_ARCHIVO_COMMITED" 1

    echo "  2) FILE_EXISTENTE"
    ./bin/query_control query_control.config "FILE_EXISTENTE" 1

    echo "  3) LECTURA_FUERA_DEL_LIMITE"
    ./bin/query_control query_control.config "LECTURA_FUERA_DEL_LIMITE" 1

    echo "  4) TAG_EXISTENTE"
    ./bin/query_control query_control.config "TAG_EXISTENTE" 1

    echo "[QUERIES] Todas las queries de error terminaron."
    echo "[INFO] Recordá verificar que cada una falle como corresponde."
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
echo "===== PRUEBA 3 - ERRORES ====="
start_infra
run_queries_errores
stop_infra
echo "===== FIN PRUEBA 3 - ERRORES ====="
