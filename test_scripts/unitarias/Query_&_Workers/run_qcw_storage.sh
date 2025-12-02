#!/usr/bin/env bash
set -u
set -o pipefail

# -------- colores --------

RED="\e[1;31m"
GREEN="\e[1;32m"
YELLOW="\e[1;33m"
BLUE="\e[1;34m"
MAGENTA="\e[1;35m"
RESET="\e[0m"

# -------- funciones de print coloreado --------

msg_error()  { echo -e "${RED}[ERROR] $1${RESET}"; }
msg_ok()     { echo -e "${GREEN}[OK] $1${RESET}"; }
msg_warn()   { echo -e "${YELLOW}[WARN] $1${RESET}"; }
msg_info()   { echo -e "${BLUE}[INFO] $1${RESET}"; }
msg_action() {
    echo -e "${MAGENTA}[ACTION] $1${RESET}"
    read -rp "" _
}

if [[ $# -lt 4 ]]; then
    echo "Uso: $0 MASTER_IP MASTER_PORT STORAGE_IP STORAGE_PORT [--clean-logs|--no-clean-logs]"
    exit 1
fi

MASTER_IP="$1"
MASTER_PORT="$2"
STORAGE_IP="$3"
STORAGE_PORT="$4"
shift 4

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
CONFIG_DIR="$ROOT/configs"
QC_DIR="$ROOT/query_control"

WORKER_CFG="$CONFIG_DIR/worker4.config"
QC_CFG="$CONFIG_DIR/query_control.config"

WORKER_PID=""

WORKER_LOG="$ROOT/worker/worker.log"
QUERY_LOG="$QC_DIR/query_control.log"

# -------- manejo de logs --------

CLEAN_LOGS=false

for arg in "$@"; do      # ahora $@ son SOLO las flags opcionales
    case "$arg" in
        --clean-logs)
            CLEAN_LOGS=true
            ;;
        --no-clean-logs)
            CLEAN_LOGS=false
            ;;
    esac
done

if $CLEAN_LOGS; then
    msg_info "Limpiando logs previos..."
    rm -f "$WORKER_LOG"
    rm -f "$QUERY_LOG"
else
    msg_info "No se limpiarán los logs."
fi

kill_processes_before_start() {
    msg_info "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill worker 2>/dev/null
    pkill query_control 2>/dev/null

    msg_info "[CLEANUP] Procesos previos matados."
}

# ----------------- main -----------------

kill_processes_before_start

update_qc_config() {
    msg_info "[CONFIG] Actualizando query_control.config (MASTER ${MASTER_IP}:${MASTER_PORT})"
    sed -i -E \
        -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
        -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
        "$QC_CFG"
}

update_worker_config() {
    msg_info "[CONFIG] Actualizando $(basename "$WORKER_CFG")"
    sed -i -E \
        -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
        -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
        -e "s/^IP_STORAGE=.*/IP_STORAGE=$STORAGE_IP/" \
        -e "s/^PUERTO_STORAGE=.*/PUERTO_STORAGE=$STORAGE_PORT/" \
        "$WORKER_CFG"
}

# ---------- helpers infra ----------

start_worker() {
    msg_info "[INFRA] Iniciando worker con $(basename "$WORKER_CFG")..."
    cd "$ROOT/worker" || exit 1
    ./bin/worker "$WORKER_CFG" &
    WORKER_PID=$!
    msg_info "[INFRA] Worker levantado (PID=$WORKER_PID)"
    sleep 1
}

stop_worker() {
    msg_info "[INFRA] Bajando worker..."
    if [[ -n "${WORKER_PID:-}" ]]; then
        kill "$WORKER_PID" 2>/dev/null || true
    fi
    msg_info "[INFRA] Worker detenido."
}

# ---------- queries ----------

run_queries_storage_iniciales() {
    msg_info "[QUERIES] Ejecutando 4 Query Control de STORAGE en orden..."

    cd "$QC_DIR" || exit 1
    sleep 1

    msg_info "  1) STORAGE_1 (PRIO=0)"
    ./bin/query_control query_control.config "STORAGE_1" 0 &

    msg_info "  2) STORAGE_2 (PRIO=2)"
    ./bin/query_control query_control.config "STORAGE_2" 2 &

    msg_info "  3) STORAGE_3 (PRIO=4)"
    ./bin/query_control query_control.config "STORAGE_3" 4 &

    msg_info "  4) STORAGE_4 (PRIO=6)"
    ./bin/query_control query_control.config "STORAGE_4" 6

    msg_info "[QUERIES] Las 4 queries STORAGE_1..4 terminaron."
}

run_query_storage_5() {
    cd "$QC_DIR" || exit 1

    # Cambiá esta prioridad si el enunciado dice otra cosa
    local PRIO_STORAGE_5=0

    msg_info "[FS] Ahora deberías validar manualmente el estado del FS."
    msg_action "Cuando termines de revisar el FS, presioná ENTER para ejecutar STORAGE_5... "

    msg_info "[QUERIES] Ejecutando STORAGE_5 (PRIO=${PRIO_STORAGE_5})..."
    ./bin/query_control query_control.config "STORAGE_5" "${PRIO_STORAGE_5}"

    msg_info "[QUERIES] STORAGE_5 finalizó. Volvé a validar el estado del FS."
}

scan_logs() {
    msg_info "[SCAN_LOGS] Escaneando logs..."

    # --------- worker ---------

    if grep -iq "error" "$WORKER_LOG"; then
        msg_error "Se encontraron errores en el Worker log."
        grep -in "error" "$WORKER_LOG" | while IFS= read -r line; do
        num=$(echo "$line" | cut -d: -f1)
        txt=$(echo "$line" | cut -d: -f2-)
        echo -e "${RED}[Linea $num] $txt${RESET}"
        done
    else
        msg_ok "No se encontraron errores en el Worker log."
    fi

    if grep -iq "warning" "$WORKER_LOG"; then
        msg_warn "Se encontraron warnings en el Worker log."
        grep -in "warning" "$WORKER_LOG" | while IFS= read -r line; do
        num=$(echo "$line" | cut -d: -f1)
        txt=$(echo "$line" | cut -d: -f2-)
        echo -e "${YELLOW}[Linea $num] $txt${RESET}"
        done
    else
        msg_ok "No se encontraron warnings en el Worker log."
    fi

    # --------- query control ---------

    if grep -iq "error" "$QUERY_LOG"; then
        msg_error "Se encontraron errores en el Query Control log."
        grep -in "error" "$QUERY_LOG" | while IFS= read -r line; do
        num=$(echo "$line" | cut -d: -f1)
        txt=$(echo "$line" | cut -d: -f2-)
        echo -e "${RED}[Linea $num] $txt${RESET}"
        done
    else
        msg_ok "No se encontraron errores en el Query Control log."
    fi

    if grep -iq "warning" "$QUERY_LOG"; then
        msg_warn "Se encontraron warnings en el Query Control log."
        grep -in "warning" "$QUERY_LOG" | while IFS= read -r line; do
        num=$(echo "$line" | cut -d: -f1)
        txt=$(echo "$line" | cut -d: -f2-)
        echo -e "${YELLOW}[Linea $num] $txt${RESET}"
        done
    else
        msg_ok "No se encontraron warnings en el Query Control log."
    fi

    msg_info "Escaneo de logs terminado."
}

# ---------------- main ----------------

msg_info "===== PRUEBA 4 - WORKER + QUERY CONTROL ====="
msg_info "[INFO] MASTER:  ${MASTER_IP}:${MASTER_PORT}"
msg_info "[INFO] STORAGE: ${STORAGE_IP}:${STORAGE_PORT}"
msg_info "[INFO] Asegurate de que master4.config y storage4.config estén corriendo en las otras PCs."

msg_action "Cuando master y storage estén listos, presioná ENTER para continuar... "

update_qc_config
update_worker_config
start_worker
run_queries_storage_iniciales
run_query_storage_5
stop_worker

msg_info "===== FIN PRUEBA 4 - WORKER + QUERY CONTROL ====="
scan_logs