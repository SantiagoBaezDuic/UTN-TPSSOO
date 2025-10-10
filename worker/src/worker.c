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
    // logear_config();
    inicializar_tablas_paginas();

    int conexion_storage;

    conexion_storage = crear_conexion(ip_storage, puerto_storage);

    if (conexion_storage != -1)
    {
        log_info(worker_logger, "Conexion al Storage exitosa. IP: %s, Puerto: %s", ip_storage, puerto_storage);
    }
    else
    {
        log_info(worker_logger, "Error de conexion al Storage.");
    }

    int handshake_storage = send(conexion_storage, &cod_op_bloque, sizeof(int), 0);

    int block_size;

    int recibir_tamanio_bloque = recv(conexion_storage, &block_size, sizeof(int), MSG_WAITALL);

    memoria_interna = malloc(storage_size);

    log_info(worker_logger, "El tamaño de bloque recibido es: %d", block_size);

    int conexion_master;

    conexion_master = crear_conexion(ip_master, puerto_master);

    if (conexion_master != -1)
    {
        log_info(worker_logger, "Conexion al Master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master);
    }
    else
   {
        log_info(worker_logger, "Error de conexion al Master.");
    }

    t_tarea *tarea = malloc(sizeof(t_tarea));

    int handshake_master = send(conexion_master, &handshake, sizeof(int), 0);

    tarea = recibir_tarea(conexion_master);
    log_info(worker_logger, "Recibi una tarea con prioridad: %d, file: %s",
             tarea->prioridad, tarea->file_path);

    char ruta[512];
    snprintf(ruta, sizeof(ruta), "%s/%s", scripts_path, tarea->file_path);

    FILE *file = fopen(ruta, "r");

    if (file == NULL)
    {
        log_error(worker_logger, "No se pudo abrir el archivo: %s", tarea->file_path);
        free(tarea);
        liberar_conexion(conexion_master);
        liberar_conexion(conexion_storage);
        log_destroy(worker_logger);
        config_destroy(worker_config);
        return -1;
    }

    char linea[512];

    bool keepRunning = true;

    int currentInstruction = 0;

    while (fgets(linea, sizeof(linea), file) != NULL && keepRunning)
    {
        currentInstruction = tarea->pc;

        // Avanzar hasta la línea indicada por el PC
        for (int i = 0; i < currentInstruction; i++)
        {
            fgets(linea, sizeof(linea), file);
        }
        
        linea[strcspn(linea, "\r\n")] = '\0';
        char **tokens = string_split(linea, " ");
        int cmd = command_from_string(tokens[0]);
        if (tokens)
        {
            switch (cmd)
            {
            case CREATE:
                handle_create(tokens, conexion_storage, worker_logger);
                break;
            case TRUNCATE:
                handle_truncate(tokens, conexion_storage, worker_logger);
                break;
            case WRITE:
                handle_write(tokens, conexion_storage, worker_logger);
                break;
            case READ:
                handle_read(tokens, conexion_storage, worker_logger);
                break;
            case TAG:
                handle_tag(tokens, conexion_storage, worker_logger);
                break;
            case COMMIT:
                handle_commit(tokens, conexion_storage, worker_logger);
                break;
            case FLUSH:
                handle_flush(tokens, conexion_storage, worker_logger);
                break;
            case DELETE:
                handle_delete(tokens, conexion_storage, worker_logger);
                break;
            case END:
                handle_end(tokens, conexion_storage, worker_logger);
                break;
            default:
                log_error(worker_logger, "Comando no reconocido: %s", tokens[0]);
                break;
            }

            currentInstruction++;
            tarea->pc = currentInstruction;

            string_array_destroy(tokens);
        }
    }

    if (ferror(file))
    {
        log_error(worker_logger, "Error leyendo el archivo: %s", ruta);
    }

    fclose(file);

    free(tarea);
    free(memoria_interna);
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