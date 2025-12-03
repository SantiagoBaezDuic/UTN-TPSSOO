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

# 🔧 Número de prueba (5 -> master5.config, storage5.config, worker51.config..worker56.config)
TEST_NUM=5

# PIDs que necesitamos controlar
WORKER1_PID=""
WORKER2_PID=""
WORKER3_PID=""
WORKER4_PID=""
WORKER5_PID=""
WORKER6_PID=""
QUERY_PIDS=()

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

# ----------------- helpers -----------------

random_sleep_30_60() {
    local secs=$((30 + RANDOM % 31))  # 30..60
    echo "[INFO] Durmiendo ${secs}s ($1)..."
    sleep "$secs"
}

start_master_storage() {
    echo "  - storage -> storage${TEST_NUM}.config"
    cd "$ROOT/storage" || return 1
    ./bin/storage "$CONFIG_DIR/storage${TEST_NUM}.config" &
    STORAGE_PID=$!

    echo "  - master -> master${TEST_NUM}.config"
    cd "$ROOT/master" || return 1
    ./bin/master "$CONFIG_DIR/master${TEST_NUM}.config" &
    MASTER_PID=$!

    echo "[INFRA] Esperando a que master/storage levanten..."
    sleep 3   # NECESARIO PARA EVITAR CAIDAS DE WORKER
}

start_storage_master_workers12() {
    echo "[STEP 1] Iniciando master, storage, worker1 y worker2 (prueba $TEST_NUM)..."

    start_master_storage

    # WORKERS 1 y 2
    cd "$ROOT/worker" || return 1
    echo "  - worker1 -> worker${TEST_NUM}1.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}1.config" &
    WORKER1_PID=$!

    echo "  - worker2 -> worker${TEST_NUM}2.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}2.config" &
    WORKER2_PID=$!

    echo "[OK] storage, master, worker1 y worker2 levantados."
}

start_workers_34() {
    echo "[STEP 3] Iniciando worker3 y worker4..."

    cd "$ROOT/worker" || return 1

    echo "  - worker3 -> worker${TEST_NUM}3.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}3.config" &
    WORKER3_PID=$!

    echo "  - worker4 -> worker${TEST_NUM}4.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}4.config" &
    WORKER4_PID=$!

    echo "[OK] worker3 y worker4 levantados."
}

stop_workers_12() {
    echo "[STEP 4] Finalizando worker1 y worker2..."

    if [[ -n "$WORKER1_PID" ]]; then
        kill "$WORKER1_PID" 2>/dev/null || echo "  - worker1 ya había terminado."
    fi
    if [[ -n "$WORKER2_PID" ]]; then
        kill "$WORKER2_PID" 2>/dev/null || echo "  - worker2 ya había terminado."
    fi

    echo "[OK] worker1 y worker2 finalizados."
}

start_workers_56() {
    echo "[STEP 5] Iniciando worker5 y worker6..."

    cd "$ROOT/worker" || return 1

    echo "  - worker5 -> worker${TEST_NUM}5.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}5.config" &
    WORKER5_PID=$!

    echo "  - worker6 -> worker${TEST_NUM}6.config"
    ./bin/worker "$CONFIG_DIR/worker${TEST_NUM}6.config" &
    WORKER6_PID=$!

    echo "[OK] worker5 y worker6 levantados."
}

launch_aging_queries() {
    echo "[STEP 2] Lanzando 100 queries de AGING..."

    local CANT_POR_TIPO=25
    local PRIORIDAD=20
    local tipos=("AGING_1" "AGING_2" "AGING_3" "AGING_4")

    cd "$QC_DIR" || return 1

    for tipo in "${tipos[@]}"; do
        echo "  - ${CANT_POR_TIPO} instancias de ${tipo} (prio=$PRIORIDAD)"

        for ((i=1; i<=CANT_POR_TIPO; i++)); do
            ./bin/query_control query_control.config "$tipo" "$PRIORIDAD" &
            QUERY_PIDS+=($!)
        done
    done

    echo "[OK] 100 queries lanzadas."
}

wait_for_queries() {
    echo "[STEP 6] Esperando que terminen todas las queries..."

    for pid in "${QUERY_PIDS[@]}"; do
        wait "$pid"
    done

    echo "[OK] Todas las queries AGING terminaron correctamente."
}

kill_processes_before_start() {
    echo "[CLEANUP] Matando procesos previos de master, storage, workers y query_control..."

    pkill master 2>/dev/null
    pkill worker 2>/dev/null
    pkill storage 2>/dev/null
    pkill query_control 2>/dev/null

    echo "[CLEANUP] Procesos previos matados."
}

shutdown_infra() {
	msg_info "[SHUTDOWN] Bajando master, storage y workers..."

	for pid in "$WORKER1_PID" "$WORKER2_PID" "$WORKER3_PID" "$WORKER4_PID" "$WORKER5_PID" "$WORKER6_PID" "$MASTER_PID" "$STORAGE_PID"; do
		if [[ -n "${pid}" ]]; then
			kill "${pid}" 2>/dev/null || true
		fi
	done

	msg_info "[SHUTDOWN] Módulos detenidos."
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

echo "===== PRUEBA DE ESTABILIDAD GENERAL (TEST $TEST_NUM) ====="

start_storage_master_workers12
launch_aging_queries

random_sleep_30_60 "antes de iniciar worker3 y worker4"
start_workers_34

random_sleep_30_60 "antes de finalizar worker1 y worker2"
stop_workers_12

random_sleep_30_60 "antes de iniciar worker5 y worker6"
start_workers_56

wait_for_queries

shutdown_infra
echo "===== FIN DE LA PRUEBA ====="
echo "Recordá verificar waits activos y memory leaks."
scan_logs

msg_info "Tiempo total de la prueba: ${GREEN}$((SECONDS / 60))mins, $((SECONDS % 60))segs${RESET}"
