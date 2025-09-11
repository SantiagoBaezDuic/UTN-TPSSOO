#include "utils.h"
#include <commons/error.h>
#include <commons/log.h> 
#include <commons/config.h>
#include <readline/readline.h>

enum { QUERY_CONTROL = 0, WORKER = 1 };

void* serializar_paquete(t_paquete* paquete, int bytes)
{
	void * magic = malloc(bytes);
	int desplazamiento = 0;

	memcpy(magic + desplazamiento, &(paquete->codigo_operacion), sizeof(int));
	desplazamiento+= sizeof(int);
	memcpy(magic + desplazamiento, &(paquete->buffer->size), sizeof(int));
	desplazamiento+= sizeof(int);
	memcpy(magic + desplazamiento, paquete->buffer->stream, paquete->buffer->size);
	desplazamiento+= paquete->buffer->size;

	return magic;
}

int crear_conexion(char *ip, char* puerto)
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

void enviar_mensaje(char* mensaje, int socket_cliente)
{
	t_paquete* paquete = malloc(sizeof(t_paquete));

	paquete->codigo_operacion = MENSAJE;
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = strlen(mensaje) + 1;
	paquete->buffer->stream = malloc(paquete->buffer->size);
	memcpy(paquete->buffer->stream, mensaje, paquete->buffer->size);

	int bytes = paquete->buffer->size + 2*sizeof(int);

	void* a_enviar = serializar_paquete(paquete, bytes);

	send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
	eliminar_paquete(paquete);
}


void crear_buffer(t_paquete* paquete)
{
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = 0;
	paquete->buffer->stream = NULL;
}

t_paquete* crear_paquete(void)
{
	t_paquete* paquete = malloc(sizeof(t_paquete));
	paquete->codigo_operacion = PAQUETE;
	crear_buffer(paquete);
	return paquete;
}

void agregar_a_paquete(t_paquete* paquete, void* valor, int tamanio)
{
	paquete->buffer->stream = realloc(paquete->buffer->stream, paquete->buffer->size + tamanio + sizeof(int));

	memcpy(paquete->buffer->stream + paquete->buffer->size, &tamanio, sizeof(int));
	memcpy(paquete->buffer->stream + paquete->buffer->size + sizeof(int), valor, tamanio);

	paquete->buffer->size += tamanio + sizeof(int);
}

void enviar_paquete(t_paquete* paquete, int socket_cliente)
{
	int bytes = paquete->buffer->size + 2*sizeof(int);
	void* a_enviar = serializar_paquete(paquete, bytes);

	send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
}

void eliminar_paquete(t_paquete* paquete)
{
	free(paquete->buffer->stream);
	free(paquete->buffer);
	free(paquete);
}

void liberar_conexion(int socket_cliente)
{
	close(socket_cliente);
}


t_log* iniciar_logger(void)
{
	t_log* nuevo_logger = NULL;

	return nuevo_logger;
}

t_config* iniciar_config(void)
{
	t_config* nuevo_config = NULL;

	return nuevo_config;
}

void terminar_programa(int conexion, t_log* logger, t_config* config)
{
	config_destroy(config); 
	log_destroy(logger); 
	close(conexion); 
} 

void paquete(int conexion)
{
	char* leido;
	t_paquete* paquete;
	paquete = NULL; 


	leido = readline("> ");
	if (strcmp(leido, "\0")) {
		// cambie el & del leido y cambie el sizeof por un strlen
		int bytes = send(conexion, leido, strlen(leido) + 1, 0);
		if(bytes == -1) {
			printf("fallo el envio del paquete"); 
		}
	}
	free(leido); 
	free(paquete); 
}

// parte servidor 

t_log* logger;

int iniciar_servidor(void)
{

	int socket_servidor;
	struct addrinfo hints, *servinfo; //Borre un *p

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

	int error = getaddrinfo(NULL, PUERTO, &hints, &servinfo);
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
	if(recv(socket_cliente, &cod_op, sizeof(int), MSG_WAITALL) > 0)
		return cod_op;
	else
	{
		close(socket_cliente);
		return -1;
	}
}

void* recibir_buffer(int* size, int socket_cliente)
{
	void * buffer;

	recv(socket_cliente, size, sizeof(int), MSG_WAITALL);
	buffer = malloc(*size);
	recv(socket_cliente, buffer, *size, MSG_WAITALL);

	return buffer;
}

void recibir_mensaje(int socket_cliente)
{
	int size;
	char* buffer = recibir_buffer(&size, socket_cliente);
	log_info(logger, "Me llego el mensaje %s", buffer);
	free(buffer);
}

t_list* recibir_paquete(int socket_cliente)
{
	int size;
	int desplazamiento = 0;
	void * buffer;
	t_list* valores = list_create();
	int tamanio;

	buffer = recibir_buffer(&size, socket_cliente);
	while(desplazamiento < size)
	{
		memcpy(&tamanio, buffer + desplazamiento, sizeof(int));
		desplazamiento+=sizeof(int);
		char* valor = malloc(tamanio);
		memcpy(valor, buffer+desplazamiento, tamanio);
		desplazamiento+=tamanio;
		list_add(valores, valor);
	}
	free(buffer);
	return valores;
}

// funciones para el log_level 

t_log_level parse_level(char* level_str) {
    if (strcmp(level_str, "INFO") == 0) return LOG_LEVEL_INFO;
    if (strcmp(level_str, "DEBUG") == 0) return LOG_LEVEL_DEBUG;
    if (strcmp(level_str, "ERROR") == 0) return LOG_LEVEL_ERROR;
    if (strcmp(level_str, "TRACE") == 0) return LOG_LEVEL_TRACE;
    if (strcmp(level_str, "WARNING") == 0) return LOG_LEVEL_WARNING;
    return LOG_LEVEL_INFO; // default
} 

// funciones de atender cliente

void* atender_cliente(void* arg) {
	t_log *logger = log_create("master.log", "TEST_LOG", 1, LOG_LEVEL_INFO);
    int fd_cliente = *((int*)arg);
    int tipo;
    recv(fd_cliente, &tipo, sizeof(tipo), 0);
	log_info(logger, "Se conecto un cliente de tipo %d", tipo);
	log_destroy(logger);
	close(fd_cliente);
    /* if (tipo == QUERY_CONTROL) {
		t_list* lista = recibir_paquete(fd_cliente);
		char* archivo_query = list_get(lista, 1);
		solicitar_worker(archivo_query); 
    } else if (tipo == WORKER) {
		// lógica para worker
    }
    // ...
	log_destroy(logger);
    close(fd_cliente);
    free(arg); */
    return NULL;
}

/*
t_paquete* deserializar_paquete(int socket_fd) {
    t_paquete* paquete = malloc(sizeof(t_paquete));

    // 1. Recibir el código de operación
    recv(socket_fd, &(paquete->codigo_operacion), sizeof(int), MSG_WAITALL);

    // 2. Recibir el tamaño del buffer
    recv(socket_fd, &(paquete->buffer->size), sizeof(int), MSG_WAITALL);

    // 3. Reservar memoria para el buffer
    paquete->buffer = malloc(paquete->buffer->size);

    // 4. Recibir el contenido del buffer
    recv(socket_fd, paquete->buffer, paquete->buffer->size, MSG_WAITALL);

    return paquete;
}

*/