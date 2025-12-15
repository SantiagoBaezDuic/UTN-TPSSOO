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

# -------- configs de la prueba 2 --------
MASTER_CFG="$CONFIG_DIR/master2.config"
STORAGE_CFG="$CONFIG_DIR/storage2.config"

WORKER_CFG_1="$CONFIG_DIR/worker21.config"   # algoritmo de reemplazo original
WORKER_CFG_2="$CONFIG_DIR/worker22.config"   # algoritmo LRU

MASTER_PID=""
STORAGE_PID=""
WORKER_PID=""

# ----------------- helpers infra -----------------

start_infra() {
    local worker_cfg="$1"

    echo "[INFRA] Iniciando master y storage..."

    # STORAGE
    echo "  - storage -> $(basename "$STORAGE_CFG")"
    cd "$ROOT/storage" || return 1
    ./bin/storage "$STORAGE_CFG" &
    STORAGE_PID=$!

    # MASTER
    echo "  - master  -> $(basename "$MASTER_CFG")"
    cd "$ROOT/master" || return 1
    ./bin/master "$MASTER_CFG" &
    MASTER_PID=$!

    # Esperar a que master & storage terminen de inicializar sockets/estructuras
    echo "[INFRA] Esperando que master/storage levanten..."
    sleep 3

    # WORKER
    echo "[INFRA] Iniciando worker..."
    echo "  - worker -> $(basename "$worker_cfg")"
    cd "$ROOT/worker" || return 1
    ./bin/worker "$worker_cfg" &
    WORKER_PID=$!

    echo "[INFRA] Worker levantado (PID=$WORKER_PID)"
    echo "[INFRA] Infraestructura lista."
}

stop_infra() {
    echo "[INFRA] Bajando master, storage y worker..."

    for pid in "$WORKER_PID" "$MASTER_PID" "$STORAGE_PID"; do
        if [[ -n "${pid}" ]]; then
            kill "${pid}" 2>/dev/null || true
        fi
    done

    echo "[INFRA] Módulos detenidos."
}

# ----------------- fases de la prueba -----------------

fase_memoria_worker_1() {
    echo "========== FASE 1: MEMORIA_WORKER (worker21, algoritmo original) =========="

    start_infra "$WORKER_CFG_1"

    echo "[QUERY] Ejecutando MEMORIA_WORKER con prioridad 0..."
    cd "$QC_DIR" || return 1
    sleep 1   # pequeño delay para evitar race con inicio del worker
    ./bin/query_control query_control.config "MEMORIA_WORKER" 0

    echo "[QUERY] MEMORIA_WORKER finalizó."
    stop_infra
}

fase_memoria_worker_2() {
    echo "========== FASE 2: MEMORIA_WORKER_2 (worker22, algoritmo LRU) =========="

    start_infra "$WORKER_CFG_2"

    echo "[QUERY] Ejecutando MEMORIA_WORKER_2 con prioridad 0..."
    cd "$QC_DIR" || return 1
    sleep 1   # pequeño delay
    ./bin/query_control query_control.config "MEMORIA_WORKER_2" 0

    echo "[QUERY] MEMORIA_WORKER_2 finalizó."
    stop_infra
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
	msg_info "[SHUTDOWN] Bajando master, storage y worker..."

	for pid in "$WORKER_PID" "$MASTER_PID" "$STORAGE_PID"; do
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
echo "===== PRUEBA 2 - MEMORIA WORKER ====="
fase_memoria_worker_1
fase_memoria_worker_2
echo "===== FIN PRUEBA 2 - MEMORIA WORKER ====="
echo "Revisá que el algoritmo usado corresponda a worker21/worker22."
shutdown_infra
scan_logs

msg_info "Tiempo total de la prueba: ${GREEN}$((SECONDS / 60))mins, $((SECONDS % 60))segs${RESET}"
