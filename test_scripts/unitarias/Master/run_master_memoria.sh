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

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
CONFIG_DIR="$ROOT/configs"

MASTER_CFG="$CONFIG_DIR/master2.config"
MASTER_PID=""

MASTER_LOG="$ROOT/master/master.log"

# -------- manejo de flags y parámetros --------

CLEAN_LOGS=false
PORT_MASTER=9001   # valor por defecto

for arg in "$@"; do
    case "$arg" in
        --clean-logs)
            CLEAN_LOGS=true
            ;;
        --no-clean-logs)
            CLEAN_LOGS=false
            ;;
        *)
            # cualquier argumento que no sea flag lo interpretamos como PUERTO
            PORT_MASTER="$arg"
            ;;
    esac
done

if $CLEAN_LOGS; then
    msg_info "Limpiando logs previos..."
    rm -f "$MASTER_LOG"
else
    msg_info "No se limpiarán los logs."
fi

update_master_port() {
    sed -i -E "s/^PUERTO_ESCUCHA=.*/PUERTO_ESCUCHA=$PORT_MASTER/" "$MASTER_CFG"
}

start_master() {
    msg_info "[MASTER] Usando $(basename "$MASTER_CFG") (PUERTO_ESCUCHA=$PORT_MASTER)"
    cd "$ROOT/master" || exit 1
    ./bin/master "$MASTER_CFG" &
    MASTER_PID=$!
}

stop_master() {
    if [[ -n "${MASTER_PID:-}" ]]; then
        msg_info "[MASTER] Bajando master (PID=$MASTER_PID)..."
        kill "$MASTER_PID" 2>/dev/null || true
    fi
}

kill_processes_before_start() {
    msg_info "[CLEANUP] Matando procesos previos de master"

    pkill master 2>/dev/null

    msg_info "[CLEANUP] Procesos previos matados."
}

scan_logs() {
    msg_info "[SCAN_LOGS] Escaneando logs..."

    # --------- master ---------

    if grep -iq "error" "$MASTER_LOG"; then
        msg_error "Se encontraron errores en el Master log."
        grep -in "error" "$MASTER_LOG" | while IFS= read -r line; do
        num=$(echo "$line" | cut -d: -f1)
        txt=$(echo "$line" | cut -d: -f2-)
        echo -e "${RED}[Linea $num] $txt${RESET}"
        done
    else
        msg_ok "No se encontraron errores en el Master log."
    fi

    if grep -iq "warning" "$MASTER_LOG"; then
        msg_warn "Se encontraron warnings en el Master log."
        grep -in "warning" "$MASTER_LOG" | while IFS= read -r line; do
        num=$(echo "$line" | cut -d: -f1)
        txt=$(echo "$line" | cut -d: -f2-)
        echo -e "${YELLOW}[Linea $num] $txt${RESET}"
        done
    else
        msg_ok "No se encontraron warnings en el Master log."
    fi
	
    msg_info "Escaneo de logs terminado."
}

# ----------------- main -----------------

kill_processes_before_start

msg_info "===== PRUEBA 2 - MASTER (PUERTO=$PORT_MASTER) ====="

msg_info "[MASTER] Ajustando puerto en master2.config..."
update_master_port

start_master
msg_action "[MASTER] Cuando termine la primera fase (MEMORIA_WORKER), presioná ENTER para bajar master... "
stop_master
msg_action "[MASTER] Presioná ENTER para levantar de nuevo el master..."
start_master
msg_action "[MASTER] Cuando termine la segunda fase (MEMORIA_WORKER_2), presioná ENTER para bajar master..."
stop_master

msg_info "===== FIN PRUEBA 2 - MASTER ====="
scan_logs
