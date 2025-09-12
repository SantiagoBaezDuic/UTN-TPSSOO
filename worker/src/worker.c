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

t_config *storage_config = NULL;

t_log *storage_logger = NULL;

void iniciar_config_storage()
{
    storage_config = config_create("worker.config");
    if (storage_config == NULL)
    {
        perror("No se pudo generar config");
        exit(EXIT_FAILURE);
    }
};

void iniciar_logger_storage(){
    log_level = config_get_string_value(storage_config, "LOG_LEVEL");
    storage_logger = log_create("worker.log", "WORKER_LOG", 1, parse_level(log_level));
    if (storage_logger == NULL)
    {
        perror("No se pudo crear el log");
        exit(EXIT_FAILURE);
    };
};

void leer_config()
{
    ip_master = config_get_string_value(storage_config, "IP_MASTER");
    puerto_master = config_get_string_value(storage_config, "PUERTO_MASTER");

    ip_storage = config_get_string_value(storage_config, "IP_STORAGE");
    puerto_storage = config_get_string_value(storage_config, "PUERTO_STORAGE");

    storage_size = config_get_int_value(storage_config, "TAM_MEMORIA");
    storage_delay = config_get_int_value(storage_config, "RETARDO_MEMORIA");
    replacement_algorithm = config_get_string_value(storage_config, "ALGORITMO_REEMPLAZO");
    scripts_path = config_get_string_value(storage_config, "PATH_SCRIPTS");
    log_level = config_get_string_value(storage_config, "LOG_LEVEL");
};

void logear_config(){
    log_info(storage_logger, "IP_MASTER: %s", ip_master);
    log_info(storage_logger, "PUERTO_MASTER: %s", puerto_master);

    log_info(storage_logger, "IP_STORAGE: %s", ip_storage);
    log_info(storage_logger, "PUERTO_STORAGE: %s", puerto_storage);

    log_info(storage_logger, "TAM_MEMORIA: %d", storage_size);
    log_info(storage_logger, "RETARDO_MEMORIA: %d", storage_delay);
    log_info(storage_logger, "ALGORITMO_REEMPLAZO: %s", replacement_algorithm);
    log_info(storage_logger, "PATH_SCRIPTS: %s", scripts_path);
    log_info(storage_logger, "LOG_LEVEL: %s", log_level);
};

int main(int argc, char *argv[])
{
    int handshake = 1;

    iniciar_config_storage();
    leer_config();
    iniciar_logger_storage();
    logear_config();

    int conexion_storage;

    conexion_storage = crear_conexion(ip_storage, puerto_storage);

    if (conexion_storage != -1)
    {
        log_info(storage_logger, "Conexion al Storage exitosa. IP: %s, Puerto: %s", ip_storage, puerto_storage);
    }
    else
    {
        log_info(storage_logger, "Error de conexion al Storage.");
    }

    int handshake_storage = send(conexion_storage, &handshake, sizeof(int), 0);

    int conexion_master;

    conexion_master = crear_conexion(ip_master, puerto_master);

    if (conexion_master != -1)
    {
        log_info(storage_logger, "Conexion al Master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master);
    }
    else
    {
        log_info(storage_logger, "Error de conexion al Master.");
    }

    int handshake_master = send(conexion_master, &handshake, sizeof(int), 0);

    liberar_conexion(conexion_master);
    liberar_conexion(conexion_storage);

    log_destroy(storage_logger);
    config_destroy(storage_config);
    return 0;
}