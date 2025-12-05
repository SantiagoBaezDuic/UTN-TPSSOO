#!/usr/bin/env bash
set -u
set -o pipefail

SECONDS=0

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

TEST_NUM=5

# configs de workers y QC
WORKER_CFG_1="$CONFIG_DIR/worker51.config"
WORKER_CFG_2="$CONFIG_DIR/worker52.config"
WORKER_CFG_3="$CONFIG_DIR/worker53.config"
WORKER_CFG_4="$CONFIG_DIR/worker54.config"
WORKER_CFG_5="$CONFIG_DIR/worker55.config"
WORKER_CFG_6="$CONFIG_DIR/worker56.config"

WORKER1_PID=""
WORKER2_PID=""

WORKER_LOG="$ROOT/worker/worker.log"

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
else
    msg_info "No se limpiarán los logs."
fi

# ----------------- helpers config -----------------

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

update_all_worker_configs() {
    for cfg in "$WORKER_CFG_1" "$WORKER_CFG_2" "$WORKER_CFG_3" "$WORKER_CFG_4" "$WORKER_CFG_5" "$WORKER_CFG_6"; do
        update_worker_config "$cfg"
    done
}

# ----------------- helpers infra (solo workers) -----------------

start_workers_12() {
    msg_info "[STEP 1] Iniciando worker1 y worker2 (worker51/worker52)..."

    cd "$ROOT/worker" || exit 1

    msg_info "  - worker1 -> $(basename "$WORKER_CFG_1")"
    ./bin/worker "$WORKER_CFG_1" &
    WORKER1_PID=$!

    msg_info "  - worker2 -> $(basename "$WORKER_CFG_2")"
    ./bin/worker "$WORKER_CFG_2" &
    WORKER2_PID=$!

    msg_info "[OK] worker1 y worker2 levantados."
}

start_workers_34() {
    msg_info "[STEP 3] Iniciando worker3 y worker4 (worker53/worker54)..."

    cd "$ROOT/worker" || exit 1

    msg_info "  - worker3 -> $(basename "$WORKER_CFG_3")"
    ./bin/worker "$WORKER_CFG_3" &

    msg_info "  - worker4 -> $(basename "$WORKER_CFG_4")"
    ./bin/worker "$WORKER_CFG_4" &

    msg_info "[OK] worker3 y worker4 levantados."
}

stop_workers_12() {
    msg_info "[STEP 4] Finalizando worker1 y worker2..."
    if [[ -n "$WORKER1_PID" ]]; then
        kill "$WORKER1_PID" 2>/dev/null || echo "  - worker1 ya había terminado."
    fi
    if [[ -n "$WORKER2_PID" ]]; then
        kill "$WORKER2_PID" 2>/dev/null || echo "  - worker2 ya había terminado."
    fi

    msg_info "[OK] worker1 y worker2 finalizados."
}

start_workers_56() {
    msg_info "[STEP 5] Iniciando worker5 y worker6 (worker55/worker56)..."
    cd "$ROOT/worker" || exit 1

    msg_info "  - worker5 -> $(basename "$WORKER_CFG_5")"
    ./bin/worker "$WORKER_CFG_5" &

    msg_info "  - worker6 -> $(basename "$WORKER_CFG_6")"
    ./bin/worker "$WORKER_CFG_6" &

    msg_info "[OK] worker5 y worker6 levantados."
}

kill_all_workers() {
    pkill worker 2>/dev/null
}

random_sleep_30_60() {
    local secs=$((30 + RANDOM % 31))  # 30..60
    msg_info "[INFO] Durmiendo ${secs}s ($1)..."
    sleep "$secs"
}

# ----------------- queries -----------------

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

    msg_info "Escaneo de logs terminado."
}

# ----------------- main -----------------

kill_processes_before_start

msg_info "===== PRUEBA DE ESTABILIDAD GENERAL (TEST $TEST_NUM) - WORKERS + QC ====="
msg_info "[INFO] MASTER:  ${MASTER_IP}:${MASTER_PORT}"
msg_info "[INFO] STORAGE: ${STORAGE_IP}:${STORAGE_PORT}"
msg_info "[INFO] Asegurate de que master5.config y storage5.config estén corriendo en las otras PCs."

msg_action "Cuando master y storage estén listos, presioná ENTER para continuar... "

update_all_worker_configs

start_workers_12

msg_action "Cuando pasen entre 30-60 segundos, tocá ENTER para levantar los workers 3 y 4..."
start_workers_34

msg_action "Cuando pasen entre 30-60 segundos, tocá ENTER para matar a los workers 1 y 2..."
stop_workers_12

msg_action "Cuando pasen entre 30-60 segundos, tocá ENTER para levantar los workers 5 y 6..."
start_workers_56

msg_action "Tocá ENTER para matar a todos los workers activos"
kill_all_workers

msg_info "===== FIN PRUEBA 5 - WORKERS + QC ====="
msg_info "Recordá verificar waits activos y memory leaks en todos los módulos."
scan_logs

msg_info "Tiempo total de ejecución: ${GREEN}$((SECONDS / 60))mins, $((SECONDS % 60))segs${RESET}"