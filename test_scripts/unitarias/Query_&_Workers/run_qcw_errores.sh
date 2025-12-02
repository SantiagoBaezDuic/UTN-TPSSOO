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

MASTER_CFG="$CONFIG_DIR/master3.config"    # solo info
STORAGE_CFG="$CONFIG_DIR/storage3.config"  # solo info

WORKER_CFG="$CONFIG_DIR/worker3.config"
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
    echo "[INFRA] Iniciando worker con $(basename "$WORKER_CFG")..."
    cd "$ROOT/worker"
    ./bin/worker "$WORKER_CFG" &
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

# ---------- ejecución de queries ----------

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

    pkill worker 2>/dev/null
    pkill query_control 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

# ----------------- main -----------------

kill_processes_before_start

echo "===== PRUEBA 3 - WORKER + QUERY CONTROL ====="
echo "[INFO] MASTER:  ${MASTER_IP}:${MASTER_PORT}"
echo "[INFO] STORAGE: ${STORAGE_IP}:${STORAGE_PORT}"
echo "[INFO] Asegurate que master3.config y storage3.config estén corriendo en las otras PCs."

read -rp "Cuando master y storage estén listos, presioná ENTER para continuar... " _

update_qc_config
update_worker_config "$WORKER_CFG"
start_worker
run_queries_errores
stop_worker

echo "===== FIN PRUEBA 3 - WORKER + QUERY CONTROL ====="
