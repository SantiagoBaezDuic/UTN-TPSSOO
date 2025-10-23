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

    // Loop principal unificado: recibir códigos de operación y procesarlos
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
                t_tarea *tarea = recibir_tarea(conexion_master);
                
                if (tarea == NULL)
                {
                    log_error(worker_logger, "Error al recibir tarea");
                    break;
                }
                
                log_info(worker_logger, "Recibida tarea ID: %d, prioridad: %d, file: %s, PC: %d",
                         tarea->Id, tarea->prioridad, tarea->file_path, tarea->PC);

                // Crear hilo ejecutor para esta tarea
                pthread_t thread_ejecutor;
                pthread_create(&thread_ejecutor, NULL, hilo_ejecutor, tarea);
                
                // Esperar a que termine (ya sea por completarse o por desalojo)
                pthread_join(thread_ejecutor, NULL);
                
                log_info(worker_logger, "Hilo ejecutor terminado para tarea ID: %d", tarea->Id);
                
                // Liberar memoria de la tarea
                if (tarea->file_path) {
                    free(tarea->file_path);
                }
                free(tarea);
                break;
            }
            
            case DESALOJO:
                log_info(worker_logger, "Recibida solicitud de desalojo del Master");
                solicitar_desalojo();
                break;
                
            default:
                log_warning(worker_logger, "Código de operación desconocido: %d", cod_op);
                break;
        }
    }

cleanup:
    log_info(worker_logger, "Finalizando Worker...");
    destruir_contexto();
    
    if (memoria_interna) {
        free(memoria_interna);
    }
    
    liberar_conexion(conexion_master);
    liberar_conexion(conexion_storage);
    log_destroy(worker_logger);
    config_destroy(worker_config);
    
    return 0;
}

int handle_create(char **tokens, int conexion_storage, t_log *worker_logger)
{
    // Implementación de la función handle_create
    log_info(worker_logger, "Ejecutando CREATE");
    return 0; // Retornar un valor adecuado
};
int handle_truncate(char **tokens, int conexion_storage, t_log *worker_logger)
{
    // Implementación de la función handle_truncate
    log_info(worker_logger, "Ejecutando TRUNCATE");
    return 0; // Retornar un valor adecuado
};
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
int handle_tag(char **tokens, int conexion_storage, t_log *worker_logger)
{
    // Implementación de la función handle_tag
    log_info(worker_logger, "Ejecutando TAG");
    return 0; // Retornar un valor adecuado
};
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
    // Implementación de la función handle_delete
    log_info(worker_logger, "Ejecutando DELETE");
    return 0; // Retornar un valor adecuado
};
int handle_end(char **tokens, int conexion_storage, t_log *worker_logger)
{
    // Implementación de la función handle_end
    log_info(worker_logger, "Ejecutando END");
    return 0; // Retornar un valor adecuado
};

static int command_from_string(const char *s) {
    if (!s) return -1;
    if (strcmp(s, "CREATE") == 0)   return CREATE;
    if (strcmp(s, "TRUNCATE") == 0) return TRUNCATE;
    if (strcmp(s, "WRITE") == 0)    return WRITE;
    if (strcmp(s, "READ") == 0)     return READ;
    if (strcmp(s, "TAG") == 0)      return TAG;
    if (strcmp(s, "COMMIT") == 0)   return COMMIT;
    if (strcmp(s, "FLUSH") == 0)    return FLUSH;
    if (strcmp(s, "DELETE") == 0)   return DELETE;
    if (strcmp(s, "END") == 0)      return END;
    return -1;
}

void inicializar_contexto(int conexion_master, int conexion_storage)
{
    contexto_global = malloc(sizeof(t_contexto_ejecucion));
    pthread_mutex_init(&contexto_global->mutex, NULL);
    contexto_global->ejecutando = false;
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
    while (true)
    {
        int cod_op = recibir_operacion(contexto_global->conexion_master);
        
        switch (cod_op)
        {
            case DESALOJO:
                log_info(worker_logger, "Recibida solicitud de desalojo del Master");
                solicitar_desalojo();
                break;
                
            case -1:
                log_error(worker_logger, "Master desconectado");
                solicitar_desalojo();
                pthread_exit(NULL);
                break;
                
            default:
                log_warning(worker_logger, "Código de operación desconocido en escucha: %d", cod_op);
                break;
        }
    }
    return NULL;
}

void *hilo_ejecutor(void *arg)
{
    t_tarea *tarea = (t_tarea *)arg;
    
    pthread_mutex_lock(&contexto_global->mutex);
    contexto_global->tarea_actual = tarea;
    contexto_global->ejecutando = true;
    
    // Si la tarea tiene un PC previo (fue desalojada), continuar desde allí
    if (tarea->PC > 0) {
        contexto_global->program_counter = tarea->PC;
        log_info(worker_logger, "Reanudando tarea ID %d desde PC: %d", tarea->Id, tarea->PC);
    } else {
        contexto_global->program_counter = 0;
    }
    pthread_mutex_unlock(&contexto_global->mutex);
    
    char ruta[512];
    snprintf(ruta, sizeof(ruta), "%s/%s", scripts_path, tarea->file_path);
    
    FILE *file = fopen(ruta, "r");
    if (file == NULL)
    {
        log_error(worker_logger, "No se pudo abrir el archivo: %s", tarea->file_path);
        pthread_mutex_lock(&contexto_global->mutex);
        contexto_global->ejecutando = false;
        pthread_mutex_unlock(&contexto_global->mutex);
        pthread_exit(NULL);
    }
    
    pthread_mutex_lock(&contexto_global->mutex);
    contexto_global->archivo_actual = file;
    pthread_mutex_unlock(&contexto_global->mutex);
    
    char linea[512];
    int linea_actual = 0;
    
    // Si es una reanudación, avanzar hasta el PC
    while (linea_actual < contexto_global->program_counter && fgets(linea, sizeof(linea), file) != NULL) {
        linea_actual++;
    }
    
    // Ciclo principal de ejecución
    while (debe_continuar_ejecutando() && fgets(linea, sizeof(linea), file) != NULL)
    {
        // Actualizar PC antes de ejecutar la instrucción
        pthread_mutex_lock(&contexto_global->mutex);
        contexto_global->program_counter = linea_actual;
        pthread_mutex_unlock(&contexto_global->mutex);
        
        linea[strcspn(linea, "\r\n")] = '\0';
        
        // Ignorar líneas vacías
        if (strlen(linea) == 0)
        {
            linea_actual++;
            continue;
        }
        
        char **tokens = string_split(linea, " ");
        if (tokens)
        {
            int cmd = command_from_string(tokens[0]);
            
            log_info(worker_logger, "Ejecutando [PC=%d]: %s", linea_actual, linea);
            
            switch (cmd)
            {
            case CREATE:
                handle_create(tokens, contexto_global->conexion_storage, worker_logger);
                break;
            case TRUNCATE:
                handle_truncate(tokens, contexto_global->conexion_storage, worker_logger);
                break;
            case WRITE:
                handle_write(tokens, contexto_global->conexion_storage, worker_logger);
                break;
            case READ:
                handle_read(tokens, contexto_global->conexion_storage, worker_logger);
                break;
            case TAG:
                handle_tag(tokens, contexto_global->conexion_storage, worker_logger);
                break;
            case COMMIT:
                handle_commit(tokens, contexto_global->conexion_storage, worker_logger);
                break;
            case FLUSH:
                handle_flush(tokens, contexto_global->conexion_storage, worker_logger);
                break;
            case DELETE:
                handle_delete(tokens, contexto_global->conexion_storage, worker_logger);
                break;
            case END:
                handle_end(tokens, contexto_global->conexion_storage, worker_logger);
                pthread_mutex_lock(&contexto_global->mutex);
                contexto_global->ejecutando = false;
                pthread_mutex_unlock(&contexto_global->mutex);
                break;
            default:
                log_error(worker_logger, "Comando no reconocido: %s", tokens[0]);
                break;
            }
            
            string_array_destroy(tokens);
        }
        
        linea_actual++;
        
        // Verificar si debe desalojar antes del delay
        if (!debe_continuar_ejecutando()) {
            break;
        }
        
        // Delay de procesamiento
        usleep(storage_delay * 1000);
    }
    
    fclose(file);
    
    pthread_mutex_lock(&contexto_global->mutex);
    contexto_global->archivo_actual = NULL;
    bool fue_desalojado = !contexto_global->ejecutando;
    bool completado = feof(file) && contexto_global->ejecutando;
    contexto_global->ejecutando = false;
    pthread_mutex_unlock(&contexto_global->mutex);
    
    if (fue_desalojado)
    {
        log_info(worker_logger, "Tarea ID %d desalojada en PC: %d", tarea->Id, linea_actual);
        enviar_respuesta_desalojo();
    }
    else if (completado)
    {
        log_info(worker_logger, "Tarea ID %d completada exitosamente", tarea->Id);
        // Enviar notificación de finalización al master
        int cod_op = PAQUETE;
        send(contexto_global->conexion_master, &cod_op, sizeof(int), 0);
    }
    
    pthread_exit(NULL);
}