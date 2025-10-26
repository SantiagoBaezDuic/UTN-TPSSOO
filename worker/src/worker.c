#include "worker.h"
#include <commons/string.h>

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

void *memoria_interna = NULL;

t_config *worker_config = NULL;

t_log *worker_logger = NULL;

t_contexto_ejecucion *contexto_global = NULL;

void iniciar_config_storage()
{
    worker_config = config_create("worker.config");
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

int main(int argc, char *argv[])
{
    int handshake = 1;
    int cod_op_bloque = TAM_BLOQUE;

    iniciar_config_storage();
    leer_config();
    iniciar_logger_storage();
    inicializar_tablas_paginas();

    int conexion_storage = crear_conexion(ip_storage, puerto_storage);

    if (conexion_storage != -1)
    {
        log_info(worker_logger, "Conexion al Storage exitosa. IP: %s, Puerto: %s",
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

    memoria_interna = malloc(storage_size);
    log_info(worker_logger, "El tamaño de bloque recibido es: %d", block_size);

    int conexion_master = crear_conexion(ip_master, puerto_master);

    if (conexion_master != -1)
    {
        log_info(worker_logger, "Conexion al Master exitosa. IP: %s, Puerto: %s",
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

    log_info(worker_logger, "Worker iniciado y esperando tareas...");

    // ✅ Loop principal: solo recibir TAREAS
    while (true)
    {
        int cod_op = recibir_operacion(conexion_master);

        if (cod_op == -1)
        {
            log_info(worker_logger, "Conexión con master cerrada");
            break;
        }

        switch (cod_op)
        {
        case TAREA:
        {
            // ✅ Usar recibir_tarea_sin_codigo porque ya leímos el código TAREA arriba
            t_tarea *tarea = recibir_tarea_sin_codigo(conexion_master);

            if (tarea == NULL)
            {
                log_error(worker_logger, "Error al recibir tarea");
                break;
            }

            log_info(worker_logger, "Recibida tarea ID: %d, prioridad: %d, file: %s, PC: %d",
                     tarea->Id, tarea->prioridad, tarea->file_path, tarea->PC);

            // ✅ Inicializar el contexto ANTES de crear los hilos
            pthread_mutex_lock(&contexto_global->mutex);
            contexto_global->tarea_actual = tarea;
            contexto_global->ejecutando = true;
            contexto_global->end_success = false;
            contexto_global->end_error = false;
            
            if (tarea->PC > 0)
            {
                contexto_global->program_counter = tarea->PC;
                log_info(worker_logger, "✅ Contexto: ejecutando = TRUE, reanudando tarea ID %d desde PC: %d", tarea->Id, tarea->PC);
            }
            else
            {
                contexto_global->program_counter = 0;
                log_info(worker_logger, "✅ Contexto: ejecutando = TRUE para tarea ID %d", tarea->Id);
            }
            pthread_mutex_unlock(&contexto_global->mutex);

            // ✅ Crear hilo de escucha para desalojos DESPUÉS de setear ejecutando=true
            pthread_t thread_escucha;
            pthread_create(&thread_escucha, NULL, hilo_escucha_master, NULL);
            pthread_detach(thread_escucha);

            // Crear hilo ejecutor para esta tarea
            pthread_t thread_ejecutor;
            pthread_create(&thread_ejecutor, NULL, hilo_ejecutor, tarea);

            // Esperar a que termine (ya sea por completarse o por desalojo)
            pthread_join(thread_ejecutor, NULL);

            log_info(worker_logger, "Hilo ejecutor terminado para tarea ID: %d", tarea->Id);

            // ✅ Detener el hilo de escucha (ya no es necesario)
            pthread_cancel(thread_escucha);

            // Liberar memoria de la tarea
            if (tarea->file_path)
            {
                free(tarea->file_path);
            }
            free(tarea);
            break;
        }

        // ❌ ELIMINAR el caso DESALOJO del main
        // case DESALOJO:
        //     ...
        //     break;

        default:
            log_warning(worker_logger, "Código de operación desconocido: %d", cod_op);
            break;
        }
    }

cleanup:
    log_info(worker_logger, "Finalizando Worker...");
    destruir_contexto();

    if (memoria_interna)
    {
        free(memoria_interna);
    }

    liberar_conexion(conexion_master);
    liberar_conexion(conexion_storage);
    log_destroy(worker_logger);
    config_destroy(worker_config);

    return 0;
}

int handle_create(char **tokens, int conexion_storage, t_log *worker_logger) {
    if (!tokens[1]) {
        log_error(worker_logger, "CREATE: Falta parámetro <NOMBRE_FILE>:<TAG>");
        return -1;
    }

    char *full_tag = tokens[1];

    t_paquete *paquete = crear_paquete();
    paquete->codigo_operacion = CREATE; 
    agregar_a_paquete(paquete, full_tag, strlen(full_tag) + 1);
    enviar_paquete(paquete, conexion_storage);
    eliminar_paquete(paquete);

    int respuesta;
    if (recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(worker_logger, "CREATE: No se pudo recibir respuesta del Storage");
        return -1;
    }

    if (respuesta != 0) {
        log_error(worker_logger, "CREATE: Error en Storage para %s (respuesta: %d)", full_tag, respuesta);
        return -1;
    }

    pthread_mutex_lock(&contexto_global->mutex);
    int query_id = contexto_global->tarea_actual->Id;
    pthread_mutex_unlock(&contexto_global->mutex);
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

    t_paquete *paquete = crear_paquete();
    paquete->codigo_operacion = TRUNCATE;
    agregar_a_paquete(paquete, file_tag, strlen(file_tag) + 1);
    agregar_a_paquete(paquete, &size, sizeof(int));
    enviar_paquete(paquete, conexion_storage);
    eliminar_paquete(paquete);

    int respuesta;
    if (recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(worker_logger, "TRUNCATE: No se pudo recibir respuesta del Storage");
        string_array_destroy(parts);
        return -1;
    }

    if (respuesta != 0) {
        log_error(worker_logger, "TRUNCATE: Error en Storage para %s (respuesta: %d)", file_tag, respuesta);
        string_array_destroy(parts);
        return -1;
    }

    pthread_mutex_lock(&contexto_global->mutex);
    int query_id = contexto_global->tarea_actual->Id;
    pthread_mutex_unlock(&contexto_global->mutex);
    log_info(worker_logger, "## Query %d: - Instrucción realizada: TRUNCATE", query_id);

    string_array_destroy(parts);
    return 0;
}

int handle_write(char **tokens, int conexion_storage, t_log *worker_logger)
{
    // Implementación de la función handle_write
    log_info(worker_logger, "Ejecutando WRITE");
    return 0; // Retornar un valor adecuado
};
int handle_read(char **tokens, int conexion_storage, t_log *worker_logger)
{
    // Implementación de la función handle_read
    log_info(worker_logger, "Ejecutando READ");
    return 0; // Retornar un valor adecuado
};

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

    t_paquete *paquete = crear_paquete();
    paquete->codigo_operacion = TAG;  
    agregar_a_paquete(paquete, tokens[1], strlen(tokens[1]) + 1); // origen
    agregar_a_paquete(paquete, tokens[2], strlen(tokens[2]) + 1); // destino
    enviar_paquete(paquete, conexion_storage);
    eliminar_paquete(paquete);

    int respuesta;
    if (recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(worker_logger, "TAG: No se pudo recibir respuesta del Storage");
        string_array_destroy(origen_parts);
        string_array_destroy(destino_parts);
        return -1;
    }

    if (respuesta != 0) {
        log_error(worker_logger, "TAG: Error en Storage (respuesta: %d)", respuesta);
        string_array_destroy(origen_parts);
        string_array_destroy(destino_parts);
        return -1;
    }

    pthread_mutex_lock(&contexto_global->mutex);
    int query_id = contexto_global->tarea_actual->Id;
    pthread_mutex_unlock(&contexto_global->mutex);
    log_info(worker_logger, "## Query %d: - Instrucción realizada: TAG", query_id);

    string_array_destroy(origen_parts);
    string_array_destroy(destino_parts);
    return 0;
}

int handle_commit(char **tokens, int conexion_storage, t_log *worker_logger)
{
    // Implementación de la función handle_commit
    log_info(worker_logger, "Ejecutando COMMIT");
    return 0; // Retornar un valor adecuado
};
int handle_flush(char **tokens, int conexion_storage, t_log *worker_logger)
{
    // Implementación de la función handle_flush
    log_info(worker_logger, "Ejecutando FLUSH");
    return 0; // Retornar un valor adecuado
};

int handle_delete(char **tokens, int conexion_storage, t_log *worker_logger)
{
    if (!tokens[1]) {
        log_error(worker_logger, "DELETE: Falta parámetro <NOMBRE_FILE>:<TAG>");
        return -1;
    }

    char *full_tag = tokens[1];

    t_paquete *paquete = crear_paquete();
    paquete->codigo_operacion = DELETE;
    agregar_a_paquete(paquete, full_tag, strlen(full_tag) + 1);
    enviar_paquete(paquete, conexion_storage);
    eliminar_paquete(paquete);

    int respuesta;
    if (recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(worker_logger, "DELETE: No se pudo recibir respuesta del Storage");
        return -1;
    }

    if (respuesta != 0) {
        log_error(worker_logger, "DELETE: Error en Storage para %s (respuesta: %d)", full_tag, respuesta);
        return -1;
    }

    pthread_mutex_lock(&contexto_global->mutex);
    int query_id = contexto_global->tarea_actual->Id;
    pthread_mutex_unlock(&contexto_global->mutex);
    log_info(worker_logger, "## Query %d: - Instrucción realizada: DELETE", query_id);

    return 0;
}

int handle_end(char **tokens, int conexion_storage, t_log *worker_logger)
{
    pthread_mutex_lock(&contexto_global->mutex);
    int query_id = contexto_global->tarea_actual->Id;
    pthread_mutex_unlock(&contexto_global->mutex);

    log_info(worker_logger, "## Query %d: - Instrucción realizada: END", query_id);

    int codigo = END;
    send(contexto_global->conexion_master, &codigo, sizeof(int), 0);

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
        }
        free(contexto_global);
        contexto_global = NULL;
    }
}

bool debe_continuar_ejecutando()
{
    pthread_mutex_lock(&contexto_global->mutex);
    bool continuar = contexto_global->ejecutando;
    pthread_mutex_unlock(&contexto_global->mutex);
    return continuar;
}

void solicitar_desalojo()
{
    pthread_mutex_lock(&contexto_global->mutex);
    contexto_global->ejecutando = false;
    pthread_mutex_unlock(&contexto_global->mutex);
    log_info(worker_logger, "Desalojo solicitado en PC: %d", contexto_global->program_counter);
}

void enviar_respuesta_desalojo()
{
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

    log_info(worker_logger, "Respuesta de desalojo enviada. Tarea ID: %d, PC: %d",
             respuesta->Id, respuesta->PC);

    free(respuesta->file_path);
    free(respuesta);
}

void *hilo_escucha_master(void *arg)
{
    log_info(worker_logger, "🎧 Hilo de escucha del master iniciado");
    
    while (contexto_global->ejecutando)  // ✅ Solo mientras se ejecuta una tarea
    {
        int cod_op = recibir_operacion(contexto_global->conexion_master);
        
        log_info(worker_logger, "📨 Hilo escucha recibió código de operación: %d", cod_op);

        switch (cod_op)
        {
        case DESALOJO:
            log_info(worker_logger, "Recibida solicitud de desalojo del Master");
            solicitar_desalojo();
            pthread_exit(NULL);  // ✅ Terminar el hilo después de desalojar
            break;

        case -1:
            log_error(worker_logger, "Error al recibir operación en escucha");
            pthread_exit(NULL);
            break;

        default:
            log_warning(worker_logger, "Código de operación inesperado en escucha: %d", cod_op);
            break;
        }
    }
    
    log_info(worker_logger, "🔚 Hilo de escucha del master terminado");
    return NULL;
}

void *hilo_ejecutor(void *arg)
{
    t_tarea *tarea = (t_tarea *)arg;
    
    // ✅ El contexto ya fue inicializado en el thread principal

    char ruta[512];
    snprintf(ruta, sizeof(ruta), "%s/%s", scripts_path, tarea->file_path);

    FILE *file = fopen(ruta, "r");
    if (file == NULL)
    {
        log_error(worker_logger, "No se pudo abrir el archivo: %s", tarea->file_path);
        pthread_mutex_lock(&contexto_global->mutex);
        contexto_global->ejecutando = false;
        contexto_global->end_error = true;
        pthread_mutex_unlock(&contexto_global->mutex);

        // ✅ Enviar directamente con tarea original
        enviar_resultado_tarea(contexto_global->conexion_master, tarea, false);
        pthread_exit(NULL);
    }

    pthread_mutex_lock(&contexto_global->mutex);
    contexto_global->archivo_actual = file;
    pthread_mutex_unlock(&contexto_global->mutex);

    char linea[512];
    int linea_actual = 0;

    // Si es una reanudación, avanzar hasta el PC
    while (linea_actual < contexto_global->program_counter && fgets(linea, sizeof(linea), file) != NULL)
    {
        linea_actual++;
    }

    // Ciclo principal de ejecución
    while (debe_continuar_ejecutando() && fgets(linea, sizeof(linea), file) != NULL)
    {
        linea[strcspn(linea, "\r\n")] = '\0';

        if (strlen(linea) == 0)
        {
            linea_actual++;
            continue;
        }

        log_info(worker_logger, "Ejecutando [PC=%d]: %s", linea_actual, linea);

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

        if (!debe_continuar_ejecutando())
        {
            break;
        }

        usleep(storage_delay * 1000);
    }

finalizar_ejecucion:
    fclose(file);

    pthread_mutex_lock(&contexto_global->mutex);
    contexto_global->archivo_actual = NULL;
    bool finalizado_ok = contexto_global->end_success;
    bool finalizado_error = contexto_global->end_error;
    bool fue_desalojado = !finalizado_ok && !finalizado_error;
    contexto_global->ejecutando = false;
    log_info(worker_logger, "❌ Contexto: ejecutando = FALSE (ok=%d, error=%d, desalojado=%d)", 
             finalizado_ok, finalizado_error, fue_desalojado);
    pthread_mutex_unlock(&contexto_global->mutex);

    // ✅ Actualizar el PC en la tarea original
    if (finalizado_error)
    {
        tarea->PC = linea_actual;
    }

    if (finalizado_ok)
    {
        log_info(worker_logger, "Tarea ID %d completada exitosamente", tarea->Id);
        log_info(worker_logger, "Enviando resultado exitoso al master...");
        
        int resultado = enviar_resultado_tarea(contexto_global->conexion_master, tarea, true);
        
        if (resultado != 0)
        {
            log_error(worker_logger, "Error al enviar resultado exitoso (código: %d)", resultado);
        }
        else
        {
            log_info(worker_logger, "✅ Resultado exitoso enviado correctamente");
        }
    }
    else if (finalizado_error)
    {
        log_error(worker_logger, "Tarea ID %d finalizada con error en PC: %d", tarea->Id, tarea->PC);
        log_info(worker_logger, "Enviando resultado con error al master...");
        
        int resultado = enviar_resultado_tarea(contexto_global->conexion_master, tarea, false);
        
        if (resultado != 0)
        {
            log_error(worker_logger, "Error al enviar resultado con error");
        }
        else
        {
            log_info(worker_logger, "✅ Resultado con error enviado correctamente");
        }
    }
    else if (fue_desalojado)
    {
        log_info(worker_logger, "Tarea ID %d desalojada en PC: %d", tarea->Id, linea_actual);
        enviar_respuesta_desalojo();
    }

    pthread_exit(NULL);
}