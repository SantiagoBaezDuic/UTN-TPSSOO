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
pthread_mutex_t mutex_tareas;  
pthread_mutex_t mutex_workers; 
pthread_mutex_t mutex_queries; 

void *atender_query(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
	t_tarea* solicitud = recibir_tarea(fd_cliente);
	log_info(logger, "Se conecta un Query Control para Ejecutar la Query %s con prioridad %d id asignado %d nivel de multiprocesamiento %d", solicitud->file_path, solicitud->prioridad, fd_cliente, list_size(data->lista_worker));
	pthread_mutex_lock(&mutex_tareas);
	list_add_in_index(data->lista_tareas, 0, solicitud);				   // Agrego la tarea al inicio de la lista
	list_add_in_index(data->lista_query, 0, (void *)(intptr_t)fd_cliente); // Agrego el socket del query al inicio de la lista
	pthread_cond_signal(&cond_tareas);
	pthread_mutex_unlock(&mutex_tareas);
	char buffer[64];
	while(1) {
		int bytes = read(fd_cliente, buffer, sizeof(buffer));

		if(bytes == 0) {  //bytes = 0 --> cliente cerro conexion
			pthread_mutex_lock(&mutex_queries);
			list_remove_element(data->lista_query, (void*)(intptr_t)fd_cliente);
			pthread_mutex_unlock(&mutex_queries);
			log_info(logger, "Se desconecta un Query Control. se finaliza la Query %d con prioridad %d. Nivel de multiprocesamiento %d", fd_cliente, solicitud->prioridad, list_size(data->lista_worker));
			close(fd_cliente); //cierra el socket
		} 
		else
		if(bytes < 0) {  //bytes < 0 --> hubo un error
			if(errno == EAGAIN  ||  errno == EWOULDBLOCK)  //Si el error es EAGAIN o EWOULDBLOCK, el socket esta en modo no bloqueante --> no hay datos
			continue;
		}
		else {
			pthread_mutex_lock(&mutex_queries);
			list_remove_element(data->lista_worker, (void*)(intptr_t)fd_cliente);
			pthread_mutex_unlock(&mutex_queries);

			log_error(logger, "Error al leer al query");
			close(fd_cliente);

			break;
		}
	}
	free(data);
	return NULL;
}

void *atender_worker(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
<<<<<<< Updated upstream
	// t_tarea* tarea = algoritmo_fifo();  //pido tarea fifo 
	pthread_mutex_lock(&mutex_workers);
	list_add(data->lista_worker, (void*)(intptr_t)fd_cliente); 
	pthread_mutex_unlock(&mutex_workers);
	log_info(logger, "Se conecta el worker %d - cantidad total de workers %d", fd_cliente, list_size(data->lista_worker));
	
=======
	log_info(logger, "Atendiendo a un nuevo WORKER");
	// t_tarea* tarea = algoritmo_fifo();  //pido tarea fifo
	pthread_mutex_lock(&mutex_workers);
	list_add(data->lista_worker, (void *)(intptr_t)fd_cliente);
	log_info(logger, "workers en cola: %d", list_size(data->lista_worker));
	pthread_mutex_unlock(&mutex_workers);

>>>>>>> Stashed changes
	char buffer[64];
	while (1)
	{
		int bytes = read(fd_cliente, buffer, sizeof(buffer));

		if (bytes == 0)
		{ // bytes = 0 --> cliente cerro conexion
			pthread_mutex_lock(&mutex_workers);
			list_remove_element(data->lista_worker, (void *)(intptr_t)fd_cliente);
			pthread_mutex_unlock(&mutex_workers);
<<<<<<< Updated upstream
			log_info(logger, "Se desconecta el worker %d - se finaliza la Query id (falta decir que query tiene asignada), cantidad total de Workers %d", fd_cliente, list_size(data->lista_worker));
			close(fd_cliente); //cierra el socket
		} 
		else
		if(bytes < 0) {  //bytes < 0 --> hubo un error
			if(errno == EAGAIN  ||  errno == EWOULDBLOCK)  //Si el error es EAGAIN o EWOULDBLOCK, el socket esta en modo no bloqueante --> no hay datos
			continue;
=======

			log_info(logger, "Worker desconectado, eliminado de la lista");
			close(fd_cliente); // cierra el socket
>>>>>>> Stashed changes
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

t_tarea *recibir_tarea(int socket_master)
{
	t_tarea *tarea = malloc(sizeof(t_tarea));

	// Recibir prioridad
	recv(socket_master, &(tarea->prioridad), sizeof(int), MSG_WAITALL);

	// Recibir fd_socket
	recv(socket_master, &(tarea->fd_socket), sizeof(int), MSG_WAITALL);

	// Recibir longitud del string
	int len;
	recv(socket_master, &len, sizeof(int), MSG_WAITALL);

	// Reservar memoria y recibir string
	tarea->file_path = malloc(len);
	recv(socket_master, tarea->file_path, len, MSG_WAITALL);

<<<<<<< Updated upstream
    return tarea;
}Pc
=======
	// Recibir contador de programa
	recv(socket_master, &(tarea->pc), sizeof(int), MSG_WAITALL);

	return tarea;
}
>>>>>>> Stashed changes

int enviar_tarea(int socket_worker, t_tarea *tarea)
{
	int ret;

	// Mandamos prioridad
	ret = send(socket_worker, &(tarea->prioridad), sizeof(int), 0);

	if (ret <= 0)
	{
		return -1;
	}

	// Mandamos fd_socket
	ret = send(socket_worker, &(tarea->fd_socket), sizeof(int), 0);
	if (ret <= 0)
	{
		return -1;
	}

	// Mandamos string: primero la longitud, luego el contenido
	int len = strlen(tarea->file_path) + 1; // +1 para '\0'

	ret = send(socket_worker, &len, sizeof(int), 0);
	if (ret <= 0)
	{
		return -1;
	}

	ret = send(socket_worker, tarea->file_path, len, 0);
	if (ret <= 0)
	{
		return -1;
	}

	// Mandamos contador de programa
	ret = send(socket_worker, &(tarea->pc), sizeof(int), 0);
	if (ret <= 0)
	{
		return -1;
	}

	return 0; // todo OK
}

// funcion de los algoritmos de planificacion

/*

t_tarea* algoritmo_planificacion(char* algoritmo, t_list* lista_tareas) {
	if(strcmp(algoritmo, "FIFO") == 0) {
		return algoritmo_fifo();
	} else {
		log_warning(logger, "Algoritmo de planificación desconocido. Usando FIFO por defecto.");
		return algoritmo_fifo();
	}
}
*/

// funcion de los algoritmos de planificacion para MULTIPLES

// socket para CADA Worker y para CADA Query Control

// utilizo hilos para manejar varios sockets al mismo tiempo

t_tarea *algoritmo_fifo(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	pthread_mutex_lock(&mutex_tareas);
	if (list_size(data->lista_tareas) == 0)
	{
		pthread_mutex_unlock(&mutex_tareas);
		return NULL;
	}

	t_tarea *tarea = list_remove(data->lista_tareas, 0);
	pthread_mutex_unlock(&mutex_tareas);
	return tarea;
}

<<<<<<< Updated upstream
// comparador de prioridades para el aging 

bool prioridad_menor(void* tarea1, void* tarea2) {
	t_tarea* tarea_1 = (t_tarea*) tarea1; 
	t_tarea* tarea_2 = (t_tarea*) tarea2; 
	return tarea_1->prioridad <= tarea_2->prioridad; 
}

t_tarea* algoritmo_aging(void* arg) {
	t_attend_client_data *data = (t_attend_client_data *)arg;
	pthread_mutex_lock(&mutex_tareas);
	if(list_size(data->lista_tareas) == 0) {
		pthread_mutex_unlock(&mutex_tareas);
		return NULL;
	}
	list_sorted(data->lista_tareas, prioridad_menor); 
	t_tarea* tarea = list_remove(data->lista_tareas, 0);
	pthread_mutex_unlock(&mutex_tareas);
	return tarea;
}

=======
>>>>>>> Stashed changes
// A traves de este hilo, saco tareas de la cola y asigno a los Workers (reparto tareas)

void *planificador(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	if (strcmp(data->algoritmo, "FIFO") == 0)
	{
		while (1)
		{
			pthread_mutex_lock(&mutex_tareas);
			while (list_size(data->lista_tareas) == 0)
			{
				pthread_cond_wait(&cond_tareas, &mutex_tareas);
			}
		}
<<<<<<< Updated upstream
	} 
=======
>>>>>>> Stashed changes

		pthread_mutex_lock(&mutex_workers);
		if (list_size(data->lista_worker) == 0)
		{
			pthread_mutex_unlock(&mutex_workers);
			t_tarea *tarea = algoritmo_fifo((void *)data);
			pthread_mutex_lock(&mutex_tareas);
			list_add_in_index(data->lista_tareas, 0, tarea); // reencola la tarea al inicio
			pthread_mutex_unlock(&mutex_tareas);
			sleep(1); // espera antes de volver a intentar
		}

		t_tarea *tarea = algoritmo_fifo((void *)data);

		int socket_worker = (int)(intptr_t)list_remove(data->lista_worker, 0);

		if (enviar_tarea(socket_worker, tarea) != 0)
		{
			log_error(logger, "Worker %d desconectado, se elimina de la lista", socket_worker);
			close(socket_worker);
			free(tarea->file_path);
			free(tarea);
			return NULL;
		}
		pthread_mutex_unlock(&mutex_workers);

		enviar_tarea(socket_worker, tarea);
		log_info(logger, "Tarea %s enviada al Worker %d", tarea->file_path, socket_worker);

		// Vuelve a estar disponible el worker
		pthread_mutex_lock(&mutex_workers);
		list_add(data->lista_worker, (void *)(intptr_t)socket_worker);
		pthread_mutex_unlock(&mutex_workers);

		free(tarea->file_path);
		free(tarea);
<<<<<<< Updated upstream
		return NULL; 
	}
	pthread_mutex_unlock(&mutex_workers);

	enviar_tarea(socket_worker, tarea);
	log_info(logger, "File de tarea enviada %s", tarea->file_path); 
	log_info(logger, "Se envia la Query %d (prioridad: %d) enviada al Worker %d", tarea->fd_socket, tarea->prioridad, socket_worker);


	//Vuelve a estar disponible el worker
	pthread_mutex_lock(&mutex_workers);
	list_add(data->lista_worker, (void*)(intptr_t)socket_worker);
	pthread_mutex_unlock(&mutex_workers);

	free(tarea->file_path);
	free(tarea);

	}
	// caso algoritmo de planificacion es aging 
	else if(strcmp(data->algoritmo, "AGING") == 0) {
		while(1) {
			pthread_mutex_lock(&mutex_tareas);
			while(list_size(data->lista_tareas) == 0) {
   				pthread_cond_wait(&cond_tareas, &mutex_tareas);
			}
		}
	pthread_mutex_lock(&mutex_workers);
	if(list_size(data->lista_worker) == 0) {
		pthread_mutex_unlock(&mutex_workers);
		t_tarea* tarea = algoritmo_aging((void *)data); 
		pthread_mutex_lock(&mutex_tareas);
		list_add_in_index(data->lista_tareas, 0, tarea);  //reencola la tarea al inicio
		pthread_mutex_unlock(&mutex_tareas);
		sleep(1); //espera antes de volver a intentar 
	}

	t_tarea* tarea = algoritmo_aging((void *)data); 

	int socket_worker = (int)(intptr_t)list_remove(data->lista_worker, 0);

	
	
	if(enviar_tarea(socket_worker, tarea) != 0) {
		log_error(logger, "Worker %d desconectado, se elimina de la lista", socket_worker);
		close(socket_worker);
		free(tarea->file_path);
		free(tarea);
		return NULL; 
	}
	pthread_mutex_unlock(&mutex_workers);

	enviar_tarea(socket_worker, tarea);
	log_info(logger, "File de tarea enviada %s", tarea->file_path); 
	log_info(logger, "Se envia la Query %d (prioridad: %d) enviada al Worker %d", tarea->fd_socket, tarea->prioridad, socket_worker);


	//Vuelve a estar disponible el worker
	pthread_mutex_lock(&mutex_workers);
	list_add(data->lista_worker, (void*)(intptr_t)socket_worker);
	pthread_mutex_unlock(&mutex_workers);

	free(tarea->file_path);
	free(tarea);

=======
>>>>>>> Stashed changes
	}

	return NULL;
}

<<<<<<< Updated upstream

/*
void desalojo_master() {
	// si el algoritmo es RR, se envia una señal de desalojo a los workers cada cierto tiempo 
	// que es el tiempo de desalojo configurado en el archivo de config del master 
	send_signal_to_workers();
	recv_PC();
	// si el algoritmo es FIFO o AGING, no se hace nada 
}
*/
/*
void desalojo_worker() {
	recv_desalojo(); 
	send_PC;
	// si el algoritmo es RR, el worker debe interrumpir la tarea que esta ejecutando y volver a la espera de una nueva tarea 
	// si el algoritmo es FIFO o AGING, no se hace nada 
}

thread --> worker --> desalojo --> otra tarea 

thread --> master --> PC --> ejecutas la tarea desde Pc mandado 


ejecucion(tarea->PC) 


// master tiene que estar al tanto de caso de error leyendo la query o en caso de terminarse la query  

output de la query al query control 



*/
//QUERY --> (cola de tareas FIFO) --> PLANIFICADOR --> (lista de Workers) --> WORKERSSS
=======
// QUERY --> (cola de tareas FIFO) --> PLANIFICADOR --> (lista de Workers) --> WORKERSSS
>>>>>>> Stashed changes
