#include <utils/hello.h>
#include <utils/utils.h>
#include <pthread.h>
#include <commons/collections/list.h>
#include <commons/collections/queue.h>

int main(int argc, char *argv[])
{
	t_log *logger = NULL;
	t_config *config;
	t_paquete *paquete;
	t_list* querys = NULL; 
	t_list* workers = NULL; 
	// exec = create_list();
	t_list* ready = list_create(); 
	// exit = create_list();
	int conexion;
	int master;
	char *algoritmo;

	config = config_create("master.config");
	char *log_level = config_get_string_value(config, "LOG_LEVEL");
	logger = log_create("master.log", "log", 1, parse_level(log_level));
	algoritmo = config_get_string_value(config, "ALGORITMO_PLANIFICACION");
	querys = list_create();
	workers = list_create();
	int tiempo_aging = config_get_int_value(config, "ALGORITMO_PLANIFICACION");

	master = iniciar_servidor(NULL); 
	int queryId = 0; 


	while (1)
	{
		pthread_t thread;

		t_attend_client_data *thread_data = malloc(sizeof(t_attend_client_data));
		thread_data->socket_cliente = accept(master, NULL, NULL);

		if (thread_data->socket_cliente == -1)
		{
			log_error(logger, "Error al aceptar conexión");
			free(thread_data);
			continue;
		}
		thread_data->logger = logger;
		thread_data->lista_tareas = ready;
		thread_data->algoritmo = algoritmo; 
		thread_data->lista_query = querys; 
		thread_data->lista_worker = workers; 
		thread_data->tiempo = tiempo_aging; 
		int cod_op;
		int bytes_recibidos = recv(thread_data->socket_cliente, &cod_op, sizeof(int), 0);

		if (bytes_recibidos <= 0)
		{
			log_error(logger, "Error al recibir código de operación");
			close(thread_data->socket_cliente);
			free(thread_data);
			continue;
		}

		log_info(logger, "Llego una nueva conexion. Cod Op: %d", cod_op);
		switch (cod_op)
		{
		case 0:
			pthread_create(&thread,
						   NULL,
						   (void *)atender_query,
						   thread_data);
			pthread_detach(thread);
			break;
		case 1:
			pthread_create(&thread,
						   NULL,
						   (void *)atender_worker,
						   thread_data);
			pthread_detach(thread);

			break;
		default:
			log_warning(logger, "Código de operación desconocido: %d", cod_op);
			close(thread_data->socket_cliente);
			free(thread_data);
			break;
		} 

		planificador((void *)thread_data); // lanza el planificador en cada iteracion del while
	}

	config_destroy(config);

	return 0;
}


// envio de tareas a traves de FIFO