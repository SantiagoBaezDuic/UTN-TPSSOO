#include <utils/hello.h>
#include <utils/utils.h>
#include <pthread.h>
#include <commons/collections/list.h>

int main(int argc, char *argv[])
{
	t_log *logger = NULL;
	t_config *config;
	t_paquete *paquete;
	t_list *lista;
	// exec = create_list();
	// ready = create_list();
	// exit = create_list();
	int conexion;
	int master;
	char *algoritmo;

	config = config_create("master.config");
	char *log_level = config_get_string_value(config, "LOG_LEVEL");
	logger = log_create("master.log", "log", 1, parse_level(log_level));
	algoritmo = config_get_string_value(config, "ALGORITMO_PLANIFICACION");

	master = iniciar_servidor(NULL);

	while (1)
	{
		pthread_t thread;

		t_attend_client_data *thread_data = malloc(sizeof(t_attend_client_data));
		thread_data->socket_cliente = accept(master, NULL, NULL);
		thread_data->logger = logger;

		pthread_create(&thread,
					   NULL,
					   (void *)atender_cliente,
					   thread_data);
		pthread_detach(thread);
	}

	config_destroy(config);

	return 0;
}