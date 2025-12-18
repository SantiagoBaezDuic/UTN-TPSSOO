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

if [[ $# -lt 2 ]]; then
    echo "Uso: $0 MASTER_IP MASTER_PORT [--clean-logs|--no-clean-logs]"
    exit 1
fi

MASTER_IP="$1"
MASTER_PORT="$2"
shift 2

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
CONFIG_DIR="$ROOT/configs"
QC_DIR="$ROOT/query_control"

QC_CFG="$CONFIG_DIR/query_control.config"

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

# ---------- ejecución de queries ----------

run_queries_errores() {
    msg_info "[QUERIES] Ejecutando queries de errores con prioridad 1..."
    cd "$QC_DIR" || exit 1
    sleep 1   # pequeño delay para evitar race

    local qc_pids=()

    msg_info "  1) ESCRITURA_ARCHIVO_COMMITED"
    ./bin/query_control query_control.config "ESCRITURA_ARCHIVO_COMMITED" 1 &
    qc_pids+=("$!")
    msg_action "ENTER para lanzar FILE_EXISTENTE..."

    msg_info "  2) FILE_EXISTENTE"
    ./bin/query_control query_control.config "FILE_EXISTENTE" 1 &
    qc_pids+=("$!")
    msg_action "ENTER para lanzar LECTURA_FUERA_DEL_LIMITE..."

    msg_info "  3) LECTURA_FUERA_DEL_LIMITE"
    ./bin/query_control query_control.config "LECTURA_FUERA_DEL_LIMITE" 1 &
    qc_pids+=("$!")
    msg_action "ENTER para lanzar TAG_EXISTENTE..."

    msg_info "  4) TAG_EXISTENTE"
    ./bin/query_control query_control.config "TAG_EXISTENTE" 1 &
    qc_pids+=("$!")

    for pid in "${qc_pids[@]}"; do
        wait "$pid"
    done

    msg_info "[QUERIES] Todas las queries de error terminaron."
    msg_info "[INFO] Recordá verificar que cada una falle como corresponde."
}

kill_processes_before_start() {
    msg_info "[CLEANUP] Matando procesos previos de query_control..."
    pkill query_control 2>/dev/null

    msg_info "[CLEANUP] Procesos previos matados."
}

scan_logs() {
    msg_info "[SCAN_LOGS] Escaneando logs..."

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

msg_info "===== PRUEBA 3 - WORKER + QUERY CONTROL ====="
msg_info "[INFO] MASTER:  ${MASTER_IP}:${MASTER_PORT}"
msg_info "[INFO] Asegurate que master3.config esté corriendo en la otra PC."

msg_action "Cuando master esté listo, presioná ENTER para continuar... "

update_qc_config
run_queries_errores

msg_info "===== FIN PRUEBA 3 - WORKER + QUERY CONTROL ====="
scan_logs
