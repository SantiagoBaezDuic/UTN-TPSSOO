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

int TAMANIO_BLOQUE;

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
    TAMANIO_BLOQUE = config_get_int_value(storage_config, "TAMANIO_BLOQUE");
};

void logear_config()
{
    log_info(storage_logger, "PUERTO_ESCUCHA: %s", puerto_escucha);
    log_info(storage_logger, "FRESH_START: %s", fresh_start);
    log_info(storage_logger, "PUNTO_MONTAJE: %s", punto_montaje);
    log_info(storage_logger, "RETARDO_OPERACION: %d", retardo_operacion);
    log_info(storage_logger, "RETARDO_ACCESO_BLOQUE: %d", retardo_acceso_bloque);
    log_info(storage_logger, "LOG_LEVEL: %s", log_level);
    log_info(storage_logger, "TAMANIO_BLOQUE: %d", TAMANIO_BLOQUE);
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

		t_attend_client_data_storage *thread_data = malloc(sizeof(t_attend_client_data_storage));
		thread_data->socket_cliente = accept(storage_server, NULL, NULL);

		if (thread_data->socket_cliente == -1)
		{
			log_error(storage_logger, "Error al aceptar conexión");
			free(thread_data);
			continue;
		}
		thread_data->logger = storage_logger;
        thread_data->block_size = TAMANIO_BLOQUE;

		int cod_op;
		int bytes_recibidos = recv(thread_data->socket_cliente, &cod_op, sizeof(int), 0);

		if (bytes_recibidos <= 0)
		{
			log_error(storage_logger, "Error al recibir código de operación");
			close(thread_data->socket_cliente);
			free(thread_data);
			continue;
		}

		log_info(storage_logger, "Llego una nueva conexion. Cod Op: %d", cod_op);
		switch (cod_op)
		{
		case 2:
			pthread_create(&thread,
						   NULL,
						   (void *)atender_worker_storage,
						   thread_data);
			pthread_detach(thread);
			break;
		default:
			log_warning(storage_logger, "Código de operación desconocido: %d", cod_op);
			close(thread_data->socket_cliente);
			free(thread_data);
			break;
		}
	}

    config_destroy(storage_config);

    return 0;
}
