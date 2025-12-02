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

# configs de la prueba 1
MASTER_CFG_FIFO="$CONFIG_DIR/master11.config"
MASTER_CFG_AGING="$CONFIG_DIR/master12.config"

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
    local cfg="$1"
    sed -i -E "s/^PUERTO_ESCUCHA=.*/PUERTO_ESCUCHA=$PORT_MASTER/" "$cfg"
}

start_master() {
    local cfg="$1"
    msg_info "[MASTER] Usando config: $(basename "$cfg") (PUERTO_ESCUCHA=$PORT_MASTER)"
    cd "$ROOT/master" || exit 1
    ./bin/master "$cfg" &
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

msg_info "===== MASTER - PRUEBA 1 (PUERTO=$PORT_MASTER) ====="

msg_info "[MASTER] Ajustando puerto en master11/master12..."
update_master_port "$MASTER_CFG_FIFO"
update_master_port "$MASTER_CFG_AGING"

msg_info "[MASTER] FASE FIFO (master11.config)"
start_master "$MASTER_CFG_FIFO"
msg_action "[MASTER] Cuando terminen las FIFO y te avisen los otros, presioná ENTER para pasar a AGING... "
stop_master

msg_info "[MASTER] FASE AGING (master12.config)"
start_master "$MASTER_CFG_AGING"
msg_action "[MASTER] Cuando finalice toda la prueba, presioná ENTER para bajar master... "
stop_master

msg_info "===== MASTER - FIN PRUEBA 1 ====="
scan_logs