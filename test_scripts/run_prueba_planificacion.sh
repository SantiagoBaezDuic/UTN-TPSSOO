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

# -------- configs de la prueba 1 --------

MASTER_CFG_FIFO="$CONFIG_DIR/master11.config"
STORAGE_CFG_FIFO="$CONFIG_DIR/storage11.config"

MASTER_CFG_AGING="$CONFIG_DIR/master12.config"
STORAGE_CFG_AGING="$CONFIG_DIR/storage12.config"

WORKER1_CFG="$CONFIG_DIR/worker11.config"
WORKER2_CFG="$CONFIG_DIR/worker12.config"

MASTER_PID=""
STORAGE_PID=""
WORKER1_PID=""
WORKER2_PID=""

# ----------------- helpers infra -----------------

start_infra() {
    local master_cfg="$1"
    local storage_cfg="$2"

    msg_info "[INFRA] Iniciando master y storage..."
    cd "$ROOT/storage" || return 1
    ./bin/storage "$storage_cfg" &
    STORAGE_PID=$!

    cd "$ROOT/master" || return 1
    ./bin/master "$master_cfg" &
    MASTER_PID=$!

    # 👇 Esto imita el tiempo que vos esperás a mano
    msg_info "[INFRA] Esperando que master/storage terminen de levantar..."
    sleep 3

    msg_info "[INFRA] Iniciando 2 workers..."
    cd "$ROOT/worker" || return 1

    msg_info "  - worker1 -> $(basename "$WORKER1_CFG")"
    ./bin/worker "$WORKER1_CFG" &
    WORKER1_PID=$!

    msg_info "  - worker2 -> $(basename "$WORKER2_CFG")"
    ./bin/worker "$WORKER2_CFG" &
    WORKER2_PID=$!

    msg_info "[INFRA] Infraestructura levantada."
}

stop_infra() {
    msg_info "[INFRA] Bajando master, storage y workers..."

    for pid in "$WORKER1_PID" "$WORKER2_PID" "$MASTER_PID" "$STORAGE_PID"; do
        if [[ -n "${pid}" ]]; then
            kill "${pid}" 2>/dev/null || true
        fi
    done

    msg_info "[INFRA] Módulos detenidos (o ya habían terminado)."
}

run_fifo_phase() {
    msg_info "========== FASE 1: FIFO =========="

    start_infra "$MASTER_CFG_FIFO" "$STORAGE_CFG_FIFO"

    msg_info "[QUERIES FIFO] Ejecutando 4 Query Control en orden..."
    cd "$QC_DIR" || return 1

    local qc_pids=()

    msg_info "  - FIFO_1 (PRIO=4)"
    ./bin/query_control query_control.config "FIFO_1" 4 &
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - FIFO_2 (PRIO=3)"
    ./bin/query_control query_control.config "FIFO_2" 3 &
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - FIFO_3 (PRIO=5)"
    ./bin/query_control query_control.config "FIFO_3" 5 &
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - FIFO_4 (PRIO=1)"
    ./bin/query_control query_control.config "FIFO_4" 1 &
    qc_pids+=("$!")

    # Esperar a que todas las queries terminen
    for pid in "${qc_pids[@]}"; do
        wait "$pid"
    done

    msg_info "[QUERIES FIFO] Las 4 queries FIFO terminaron."

    stop_infra
}

run_aging_phase() {
    msg_info "========== FASE 2: AGING =========="

    start_infra "$MASTER_CFG_AGING" "$STORAGE_CFG_AGING"

    msg_info "[QUERIES AGING] Ejecutando 4 Query Control en orden..."
    cd "$QC_DIR" || return 1

    local qc_pids=()

    msg_info "  - AGING_1 (PRIO=4)"
    ./bin/query_control query_control.config "AGING_1" 4 &
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - AGING_2 (PRIO=3)"
    ./bin/query_control query_control.config "AGING_2" 3 &
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - AGING_3 (PRIO=5)"
    ./bin/query_control query_control.config "AGING_3" 5 &
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - AGING_4 (PRIO=1)"
    ./bin/query_control query_control.config "AGING_4" 1 &
    qc_pids+=("$!")

    # Esperar a que todas las queries terminen
    for pid in "${qc_pids[@]}"; do
        wait "$pid"
    done

    msg_info "[QUERIES AGING] Las 4 queries AGING terminaron."

    stop_infra
}

kill_processes_before_start() {
    msg_info "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill master 2>/dev/null
    pkill worker 2>/dev/null
    pkill storage 2>/dev/null
    pkill query_control 2>/dev/null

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

# ----------------- main -----------------

kill_processes_before_start
msg_info "===== PRUEBA PLANIFICACIÓN - TEST 1 ====="
run_fifo_phase
run_aging_phase
msg_info "===== FIN DE LA PRUEBA PLANIFICACIÓN ====="
scan_logs

msg_info "Tiempo total de la prueba: ${GREEN}$((SECONDS / 60))mins, $((SECONDS % 60))segs${RESET}"
