#include "worker.h"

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

    t_tarea* tarea = malloc(sizeof(t_tarea));

    int handshake_master = send(conexion_master, &handshake, sizeof(int), 0);

    tarea = recibir_tarea(conexion_master);
    log_info(worker_logger, "Recibi una tarea con prioridad: %d, file: %s",
             tarea->prioridad, tarea->file_path);

    free(tarea); 

    sleep(20000); 

    liberar_conexion(conexion_master);
    liberar_conexion(conexion_storage);

    log_destroy(worker_logger);
    config_destroy(worker_config);
    return 0;
}