#include <utils/utils.h>
#include <pthread.h>

// Definición de variables globales

t_config *storage_config = NULL;

t_log *storage_logger = NULL;

char *puerto_escucha;
char *fresh_start;
char *punto_montaje;
int retardo_operacion;
int retardo_acceso_bloque;
char *log_level;

int storage_server;

void iniciar_config_storage()
{
    storage_config = config_create("storage.config");
    if (storage_config == NULL)
    {
        perror("No se pudo generar config");
        exit(EXIT_FAILURE);
    }
};

void iniciar_logger_storage()
{
    log_level = config_get_string_value(storage_config, "LOG_LEVEL");
    storage_logger = log_create("storage.log", "STORAGE_LOG", 1, parse_level(log_level));
    if (storage_logger == NULL)
    {
        perror("No se pudo crear el log");
        exit(EXIT_FAILURE);
    };
};

void leer_config()
{
    puerto_escucha = config_get_string_value(storage_config, "PUERTO_ESCUCHA");
    fresh_start = config_get_string_value(storage_config, "FRESH_START");
    punto_montaje = config_get_string_value(storage_config, "PUNTO_MONTAJE");
    retardo_operacion = config_get_int_value(storage_config, "RETARDO_OPERACION");
    retardo_acceso_bloque = config_get_int_value(storage_config, "RETARDO_ACCESO_BLOQUE");
    log_level = config_get_string_value(storage_config, "LOG_LEVEL");
};

void logear_config()
{
    log_info(storage_logger, "PUERTO_ESCUCHA: %s", puerto_escucha);
    log_info(storage_logger, "FRESH_START: %s", fresh_start);
    log_info(storage_logger, "PUNTO_MONTAJE: %s", punto_montaje);
    log_info(storage_logger, "RETARDO_OPERACION: %d", retardo_operacion);
    log_info(storage_logger, "RETARDO_ACCESO_BLOQUE: %d", retardo_acceso_bloque);
    log_info(storage_logger, "LOG_LEVEL: %s", log_level);
};

int main(int argc, char *argv[])
{
    iniciar_config_storage();
    iniciar_logger_storage();
    leer_config();
    // logear_config();

    storage_server = iniciar_servidor(puerto_escucha);

    while (1)
    {
        pthread_t thread;
        t_attend_client_data *thread_data = malloc(sizeof(t_attend_client_data));
        thread_data->socket_cliente = accept(storage_server, NULL, NULL);
        thread_data->logger = storage_logger;

        // pthread_create(&thread,
        //                NULL,
        //                (void *)atender_cliente,
        //                thread_data);
        // pthread_detach(thread);
    }

    config_destroy(storage_config);

    return 0;
}
