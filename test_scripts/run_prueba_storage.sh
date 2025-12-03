#!/usr/bin/env bash
set -u
set -o pipefail

SECONDS=0

# -------- colores --------

RED="\e[1;31m"
GREEN="\e[1;32m"
YELLOW="\e[1;33m"
BLUE="\e[1;34m"
RESET="\e[0m"

# -------- funciones de print coloreado --------

msg_error()  { echo -e "${RED}[ERROR] $1${RESET}"; }
msg_ok()     { echo -e "${GREEN}[OK] $1${RESET}"; }
msg_warn()   { echo -e "${YELLOW}[WARN] $1${RESET}"; }
msg_info()   { echo -e "${BLUE}[INFO] $1${RESET}"; }

# -------- rutas --------

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
CONFIG_DIR="$ROOT/configs"
QC_DIR="$ROOT/query_control"

MASTER_CFG="$CONFIG_DIR/master4.config"
STORAGE_CFG="$CONFIG_DIR/storage4.config"
WORKER_CFG="$CONFIG_DIR/worker4.config"

MASTER_PID=""
STORAGE_PID=""
WORKER_PID=""

MASTER_LOG="$ROOT/master/master.log"
STORAGE_LOG="$ROOT/storage/storage.log"
WORKER_LOG="$ROOT/worker/worker.log"
QUERY_LOG="$QC_DIR/query_control.log"

# -------- manejo de logs --------

CLEAN_LOGS=false

for arg in "$@"; do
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
    rm -f "$MASTER_LOG"
    rm -f "$STORAGE_LOG"
    rm -f "$WORKER_LOG"
    rm -f "$QUERY_LOG"
else
    msg_info "No se limpiarán los logs."
fi

# ---------- helpers infraestructura ----------

start_infra() {
    echo "[INFRA] Iniciando master y storage..."

    # MASTER
    echo "  - master  -> $(basename "$MASTER_CFG")"
    cd "$ROOT/master" || return 1
    ./bin/master "$MASTER_CFG" &
    MASTER_PID=$!

    # STORAGE
    echo "  - storage -> $(basename "$STORAGE_CFG")"
    cd "$ROOT/storage" || return 1
    ./bin/storage "$STORAGE_CFG" &
    STORAGE_PID=$!

    echo "[INFRA] Esperando que master/storage levanten..."
    sleep 3

    # WORKER
    echo "[INFRA] Iniciando worker..."
    echo "  - worker  -> $(basename "$WORKER_CFG")"
    cd "$ROOT/worker" || return 1
    ./bin/worker "$WORKER_CFG" &
    WORKER_PID=$!

    echo "[INFRA] Infraestructura levantada (master+storage+worker)."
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

run_queries_storage_iniciales() {
    echo "[QUERIES] Ejecutando 4 Query Control de STORAGE en orden..."

    cd "$QC_DIR" || return 1
    # pequeño delay por las dudas
    sleep 1

    local qc_pids=()

    echo "  1) STORAGE_1 (PRIO=0)"
    ./bin/query_control query_control.config "STORAGE_1" 0 &
    qc_pids+=("$!")
    sleep 0.1
    
    echo "  2) STORAGE_2 (PRIO=2)"
    ./bin/query_control query_control.config "STORAGE_2" 2 &
    qc_pids+=("$!")
    sleep 0.1
    
    echo "  3) STORAGE_3 (PRIO=4)"
    ./bin/query_control query_control.config "STORAGE_3" 4 &
    qc_pids+=("$!")
    sleep 0.1
    
    echo "  4) STORAGE_4 (PRIO=6)"
    ./bin/query_control query_control.config "STORAGE_4" 6 &
    qc_pids+=("$!")
    
    for pid in "${qc_pids[@]}"; do
	wait "$pid"
    done
    
    echo "[QUERIES] Las 4 queries STORAGE_1..4 terminaron."
}

run_query_storage_5() {
    cd "$QC_DIR" || return 1

    # 🔧 Cambiá esta prioridad si en el enunciado te piden otra
    local PRIO_STORAGE_5=0

    echo "[FS] Ahora deberías validar manualmente el estado del FS."
    read -rp "Cuando termines de revisar el FS, presioná ENTER para ejecutar STORAGE_5... "

    echo "[QUERIES] Ejecutando STORAGE_5 (PRIO=${PRIO_STORAGE_5})..."
    local qc_pid="$!"
    ./bin/query_control query_control.config "STORAGE_5" "${PRIO_STORAGE_5}"

    wait "$qc_pid"
    
    echo "[QUERIES] STORAGE_5 finalizó. Volvé a validar el estado del FS."
}

kill_processes_before_start() {
    echo "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill master 2>/dev/null
    pkill worker 2>/dev/null
    pkill storage 2>/dev/null
    pkill query_control 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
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

kill_processes_before_start
echo "===== PRUEBA 4 - STORAGE ====="
start_infra
run_queries_storage_iniciales
run_query_storage_5
stop_infra
echo "===== FIN PRUEBA 4 - STORAGE ====="
scan_logs

msg_info "Tiempo total de la prueba: ${GREEN}$((SECONDS / 60))mins, $((SECONDS % 60))segs${RESET}"
