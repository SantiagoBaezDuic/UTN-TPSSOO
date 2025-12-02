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

WORKER_CFG_1="$CONFIG_DIR/worker21.config"   # algoritmo original
WORKER_CFG_2="$CONFIG_DIR/worker22.config"   # algoritmo LRU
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

# ---------- helpers config ----------

update_qc_config() {
    msg_info "[CONFIG] Actualizando query_control.config (MASTER ${MASTER_IP}:${MASTER_PORT})"
    sed -i -E \
        -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
        -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
        "$QC_CFG"
}

update_worker_config() {
    local cfg="$1"
    msg_info "[CONFIG] Actualizando $(basename "$cfg")"
    sed -i -E \
        -e "s/^IP_MASTER=.*/IP_MASTER=$MASTER_IP/" \
        -e "s/^PUERTO_MASTER=.*/PUERTO_MASTER=$MASTER_PORT/" \
        -e "s/^IP_STORAGE=.*/IP_STORAGE=$STORAGE_IP/" \
        -e "s/^PUERTO_STORAGE=.*/PUERTO_STORAGE=$STORAGE_PORT/" \
        "$cfg"
}

# ---------- helpers infra ----------

start_worker() {
    local cfg="$1"
    msg_info "[INFRA] Iniciando worker con $(basename "$cfg")..."
    cd "$ROOT/worker" || exit 1
    ./bin/worker "$cfg" &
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

# ---------- fases ----------

fase_memoria_worker_1() {
    msg_info "========== FASE 1: MEMORIA_WORKER (worker21, algoritmo original) =========="
    msg_info "Asegurate de que en las otras PCs estén corriendo:"
    msg_info "       - master2.config (PUERTO_ESCUCHA=$MASTER_PORT)"
    msg_info "       - storage2.config (PUERTO_ESCUCHA=$STORAGE_PORT)"
    msg_action "Cuando master y storage estén listos, presioná ENTER para continuar... "

    update_qc_config
    update_worker_config "$WORKER_CFG_1"
    start_worker "$WORKER_CFG_1"

    msg_info "[QUERY] Ejecutando MEMORIA_WORKER con prioridad 0..."
    cd "$QC_DIR" || exit 1
    sleep 1
    ./bin/query_control query_control.config "MEMORIA_WORKER" 0
    finalizar
}

fase_memoria_worker_2() {
    msg_info "========== FASE 2: MEMORIA_WORKER_2 (worker22, algoritmo LRU) =========="
    msg_info "Master y Storage siguen siendo los mismos (mismas configs)."

    update_qc_config
    update_worker_config "$WORKER_CFG_2"
    start_worker "$WORKER_CFG_2"

    msg_info "[QUERY] Ejecutando MEMORIA_WORKER_2 con prioridad 0..."
    cd "$QC_DIR" || exit 1
    sleep 1
    ./bin/query_control query_control.config "MEMORIA_WORKER_2" 0
    finalizar
}

finalizar() {
    msg_action "finalizar la etapa. Presioná ENTER para continuar... "

    stop_worker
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

msg_info "===== PRUEBA 2 - WORKERS + QUERY CONTROL ====="
msg_info "[INFO] MASTER:  ${MASTER_IP}:${MASTER_PORT}"
msg_info "[INFO] STORAGE: ${STORAGE_IP}:${STORAGE_PORT}"

fase_memoria_worker_1
fase_memoria_worker_2

msg_info "===== FIN PRUEBA 2 - WORKERS + QUERY CONTROL ====="
msg_info "Revisá que el comportamiento de reemplazo coincida con worker21 (original) y worker22 (LRU)."
scan_logs