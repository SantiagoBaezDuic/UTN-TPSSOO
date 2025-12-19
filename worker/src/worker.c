#include "worker.h"
#include "reemplazo.h"
#include <commons/string.h>
#include <sys/select.h>
#include <sys/time.h>
#include <errno.h>

// Definición de variables globales
char *ip_master;
char *puerto_master;

char *ip_storage;
char *puerto_storage;

int storage_size;
int storage_delay;
char *replacement_algorithm;
char *scripts_path;
char *log_level;

t_memoria* memoria_worker = NULL;

t_config *worker_config = NULL;

t_log *worker_logger = NULL;

t_contexto_ejecucion *contexto_global = NULL;

pthread_mutex_t mutex_paginas_en_memoria = PTHREAD_MUTEX_INITIALIZER; 
pthread_mutex_t mutex_tablas_paginas = PTHREAD_MUTEX_INITIALIZER; 

void iniciar_config_storage(char* ruta_config)
{
    worker_config = config_create(ruta_config);
    if (worker_config == NULL)
    {
        perror("No se pudo generar config");
        exit(EXIT_FAILURE);
    }
};

void iniciar_logger_storage()
{
    log_level = config_get_string_value(worker_config, "LOG_LEVEL");
    worker_logger = log_create("worker.log", "WORKER_LOG", 1, parse_level(log_level));
    if (worker_logger == NULL)
    {
        perror("No se pudo crear el log");
        exit(EXIT_FAILURE);
    };
};

void leer_config()
{
    ip_master = config_get_string_value(worker_config, "IP_MASTER");
    puerto_master = config_get_string_value(worker_config, "PUERTO_MASTER");

    ip_storage = config_get_string_value(worker_config, "IP_STORAGE");
    puerto_storage = config_get_string_value(worker_config, "PUERTO_STORAGE");

    storage_size = config_get_int_value(worker_config, "TAM_MEMORIA");
    storage_delay = config_get_int_value(worker_config, "RETARDO_MEMORIA");
    replacement_algorithm = config_get_string_value(worker_config, "ALGORITMO_REEMPLAZO");
    scripts_path = config_get_string_value(worker_config, "PATH_SCRIPTS");
    log_level = config_get_string_value(worker_config, "LOG_LEVEL");
};

void logear_config()
{
    log_info(worker_logger, "IP_MASTER: %s", ip_master);
    log_info(worker_logger, "PUERTO_MASTER: %s", puerto_master);

    log_info(worker_logger, "IP_STORAGE: %s", ip_storage);
    log_info(worker_logger, "PUERTO_STORAGE: %s", puerto_storage);
    log_info(worker_logger, "TAM_MEMORIA: %d", storage_size);
    log_info(worker_logger, "RETARDO_MEMORIA: %d", storage_delay);
    log_info(worker_logger, "ALGORITMO_REEMPLAZO: %s", replacement_algorithm);
    log_info(worker_logger, "PATH_SCRIPTS: %s", scripts_path);
    log_info(worker_logger, "LOG_LEVEL: %s", log_level);
};

// ✅ Función global para obtener query_id (usada también en reemplazo.c)
int obtener_query_id(void) {
    pthread_mutex_lock(&contexto_global->mutex);
    int query_id = contexto_global->tarea_actual ? contexto_global->tarea_actual->Id : -1;
    pthread_mutex_unlock(&contexto_global->mutex);
    return query_id;
}

// Función auxiliar para separar file y tag
static void separar_file_tag(const char* file_tag, char** file, char** tag) {
    char** parts = string_split(file_tag, ":");
    if (parts && parts[0] && parts[1]) {
        *file = strdup(parts[0]);
        *tag = strdup(parts[1]);
    } else {
        *file = strdup(file_tag);
        *tag = strdup("");
    }
    if (parts) string_array_destroy(parts);
}

int main(int argc, char *argv[])
{
    int handshake = 1;
    int cod_op_bloque = TAM_BLOQUE;

    signal(SIGPIPE, SIG_IGN);

    iniciar_config_storage(argv[1]);
    leer_config();
    iniciar_logger_storage();
    inicializar_tablas_paginas();
    logear_config();

    int conexion_storage = crear_conexion(ip_storage, puerto_storage);

    if (conexion_storage != -1)
    {
        log_debug(worker_logger, "Conexion al Storage exitosa. IP: %s, Puerto: %s",
                 ip_storage, puerto_storage);
    }
    else
    {
        log_error(worker_logger, "Error de conexion al Storage.");
        goto cleanup;
    }

    send(conexion_storage, &cod_op_bloque, sizeof(int), 0);

    int block_size;
    recv(conexion_storage, &block_size, sizeof(int), MSG_WAITALL);

    memoria_worker = inicializar_memoria(storage_size, block_size);
    inicializar_reemplazo();
    
    log_debug(worker_logger, "El tamaño de bloque recibido es: %d", block_size);
    log_debug(worker_logger, "Memoria inicializada: %d bytes, %d marcos", 
             storage_size, memoria_worker->cantidad_marcos);

    int conexion_master = crear_conexion(ip_master, puerto_master);

    if (conexion_master != -1)
    {
        log_debug(worker_logger, "Conexion al Master exitosa. IP: %s, Puerto: %s",
                 ip_master, puerto_master);
    }
    else
    {
        log_error(worker_logger, "Error de conexion al Master.");
        goto cleanup;
    }

    // Inicializar contexto global
    inicializar_contexto(conexion_master, conexion_storage);

    send(conexion_master, &handshake, sizeof(int), 0);

    log_debug(worker_logger, "Worker iniciado y esperando tareas...");

    // ✅ Loop principal: solo recibir TAREAS
    while (true)
    {
        int cod_op = recibir_operacion(conexion_master);

        if (cod_op == -1)
        {
            log_info(worker_logger, "Conexión con Master cerrada. Apagando Worker...");
            conexion_master = -1; // Marcar como inválida
            break;
        }

        switch (cod_op)
        {
        case TAREA:
        {
            log_debug(worker_logger, "=== NUEVA TAREA RECIBIDA ===");
            
            // ✅ Usar recibir_tarea_sin_codigo porque ya leímos el código TAREA arriba
            t_tarea *tarea = recibir_tarea_sin_codigo(conexion_master);

            if (tarea == NULL)
            {
                log_error(worker_logger, "Error al recibir tarea");
                break;
            }

            // ✅ Log obligatorio: Recepción de Query
            log_info(worker_logger, "## Query %d: Se recibe la Query. El path de operaciones es: %s/%s",
                     tarea->Id, scripts_path, tarea->file_path);

            // ✅ Guardar el ID antes de que el hilo ejecutor libere la tarea
            int tarea_id = tarea->Id;

            // ✅ Inicializar el contexto ANTES de crear los hilos
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->tarea_actual = tarea;
            contexto_global->ejecutando = true;
            contexto_global->desalojo_pendiente = false;
            contexto_global->end_success = false;
            contexto_global->end_error = false;
            
            if (tarea->PC > 0)
            {
                contexto_global->program_counter = tarea->PC;
                log_debug(worker_logger, "✅ Contexto: ejecutando = TRUE, reanudando tarea ID %d desde PC: %d", tarea->Id, tarea->PC);
            }
            else
            {
                contexto_global->program_counter = 0;
                log_debug(worker_logger, "✅ Contexto: ejecutando = TRUE para tarea ID %d", tarea->Id);
            }
            pthread_mutex_unlock(&contexto_global->mutex);

            // ✅ Crear hilo de escucha para desalojos DESPUÉS de setear ejecutando=true
            pthread_t thread_escucha;
            pthread_create(&thread_escucha, NULL, hilo_escucha_master, NULL);
            // ✅ NO hacer detach - vamos a hacer join después

            // Crear hilo ejecutor para esta tarea
            pthread_t thread_ejecutor;
            
            // ✅ Guardar el thread_id en el contexto para poder cancelarlo si es necesario
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->thread_ejecutor = thread_ejecutor;
            pthread_mutex_unlock(&contexto_global->mutex);
            
            pthread_create(&thread_ejecutor, NULL, hilo_ejecutor, tarea);
            
            // ✅ Actualizar el thread_id real después de crear el hilo
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->thread_ejecutor = thread_ejecutor;
            pthread_mutex_unlock(&contexto_global->mutex);

            // Esperar a que termine (ya sea por completarse o por desalojo)
            pthread_join(thread_ejecutor, NULL);

            log_debug(worker_logger, "Hilo ejecutor terminado para tarea ID: %d", tarea_id);

            // ✅ Detener el hilo de escucha de forma segura
            // Primero asegurar que ejecutando=false para que el hilo salga del loop
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->ejecutando = false;
            bool master_caido = contexto_global->master_desconectado;
            pthread_mutex_unlock(&contexto_global->mutex);
            
            // Ahora esperar a que el hilo de escucha termine naturalmente (timeout de 1s en select)
            pthread_join(thread_escucha, NULL);
            log_debug(worker_logger, "Hilo de escucha terminado para tarea ID: %d", tarea_id);

            // ✅ Si Master se desconectó durante la ejecución, terminar el Worker
            if (master_caido) {
                conexion_master = -1;  // Marcar como inválida
                goto cleanup;
            }
            
            // ✅ Si Storage se desconectó durante la ejecución, terminar el Worker
            pthread_mutex_lock(&contexto_global->mutex);
            bool storage_caido = contexto_global->storage_desconectado;
            pthread_mutex_unlock(&contexto_global->mutex);
            
            if (storage_caido) {
                log_debug(worker_logger, "Storage caído detectado, yendo a cleanup...");
                conexion_storage = -1;  // Marcar como inválida
                goto cleanup;
            }

            // ✅ NO liberar la tarea aquí - ya la liberó el hilo_ejecutor con liberar_tarea(tarea)
            // Evita el "double free or corruption" que ocurría al finalizar la segunda query
            
            break;
        }

        case DESALOJO:
        log_debug(worker_logger, "Se intentó desalojar un worker que no estaba en ejecución.");
        break;

        default:
            log_warning(worker_logger, "Código de operación desconocido: %d", cod_op);
            break;
        }
    }

cleanup:
    log_info(worker_logger, "Finalizando Worker...");
    
    destruir_reemplazo();
    destruir_tablas_paginas();

    if (memoria_worker)
    {
        destruir_memoria(memoria_worker);
        memoria_worker = NULL;
    }
    
    destruir_contexto();
    
    // Solo liberar conexiones válidas
    if (conexion_master >= 0) {
        liberar_conexion(conexion_master);
    }
    if (conexion_storage >= 0) {
        liberar_conexion(conexion_storage);
    }
    
    log_destroy(worker_logger);
    config_destroy(worker_config);

    return 0;
}

//aux para flush
int flush_file_tag(char* file_tag, int conexion_storage, t_log* logger) {
    // ✅ Usar file_tag completo directamente
    t_list* tabla = obtener_tabla(file_tag);
    
    if (!tabla) {
                log_debug(logger, "[DEBUG] flush_file_tag: No hay tabla para %s", file_tag);
        return 0; // No hay nada que hacer
    }

    log_debug(logger, "[DEBUG] flush_file_tag: Procesando %d páginas de %s", 
              list_size(tabla), file_tag);
    
    // ✅ Recorrer todas las páginas del archivo
    for (int i = 0; i < list_size(tabla); i++) {
        entrada_pagina_t* pagina = list_get(tabla, i);
        
        if (pagina->presente && pagina->modificado) {
            int flush_result = flush_pagina_a_storage(pagina, conexion_storage);
            if (flush_result == -2) {
                return -2;  // Desalojo
            }
            if (flush_result != 0) {
                log_error(logger, "Error al hacer flush - archivo COMMITED");
                // log_error(logger, "Error al hacer flush de página %d del archivo %s", 
                //          pagina->numero_pagina, file_tag);
                return -1;
            }
        }
    }
    
    log_debug(logger, "[DEBUG] flush_file_tag: Completado exitosamente");
    return 0;
}

//instruction handlers

int handle_create(char **tokens, int conexion_storage, t_log *worker_logger) {
    if (!tokens[1]) {
        log_error(worker_logger, "CREATE: Falta parámetro <NOMBRE_FILE>:<TAG>");
        return -1;
    }

    char *full_tag = tokens[1];
    int query_id = obtener_query_id();

        log_debug(worker_logger, "[DEBUG] CREATE: Enviando paquete a Storage para %s", full_tag);

    t_paquete *paquete = crear_paquete();
    paquete->codigo_operacion = CREATE; 
    agregar_a_paquete(paquete, &query_id, sizeof(int));  // ✅ Enviar query_id primero
    agregar_a_paquete(paquete, full_tag, strlen(full_tag) + 1);
    log_debug(worker_logger, "[DEBUG] CREATE: Paquete armado, enviando... (socket=%d)", 
              conexion_storage);
    enviar_paquete(paquete, conexion_storage);
    eliminar_paquete(paquete);
    
        log_debug(worker_logger, "[DEBUG] CREATE: Paquete enviado, esperando respuesta...");

    int respuesta;
    if (recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        log_debug(worker_logger, "[DEBUG] CREATE: recv retornó %d bytes (errno=%d: %s)", 
              recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL), errno, strerror(errno));
        // ✅ Verificar si fue por desalojo
        if (!debe_continuar_ejecutando()) {
            log_debug(worker_logger, "CREATE: Desalojo detectado");
            return -2;
        }
        // ✅ Storage se desconectó
        marcar_storage_desconectado();
        return -3;
    }

    if (respuesta != 0) {
        log_error(worker_logger, "Error al crear %s - FILE ya existente", full_tag);
        // log_error(worker_logger, "CREATE: Error en Storage para %s (respuesta: %d)", full_tag, respuesta);
        return -1;
    }

    log_info(worker_logger, "## Query %d: - Instrucción realizada: CREATE", query_id);

    return 0;
}

int handle_truncate(char **tokens, int conexion_storage, t_log *worker_logger) {
    if (!tokens[1] || !tokens[2]) {
        log_error(worker_logger, "TRUNCATE: Falta parámetro <NOMBRE_FILE>:<TAG> <TAMAÑO>");
        return -1;
    }

    char **parts = string_split(tokens[1], ":");
    if (!parts || !parts[0] || !parts[1]) {
        log_error(worker_logger, "TRUNCATE: Formato inválido (esperado File:Tag)");
        if (parts) string_array_destroy(parts);
        return -1;
    }

    char *file_tag = tokens[1];
    char *size_str = tokens[2];
    int size = atoi(size_str);
    int query_id = obtener_query_id();

    t_paquete *paquete = crear_paquete();
    paquete->codigo_operacion = TRUNCATE;
    agregar_a_paquete(paquete, &query_id, sizeof(int));  // ✅ Enviar query_id primero
    agregar_a_paquete(paquete, file_tag, strlen(file_tag) + 1);
    agregar_a_paquete(paquete, &size, sizeof(int));
    enviar_paquete(paquete, conexion_storage);
    eliminar_paquete(paquete);

    int respuesta;
    if (recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        // ✅ Verificar si fue por desalojo
        if (!debe_continuar_ejecutando()) {
            log_debug(worker_logger, "TRUNCATE: Desalojo detectado");
            string_array_destroy(parts);
            return -2;
        }
        // ✅ Storage se desconectó
        marcar_storage_desconectado();
        string_array_destroy(parts);
        return -3;
    }

    if (respuesta != 0) {
        log_error(worker_logger, "TRUNCATE: Error en Storage para %s (respuesta: %d)", file_tag, respuesta);
        string_array_destroy(parts);
        return -1;
    }

    log_info(worker_logger, "## Query %d: - Instrucción realizada: TRUNCATE", query_id);

    string_array_destroy(parts);
    return 0;
}

int handle_write(char **tokens, int conexion_storage, t_log *worker_logger) {
    if (!tokens[1] || !tokens[2] || !tokens[3]) {
        log_error(worker_logger, "WRITE: Faltan parámetros <FILE:TAG> <DIR_BASE> <CONTENIDO>");
        return -1;
    }
    
    char* file_tag = tokens[1];
    int dir_base = atoi(tokens[2]);
    char* contenido = tokens[3];
    int tamanio_contenido = strlen(contenido);
    
    // Obtener query_id al inicio
    int query_id = obtener_query_id();
    
    // ✅ Validar parámetros ANTES de procesarlos
    if (dir_base < 0) {
        log_error(worker_logger, "WRITE: dir_base=%d es negativo", dir_base);
        return -1;
    }
    
    if (tamanio_contenido < 0) {
        log_error(worker_logger, "WRITE: tamanio_contenido=%d es negativo", tamanio_contenido);
        return -1;
    }
    
    if (tamanio_contenido == 0) {
        log_warning(worker_logger, "WRITE: contenido vacío, nada que escribir");
        return 0;
    }
    
    // ✅ Extraer nombre de archivo y tag
    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1]) {
        log_error(worker_logger, "WRITE: Formato inválido en FILE:TAG");
        if (parts) string_array_destroy(parts);
        return -1;
    }
    
    char* file_name = parts[0];
    char* tag_name = parts[1];
    
    // ✅ Crear tabla de páginas si no existe (usar file_tag completo)
    if (!obtener_tabla(file_tag)) {
        crear_tabla_para_archivo(file_tag);
    }
    
    // ✅ Calcular páginas necesarias
    int tamanio_pagina = memoria_worker->tamanio_pagina;
    if (tamanio_pagina <= 0) {
        log_error(worker_logger, "WRITE: tamanio_pagina=%d inválido", tamanio_pagina);
        string_array_destroy(parts);
        return -1;
    }
    
    int pagina_inicio = dir_base / tamanio_pagina;
    int offset_inicio = dir_base % tamanio_pagina;
    int bytes_escritos = 0;
    
    while (bytes_escritos < tamanio_contenido) {
        int numero_pagina = pagina_inicio + (bytes_escritos + offset_inicio) / tamanio_pagina;
        int offset_pagina = (offset_inicio + bytes_escritos) % tamanio_pagina;
        int bytes_a_escribir = tamanio_pagina - offset_pagina;
        
        // ✅ Validar que bytes_a_escribir sea válido
        if (bytes_a_escribir <= 0) {
            log_error(worker_logger, "WRITE: bytes_a_escribir=%d inválido (offset_pagina=%d, tamanio_pagina=%d)", 
                      bytes_a_escribir, offset_pagina, tamanio_pagina);
            string_array_destroy(parts);
            return -1;
        }
        
        if (bytes_a_escribir > (tamanio_contenido - bytes_escritos)) {
            bytes_a_escribir = tamanio_contenido - bytes_escritos;
        }
        
        // ✅ Validación final
        if (bytes_a_escribir <= 0 || bytes_a_escribir > tamanio_contenido) {
            log_error(worker_logger, "WRITE: bytes_a_escribir=%d fuera de rango (tamanio_contenido=%d)", 
                      bytes_a_escribir, tamanio_contenido);
            string_array_destroy(parts);
            return -1;
        }
        
        // ✅ Buscar página en memoria (usar file_tag completo)
        entrada_pagina_t* pagina = buscar_pagina_en_memoria(file_tag, numero_pagina);
        
        if (!pagina) {
            // ✅ Página no presente: cargar desde Storage o crear vacía
            // ✅ Log obligatorio: Bloque faltante en Memoria (Memory Miss)
            log_info(worker_logger, "Query %d: - Memoria Miss - File: %s - Tag: %s - Pagina: %d",
                     obtener_query_id(), file_name, tag_name, numero_pagina);
            
            // 1. Obtener marco libre o desalojar
            int marco = obtener_marco_libre(memoria_worker);
            
            if (marco == -1) {
                // ✅ Memoria llena: seleccionar víctima
                pthread_mutex_lock(&mutex_tablas_paginas); 
                entrada_pagina_t* victima = seleccionar_victima(replacement_algorithm);
                pthread_mutex_unlock(&mutex_tablas_paginas); 
                
                if (victima) {

                    // Separar file y tag de la víctima para el log
                    char *victima_file, *victima_tag;
                    separar_file_tag(victima->nombre_archivo, &victima_file, &victima_tag);
                    
                    // ✅ Log obligatorio: Reemplazo Algoritmo
                    log_info(worker_logger, "## Query %d: Se reemplaza la página %s:%s/%d por la %s:%s/%d",
                             query_id, victima_file, victima_tag, victima->numero_pagina,
                             file_name, tag_name, numero_pagina);
                    
                    // ✅ Log obligatorio: Liberación de Marco
                    log_info(worker_logger, "Query %d: Se libera el Marco: %d perteneciente al - File: %s - Tag: %s",
                             query_id, victima->marco, victima_file, victima_tag);
                    
                    free(victima_file);
                    free(victima_tag);

                    // ✅ Flush si está modificada
                    if (flush_pagina_a_storage(victima, conexion_storage) != 0) {
                        log_error(worker_logger, "WRITE: Error al hacer flush de página víctima");
                        string_array_destroy(parts);
                        return -1;
                    }
                    
                    marco = victima->marco;
                    
                    // ✅ Marcar la víctima como no presente y remover de la lista de reemplazo
                    victima->presente = 0;
                    list_remove_element(paginas_en_memoria, victima);
                    
                    // ✅ NO liberamos el marco en el bitmap porque lo vamos a usar inmediatamente
                } else {
                    // ✅ No hay víctima disponible - esto no debería pasar si hay páginas en memoria
                    log_error(worker_logger, "WRITE: No se pudo obtener marco ni seleccionar víctima");
                    string_array_destroy(parts);
                    return -1;
                }
            }

            // ✅ Log obligatorio: Asignar Marco
            log_info(worker_logger, "Query %d: Se asigna el Marco: %d a la Página: %d perteneciente al - File: %s - Tag: %s",
                     query_id, marco, numero_pagina, file_name, tag_name);
            
            // 2. Inicializar marco con ceros
            void* direccion_marco = memoria_worker->espacio_usuario + (marco * tamanio_pagina);
            memset(direccion_marco, 0, tamanio_pagina);
            
            // 3. Determinar si necesitamos leer el contenido anterior del Storage
            // Solo necesitamos leer si:
            //   - El WRITE no empieza al inicio de la página (offset_pagina != 0), O
            //   - El WRITE no cubre toda la página (bytes_a_escribir < tamanio_pagina)
            // Esto preserva el contenido anterior que no será sobrescrito
            bool necesita_leer = (offset_pagina != 0) || (bytes_a_escribir < tamanio_pagina);
            
            if (necesita_leer) {
                log_debug(worker_logger, "WRITE: Cargando página %d de %s desde Storage (offset=%d, bytes_a_escribir=%d)",
                         numero_pagina, file_tag, offset_pagina, bytes_a_escribir);
                
                // Solicitar página al Storage
                int cod_op = READ;
                send(conexion_storage, &cod_op, sizeof(int), 0);
                
                // ✅ Enviar query_id primero
                send(conexion_storage, &query_id, sizeof(int), 0);
                
                int len_file = strlen(file_tag) + 1;
                send(conexion_storage, &len_file, sizeof(int), 0);
                send(conexion_storage, file_tag, len_file, 0);
                send(conexion_storage, &numero_pagina, sizeof(int), 0);
                
                // Recibir código de resultado primero
                int resultado;
                int recv_bytes = recv(conexion_storage, &resultado, sizeof(int), MSG_WAITALL);
                
                // ✅ Verificar si fue por desalojo o Storage caído
                if (recv_bytes <= 0) {
                    if (!debe_continuar_ejecutando()) {
                        log_debug(worker_logger, "WRITE: Desalojo detectado durante lectura de página");
                        string_array_destroy(parts);
                        return -2;
                    }
                    marcar_storage_desconectado();
                    string_array_destroy(parts);
                    return -3;
                }
                
                if (resultado != 0) {
                    log_error(worker_logger, "WRITE: Error del Storage al leer página %d", numero_pagina);
                }
                
                // Recibir contenido
                recv_bytes = recv(conexion_storage, direccion_marco, tamanio_pagina, MSG_WAITALL);
                
                // ✅ Verificar si fue por desalojo o Storage caído
                if (recv_bytes <= 0) {
                    if (!debe_continuar_ejecutando()) {
                        log_debug(worker_logger, "WRITE: Desalojo detectado durante recv contenido");
                        string_array_destroy(parts);
                        return -2;
                    }
                    marcar_storage_desconectado();
                    string_array_destroy(parts);
                    return -3;
                }
                
                log_debug(worker_logger, "WRITE: Página %d cargada desde Storage", numero_pagina);
            } else {
                log_debug(worker_logger, "WRITE: Página %d de %s inicializada en ceros (sin READ del Storage)",
                         numero_pagina, file_tag);
            }
            
            // 4. Reutilizar entrada existente o crear nueva
            pagina = buscar_pagina_en_tabla(file_tag, numero_pagina);
            if (pagina) {
                // Reutilizar entrada existente (estaba con presente=0)
                pagina->marco = marco;
                pagina->presente = 1;
                pagina->modificado = 0;
                pagina->bit_uso = 0;
                pagina->ultimo_acceso = time(NULL);
            } else {
                // Crear nueva entrada solo si no existe
                pagina = crear_entrada_pagina(numero_pagina, marco, file_tag);
                t_list* tabla = obtener_tabla(file_tag);
                list_add(tabla, pagina);
            }
            pthread_mutex_lock(&mutex_paginas_en_memoria);
            list_add(paginas_en_memoria, pagina);
            pthread_mutex_unlock(&mutex_paginas_en_memoria);

            // ✅ Log obligatorio: Bloque ingresado en Memoria
            log_info(worker_logger, "Query %d: - Memoria Add - File: %s - Tag: %s - Pagina: %d - Marco: %d",
                     query_id, file_name, tag_name, numero_pagina, marco);
        }
        
        // ✅ Escribir en memoria
        int direccion_fisica = (pagina->marco * tamanio_pagina) + offset_pagina;
        void* direccion = memoria_worker->espacio_usuario + direccion_fisica;
        memcpy(direccion, contenido + bytes_escritos, bytes_a_escribir);

        // ✅ Log obligatorio: Escritura Memoria
        char valor_escrito[64];
        snprintf(valor_escrito, sizeof(valor_escrito), "%.*s", 
                 bytes_a_escribir > 20 ? 20 : bytes_a_escribir, contenido + bytes_escritos);
        log_info(worker_logger, "Query %d: Acción: ESCRIBIR - Dirección Física: %d - Valor: %s",
                 query_id, direccion_fisica, valor_escrito);
        
        // ✅ Marcar página como modificada y accedida
        marcar_modificacion_pagina(pagina);
        marcar_acceso_pagina(pagina);
        
        bytes_escritos += bytes_a_escribir;
    }
    
    string_array_destroy(parts);
    
    log_info(worker_logger, "## Query %d: - Instrucción realizada: WRITE %s %d %d bytes", 
             query_id, file_tag, dir_base, tamanio_contenido);
    
    return 0;
}

/*int handle_read(char **tokens, int conexion_storage, t_log *worker_logger) {
    if (!tokens[1] || !tokens[2] || !tokens[3]) {
        log_error(worker_logger, "READ: Faltan parámetros <FILE:TAG> <DIR_BASE> <TAMAÑO>");
        return -1;
    }
    
    char* file_tag = tokens[1];
    int dir_base = atoi(tokens[2]);
    int tamanio_lectura = atoi(tokens[3]);
    
    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1]) {
        log_error(worker_logger, "READ: Formato inválido en FILE:TAG");
        if (parts) string_array_destroy(parts);
        return -1;
    }
    
    // ✅ Buffer para acumular lo leído
    char* buffer_lectura = malloc(tamanio_lectura + 1);
    memset(buffer_lectura, 0, tamanio_lectura + 1);
    
    int tamanio_pagina = memoria_worker->tamanio_pagina;
    int pagina_inicio = dir_base / tamanio_pagina;
    int offset_inicio = dir_base % tamanio_pagina;
    int bytes_leidos = 0;
    
    while (bytes_leidos < tamanio_lectura) {
        int numero_pagina = pagina_inicio + (bytes_leidos + offset_inicio) / tamanio_pagina;
        int offset_pagina = (offset_inicio + bytes_leidos) % tamanio_pagina;
        int bytes_a_leer = tamanio_pagina - offset_pagina;
        
        if (bytes_a_leer > (tamanio_lectura - bytes_leidos)) {
            bytes_a_leer = tamanio_lectura - bytes_leidos;
        }
        
        // ✅ Buscar página en memoria (usar file_tag completo)
        entrada_pagina_t* pagina = buscar_pagina_en_memoria(file_tag, numero_pagina);
        
        if (!pagina) {
            // ✅ Cargar página desde Storage (similar a WRITE)
            int marco = obtener_marco_libre(memoria_worker);

        if (marco == -1) {
            entrada_pagina_t* victima = seleccionar_victima(replacement_algorithm);

            if (!victima) {
                log_error(worker_logger, "READ: no hay marco libre ni víctima");
                free(buffer_lectura);
                string_array_destroy(parts);
                return -1;
            }

            // Solo flushea si la víctima está modificada
            if (flush_pagina_a_storage(victima, conexion_storage) != 0) {
                log_error(worker_logger, "READ: Error flush víctima");
                free(buffer_lectura);
                string_array_destroy(parts);
                return -1;
            }

            marco = victima->marco;
            victima->presente = 0;
            list_remove_element(paginas_en_memoria, victima);
        }
            
            // ✅ Validar que obtuvimos un marco válido
            if (marco < 0 || marco >= memoria_worker->cantidad_marcos) {
                log_error(worker_logger, "READ: Marco inválido: %d", marco);
                free(buffer_lectura);
                string_array_destroy(parts);
                return -1;
            }
            
            // Solicitar al Storage
            log_debug(worker_logger, "READ: Solicitando página %d de %s al Storage", numero_pagina, file_tag);
            
            int cod_op = READ;
            send(conexion_storage, &cod_op, sizeof(int), 0);
            
            // ✅ Enviar query_id primero
            int query_id = obtener_query_id();
            send(conexion_storage, &query_id, sizeof(int), 0);
            
            int len_file = strlen(file_tag) + 1;
            send(conexion_storage, &len_file, sizeof(int), 0);
            send(conexion_storage, file_tag, len_file, 0);
            send(conexion_storage, &numero_pagina, sizeof(int), 0);
            
            // Recibir código de resultado primero
            int resultado;
            int recv_bytes = recv(conexion_storage, &resultado, sizeof(int), MSG_WAITALL);
            
            // ✅ Verificar si recv falló (posiblemente por desalojo o Storage caído)
            if (recv_bytes <= 0) {
                if (!debe_continuar_ejecutando()) {
                    log_debug(worker_logger, "READ: Desalojo detectado (recv=%d)", recv_bytes);
                    free(buffer_lectura);
                    string_array_destroy(parts);
                    return -2;
                }
                marcar_storage_desconectado();
                free(buffer_lectura);
                string_array_destroy(parts);
                return -3;
            }
            
            if (resultado != 0) {
                log_error(worker_logger, "READ: Error del Storage - lectura fuera del límite - resultado: %d", resultado);
                free(buffer_lectura);
                string_array_destroy(parts);
                return -1;
            }
            
            void* direccion_marco = memoria_worker->espacio_usuario + (marco * tamanio_pagina);
            recv_bytes = recv(conexion_storage, direccion_marco, tamanio_pagina, MSG_WAITALL);
            
            // ✅ Verificar si recv falló (posiblemente por desalojo o Storage caído)
            if (recv_bytes <= 0) {
                if (!debe_continuar_ejecutando()) {
                    log_debug(worker_logger, "READ: Desalojo detectado después de recv datos Storage (recv=%d)", recv_bytes);
                    free(buffer_lectura);
                    string_array_destroy(parts);
                    return -2;
                }
                marcar_storage_desconectado();
                free(buffer_lectura);
                string_array_destroy(parts);
                return -3;
            }
            
            log_debug(worker_logger, "READ: Página %d recibida del Storage", numero_pagina);
            
            // ✅ Crear entrada y agregar a tabla (usar file_tag completo)
            pagina = crear_entrada_pagina(numero_pagina, marco, file_tag);
            t_list* tabla = obtener_tabla(file_tag);
            
            // ✅ FIX: Crear la tabla si no existe (para archivos que existen en Storage pero no en esta sesión)
            if (!tabla) {
                log_debug(worker_logger, "READ: Creando tabla de páginas para %s (archivo existente en Storage)", file_tag);
                crear_tabla_para_archivo(file_tag);
                tabla = obtener_tabla(file_tag);
            }
            
            list_add(tabla, pagina);
            list_add(paginas_en_memoria, pagina);
        }
        
        // ✅ Leer de memoria
        int direccion_fisica = (pagina->marco * tamanio_pagina) + offset_pagina;
        void* direccion = memoria_worker->espacio_usuario + direccion_fisica;
        memcpy(buffer_lectura + bytes_leidos, direccion, bytes_a_leer);

        // ✅ Log obligatorio: Lectura Memoria
        char valor_leido[64];
        snprintf(valor_leido, sizeof(valor_leido), "%.*s", 
                 bytes_a_leer > 20 ? 20 : bytes_a_leer, buffer_lectura + bytes_leidos);
        log_info(worker_logger, "Query %d: Acción: LEER - Dirección Física: %d - Valor: %s",
                 obtener_query_id(), direccion_fisica, valor_leido);
        
        marcar_acceso_pagina(pagina);
        
        bytes_leidos += bytes_a_leer;
    }
    
    pthread_mutex_lock(&contexto_global->mutex);
    int query_id = contexto_global->tarea_actual->Id;
    pthread_mutex_unlock(&contexto_global->mutex);
    
    // ✅ Log del contenido leído
    log_debug(worker_logger, "READ: Contenido leído (%d bytes): '%.*s'", tamanio_lectura, tamanio_lectura, buffer_lectura);
    
    log_info(worker_logger, "## Query %d: - Instrucción realizada: READ %s %d %d bytes", 
             query_id, file_tag, dir_base, tamanio_lectura);
    
    // ✅ Notificar a Master sobre la lectura (con file_tag y contenido)
    enviar_notificacion_read(file_tag, buffer_lectura, tamanio_lectura);
    
    free(buffer_lectura);
    string_array_destroy(parts);
    return 0;
}*/

int handle_read(char **tokens, int conexion_storage, t_log *worker_logger) {
    if (!tokens[1] || !tokens[2] || !tokens[3]) {
        log_error(worker_logger, "READ: Faltan parámetros <FILE:TAG> <DIR_BASE> <TAMAÑO>");
        return -1;
    }

    char* file_tag = tokens[1];
    int dir_base = atoi(tokens[2]);
    int tamanio_lectura = atoi(tokens[3]);

    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1]) {
        log_error(worker_logger, "READ: Formato inválido en FILE:TAG");
        if (parts) string_array_destroy(parts);
        return -1;
    }

    char* buffer_lectura = malloc(tamanio_lectura + 1);
    memset(buffer_lectura, 0, tamanio_lectura + 1);

    int tamanio_pagina = memoria_worker->tamanio_pagina;
    int pagina_inicio = dir_base / tamanio_pagina;
    int offset_inicio = dir_base % tamanio_pagina;
    int bytes_leidos = 0;

    while (bytes_leidos < tamanio_lectura) {

        int numero_pagina = pagina_inicio + (bytes_leidos + offset_inicio) / tamanio_pagina;
        int offset_pagina = (offset_inicio + bytes_leidos) % tamanio_pagina;
        int bytes_a_leer = tamanio_pagina - offset_pagina;

        if (bytes_a_leer > (tamanio_lectura - bytes_leidos)) {
            bytes_a_leer = tamanio_lectura - bytes_leidos;
        }

        entrada_pagina_t* pagina = buscar_pagina_en_memoria(file_tag, numero_pagina);

        if (!pagina) {
            // Log obligatorio: Memory Miss
            log_info(worker_logger, "Query %d: - Memoria Miss - File: %s - Tag: %s - Pagina: %d",
                     obtener_query_id(), parts[0], parts[1], numero_pagina);

            int marco = obtener_marco_libre(memoria_worker);
            if (marco == -1) {
                pthread_mutex_lock(&mutex_tablas_paginas);
                entrada_pagina_t* victima = seleccionar_victima(replacement_algorithm);
                pthread_mutex_unlock(&mutex_tablas_paginas);

                if (!victima) {
                    log_error(worker_logger, "READ: No hay marcos libres ni víctima para reemplazar");
                    goto error_read;
                }

                // Separar file y tag de la víctima para el log
                char *victima_file, *victima_tag;
                separar_file_tag(victima->nombre_archivo, &victima_file, &victima_tag);
                
                // Log obligatorio: Reemplazo Algoritmo
                log_info(worker_logger, "## Query %d: Se reemplaza la página %s:%s/%d por la %s:%s/%d",
                         obtener_query_id(), victima_file, victima_tag, victima->numero_pagina,
                         parts[0], parts[1], numero_pagina);
                
                // Log obligatorio: Liberación de Marco
                log_info(worker_logger, "Query %d: Se libera el Marco: %d perteneciente al - File: %s - Tag: %s",
                         obtener_query_id(), victima->marco, victima_file, victima_tag);
                
                free(victima_file);
                free(victima_tag);

                if (victima->modificado) {
                    if (flush_pagina_a_storage(victima, conexion_storage) != 0) {
                        log_error(worker_logger, "READ: Error en flush de página víctima");
                        goto error_read;
                    }
                }

                marco = victima->marco;
                victima->presente = 0;
                list_remove_element(paginas_en_memoria, victima);
            }

            // Log obligatorio: Se asigna el Marco
            log_info(worker_logger, "Query %d: Se asigna el Marco: %d a la Página: %d perteneciente al - File: %s - Tag: %s",
                     obtener_query_id(), marco, numero_pagina, parts[0], parts[1]);

            // -----------------------
            //   PEDIR BLOQUE A STORAGE
            // -----------------------

            int cod_op = READ;
            send(conexion_storage, &cod_op, sizeof(int), 0);

            int query_id = obtener_query_id();
            send(conexion_storage, &query_id, sizeof(int), 0);

            int len_file = strlen(file_tag) + 1;
            send(conexion_storage, &len_file, sizeof(int), 0);
            send(conexion_storage, file_tag, len_file, 0);
            send(conexion_storage, &numero_pagina, sizeof(int), 0);

            // -----------------------
            //   RECIBIR RESULTADO
            // -----------------------

            int resultado;
            int recv_bytes = recv(conexion_storage, &resultado, sizeof(int), MSG_WAITALL);

            log_info(worker_logger, "Resultado obtenido %d", resultado);

            if (recv_bytes <= 0) {
                log_error(worker_logger, "READ: Storage desconectado (recv resultado)");
                goto error_read;
            }

            if (resultado != 0) {
                // 🔥 IMPORTANTE: diferenciamos el error
                if (resultado == -1) {
                    log_error(worker_logger,
                             "READ: Storage informó 'fuera de límite' (bloque inexistente)");
                } else {
                    log_error(worker_logger,
                             "READ: Storage devolvió error código %d", resultado);
                }
                goto error_read;
            }

            void* direccion_marco = memoria_worker->espacio_usuario + (marco * tamanio_pagina);
            recv_bytes = recv(conexion_storage, direccion_marco, tamanio_pagina, MSG_WAITALL);

            if (recv_bytes <= 0) {
                log_error(worker_logger, "READ: Error recibiendo contenido desde Storage");
                goto error_read;
            }

            // Reutilizar entrada existente o crear nueva
            pagina = buscar_pagina_en_tabla(file_tag, numero_pagina);
            if (pagina) {
                // Reutilizar entrada existente (estaba con presente=0)
                pagina->marco = marco;
                pagina->presente = 1;
                pagina->modificado = 0;
                pagina->bit_uso = 0;
                pagina->ultimo_acceso = time(NULL);
            } else {
                // Crear nueva entrada solo si no existe
                pagina = crear_entrada_pagina(numero_pagina, marco, file_tag);
                t_list* tabla = obtener_tabla(file_tag);
                if (!tabla) {
                    crear_tabla_para_archivo(file_tag);
                    tabla = obtener_tabla(file_tag);
                }
                list_add(tabla, pagina);
            }

            pthread_mutex_lock(&mutex_paginas_en_memoria);
            list_add(paginas_en_memoria, pagina);
            pthread_mutex_unlock(&mutex_paginas_en_memoria);
        }

        // -----------------------
        //   LEER DE MEMORIA
        // -----------------------

        int direccion_fisica = (pagina->marco * tamanio_pagina) + offset_pagina;
        void* direccion = memoria_worker->espacio_usuario + direccion_fisica;

        memcpy(buffer_lectura + bytes_leidos, direccion, bytes_a_leer);

        // Log mínimo requerido
        char valor_leido[32];
        snprintf(valor_leido, sizeof(valor_leido), "%.*s", bytes_a_leer > 20 ? 20 : bytes_a_leer,
                 buffer_lectura + bytes_leidos);

        log_info(worker_logger,
                 "Query %d: Acción: LEER - Dirección Física: %d - Valor: %s",
                 obtener_query_id(), direccion_fisica, valor_leido);

        marcar_acceso_pagina(pagina);
        bytes_leidos += bytes_a_leer;
    }

    // -----------------------
    //  OK → ENVIAR A QUERY CONTROL
    // -----------------------

    pthread_mutex_lock(&contexto_global->mutex);
    int query_id_final = contexto_global->tarea_actual->Id;
    pthread_mutex_unlock(&contexto_global->mutex);

    log_debug(worker_logger,
              "READ: Contenido leído (%d bytes): '%.*s'",
              tamanio_lectura, tamanio_lectura, buffer_lectura);

    log_info(worker_logger,
             "## Query %d: - Instrucción realizada: READ %s %d %d bytes",
             query_id_final, file_tag, dir_base, tamanio_lectura);

    enviar_notificacion_read(file_tag, buffer_lectura, tamanio_lectura);

    free(buffer_lectura);
    string_array_destroy(parts);
    return 0;

    // -----------------------
    //  ERROR
    // -----------------------
error_read:
    if (buffer_lectura) free(buffer_lectura);
    if (parts) string_array_destroy(parts);
    return -1;
}


int handle_tag(char **tokens, int conexion_storage, t_log *worker_logger) {
    if (!tokens[1] || !tokens[2]) {
        log_error(worker_logger, "TAG: Faltan parámetros <ORIGEN> <DESTINO>");
        return -1;
    }

    char **origen_parts = string_split(tokens[1], ":");
    char **destino_parts = string_split(tokens[2], ":");

    if (!origen_parts || !origen_parts[0] || !origen_parts[1] ||
        !destino_parts || !destino_parts[0] || !destino_parts[1]) {
        log_error(worker_logger, "TAG: Formato inválido. Esperado <File:Tag> <File:Tag>");
        if (origen_parts) string_array_destroy(origen_parts);
        if (destino_parts) string_array_destroy(destino_parts);
        return -1;
    }

    int query_id = obtener_query_id();
    
    t_paquete *paquete = crear_paquete();
    paquete->codigo_operacion = TAG;
    agregar_a_paquete(paquete, &query_id, sizeof(int));  // ✅ Enviar query_id primero
    agregar_a_paquete(paquete, tokens[1], strlen(tokens[1]) + 1); // origen
    agregar_a_paquete(paquete, tokens[2], strlen(tokens[2]) + 1); // destino
    enviar_paquete(paquete, conexion_storage);
    eliminar_paquete(paquete);

    int respuesta;
    if (recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        // ✅ Verificar si fue por desalojo
        if (!debe_continuar_ejecutando()) {
            log_debug(worker_logger, "TAG: Desalojo detectado");
            string_array_destroy(origen_parts);
            string_array_destroy(destino_parts);
            return -2;
        }
        // ✅ Storage se desconectó
        marcar_storage_desconectado();
        string_array_destroy(origen_parts);
        string_array_destroy(destino_parts);
        return -3;
    }

    if (respuesta != 0) {
        log_error(worker_logger, "Error al crear %s - TAG existente", tokens[2]);
        // log_error(worker_logger, "TAG: Error en Storage (respuesta: %d)", respuesta);
        string_array_destroy(origen_parts);
        string_array_destroy(destino_parts);
        return -1;
    }

    // ✅ Después de TAG, invalidar páginas del archivo origen en memoria
    // porque ahora son dos archivos independientes en Storage
    // IMPORTANTE: Primero recolectamos las páginas a invalidar, luego las procesamos
    // para evitar modificar listas mientras se iteran
    t_list* tabla_origen = obtener_tabla(tokens[1]);
    if (tabla_origen) {
        // Fase 1: Recolectar páginas presentes a invalidar
        t_list* paginas_a_invalidar = list_create();
        for (int i = 0; i < list_size(tabla_origen); i++) {
            entrada_pagina_t* pagina = list_get(tabla_origen, i);
            if (pagina && pagina->presente) {
                list_add(paginas_a_invalidar, pagina);
            }
        }
        
        // Fase 2: Invalidar las páginas recolectadas
        for (int i = 0; i < list_size(paginas_a_invalidar); i++) {
            entrada_pagina_t* pagina = list_get(paginas_a_invalidar, i);
            
            // ✅ Log obligatorio: Liberación de Marco
            log_info(worker_logger, "Query %d: Se libera el Marco: %d perteneciente al - File: %s - Tag: %s",
                     obtener_query_id(), pagina->marco, origen_parts[0], origen_parts[1]);
            
            // Liberar el marco
            liberar_marco(memoria_worker, pagina->marco);
            pagina->presente = 0;
            pagina->marco = -1;
            
            // Buscar y remover de paginas_en_memoria manualmente (sin función anidada)
            for (int j = 0; j < list_size(paginas_en_memoria); j++) {
                if (list_get(paginas_en_memoria, j) == pagina) {
                    list_remove(paginas_en_memoria, j);
                    break;
                }
            }
        }
        
        list_destroy(paginas_a_invalidar);  // Solo destruye la lista, no los elementos
    }

    log_info(worker_logger, "## Query %d: - Instrucción realizada: TAG", query_id);

    string_array_destroy(origen_parts);
    string_array_destroy(destino_parts);
    return 0;
}

int handle_commit(char **tokens, int conexion_storage, t_log *worker_logger) {
    if (!tokens[1]) {
        log_error(worker_logger, "COMMIT: Falta parámetro <FILE:TAG>");
        return -1;
    }
    
    char* file_tag = tokens[1];
    int query_id = obtener_query_id();
    
    // ✅ FLUSH implícito antes del COMMIT
    int flush_result = flush_file_tag(file_tag, conexion_storage, worker_logger);
    if (flush_result == -2) {
        return -2;  // Desalojo
    }
    if (flush_result != 0) {
        log_error(worker_logger, "COMMIT: Error en flush implícito");
        return -1;
    }
    
    // ✅ Enviar COMMIT al Storage
    t_paquete *paquete = crear_paquete();
    paquete->codigo_operacion = COMMIT;
    agregar_a_paquete(paquete, &query_id, sizeof(int));  // ✅ Enviar query_id primero
    agregar_a_paquete(paquete, file_tag, strlen(file_tag) + 1);
    enviar_paquete(paquete, conexion_storage);
    eliminar_paquete(paquete);
    
    int respuesta;
    if (recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        // ✅ Verificar si fue por desalojo
        if (!debe_continuar_ejecutando()) {
            log_debug(worker_logger, "COMMIT: Desalojo detectado");
            return -2;
        }
        // ✅ Storage se desconectó
        marcar_storage_desconectado();
        return -3;
    }
    
    if (respuesta != 0) {
        log_error(worker_logger, "COMMIT: Error en Storage (respuesta: %d)", respuesta);
        return -1;
    }
    
    log_info(worker_logger, "## Query %d: - Instrucción realizada: COMMIT %s", 
             query_id, file_tag);
    
    return 0;
}

int handle_flush(char **tokens, int conexion_storage, t_log *worker_logger) {
    if (!tokens[1]) {
        log_error(worker_logger, "FLUSH: Falta parámetro <FILE:TAG>");
        return -1;
    }
    
    char* file_tag = tokens[1];
    
    int flush_result = flush_file_tag(file_tag, conexion_storage, worker_logger);
    if (flush_result == -2) {
        return -2;  // Desalojo
    }
    if (flush_result != 0) {
        return -1;
    }
    
    pthread_mutex_lock(&contexto_global->mutex);
    int query_id = contexto_global->tarea_actual->Id;
    pthread_mutex_unlock(&contexto_global->mutex);
    
    log_info(worker_logger, "## Query %d: - Instrucción realizada: FLUSH %s", 
             query_id, file_tag);
    
    return 0;
}

int handle_delete(char **tokens, int conexion_storage, t_log *worker_logger)
{
    if (!tokens[1]) {
        log_error(worker_logger, "DELETE: Falta parámetro <NOMBRE_FILE>:<TAG>");
        return -1;
    }

    char *full_tag = tokens[1];
    int query_id = obtener_query_id();

    t_paquete *paquete = crear_paquete();
    paquete->codigo_operacion = DELETE;
    agregar_a_paquete(paquete, &query_id, sizeof(int));  // ✅ Enviar query_id primero
    agregar_a_paquete(paquete, full_tag, strlen(full_tag) + 1);
    enviar_paquete(paquete, conexion_storage);
    eliminar_paquete(paquete);

    int respuesta;
    if (recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        // ✅ Verificar si fue por desalojo
        if (!debe_continuar_ejecutando()) {
            log_debug(worker_logger, "DELETE: Desalojo detectado");
            return -2;
        }
        // ✅ Storage se desconectó
        marcar_storage_desconectado();
        return -3;
    }

    if (respuesta != 0) {
        log_error(worker_logger, "DELETE: Error en Storage para %s (respuesta: %d)", full_tag, respuesta);
        return -1;
    }

    // Eliminar la tabla de páginas del archivo borrado
    eliminar_tabla_archivo(full_tag);

    log_info(worker_logger, "## Query %d: - Instrucción realizada: DELETE", query_id);

    return 0;
}

int handle_end(char **tokens, int conexion_storage, t_log *worker_logger)
{
    pthread_mutex_lock(&contexto_global->mutex);
    int query_id = contexto_global->tarea_actual->Id;
    pthread_mutex_unlock(&contexto_global->mutex);

    log_info(worker_logger, "## Query %d: - Instrucción realizada: END", query_id);

    // ✅ NO enviar nada al Master - END es solo una marca local
    // El resultado se enviará al finalizar la ejecución completa

    return 0;
}

static int command_from_string(const char *s)
{
    if (!s)
        return -1;
    if (strcmp(s, "CREATE") == 0)
        return CREATE;
    if (strcmp(s, "TRUNCATE") == 0)
        return TRUNCATE;
    if (strcmp(s, "WRITE") == 0)
        return WRITE;
    if (strcmp(s, "READ") == 0)
        return READ;
    if (strcmp(s, "TAG") == 0)
        return TAG;
    if (strcmp(s, "COMMIT") == 0)
        return COMMIT;
    if (strcmp(s, "FLUSH") == 0)
        return FLUSH;
    if (strcmp(s, "DELETE") == 0)
        return DELETE;
    if (strcmp(s, "END") == 0)
        return END;
    return -1;
}

void inicializar_contexto(int conexion_master, int conexion_storage)
{
    contexto_global = malloc(sizeof(t_contexto_ejecucion));
    pthread_mutex_init(&contexto_global->mutex, NULL);
    contexto_global->ejecutando = false;
    contexto_global->end_success = false;
    contexto_global->end_error = false;
    contexto_global->master_desconectado = false;
    contexto_global->storage_desconectado = false;
    contexto_global->program_counter = 0;
    contexto_global->tarea_actual = NULL;
    contexto_global->conexion_master = conexion_master;
    contexto_global->conexion_storage = conexion_storage;
    contexto_global->archivo_actual = NULL;
}

void destruir_contexto()
{
    if (contexto_global)
    {
        pthread_mutex_destroy(&contexto_global->mutex);
        
        if (contexto_global->archivo_actual)
        {
            fclose(contexto_global->archivo_actual);
            contexto_global->archivo_actual = NULL;
        }
        
        free(contexto_global);
        contexto_global = NULL;
    }
}

bool debe_continuar_ejecutando()
{
    if (!contexto_global) {
        return false;
    }
    
    int lock_result = pthread_mutex_lock(&contexto_global->mutex);
    if (lock_result != 0) {
        return false;
    }
    
    bool continuar = contexto_global->ejecutando;
    pthread_mutex_unlock(&contexto_global->mutex);
    return continuar;
}

void solicitar_desalojo()
{
    pthread_mutex_lock(&contexto_global->mutex);
    contexto_global->desalojo_pendiente = true;
    pthread_mutex_unlock(&contexto_global->mutex);
    log_debug(worker_logger, "Desalojo solicitado en PC: %d", contexto_global->program_counter);
}

// ✅ Marcar que Storage se desconectó
void marcar_storage_desconectado()
{
    pthread_mutex_lock(&contexto_global->mutex);
    contexto_global->ejecutando = false;
    contexto_global->storage_desconectado = true;
    pthread_mutex_unlock(&contexto_global->mutex);
    log_info(worker_logger, "Conexión con Storage cerrada. Apagando Worker...");
}

void enviar_respuesta_desalojo()
{
    // ✅ FLUSH de todos los archivos modificados antes de desalojar
    // Iterar manualmente sobre las claves del diccionario
    t_list* keys = dictionary_keys(tablas_paginas);
    for (int k = 0; k < list_size(keys); k++) {
        char* key = list_get(keys, k);
        t_list* tabla = dictionary_get(tablas_paginas, key);
        
        if (tabla) {
            for (int i = 0; i < list_size(tabla); i++) {
                entrada_pagina_t* pagina = list_get(tabla, i);
                
                if (pagina && pagina->presente && pagina->modificado) {
                    flush_pagina_a_storage(pagina, contexto_global->conexion_storage);
                }
            }
        }
    }
    list_destroy(keys);

    t_tarea *respuesta = malloc(sizeof(t_tarea));

    pthread_mutex_lock(&contexto_global->mutex);

    // Copiar datos de la tarea actual
    respuesta->Id = contexto_global->tarea_actual->Id;
    respuesta->prioridad = contexto_global->tarea_actual->prioridad;
    respuesta->fd_socket = contexto_global->tarea_actual->fd_socket;
    respuesta->PC = contexto_global->program_counter;
    respuesta->file_path = strdup(contexto_global->tarea_actual->file_path);

    pthread_mutex_unlock(&contexto_global->mutex);

    // Enviar código de operación
    int cod_op = RESPUESTA_DESALOJO;
    send(contexto_global->conexion_master, &cod_op, sizeof(int), 0);

    // Enviar la tarea con el PC actualizado
    enviar_tarea(contexto_global->conexion_master, respuesta);

    log_debug(worker_logger, "Respuesta de desalojo enviada. Tarea ID: %d, PC: %d",
             respuesta->Id, respuesta->PC);

    free(respuesta->file_path);
    free(respuesta);
}

// ✅ Enviar notificación de lectura a Master con file_tag y contenido
void enviar_notificacion_read(const char* file_tag, const char* contenido, int tamanio)
{
    pthread_mutex_lock(&contexto_global->mutex);
    
    if (!contexto_global->tarea_actual) {
        pthread_mutex_unlock(&contexto_global->mutex);
        return;
    }
    
    // ✅ No enviar NOTIF_READ si ya se solicitó desalojo
    if (!contexto_global->ejecutando) {
        pthread_mutex_unlock(&contexto_global->mutex);
        log_debug(worker_logger, "Notificación de lectura cancelada - desalojo en progreso");
        return;
    }
    
    int query_id = contexto_global->tarea_actual->Id;
    pthread_mutex_unlock(&contexto_global->mutex);
    
    // Enviar código de operación NOTIF_READ
    int cod_op = NOTIF_READ;
    send(contexto_global->conexion_master, &cod_op, sizeof(int), 0);
    
    // Enviar query_id
    send(contexto_global->conexion_master, &query_id, sizeof(int), 0);
    
    // Enviar file_tag (longitud + string)
    int len_file_tag = strlen(file_tag) + 1;
    send(contexto_global->conexion_master, &len_file_tag, sizeof(int), 0);
    send(contexto_global->conexion_master, file_tag, len_file_tag, 0);
    
    // Enviar contenido (longitud + datos)
    send(contexto_global->conexion_master, &tamanio, sizeof(int), 0);
    send(contexto_global->conexion_master, contenido, tamanio, 0);
    
    log_debug(worker_logger, "Notificación de lectura enviada a Master para Query %d - File: %s", query_id, file_tag);
}

void *hilo_escucha_master(void *arg)
{
    log_debug(worker_logger, "🎧 Hilo de escucha del master iniciado");
    
    while (debe_continuar_ejecutando())  // ✅ Usar la función con mutex
    {
        // ✅ Usar select() con timeout para evitar bloqueo indefinido
        fd_set readfds;
        struct timeval timeout;
        
        FD_ZERO(&readfds);
        FD_SET(contexto_global->conexion_master, &readfds);
        
        timeout.tv_sec = 0;  // ✅ Reducir timeout a 500ms para respuesta más rápida
        timeout.tv_usec = 500000;
        
        int activity = select(contexto_global->conexion_master + 1, &readfds, NULL, NULL, &timeout);
        
        if (activity < 0) {
            log_error(worker_logger, "Error en select() del hilo de escucha");
            break;
        }
        
        if (activity == 0) {
            // Timeout - no hay datos, continuar esperando
            continue;
        }
        
        // Hay datos disponibles para leer
        int cod_op = recibir_operacion(contexto_global->conexion_master);
        
        log_debug(worker_logger, "📨 Hilo escucha recibió código de operación: %d", cod_op);

        switch (cod_op)
        {
        case DESALOJO:
            log_info(worker_logger, "## Query %d: Desalojada por pedido del Master", obtener_query_id());
            solicitar_desalojo();
            
            // Esperamos a que termine naturalmente hilo ejecutor de procesar la instrucción actual, no lo cortamos
            // pthread_mutex_lock(&contexto_global->mutex);
            // pthread_t ejecutor = contexto_global->thread_ejecutor;
            // pthread_mutex_unlock(&contexto_global->mutex);
            
            // if (ejecutor != 0) {
            //     pthread_cancel(ejecutor);
            //     log_debug(worker_logger, "🔴 Hilo ejecutor cancelado");
            // }
            
            // ✅ Enviar respuesta de desalojo INMEDIATAMENTE desde el hilo de escucha
            // enviar_respuesta_desalojo();
            log_debug(worker_logger, "🔚 Hilo de escucha terminando por desalojo");
            return NULL;  // ✅ Terminar el hilo después de desalojar

        case -1:
            log_info(worker_logger, "Conexión con Master cerrada. Apagando Worker...");
            
            // ✅ Señalizar al hilo ejecutor que debe parar
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->ejecutando = false;
            contexto_global->master_desconectado = true;
            pthread_t ejecutor_master_caido = contexto_global->thread_ejecutor;
            pthread_mutex_unlock(&contexto_global->mutex);
            
            // ✅ Cancelar el hilo ejecutor
            if (ejecutor_master_caido != 0) {
                pthread_cancel(ejecutor_master_caido);
                log_debug(worker_logger, "🔴 Hilo ejecutor cancelado por caída de Master");
            }
            
            return NULL;

        default:
            log_warning(worker_logger, "Código de operación inesperado en escucha: %d", cod_op);
            break;
        }
    }
    
    log_debug(worker_logger, "🔚 Hilo de escucha del master terminado");
    return NULL;
}

void *hilo_ejecutor(void *arg)
{
    t_tarea *tarea = (t_tarea *)arg;
    
    // ✅ El contexto ya fue inicializado en el thread principal
    log_debug(worker_logger, "=== INICIO HILO EJECUTOR ===");

    char ruta[512];
    snprintf(ruta, sizeof(ruta), "%s/%s", scripts_path, tarea->file_path);
    log_debug(worker_logger, "Intentando abrir archivo: %s", ruta);

    FILE *file = fopen(ruta, "r");
    if (file == NULL)
    {
        log_error(worker_logger, "No se pudo abrir el archivo: %s (errno=%d: %s)", 
                  tarea->file_path, errno, strerror(errno));
        pthread_mutex_lock(&contexto_global->mutex);
        contexto_global->ejecutando = false;
        contexto_global->end_error = true;
        pthread_mutex_unlock(&contexto_global->mutex);

        // ✅ Enviar directamente con tarea original
        enviar_resultado_tarea(contexto_global->conexion_master, tarea, false);
        pthread_exit(NULL);
    }
    
    log_debug(worker_logger, "Archivo abierto exitosamente, file=%p", (void*)file);

    pthread_mutex_lock(&contexto_global->mutex);
    contexto_global->archivo_actual = file;
    pthread_mutex_unlock(&contexto_global->mutex);

    char linea[512];
    int linea_actual = 0;

    log_debug(worker_logger, "Antes del loop de reanudación, program_counter=%d", 
             contexto_global->program_counter);
    
    // Si es una reanudación, avanzar hasta el PC
    while (linea_actual < contexto_global->program_counter && fgets(linea, sizeof(linea), file) != NULL)
    {
        linea_actual++;
    }
    
    log_debug(worker_logger, "Comenzando ejecución desde PC=%d", linea_actual);
    
    
    if (file == NULL) {
        log_debug(worker_logger, "file es NULL antes del while!");
        goto finalizar_ejecucion;
    }
    
    // Verificar que file no está corrupto
    int fd = fileno(file);
    
    if (fd < 0) {
        log_error(worker_logger, "DEBUG: fileno retornó %d, file corrupto!", fd);
        goto finalizar_ejecucion;
    }
    
    bool continuar = debe_continuar_ejecutando();

    while (continuar) 
    {
        char* fgets_result = fgets(linea, sizeof(linea), file);
        
        log_debug(worker_logger, "DEBUG: fgets retornó %p", (void*)fgets_result);
        fflush(NULL);
        
        if (fgets_result == NULL) {
            break;
        }

        linea[strcspn(linea, "\r\n")] = '\0';

        if (strlen(linea) == 0)
        {
            linea_actual++;
            continuar = debe_continuar_ejecutando();
            continue;
        }

         // ✅ Log obligatorio: Fetch Instrucción
        log_info(worker_logger, "## Query %d: FETCH - Program Counter: %d - %s", 
                 obtener_query_id(), linea_actual, linea);

        // ✅ Incrementar PC ANTES de ejecutar la instrucción
        // Así, si se desaloja DURANTE la ejecución, al reanudar saltea esta instrucción
        pthread_mutex_lock(&contexto_global->mutex);
        contexto_global->program_counter = linea_actual + 1;  // ← Próxima instrucción
        pthread_mutex_unlock(&contexto_global->mutex);

        char **tokens = string_split(linea, " ");
        if (!tokens || !tokens[0])
        {
            log_error(worker_logger, "Error al parsear línea en PC=%d: '%s'", linea_actual, linea);
            if (tokens)
            {
                string_array_destroy(tokens);
            }

            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->ejecutando = false;
            contexto_global->end_error = true;
            pthread_mutex_unlock(&contexto_global->mutex);
            goto finalizar_ejecucion;
        }

        int cmd = command_from_string(tokens[0]);

        if (cmd == -1)
        {
            log_error(worker_logger, "Comando no reconocido: %s", tokens[0]);
            string_array_destroy(tokens);

            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->ejecutando = false;
            contexto_global->end_error = true;
            pthread_mutex_unlock(&contexto_global->mutex);
            goto finalizar_ejecucion;
        }

        int result = 0;

        switch (cmd)
        {
        case CREATE:
            result = handle_create(tokens, contexto_global->conexion_storage, worker_logger);
            break;
        case TRUNCATE:
            result = handle_truncate(tokens, contexto_global->conexion_storage, worker_logger);
            break;
        case WRITE:
            result = handle_write(tokens, contexto_global->conexion_storage, worker_logger);
            break;
        case READ:
            result = handle_read(tokens, contexto_global->conexion_storage, worker_logger);
            break;
        case TAG:
            result = handle_tag(tokens, contexto_global->conexion_storage, worker_logger);
            break;
        case COMMIT:
            result = handle_commit(tokens, contexto_global->conexion_storage, worker_logger);
            break;
        case FLUSH:
            result = handle_flush(tokens, contexto_global->conexion_storage, worker_logger);
            break;
        case DELETE:
            result = handle_delete(tokens, contexto_global->conexion_storage, worker_logger);
            break;
        case END:
            result = handle_end(tokens, contexto_global->conexion_storage, worker_logger);
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->ejecutando = false;
            contexto_global->end_success = true;
            pthread_mutex_unlock(&contexto_global->mutex);
            string_array_destroy(tokens);
            goto finalizar_ejecucion;
        }

        string_array_destroy(tokens);

        pthread_mutex_lock(&contexto_global->mutex);
        bool hay_desalojo = contexto_global->desalojo_pendiente;
        int query_id = contexto_global->tarea_actual->Id;
        int pc_actual = contexto_global->program_counter;
        pthread_mutex_unlock(&contexto_global->mutex);

        if (hay_desalojo) {
            log_debug(worker_logger, "## Query %d: Desalojada después de completar instrucción en PC=%d", query_id, pc_actual);
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->desalojo_pendiente = false;
            contexto_global->ejecutando = false;
            pthread_mutex_unlock(&contexto_global->mutex);

            enviar_respuesta_desalojo();

            goto finalizar_ejecucion;  // Salir sin marcar error
        }

        // ✅ -2 significa desalojo durante la operación, no es un error real
        if (result == -2) {
            log_debug(worker_logger, "Desalojo detectado durante instrucción en PC=%d", linea_actual);
            goto finalizar_ejecucion;  // Salir sin marcar error
        }

        // ✅ -3 significa Storage desconectado
        if (result == -3) {
            log_debug(worker_logger, "Storage desconectado durante instrucción en PC=%d", linea_actual);
            goto finalizar_ejecucion;  // Salir sin marcar error (ya lo marcó marcar_storage_desconectado)
        }

        if (result != 0)
        {
            log_error(worker_logger, "Error ejecutando instrucción en PC=%d", linea_actual);
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->ejecutando = false;
            contexto_global->end_error = true;
            pthread_mutex_unlock(&contexto_global->mutex);
            goto finalizar_ejecucion;
        }

        linea_actual++;

        continuar = debe_continuar_ejecutando();
        if (!continuar)
        {
            break;
        }

        usleep(storage_delay * 1000);
    }

finalizar_ejecucion:
    if (file)
    {
        fclose(file);
        // ✅ Marcar archivo_actual como NULL para evitar double fclose en destruir_contexto
        pthread_mutex_lock(&contexto_global->mutex);
        contexto_global->archivo_actual = NULL;
        pthread_mutex_unlock(&contexto_global->mutex);
    }
    
    // ✅ Obtener el estado final del contexto
    pthread_mutex_lock(&contexto_global->mutex);
    bool finalizado_ok = contexto_global->end_success;
    bool finalizado_error = contexto_global->end_error;
    bool master_caido = contexto_global->master_desconectado;
    bool storage_caido = contexto_global->storage_desconectado;
    bool fue_desalojado = !finalizado_ok && !finalizado_error && !contexto_global->ejecutando && !master_caido && !storage_caido;
    
    // ✅ IMPORTANTE: Marcar ejecutando = false ANTES de enviar el resultado
    // Esto hace que el hilo de escucha termine antes de que el Master envíe la siguiente tarea
    contexto_global->ejecutando = false;
    pthread_mutex_unlock(&contexto_global->mutex);
    
    // ✅ Si Master o Storage cayó, no intentar enviar nada, solo limpiar y salir
    if (master_caido || storage_caido) {
        log_debug(worker_logger, "%s desconectado, saliendo sin enviar resultado", 
                  master_caido ? "Master" : "Storage");
        pthread_mutex_lock(&contexto_global->mutex);
        contexto_global->tarea_actual = NULL;
        pthread_mutex_unlock(&contexto_global->mutex);
        liberar_tarea(tarea);
        return NULL;
    }
    
    log_debug(worker_logger, "❌ Contexto: ejecutando = FALSE (ok=%d, error=%d, desalojado=%d)",
             finalizado_ok, finalizado_error, fue_desalojado);
    
    // ✅ Esperar a que el hilo de escucha detecte el cambio y termine
    // El select tiene timeout de 500ms, así que esperamos un poco más
    log_debug(worker_logger, "⏳ Esperando que el hilo de escucha termine...");
    usleep(600000);  // 600ms para asegurar que el select con timeout de 500ms termine
    log_debug(worker_logger, "✅ Procediendo a enviar resultado...");
    
    if (finalizado_ok)
    {
        log_debug(worker_logger, "Tarea ID %d completada exitosamente", tarea->Id);
        log_debug(worker_logger, "Enviando resultado exitoso al master...");
        int resultado = enviar_resultado_tarea(contexto_global->conexion_master, tarea, true);
        if (resultado == 0)
        {
            log_debug(worker_logger, "✅ Resultado exitoso enviado correctamente");
        }
        else
        {
            // ✅ Master se desconectó mientras ejecutábamos
            log_info(worker_logger, "Conexión con Master cerrada. Apagando Worker...");
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->master_desconectado = true;
            pthread_mutex_unlock(&contexto_global->mutex);
        }
    }
    else if (finalizado_error)
    {
        log_error(worker_logger, "Tarea ID %d terminó con error", tarea->Id);
        int resultado = enviar_resultado_tarea(contexto_global->conexion_master, tarea, false);
        if (resultado != 0)
        {
            // ✅ Master se desconectó mientras ejecutábamos
            log_info(worker_logger, "Conexión con Master cerrada. Apagando Worker...");
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->master_desconectado = true;
            pthread_mutex_unlock(&contexto_global->mutex);
        }
    }
    else if (fue_desalojado)
    {
        log_debug(worker_logger, "Tarea ID %d desalojada en PC: %d (respuesta ya enviada por hilo escucha)", tarea->Id, linea_actual);
        // ✅ NO enviar respuesta aquí, ya la envió el hilo de escucha
        // enviar_respuesta_desalojo();
    }

    // ✅ Limpiar tarea_actual antes de liberar
    pthread_mutex_lock(&contexto_global->mutex);
    contexto_global->tarea_actual = NULL;
    pthread_mutex_unlock(&contexto_global->mutex);
    
    liberar_tarea(tarea);
    return NULL;
}