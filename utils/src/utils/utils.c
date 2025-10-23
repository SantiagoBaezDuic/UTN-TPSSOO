#include "utils.h"
#include <commons/error.h>
#include <commons/log.h>
#include <commons/config.h>
#include <readline/readline.h>
#include <commons/collections/queue.h>
#include <stdint.h>
#include <pthread.h>
#include <errno.h>
#include <sys/socket.h>
#include <commons/temporal.h>
#include <pthread.h>

enum
{
	QUERY_CONTROL = 0,
	WORKER = 1
} HANDSHAKE;

void *serializar_paquete(t_paquete *paquete, int bytes)
{
	void *magic = malloc(bytes);
	int desplazamiento = 0;

	memcpy(magic + desplazamiento, &(paquete->codigo_operacion), sizeof(int));
	desplazamiento += sizeof(int);
	memcpy(magic + desplazamiento, &(paquete->buffer->size), sizeof(int));
	desplazamiento += sizeof(int);
	memcpy(magic + desplazamiento, paquete->buffer->stream, paquete->buffer->size);
	desplazamiento += paquete->buffer->size;

	return magic;
}

int crear_conexion(char *ip, char *puerto)
{
	struct addrinfo hints;
	struct addrinfo *server_info;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

	getaddrinfo(ip, puerto, &hints, &server_info);

	// Ahora vamos a crear el socket.
	int socket_cliente = 0;
	// cambie NULL por ip
	int error = getaddrinfo(ip, puerto, &hints, &server_info);
	error_show("%s", strerror(error));

	socket_cliente = socket(server_info->ai_family,
							server_info->ai_socktype,
							server_info->ai_protocol);

	// Ahora que tenemos el socket, vamos a conectarlo

	error = connect(socket_cliente, server_info->ai_addr, server_info->ai_addrlen);
	error_show("%s", strerror(error));

	freeaddrinfo(server_info);

	return socket_cliente;
}

void enviar_mensaje(char *mensaje, int socket_cliente)
{
	t_paquete *paquete = malloc(sizeof(t_paquete));

	paquete->codigo_operacion = MENSAJE;
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = strlen(mensaje) + 1;
	paquete->buffer->stream = malloc(paquete->buffer->size);
	memcpy(paquete->buffer->stream, mensaje, paquete->buffer->size);

	int bytes = paquete->buffer->size + 2 * sizeof(int);

	void *a_enviar = serializar_paquete(paquete, bytes);

	send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
	eliminar_paquete(paquete);
}

void crear_buffer(t_paquete *paquete)
{
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = 0;
	paquete->buffer->stream = NULL;
}

t_paquete *crear_paquete(void)
{
	t_paquete *paquete = malloc(sizeof(t_paquete));
	paquete->codigo_operacion = PAQUETE;
	crear_buffer(paquete);
	return paquete;
}

void agregar_a_paquete(t_paquete *paquete, void *valor, int tamanio)
{
	paquete->buffer->stream = realloc(paquete->buffer->stream, paquete->buffer->size + tamanio + sizeof(int));

	memcpy(paquete->buffer->stream + paquete->buffer->size, &tamanio, sizeof(int));
	memcpy(paquete->buffer->stream + paquete->buffer->size + sizeof(int), valor, tamanio);

	paquete->buffer->size += tamanio + sizeof(int);
}

void enviar_paquete(t_paquete *paquete, int socket_cliente)
{
	int bytes = paquete->buffer->size + 2 * sizeof(int);
	void *a_enviar = serializar_paquete(paquete, bytes);

	send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
}

void eliminar_paquete(t_paquete *paquete)
{
	free(paquete->buffer->stream);
	free(paquete->buffer);
	free(paquete);
}

void liberar_conexion(int socket_cliente)
{
	close(socket_cliente);
}

t_log *iniciar_logger(void)
{
	t_log *nuevo_logger = NULL;

	return nuevo_logger;
}

t_config *iniciar_config(void)
{
	t_config *nuevo_config = NULL;

	return nuevo_config;
}

void terminar_programa(int conexion, t_log *logger, t_config *config)
{
	config_destroy(config);
	log_destroy(logger);
	close(conexion);
}

void paquete(int conexion)
{
	char *leido;
	t_paquete *paquete;
	paquete = NULL;

	leido = readline("> ");
	if (strcmp(leido, "\0"))
	{
		// cambie el & del leido y cambie el sizeof por un strlen
		int bytes = send(conexion, leido, strlen(leido) + 1, 0);
		if (bytes == -1)
		{
			printf("fallo el envio del paquete");
		}
	}
	free(leido);
	free(paquete);
}

// parte servidor

t_log *logger;

int iniciar_servidor(char *puerto)
{
	char *puerto_a_usar = (puerto != NULL) ? puerto : PUERTO;

	int socket_servidor;
	struct addrinfo hints, *servinfo; // Borre un *p

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

	int error = getaddrinfo(NULL, puerto_a_usar, &hints, &servinfo);
	error_show("%s", strerror(error));

	socket_servidor = socket(servinfo->ai_family,
							 servinfo->ai_socktype,
							 servinfo->ai_protocol);

	// Creamos el socket de escucha del servidor

	error = setsockopt(socket_servidor, SOL_SOCKET, SO_REUSEPORT, &(int){1}, sizeof(int));
	error_show("%s", strerror(error));

	// Asociamos el socket a un puerto

	error = bind(socket_servidor, servinfo->ai_addr, servinfo->ai_addrlen);
	error_show("%s", strerror(error));

	// Escuchamos las conexiones entrantes

	error = listen(socket_servidor, SOMAXCONN);
	error_show("%s", strerror(error));
	freeaddrinfo(servinfo);
	return socket_servidor;
}

int esperar_cliente(int socket_servidor)
{

	// Aceptamos un nuevo cliente
	int socket_cliente = accept(socket_servidor, NULL, NULL);
	t_log *logger = log_create("tp.log", "log", 1, LOG_LEVEL_INFO);
	log_info(logger, "Se conecto un cliente!");
	log_destroy(logger);
	return socket_cliente;
}

int recibir_operacion(int socket_cliente)
{
	int cod_op;
	if (recv(socket_cliente, &cod_op, sizeof(int), MSG_WAITALL) > 0)
		return cod_op;
	else
	{
		close(socket_cliente);
		return -1;
	}
}

void *recibir_buffer(int *size, int socket_cliente)
{
	void *buffer;

	recv(socket_cliente, size, sizeof(int), MSG_WAITALL);
	buffer = malloc(*size);
	recv(socket_cliente, buffer, *size, MSG_WAITALL);

	return buffer;
}

void recibir_mensaje(int socket_cliente)
{
	int size;
	char *buffer = recibir_buffer(&size, socket_cliente);
	log_info(logger, "Me llego el mensaje %s", buffer);
	free(buffer);
}

t_list *recibir_paquete(int socket_cliente)
{
	int size;
	int desplazamiento = 0;
	void *buffer;
	t_list *valores = list_create();
	int tamanio;

	buffer = recibir_buffer(&size, socket_cliente);
	while (desplazamiento < size)
	{
		memcpy(&tamanio, buffer + desplazamiento, sizeof(int));
		desplazamiento += sizeof(int);
		char *valor = malloc(tamanio);
		memcpy(valor, buffer + desplazamiento, tamanio);
		desplazamiento += tamanio;
		list_add(valores, valor);
	}
	free(buffer);
	return valores;
}

// funciones para el log_level

t_log_level parse_level(char *level_str)
{
	if (strcmp(level_str, "INFO") == 0)
		return LOG_LEVEL_INFO;
	if (strcmp(level_str, "DEBUG") == 0)
		return LOG_LEVEL_DEBUG;
	if (strcmp(level_str, "ERROR") == 0)
		return LOG_LEVEL_ERROR;
	if (strcmp(level_str, "TRACE") == 0)
		return LOG_LEVEL_TRACE;
	if (strcmp(level_str, "WARNING") == 0)
		return LOG_LEVEL_WARNING;
	return LOG_LEVEL_INFO; // default
}

// funciones de atender cliente

pthread_cond_t cond_tareas = PTHREAD_COND_INITIALIZER;
pthread_mutex_t mutex_tareas = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_workers = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_queries = PTHREAD_MUTEX_INITIALIZER;

void *aging_thread(t_attend_client_data *arg)
{
	if (!arg)
		return NULL;
	log_info(arg->logger, "Iniciando aging para la tarea %d con prioridad %d", arg->tarea->Id, arg->tarea->prioridad);

	// Si no hay tarea o tiempo inválido salir
	if (!arg->tarea || arg->tiempo <= 0)
	{
		log_info(arg->logger, "tiempo de aging nulo, no se aplica aging a la tarea");
		free(arg);
		return NULL;
	}

	while (1)
	{
		// Espera el intervalo de aging (si tiempo está en ms usar usleep)
		int tiempo = arg->tiempo;
		usleep(tiempo * 1000);

		// Comprueba que la tarea siga existiendo antes de modificarla.
		pthread_mutex_lock(&mutex_tareas);
		if (arg->tarea == NULL)
		{
			pthread_mutex_unlock(&mutex_tareas);
			break;
		}
		// Si la tarea ya fue marcada como "asignada" por el planificador,
		// el aging debe terminar. Para esto puede emplearse un campo en t_tarea
		// (p.ej. tarea->estado) o detectar si la tarea fue removida de la lista.
		// Aquí hacemos la reducción de prioridad solo si prioridad > 0.
		if (arg->tarea->prioridad > 0)
		{
			arg->tarea->prioridad -= 1;
			log_info(arg->logger, "nueva prioridad tarea %d es: %d", arg->tarea->Id, arg->tarea->prioridad);
			pthread_mutex_unlock(&mutex_tareas);
		}
		else
		{
			pthread_mutex_unlock(&mutex_tareas);
			break;
		}
	}

	return NULL;
}

void *atender_query(t_attend_client_data *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
	t_tarea *solicitud = recibir_tarea(fd_cliente);
	solicitud->Id = arg->Id;
	solicitud->PC = 0; // Inicializo el PC en 0
	log_info(logger, "Se conecta un Query Control para Ejecutar la Query %s con prioridad %d id asignado %d nivel de multiprocesamiento %d", solicitud->file_path, solicitud->prioridad, solicitud->Id, list_size(data->lista_worker));
	pthread_mutex_lock(&mutex_tareas);
	list_add_in_index(data->lista_tareas, 0, solicitud);				   // Agrego la tarea al inicio de la lista
	list_add_in_index(data->lista_query, 0, (void *)(intptr_t)fd_cliente); // Agrego el socket del query al inicio de la lista
	pthread_cond_signal(&cond_tareas);
	pthread_mutex_unlock(&mutex_tareas);
	log_info(logger, "Se agrega la Query %d con prioridad %d a la lista de tareas. Nivel de multiprocesamiento %d", solicitud->Id, solicitud->prioridad, list_size(data->lista_worker));
	// aging
	log_info(logger, "algoritmo usado: %s", data->algoritmo);

	if (!strcmp(data->algoritmo, "AGING"))
	{
		log_info(logger, "Se inicia el aging para la Query %d con prioridad %d", solicitud->Id, solicitud->prioridad);
		pthread_t thread_aging;
		t_attend_client_data *data_aging = malloc(sizeof(t_attend_client_data));
		data_aging->tarea = solicitud;
		data_aging->tiempo = data->tiempo;
		data_aging->logger = data->logger;

		pthread_create(&thread_aging, NULL, (void *(*)(void *))aging_thread, data_aging);

		char buffer[64];
		while (1)
		{
			int bytes = read(fd_cliente, buffer, sizeof(buffer));
			if (bytes == 0)
			{ // bytes = 0 --> cliente cerro conexion
				pthread_mutex_lock(&mutex_queries);
				list_remove_element(data->lista_query, (void *)(intptr_t)fd_cliente);
				pthread_mutex_unlock(&mutex_queries);
				pthread_detach(thread_aging);
				log_info(logger, "Se desconecta un Query Control. se finaliza la Query %d con prioridad %d. Nivel de multiprocesamiento %d", solicitud->Id, solicitud->prioridad, list_size(data->lista_worker));
				close(fd_cliente); // cierra el socket
			}
			else if (bytes < 0)
			{												 // bytes < 0 --> hubo un error
				if (errno == EAGAIN || errno == EWOULDBLOCK) // Si el error es EAGAIN o EWOULDBLOCK, el socket esta en modo no bloqueante --> no hay datos
					continue;
			}
			else
			{
				pthread_mutex_lock(&mutex_queries);
				list_remove_element(data->lista_worker, (void *)(intptr_t)fd_cliente);
				pthread_mutex_unlock(&mutex_queries);

				log_error(logger, "Error al leer al query");
				close(fd_cliente);

				break;
			}
		}
	}
	else
	{
		log_info(logger, "No se aplica aging (algoritmo='%s')", data->algoritmo);
		char buffer[64];
		while (1)
		{
			int bytes = read(fd_cliente, buffer, sizeof(buffer));
			if (bytes == 0)
			{ // bytes = 0 --> cliente cerro conexion
				pthread_mutex_lock(&mutex_queries);
				list_remove_element(data->lista_query, (void *)(intptr_t)fd_cliente);
				pthread_mutex_unlock(&mutex_queries);
				log_info(logger, "Se desconecta un Query Control. se finaliza la Query %d con prioridad %d. Nivel de multiprocesamiento %d", solicitud->Id, solicitud->prioridad, list_size(data->lista_worker));
				close(fd_cliente); // cierra el socket
			}
			else if (bytes < 0)
			{												 // bytes < 0 --> hubo un error
				if (errno == EAGAIN || errno == EWOULDBLOCK) // Si el error es EAGAIN o EWOULDBLOCK, el socket esta en modo no bloqueante --> no hay datos
					continue;
			}
			else
			{
				pthread_mutex_lock(&mutex_queries);
				list_remove_element(data->lista_worker, (void *)(intptr_t)fd_cliente);
				pthread_mutex_unlock(&mutex_queries);

				log_error(logger, "Error al leer al query");
				close(fd_cliente);

				break;
			}
		}
	}

	return NULL;
}

void *atender_worker(t_attend_client_data *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
	// t_tarea* tarea = algoritmo_fifo();  //pido tarea fifo
	pthread_mutex_lock(&mutex_workers);
	list_add(data->lista_worker, (void *)(intptr_t)fd_cliente);
	pthread_mutex_unlock(&mutex_workers);

	pthread_cond_signal(&cond_tareas);

	log_info(logger, "Se conecta el worker %d - cantidad total de workers %d", arg->workerId, list_size(data->lista_worker));

	char buffer[64];
	while (1)
	{
		int bytes = read(fd_cliente, buffer, sizeof(buffer));

		if (bytes == 0)
		{ // bytes = 0 --> cliente cerro conexion
			pthread_mutex_lock(&mutex_workers);
			list_remove_element(data->lista_worker, (void *)(intptr_t)fd_cliente);
			pthread_mutex_unlock(&mutex_workers);
			log_info(logger, "Se desconecta el worker %d - se finaliza la Query id (falta decir que query tiene asignada), cantidad total de Workers %d", arg->workerId, list_size(data->lista_worker));
			close(fd_cliente); // cierra el socket
		}
		else if (bytes < 0)
		{												 // bytes < 0 --> hubo un error
			if (errno == EAGAIN || errno == EWOULDBLOCK) // Si el error es EAGAIN o EWOULDBLOCK, el socket esta en modo no bloqueante --> no hay datos
				continue;
		}
		else
		{
			pthread_mutex_lock(&mutex_workers);
			list_remove_element(data->lista_worker, (void *)(intptr_t)fd_cliente);
			pthread_mutex_unlock(&mutex_workers);

			log_error(logger, "Error al leer al worker");
			close(fd_cliente);

			break;
		}
	}
	free(data);
	return NULL;
}

void *atender_worker_storage(void *arg)
{
	t_attend_client_data_storage *data = (t_attend_client_data_storage *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
	log_info(logger, "Atendiendo a un nuevo WORKER");
	log_info(logger, "Tamaño de bloque: %d", data->block_size);
	int bytes = send(fd_cliente, &(data->block_size), sizeof(int), 0);
	if (bytes == -1)
	{
		log_error(logger, "Fallo el envio del tamaño de bloque");
	}
	close(fd_cliente);
	free(data);
	return NULL;
}

// t_tarea* recibir_tarea(int socket_master) {
//     t_tarea* tarea = malloc(sizeof(t_tarea));

//     // Recibir prioridad
//     recv(socket_master, &(tarea->prioridad), sizeof(int), MSG_WAITALL);

//     // Recibir fd_socket
//     recv(socket_master, &(tarea->fd_socket), sizeof(int), MSG_WAITALL);

//     // Recibir longitud del string
//     int len;
//     recv(socket_master, &len, sizeof(int), MSG_WAITALL);

//     // Reservar memoria y recibir string
//     tarea->file_path = malloc(len);
//     recv(socket_master, tarea->file_path, len, MSG_WAITALL);

//     return tarea;
// }

// int enviar_tarea(int socket_worker, t_tarea* tarea) {
//     int ret;

// 	// Mandamos prioridad
//    ret = send(socket_worker, &(tarea->prioridad), sizeof(int), 0);

// 	if(ret <= 0) {
// 		return -1;
// 	}

//     // Mandamos fd_socket
//     ret = send(socket_worker, &(tarea->fd_socket), sizeof(int), 0);
// 	if(ret <= 0) {
// 		return -1;
// 	}

//     // Mandamos string: primero la longitud, luego el contenido
//     int len = strlen(tarea->file_path) + 1; // +1 para '\0'

//     ret = send(socket_worker, &len, sizeof(int), 0);
// 	if(ret <= 0) {
// 		return -1;
// 	}

//     ret = send(socket_worker, tarea->file_path, len, 0);
// 	if(ret <= 0) {
// 		return -1;
// 	}

// 	return 0;  // todo OK
// }

bool prioridad_menor(void *tarea1, void *tarea2)
{
	t_tarea *tarea_1 = (t_tarea *)tarea1;
	t_tarea *tarea_2 = (t_tarea *)tarea2;
	return tarea_1->prioridad <= tarea_2->prioridad;
}

// funciones de los hilos del planificador

void *recibir_resultado(void *arg)
{
	t_attend_client_data_result *data = (t_attend_client_data_result *)arg;
	// Recibir resultado de la tarea
	t_tarea *resultado = recibir_tarea(data->socket_cliente);
	char *lectura;
	enviar_tarea(data->tarea->fd_socket, resultado); // envio el resultado al query control
	recv(data->socket_cliente, &lectura, sizeof(lectura), 0);
	send(data->tarea->fd_socket, &lectura, sizeof(lectura), 0);
	// Vuelve a estar disponible el worker
	pthread_mutex_lock(&mutex_workers);
	list_add(data->lista_worker, (void *)(intptr_t)data->socket_cliente);
	pthread_mutex_unlock(&mutex_workers);

	liberar_tarea(data->tarea);
	return NULL;
}

// void* desalojo_worker(void* arg) {
// 	t_attend_client_data_desalojo *data = (t_attend_client_data_desalojo *)arg;
// 	list_sorted(data->lista_tareas, prioridad_menor);
// 		t_tarea* tarea_nueva = list_get(data->lista_tareas, 0); // Ver la tarea con mayor prioridad
//         if (tarea_nueva->prioridad < data->tarea->prioridad) {
//             // Enviar señal de desalojo
//             int cod_desalojo = DESALOJO;
//             send(data->socket_cliente, &cod_desalojo, sizeof(int), 0);

//             // Recibir estado de la tarea desalojada (ej: PC, etc.)
//             t_tarea* tarea_desalojada = recibir_tarea(data->socket_cliente);

//             // Reencolar la tarea desalojada
//             pthread_mutex_lock(&mutex_tareas);
//             list_add(data->lista_tareas, tarea_desalojada);
//             pthread_mutex_unlock(&mutex_tareas);

// 			data->tarea = tarea_nueva;
// 			// Actualizar la tarea actual del worker

//             // Asignar la nueva tarea al worker
//             enviar_tarea(data->socket_cliente, tarea_nueva);
// 		}
// }

void *desalojo_worker(void *arg)
{
	t_attend_client_data_desalojo *data = (t_attend_client_data_desalojo *)arg;

	while (1)
	{
		pthread_mutex_lock(&mutex_tareas);

		// Si no hay tareas en espera, no hay nada que desalojar
		if (list_size(data->lista_tareas) == 0)
		{
			pthread_mutex_unlock(&mutex_tareas);
			usleep(100000); // 100ms
			continue;
		}

		// Ordenar por prioridad
		list_sort(data->lista_tareas, prioridad_menor);
		t_tarea *tarea_nueva = list_get(data->lista_tareas, 0);

		// Solo desalojar si la nueva tiene MAYOR prioridad (menor número)
		if (tarea_nueva->prioridad < data->tarea->prioridad)
		{
			// Remover la tarea nueva de la lista
			list_remove(data->lista_tareas, 0);
			pthread_mutex_unlock(&mutex_tareas);

			log_info(data->logger, "Desalojando tarea ID %d (prioridad %d) por tarea ID %d (prioridad %d)",
					 data->tarea->Id, data->tarea->prioridad,
					 tarea_nueva->Id, tarea_nueva->prioridad);

			// 1. Enviar señal de desalojo
			int cod_desalojo = DESALOJO;
			int ret = send(data->socket_cliente, &cod_desalojo, sizeof(int), 0);

			if (ret <= 0)
			{
				log_error(data->logger, "Error al enviar desalojo");
				pthread_mutex_lock(&mutex_tareas);
				list_add(data->lista_tareas, tarea_nueva);
				pthread_mutex_unlock(&mutex_tareas);
				break;
			}

			// 2. Esperar código de respuesta
			int cod_op = recibir_operacion(data->socket_cliente);

			if (cod_op != RESPUESTA_DESALOJO)
			{
				log_error(data->logger, "No se recibió RESPUESTA_DESALOJO (cod: %d)", cod_op);
				pthread_mutex_lock(&mutex_tareas);
				list_add(data->lista_tareas, tarea_nueva);
				pthread_mutex_unlock(&mutex_tareas);
				break;
			}

			// 3. Recibir la tarea desalojada con PC actualizado
			t_tarea *tarea_desalojada = recibir_tarea(data->socket_cliente);

			log_info(data->logger, "Tarea ID %d desalojada en PC %d",
					 tarea_desalojada->Id, tarea_desalojada->PC);

			// 4. Reencolar la tarea desalojada
			pthread_mutex_lock(&mutex_tareas);
			list_add(data->lista_tareas, tarea_desalojada);
			pthread_mutex_unlock(&mutex_tareas);

			// 5. Enviar la nueva tarea al worker
			if (enviar_tarea(data->socket_cliente, tarea_nueva) != 0)
			{
				log_error(data->logger, "Error al enviar nueva tarea");
				pthread_mutex_lock(&mutex_tareas);
				list_add(data->lista_tareas, tarea_nueva);
				pthread_mutex_unlock(&mutex_tareas);
				break;
			}

			log_info(data->logger, "Nueva tarea ID %d asignada al worker", tarea_nueva->Id);

			// 6. Actualizar la tarea actual
			data->tarea = tarea_nueva;
		}
		else
		{
			pthread_mutex_unlock(&mutex_tareas);
			usleep(100000); // Revisar cada 100ms
		}
	}

	free(data);
	return NULL;
}

void *algoritmo_fifo(t_attend_client_data *arg)
{
	t_tarea *tarea = NULL;
	tarea = list_remove(arg->lista_tareas, 0);
	int socket_worker = (int)(intptr_t)list_remove(arg->lista_worker, 0);

	pthread_mutex_unlock(&mutex_workers);
	pthread_mutex_unlock(&mutex_tareas);

	if (enviar_tarea(socket_worker, tarea) != 0)
	{
		log_error(arg->logger, "Worker %d desconectado, se elimina de la lista", socket_worker);
		close(socket_worker);
		free(tarea->file_path);
		free(tarea);
	}

	log_info(arg->logger, "File de tarea enviada %s", tarea->file_path);
	log_info(arg->logger, "Se envia la Query %d (prioridad: %d) enviada al Worker %d", tarea->Id, tarea->prioridad, socket_worker);

	// Recibir resultado de la tarea

	pthread_t hilo_resultado;
	t_attend_client_data_result *resultado_data = malloc(sizeof(t_attend_client_data_result));
	resultado_data->socket_cliente = socket_worker;
	resultado_data->tarea = tarea;

	pthread_create(&hilo_resultado, NULL, (void *)recibir_resultado, (void *)resultado_data);
}

// comparador de prioridades para el aging

void *algoritmo_aging(t_attend_client_data *arg)
{
	t_tarea *tarea = NULL;
	// pthread_mutex_lock(&mutex_tareas);
	list_sorted(arg->lista_tareas, prioridad_menor);
	tarea = list_remove(arg->lista_tareas, 0);
	// pthread_mutex_unlock(&mutex_tareas);
	// pthread_mutex_lock(&mutex_workers);
	int socket_worker = (int)(intptr_t)list_remove(arg->lista_worker, 0);
	// pthread_mutex_unlock(&mutex_workers);

	pthread_mutex_unlock(&mutex_workers);
    pthread_mutex_unlock(&mutex_tareas);

	if (enviar_tarea(socket_worker, tarea) != 0)
	{
		log_error(arg->logger, "Worker %d desconectado, se elimina de la lista", socket_worker);
		close(socket_worker);
		free(tarea->file_path);
		free(tarea);
	}

	log_info(arg->logger, "File de tarea enviada %s", tarea->file_path);
	log_info(arg->logger, "Se envia la Query %d (prioridad: %d) enviada al Worker %d", tarea->Id, tarea->prioridad, socket_worker);
	// Desalojo

	pthread_t hilo_desalojo;
	t_attend_client_data_desalojo *desalojo_data = malloc(sizeof(t_attend_client_data_desalojo));
	desalojo_data->socket_cliente = socket_worker;
	desalojo_data->lista_tareas = arg->lista_tareas;
	desalojo_data->tarea = tarea;

	pthread_create(&hilo_desalojo, NULL, (void *)desalojo_worker, (void *)desalojo_data);

	// Recibir resultado de la tarea

	pthread_t hilo_resultado;
	t_attend_client_data_result *resultado_data = malloc(sizeof(t_attend_client_data_result));
	resultado_data->socket_cliente = socket_worker;
	resultado_data->tarea = tarea;

	pthread_create(&hilo_resultado, NULL, (void *)recibir_resultado, (void *)resultado_data);
}

// A traves de este hilo, saco tareas de la cola y asigno a los Workers (reparto tareas)

void *planificador(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;

	log_info(data->logger, "Planificador iniciado con algoritmo: %s", data->algoritmo);

	while (1)
	{
		pthread_mutex_lock(&mutex_tareas);
		pthread_mutex_lock(&mutex_workers);

		log_info(data->logger, "Planificador: tareas=%d, workers=%d",
				 list_size(data->lista_tareas),
				 list_size(data->lista_worker));

		// Esperar hasta que haya al menos una tarea y un worker disponible
		while (list_size(data->lista_tareas) == 0 || list_size(data->lista_worker) == 0)
		{
			pthread_mutex_unlock(&mutex_workers);
			log_info(data->logger, "Planificador esperando... tareas=%d, workers=%d",
					 list_size(data->lista_tareas),
					 list_size(data->lista_worker));
			pthread_cond_wait(&cond_tareas, &mutex_tareas);
			pthread_mutex_lock(&mutex_workers);
		}

		log_info(data->logger, "Planificador asignando tarea...");

		if (strcmp(data->algoritmo, "FIFO") == 0)
		{
			algoritmo_fifo(data);
		}
		else if (strcmp(data->algoritmo, "AGING") == 0)
		{
			algoritmo_aging(data);
		}
		else
		{
			algoritmo_fifo(data);
		}
	}

	return NULL;
}

void liberar_tarea(t_tarea *tarea)
{
	if (tarea)
	{
		if (tarea->file_path)
		{
			free(tarea->file_path); // ✅ OK
		}
		free(tarea); // ✅ OK

		// ❌ ELIMINAR ESTAS LÍNEAS (están mal):
		// free(tarea->fd_socket);
		// free(tarea->prioridad);
		// free(tarea->PC);
	}
}

int enviar_tarea(int socket_worker, t_tarea *tarea)
{
    int ret;

    // ← NUEVO: Enviar código de operación primero
    int cod_op = TAREA;
    ret = send(socket_worker, &cod_op, sizeof(int), 0);
    if (ret <= 0)
        return -1;

    ret = send(socket_worker, &(tarea->prioridad), sizeof(int), 0);
    if (ret <= 0)
        return -1;

    ret = send(socket_worker, &(tarea->fd_socket), sizeof(int), 0);
    if (ret <= 0)
        return -1;

    ret = send(socket_worker, &(tarea->Id), sizeof(int), 0);
    if (ret <= 0)
        return -1;

    ret = send(socket_worker, &(tarea->PC), sizeof(int), 0);
    if (ret <= 0)
        return -1;

    int len = strlen(tarea->file_path) + 1;
    ret = send(socket_worker, &len, sizeof(int), 0);
    if (ret <= 0)
        return -1;

    ret = send(socket_worker, tarea->file_path, len, 0);
    if (ret <= 0)
        return -1;

    return 0;
}

t_tarea *recibir_tarea(int socket_master)
{
	t_tarea *tarea = malloc(sizeof(t_tarea));

	recv(socket_master, &(tarea->prioridad), sizeof(int), MSG_WAITALL);
	recv(socket_master, &(tarea->fd_socket), sizeof(int), MSG_WAITALL);

	// ← NUEVO: Recibir Id
	recv(socket_master, &(tarea->Id), sizeof(int), MSG_WAITALL);

	// ← NUEVO: Recibir PC
	recv(socket_master, &(tarea->PC), sizeof(int), MSG_WAITALL);

	int len;
	recv(socket_master, &len, sizeof(int), MSG_WAITALL);
	tarea->file_path = malloc(len);
	recv(socket_master, tarea->file_path, len, MSG_WAITALL);

	return tarea;
}

int enviar_desalojo(int socket_worker)
{
	int cod_op = DESALOJO;
	int bytes = send(socket_worker, &cod_op, sizeof(int), 0);
	if (bytes <= 0)
	{
		return -1;
	}
	return 0;
}

t_tarea *recibir_respuesta_desalojo(int socket_worker)
{
	// El worker ya envió el código RESPUESTA_DESALOJO
	// Solo recibimos la tarea con el PC actualizado
	return recibir_tarea(socket_worker);
}