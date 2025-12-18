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

STORAGE_CFG="$CONFIG_DIR/storage2.config"
STORAGE_PID=""

STORAGE_LOG="$ROOT/storage/storage.log"

# -------- manejo de flags y parámetros --------

CLEAN_LOGS=false
PORT_STORAGE=9002   # valor por defecto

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
            PORT_STORAGE="$arg"
            ;;
    esac
done

if $CLEAN_LOGS; then
    msg_info "Limpiando logs previos..."
    rm -f "$STORAGE_LOG"
else
    msg_info "No se limpiarán los logs."
fi

update_storage_port() {
    sed -i -E "s/^PUERTO_ESCUCHA=.*/PUERTO_ESCUCHA=$PORT_STORAGE/" "$STORAGE_CFG"
}

start_storage() {
    msg_info "[STORAGE] Usando $(basename "$STORAGE_CFG") (PUERTO_ESCUCHA=$PORT_STORAGE)"
    cd "$ROOT/storage" || exit 1
    ./bin/storage "$STORAGE_CFG" &
    STORAGE_PID=$!
}

stop_storage() {
    if [[ -n "${STORAGE_PID:-}" ]]; then
        msg_info "[STORAGE] Bajando storage (PID=$STORAGE_PID)..."
        kill "$STORAGE_PID" 2>/dev/null || true
    fi
}

kill_processes_before_start() {
    msg_info "[CLEANUP] Matando procesos previos de storage..."

    pkill storage 2>/dev/null

    msg_info "[CLEANUP] Procesos previos matados."
}

scan_logs() {
    msg_info "[SCAN_LOGS] Escaneando logs..."

    # --------- storage ---------

    if grep -iq "error" "$STORAGE_LOG"; then
        msg_error "Se encontraron errores en el Storage log."
        grep -in "error" "$STORAGE_LOG" | while IFS= read -r line; do
        num=$(echo "$line" | cut -d: -f1)
        txt=$(echo "$line" | cut -d: -f2-)
        echo -e "${RED}[Linea $num] $txt${RESET}"
        done
    else
        msg_ok "No se encontraron errores en el Storage log."
    fi

    if grep -iq "warning" "$STORAGE_LOG"; then
        msg_warn "Se encontraron warnings en el Storage log."
        grep -in "warning" "$STORAGE_LOG" | while IFS= read -r line; do
        num=$(echo "$line" | cut -d: -f1)
        txt=$(echo "$line" | cut -d: -f2-)
        echo -e "${YELLOW}[Linea $num] $txt${RESET}"
        done
    else
        msg_ok "No se encontraron warnings en el Storage log."
    fi

    msg_info "Escaneo de logs terminado."
}

# -------------- main --------------

kill_processes_before_start

msg_info "===== PRUEBA 2 - STORAGE (PUERTO=$PORT_STORAGE) ====="

msg_info "[STORAGE] Ajustando puerto en storage2.config..."
update_storage_port

start_storage
msg_action "[STORAGE] Cuando termine la primera fase (MEMORIA_WORKER), presioná ENTER para bajar storage... "
stop_storage
msg_action "[STORAGE] Presioná ENTER para levantar de nuevo al storage..."
start_storage
msg_action "[STORAGE] Cuando termine la segunda fase (MEMORIA_WORKER_2), presioná ENTER para bajar storage..."
stop_storage

msg_info "===== FIN PRUEBA 2 - STORAGE ====="
scan_logs
