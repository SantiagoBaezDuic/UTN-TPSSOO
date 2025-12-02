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

MASTER_CFG="$CONFIG_DIR/master4.config"    # solo info
STORAGE_CFG="$CONFIG_DIR/storage4.config"  # solo info

WORKER_CFG="$CONFIG_DIR/worker4.config"
QC_CFG="$CONFIG_DIR/query_control.config"

WORKER_PID=""

kill_processes_before_start() {
    echo "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill worker 2>/dev/null
    pkill query_control 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

# ----------------- main -----------------

kill_processes_before_start

update_qc_config() {
    echo "[CONFIG] Actualizando query_control.config (MASTER ${MASTER_IP}:${MASTER_PORT})"
    sed -i -E \
        -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
        -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
        "$QC_CFG"
}

update_worker_config() {
    echo "[CONFIG] Actualizando $(basename "$WORKER_CFG")"
    sed -i -E \
        -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
        -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
        -e "s/^IP_STORAGE=.*/IP_STORAGE=$STORAGE_IP/" \
        -e "s/^PUERTO_STORAGE=.*/PUERTO_STORAGE=$STORAGE_PORT/" \
        "$WORKER_CFG"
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

# ---------- queries ----------

run_queries_storage_iniciales() {
    echo "[QUERIES] Ejecutando 4 Query Control de STORAGE en orden..."

    cd "$QC_DIR"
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

    # Cambiá esta prioridad si el enunciado dice otra cosa
    local PRIO_STORAGE_5=0

    echo "[FS] Ahora deberías validar manualmente el estado del FS."
    read -rp "Cuando termines de revisar el FS, presioná ENTER para ejecutar STORAGE_5... " _

    echo "[QUERIES] Ejecutando STORAGE_5 (PRIO=${PRIO_STORAGE_5})..."
    ./bin/query_control query_control.config "STORAGE_5" "${PRIO_STORAGE_5}"

    echo "[QUERIES] STORAGE_5 finalizó. Volvé a validar el estado del FS."
}

# ---------------- main ----------------

echo "===== PRUEBA 4 - WORKER + QUERY CONTROL ====="
echo "[INFO] MASTER:  ${MASTER_IP}:${MASTER_PORT}"
echo "[INFO] STORAGE: ${STORAGE_IP}:${STORAGE_PORT}"
echo "[INFO] Asegurate de que master4.config y storage4.config estén corriendo en las otras PCs."

read -rp "Cuando master y storage estén listos, presioná ENTER para continuar... " _

update_qc_config
update_worker_config
start_worker
run_queries_storage_iniciales
run_query_storage_5
stop_worker

echo "===== FIN PRUEBA 4 - WORKER + QUERY CONTROL ====="
