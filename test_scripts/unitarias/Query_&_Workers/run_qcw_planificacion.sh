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

WORKER1_CFG="$CONFIG_DIR/worker11.config"
WORKER2_CFG="$CONFIG_DIR/worker12.config"
QC_CFG="$CONFIG_DIR/query_control.config"

WORKER1_PID=""
WORKER2_PID=""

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

# ---------- helpers config ----------

update_qc_config() {
    msg_info "[CONFIG] Actualizando query_control.config (MASTER ${MASTER_IP}:${MASTER_PORT})"
    sed -i -E \
        -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
        -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
        "$QC_CFG"
}

update_worker_configs() {
    for cfg in "$WORKER1_CFG" "$WORKER2_CFG"; do
        msg_info "[CONFIG] Actualizando $(basename "$cfg")"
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
    msg_info "[INFRA] Iniciando 2 workers..."

    cd "$ROOT/worker" || exit 1

    msg_info "  - worker1 -> $(basename "$WORKER1_CFG")"
    ./bin/worker "$WORKER1_CFG" &
    WORKER1_PID=$!

    msg_info "  - worker2 -> $(basename "$WORKER2_CFG")"
    ./bin/worker "$WORKER2_CFG" &
    WORKER2_PID=$!

    msg_info "[INFRA] Workers levantados. Esperando 1s..."
    sleep 1
}

stop_workers() {
    msg_info "[INFRA] Bajando workers..."

    for pid in "$WORKER1_PID" "$WORKER2_PID"; do
        if [[ -n "${pid}" ]]; then
            kill "$pid" 2>/dev/null || true
        fi
    done

    msg_info "[INFRA] Workers detenidos."
}

run_fifo_phase() {
    msg_info "========== FASE 1: FIFO =========="
    msg_info "Asegurate de que en las otras PCs estén corriendo:"
    msg_info "       - master11.config (PUERTO_ESCUCHA=$MASTER_PORT)"
    msg_info "       - storage11.config (PUERTO_ESCUCHA=$STORAGE_PORT)"
    msg_action "Cuando master y storage estén listos, presioná ENTER para continuar... "

    update_qc_config
    update_worker_configs
    start_workers

    msg_info "[QUERIES FIFO] Ejecutando 4 Query Control en orden..."
    cd "$QC_DIR" || exit 1

    msg_info "  - FIFO_1 (PRIO=4)"
    ./bin/query_control query_control.config "FIFO_1" 4 &

    msg_info "  - FIFO_2 (PRIO=3)"
    ./bin/query_control query_control.config "FIFO_2" 3 &

    msg_info "  - FIFO_3 (PRIO=5)"
    ./bin/query_control query_control.config "FIFO_3" 5 &

    msg_info "  - FIFO_4 (PRIO=1)"
    ./bin/query_control query_control.config "FIFO_4" 1
    finalizar
    
}

finalizar() {
    msg_action "finalizar: Deteniendo workers..."
    stop_workers
}

run_aging_phase() {
    msg_info "========== FASE 2: AGING =========="
    msg_info "Ahora en las otras PCs deben levantar:"
    msg_info "       - master12.config (PUERTO_ESCUCHA=$MASTER_PORT)"
    msg_info "       - storage12.config (PUERTO_ESCUCHA=$STORAGE_PORT, FRESH_START=FALSE)"
    msg_action "Cuando master/storage estén listos para AGING, presioná ENTER... "

    # Las IP/puertos no cambian, así que en general no hace falta tocar configs de nuevo,
    # pero por las dudas volvemos a ajustar:
    update_qc_config
    update_worker_configs
    start_workers

    msg_info "[QUERIES AGING] Ejecutando 4 Query Control en orden..."
    cd "$QC_DIR" || exit 1

    msg_info "  - AGING_1 (PRIO=4)"
    ./bin/query_control query_control.config "AGING_1" 4 &

    msg_info "  - AGING_2 (PRIO=3)"
    ./bin/query_control query_control.config "AGING_2" 3 &

    msg_info "  - AGING_3 (PRIO=5)"
    ./bin/query_control query_control.config "AGING_3" 5 &

    msg_info "  - AGING_4 (PRIO=1)"
    ./bin/query_control query_control.config "AGING_4" 1

    msg_info "[QUERIES AGING] Las 4 queries AGING terminaron."
    finalizar
}

kill_processes_before_start() {
    msg_info "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill worker 2>/dev/null
    pkill query_control 2>/dev/null

    msg_info "[CLEANUP] Procesos previos matados."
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

# ----------------- main -----------------

kill_processes_before_start

msg_info "===== PRUEBA 1 - WORKERS + QUERY CONTROL ====="
msg_info "[INFO] MASTER:  ${MASTER_IP}:${MASTER_PORT}"
msg_info "[INFO] STORAGE: ${STORAGE_IP}:${STORAGE_PORT}"

run_fifo_phase
run_aging_phase

msg_info "===== FIN PRUEBA 1 - WORKERS + QUERY CONTROL ====="
scan_logs