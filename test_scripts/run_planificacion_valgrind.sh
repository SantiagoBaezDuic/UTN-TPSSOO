#!/usr/bin/env bash
set -u
set -o pipefail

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
msg_info()   { echo -e "${BLUE}[INFO]  $1${RESET}"; }

# -------- rutas --------

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
CONFIG_DIR="$ROOT/configs"
QC_DIR="$ROOT/query_control"

MASTER_LOG="$ROOT/master/master.log"
STORAGE_LOG="$ROOT/storage/storage.log"
WORKER_LOG="$ROOT/worker/worker.log"
QUERY_LOG="$QC_DIR/query_control.log"

VALGRIND_DIR="$ROOT/valgrind_logs"

# -------- manejo de logs + valgrind/helgrind flags --------

CLEAN_LOGS=false

VG_MASTER_TOOL=""
VG_STORAGE_TOOL=""
VG_WORKER_TOOL=""
VG_QC_TOOL=""

for arg in "$@"; do
    case "$arg" in
        --clean-logs)
            CLEAN_LOGS=true
            ;;
        --no-clean-logs)
            CLEAN_LOGS=false
            ;;

        # master
        --valgrind-master)
            VG_MASTER_TOOL="memcheck"
            ;;
        --helgrind-master)
            VG_MASTER_TOOL="helgrind"
            ;;

        # storage
        --valgrind-storage)
            VG_STORAGE_TOOL="memcheck"
            ;;
        --helgrind-storage)
            VG_STORAGE_TOOL="helgrind"
            ;;

        # worker (aplica a worker1 y worker2)
        --valgrind-worker)
            VG_WORKER_TOOL="memcheck"
            ;;
        --helgrind-worker)
            VG_WORKER_TOOL="helgrind"
            ;;

        # query_control
        --valgrind-qc)
            VG_QC_TOOL="memcheck"
            ;;
        --helgrind-qc)
            VG_QC_TOOL="helgrind"
            ;;
    esac
done

if $CLEAN_LOGS; then
    msg_info "Limpiando logs previos..."
    rm -f "$MASTER_LOG" "$STORAGE_LOG" "$WORKER_LOG" "$QUERY_LOG"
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

# -------- helpers valgrind --------

run_with_valgrind() {
    # $1 = tool (memcheck/helgrind)
    # $2 = log_file
    # $3.. = comando
    local tool="$1"
    local log="$2"
    shift 2

    mkdir -p "$VALGRIND_DIR"

    valgrind \
        --tool="$tool" \
        --leak-check=full \
        --show-leak-kinds=all \
        --track-origins=yes \
        --error-exitcode=99 \
        --log-file="$log" \
        "$@"
}

# ----------------- helpers infra -----------------

start_infra() {
    local master_cfg="$1"
    local storage_cfg="$2"

    mkdir -p "$VALGRIND_DIR"

    # --------- STORAGE ---------
    msg_info "[INFRA] Iniciando storage..."
    cd "$ROOT/storage" || return 1
    local storage_cfg_base
    storage_cfg_base="$(basename "$storage_cfg")"

    if [[ -n "$VG_STORAGE_TOOL" ]]; then
        local vg_log_storage="$VALGRIND_DIR/storage_${storage_cfg_base}_${VG_STORAGE_TOOL}.log"
        msg_info "  - storage (Valgrind: $VG_STORAGE_TOOL) -> $storage_cfg_base (log: $(basename "$vg_log_storage"))"
        run_with_valgrind "$VG_STORAGE_TOOL" "$vg_log_storage" ./bin/storage "$storage_cfg" &
    else
        msg_info "  - storage -> $storage_cfg_base"
        ./bin/storage "$storage_cfg" &
    fi
    STORAGE_PID=$!

    # --------- MASTER ---------
    msg_info "[INFRA] Iniciando master..."
    cd "$ROOT/master" || return 1
    local master_cfg_base
    master_cfg_base="$(basename "$master_cfg")"

    if [[ -n "$VG_MASTER_TOOL" ]]; then
        local vg_log_master="$VALGRIND_DIR/master_${master_cfg_base}_${VG_MASTER_TOOL}.log"
        msg_info "  - master (Valgrind: $VG_MASTER_TOOL) -> $master_cfg_base (log: $(basename "$vg_log_master"))"
        run_with_valgrind "$VG_MASTER_TOOL" "$vg_log_master" ./bin/master "$master_cfg" &
    else
        msg_info "  - master -> $master_cfg_base"
        ./bin/master "$master_cfg" &
    fi
    MASTER_PID=$!

    # --------- ESPERA ---------
    msg_info "[INFRA] Esperando que master/storage terminen de levantar..."
    sleep 3

    # --------- WORKERS ---------
    msg_info "[INFRA] Iniciando 2 workers..."
    cd "$ROOT/worker" || return 1

    # worker 1
    local w1_base
    w1_base="$(basename "$WORKER1_CFG")"
    if [[ -n "$VG_WORKER_TOOL" ]]; then
        local vg_log_w1="$VALGRIND_DIR/worker1_${w1_base}_${VG_WORKER_TOOL}.log"
        msg_info "  - worker1 (Valgrind: $VG_WORKER_TOOL) -> $w1_base (log: $(basename "$vg_log_w1"))"
        run_with_valgrind "$VG_WORKER_TOOL" "$vg_log_w1" ./bin/worker "$WORKER1_CFG" &
    else
        msg_info "  - worker1 -> $w1_base"
        ./bin/worker "$WORKER1_CFG" &
    fi
    WORKER1_PID=$!

    # worker 2
    local w2_base
    w2_base="$(basename "$WORKER2_CFG")"
    if [[ -n "$VG_WORKER_TOOL" ]]; then
        local vg_log_w2="$VALGRIND_DIR/worker2_${w2_base}_${VG_WORKER_TOOL}.log"
        msg_info "  - worker2 (Valgrind: $VG_WORKER_TOOL) -> $w2_base (log: $(basename "$vg_log_w2"))"
        run_with_valgrind "$VG_WORKER_TOOL" "$vg_log_w2" ./bin/worker "$WORKER2_CFG" &
    else
        msg_info "  - worker2 -> $w2_base"
        ./bin/worker "$WORKER2_CFG" &
    fi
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

# -------- helper para ejecutar query_control (con o sin valgrind) --------

run_qc() {
    # $1 = nombre query, $2 = prioridad, $3 = "bg" o "fg"
    local name="$1"
    local prio="$2"
    local mode="${3:-fg}"  # default fg

    if [[ -n "$VG_QC_TOOL" ]]; then
        local vg_log_qc="$VALGRIND_DIR/qc_${name}_${VG_QC_TOOL}.log"
        msg_info "    -> query_control (Valgrind: $VG_QC_TOOL), log: $(basename "$vg_log_qc"))"
        if [[ "$mode" == "bg" ]]; then
            run_with_valgrind "$VG_QC_TOOL" "$vg_log_qc" ./bin/query_control query_control.config "$name" "$prio" &
        else
            run_with_valgrind "$VG_QC_TOOL" "$vg_log_qc" ./bin/query_control query_control.config "$name" "$prio"
        fi
    else
        if [[ "$mode" == "bg" ]]; then
            ./bin/query_control query_control.config "$name" "$prio" &
        else
            ./bin/query_control query_control.config "$name" "$prio"
        fi
    fi
}

run_fifo_phase() {
    msg_info "========== FASE 1: FIFO =========="

    start_infra "$MASTER_CFG_FIFO" "$STORAGE_CFG_FIFO"

    msg_info "[QUERIES FIFO] Ejecutando 4 Query Control en orden..."
    cd "$QC_DIR" || return 1

    local qc_pids=()

    msg_info "  - FIFO_1 (PRIO=4)"
    run_qc "FIFO_1" 4 "bg"
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - FIFO_2 (PRIO=3)"
    run_qc "FIFO_2" 3 "bg"
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - FIFO_3 (PRIO=5)"
    run_qc "FIFO_3" 5 "bg"
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - FIFO_4 (PRIO=1)"
    run_qc "FIFO_4" 1 "fg"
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
    run_qc "AGING_1" 4 "bg"
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - AGING_2 (PRIO=3)"
    run_qc "AGING_2" 3 "bg"
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - AGING_3 (PRIO=5)"
    run_qc "AGING_3" 5 "bg"
    qc_pids+=("$!")
    sleep 0.1

    msg_info "  - AGING_4 (PRIO=1)"
    run_qc "AGING_4" 1 "fg"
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

    pkill master 2>/dev/null || true
    pkill worker 2>/dev/null || true
    pkill storage 2>/dev/null || true
    pkill query_control 2>/dev/null || true

    msg_info "[CLEANUP] Procesos previos matados."
}

scan_logs() {
    msg_info "[SCAN_LOGS] Escaneando logs..."

    _scan_one_log() {
        local name="$1"
        local file="$2"

        if [[ ! -f "$file" ]]; then
            msg_warn "Log de $name no encontrado: $file"
            return
        fi

        if grep -iq "error" "$file"; then
            msg_error "Se encontraron errores en el log de $name."
            grep -in "error" "$file" | while IFS= read -r line; do
                num=$(echo "$line" | cut -d: -f1)
                txt=$(echo "$line" | cut -d: -f2-)
                echo -e "${RED}[Linea $num] $txt${RESET}"
            done
        else
            msg_ok "No se encontraron errores en el log de $name."
        fi

        if grep -iq "warning" "$file"; then
            msg_warn "Se encontraron warnings en el log de $name."
            grep -in "warning" "$file" | while IFS= read -r line; do
                num=$(echo "$line" | cut -d: -f1)
                txt=$(echo "$line" | cut -d: -f2-)
                echo -e "${YELLOW}[Linea $num] $txt${RESET}"
            done
        else
            msg_ok "No se encontraron warnings en el log de $name."
        fi
    }

    _scan_one_log "Master"        "$MASTER_LOG"
    _scan_one_log "Storage"       "$STORAGE_LOG"
    _scan_one_log "Worker"        "$WORKER_LOG"
    _scan_one_log "Query Control" "$QUERY_LOG"

    msg_info "Escaneo de logs terminado."
}

# -------- análisis de logs de Valgrind / Helgrind --------

check_valgrind_log() {
    local log_file="$1"
    local base
    base="$(basename "$log_file")"

    # Inferimos la herramienta a partir del nombre del archivo
    local tool="memcheck"
    if [[ "$base" == *"helgrind"* ]]; then
        tool="helgrind"
    fi

    msg_info "Analizando log de $tool: $base"

    if [[ ! -f "$log_file" ]]; then
        msg_warn "  Log no encontrado: $log_file"
        return
    fi

    if [[ "$tool" == "memcheck" ]]; then
        # Queremos ERROR SUMMARY: 0 errors y definitely lost: 0 bytes
        if grep -q "ERROR SUMMARY: 0 errors" "$log_file" && \
           grep -q "definitely lost: 0 bytes" "$log_file"; then
            msg_ok "  Memcheck OK (sin errores ni leaks definitivos)."
        else
            msg_error "  Memcheck detectó problemas."
            grep -E "ERROR SUMMARY|definitely lost:" "$log_file" || true
        fi
    else
        # helgrind: buscamos error summary y posibles races
        local has_errors=1
        if grep -q "ERROR SUMMARY: 0 errors" "$log_file"; then
            has_errors=0
        fi

        if (( has_errors == 0 )) && ! grep -qi "race" "$log_file"; then
            msg_ok "  Helgrind OK (sin errores reportados ni data races)."
        else
            msg_error "  Helgrind detectó posibles problemas de concurrencia."
            grep -E "ERROR SUMMARY" "$log_file" || true
            # Mostramos algunas líneas con 'race' si existen
            grep -i "race" "$log_file" | head -n 10 || true
        fi
    fi
}

check_all_valgrind_logs() {
    if [[ ! -d "$VALGRIND_DIR" ]]; then
        msg_info "No se generaron logs de Valgrind/Helgrind (directorio $VALGRIND_DIR no existe)."
        return
    fi

    shopt -s nullglob
    local logs=("$VALGRIND_DIR"/*.log)
    shopt -u nullglob

    if (( ${#logs[@]} == 0 )); then
        msg_info "No se generaron logs de Valgrind/Helgrind (no hay .log)."
        return
    fi

    msg_info "===== ANALIZANDO LOGS DE VALGRIND / HELGRIND ====="
    for lf in "${logs[@]}"; do
        check_valgrind_log "$lf"
    done
    msg_info "===== FIN ANÁLISIS VALGRIND / HELGRIND ====="
}

# ----------------- main -----------------

kill_processes_before_start
msg_info "===== PRUEBA PLANIFICACIÓN - TEST 1 ====="
run_fifo_phase
run_aging_phase
msg_info "===== FIN DE LA PRUEBA PLANIFICACIÓN ====="
scan_logs
check_all_valgrind_logs
