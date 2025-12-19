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

// Forward declarations para funciones estáticas
static void registrar_worker_ejecutando(int socket, int tarea_id, int tarea_prioridad, int fd_query_control, bool *qc_desconectado);
static void remover_worker_ejecutando(int socket);
static void actualizar_prioridad_ejecutando(int tarea_id, int nueva_prioridad);
static void *enviar_tarea_a_worker(t_attend_client_data *arg, t_tarea *tarea, int socket_worker);
static void limpiar_reservas_worker(t_list *lista_tareas, int socket_worker);
static void verificar_qc_desconectados(t_log *logger);

// Forward declaration para función de comparación
bool prioridad_menor(void *tarea1, void *tarea2);

void *serializar_paquete(t_paquete *paquete, int bytes)
{
	CHECK_NULL(paquete, "paquere NULL");
    CHECK_NULL(paquete -> buffer, "paquete -> buffer NULL");    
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

    int res = getaddrinfo(ip, puerto, &hints, &server_info);
    if(res != 0)
    {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(res));
        exit(EXIT_FAILURE);
    }

	// getaddrinfo(ip, puerto, &hints, &server_info);

	// Ahora vamos a crear el socket.
	/*int socket_cliente = 0;
	// cambie NULL por ip
	int error = getaddrinfo(ip, puerto, &hints, &server_info);
	error_show("%s", strerror(error)); */

	int socket_cliente = socket(server_info->ai_family,
							server_info->ai_socktype,
							server_info->ai_protocol);
    
    CHECK_NEG1(socket_cliente, "socket");

    CHECK_NEG1(connect(socket_cliente, server_info->ai_addr, server_info->ai_addrlen),"connect");

	// Ahora que tenemos el socket, vamos a conectarlo
    
	

	freeaddrinfo(server_info);

	return socket_cliente;
}

void enviar_mensaje(char *mensaje, int socket_cliente)
{
    CHECK_NULL(mensaje, "mensaje NULL");

    t_paquete *paquete = malloc(sizeof(t_paquete));
    CHECK_NULL(paquete, "malloc paquete");

    paquete->codigo_operacion = MENSAJE;
    paquete->buffer = malloc(sizeof(t_buffer));
    CHECK_NULL(paquete->buffer, "malloc paquete->buffer");

    paquete->buffer->size = strlen(mensaje) + 1;

    paquete->buffer->stream = malloc(paquete->buffer->size);
    CHECK_NULL(paquete->buffer->stream, "malloc buffer->stream");

    memcpy(paquete->buffer->stream, mensaje, paquete->buffer->size);

    int bytes = paquete->buffer->size + 2 * sizeof(int);

    void *a_enviar = serializar_paquete(paquete, bytes);
    CHECK_NULL(a_enviar, "serializar_paquete");

    CHECK_NEG1(send(socket_cliente, a_enviar, bytes, 0), "send mensaje");

    free(a_enviar);
    eliminar_paquete(paquete);
}

void crear_buffer(t_paquete *paquete)
{
    CHECK_NULL(paquete, "paquete NULL");
    paquete->buffer = malloc(sizeof(t_buffer));
    CHECK_NULL(paquete->buffer, "malloc buffer");

    paquete->buffer->size = 0;
    paquete->buffer->stream = NULL;
}

t_paquete *crear_paquete(void)
{
    t_paquete *paquete = malloc(sizeof(t_paquete));
    CHECK_NULL(paquete, "malloc paquete");

    paquete->codigo_operacion = PAQUETE;
    crear_buffer(paquete);
    return paquete;
}
void agregar_a_paquete(t_paquete *paquete, void *valor, int tamanio)
{
    CHECK_NULL(paquete, "paquete NULL");
    CHECK_NULL(paquete->buffer, "paquete->buffer NULL");

    paquete->buffer->stream = realloc(paquete->buffer->stream,
                                      paquete->buffer->size + tamanio + sizeof(int));
    CHECK_NULL(paquete->buffer->stream, "realloc agregar_a_paquete");

    memcpy(paquete->buffer->stream + paquete->buffer->size, &tamanio, sizeof(int));
    memcpy(paquete->buffer->stream + paquete->buffer->size + sizeof(int), valor, tamanio);

    paquete->buffer->size += tamanio + sizeof(int);
}

void enviar_paquete(t_paquete *paquete, int socket_cliente)
{
    CHECK_NULL(paquete, "paquete NULL");

    int bytes = paquete->buffer->size + 2 * sizeof(int);
    void *a_enviar = serializar_paquete(paquete, bytes);
    CHECK_NULL(a_enviar, "serializar_paquete");

    CHECK_NEG1(send(socket_cliente, a_enviar, bytes, 0), "send paquete");

    free(a_enviar);
}

void eliminar_paquete(t_paquete *paquete)
{
    if (!paquete)
        return;

    if (paquete->buffer)
    {
        free(paquete->buffer->stream);
        free(paquete->buffer);
    }
    free(paquete);
}

void liberar_conexion(int socket_cliente)
{
    CHECK_NEG1(close(socket_cliente), "close conexion");
}

t_log *iniciar_logger(void)
{
    return NULL;
}

t_config *iniciar_config(void)
{
    return NULL;
}

void terminar_programa(int conexion, t_log *logger, t_config *config)
{
    if (config)
        config_destroy(config);
    if (logger)
        log_destroy(logger);

    if (conexion >= 0)
        close(conexion);
}

void paquete(int conexion)
{
    char *leido;
    t_paquete *paquete;
    paquete = NULL;

    leido = readline("> ");
    CHECK_NULL(leido, "readline");

    if (strcmp(leido, "\0"))
    {
        int bytes = send(conexion, leido, strlen(leido) + 1, 0);
        CHECK_NEG1(bytes, "send paquete()");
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
    struct addrinfo hints, *servinfo;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    int res = getaddrinfo(NULL, puerto_a_usar, &hints, &servinfo);
    if (res != 0)
    {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(res));
        exit(EXIT_FAILURE);
    }

    socket_servidor = socket(servinfo->ai_family,
                             servinfo->ai_socktype,
                             servinfo->ai_protocol);
    CHECK_NEG1(socket_servidor, "socket servidor");

    CHECK_NEG1(setsockopt(socket_servidor, SOL_SOCKET, SO_REUSEPORT, &(int){1}, sizeof(int)),
               "setsockopt");

    CHECK_NEG1(bind(socket_servidor, servinfo->ai_addr, servinfo->ai_addrlen),
               "bind");

    CHECK_NEG1(listen(socket_servidor, SOMAXCONN), "listen");

    freeaddrinfo(servinfo);
    return socket_servidor;
}

int esperar_cliente(int socket_servidor)
{
    int socket_cliente = accept(socket_servidor, NULL, NULL);
    CHECK_NEG1(socket_cliente, "accept");

    t_log *logger = log_create("tp.log", "log", 1, LOG_LEVEL_INFO);
    if (logger)
    {
        log_debug(logger, "Se conecto un cliente!");
        log_destroy(logger);
    }

    return socket_cliente;
}

int recibir_operacion(int socket_cliente)
{
    int cod_op;
    int ret = recv(socket_cliente, &cod_op, sizeof(int), MSG_WAITALL);

    if (ret == -1)
    {
        perror("recv recibir_operacion");
        close(socket_cliente);
        return -1;
    }
    else if (ret == 0)
    {
        close(socket_cliente);
        return -1;
    }

    return cod_op;
}

void *recibir_buffer(int *size, int socket_cliente)
{
    int ret = recv(socket_cliente, size, sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv tamaño buffer");

    void *buffer = malloc(*size);
    CHECK_NULL(buffer, "malloc recibir_buffer");

    ret = recv(socket_cliente, buffer, *size, MSG_WAITALL);
    CHECK_NEG1(ret, "recv contenido buffer");

    return buffer;
}

void recibir_mensaje(int socket_cliente)
{
    int size;
    char *buffer = recibir_buffer(&size, socket_cliente);
    CHECK_NULL(buffer, "buffer recibir_mensaje");

    log_debug(logger, "Me llego el mensaje %s", buffer);
    free(buffer);
}

t_list *recibir_paquete(int socket_cliente)
{
    int size;
    int desplazamiento = 0;
    void *buffer = recibir_buffer(&size, socket_cliente);
    CHECK_NULL(buffer, "buffer recibir_paquete");

    t_list *valores = list_create();
    CHECK_NULL(valores, "list_create recibir_paquete");

    int tamanio;

    while (desplazamiento < size)
    {
        memcpy(&tamanio, buffer + desplazamiento, sizeof(int));
        desplazamiento += sizeof(int);

        char *valor = malloc(tamanio);
        CHECK_NULL(valor, "malloc valor recibir_paquete");

        memcpy(valor, buffer + desplazamiento, tamanio);
        desplazamiento += tamanio;

        list_add(valores, valor);
    }

    free(buffer);
    return valores;
}

// nivel del log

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
    return LOG_LEVEL_INFO; //default
}

// funciones de atender cliente

pthread_cond_t cond_tareas = PTHREAD_COND_INITIALIZER;
pthread_mutex_t mutex_tareas = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_workers = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_queries = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_ejecutando = PTHREAD_MUTEX_INITIALIZER;

// Lista global de workers en ejecución
t_list *workers_ejecutando = NULL;

// =====================================================================
// IMPLEMENTACIÓN ANTERIOR (COMENTADA) - Múltiples hilos causaban race conditions
// =====================================================================

/*
// COMENTADO: aging_thread - Ahora el aging se maneja en el planificador unificado
void *aging_thread(t_attend_client_data *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    
    while (1)
    {
        usleep(data->tiempo * 1000);

        pthread_mutex_lock(&mutex_tareas);
        
        // Si no hay tareas pendientes, terminar el aging
        if (list_size(data->lista_tareas) == 0)
        {
            pthread_mutex_unlock(&mutex_tareas);
            log_debug(data->logger, "Aging terminado: no hay tareas pendientes");
            free(data);
            return NULL;
        }
        
        // Verificar si la tarea sigue en la lista de tareas pendientes
        bool tarea_encontrada = false;
        for (int i = 0; i < list_size(data->lista_tareas); i++)
        {
            t_tarea *t = list_get(data->lista_tareas, i);
            if (t && t->Id == data->tarea->Id)
            {
                tarea_encontrada = true;
                break;
            }
        }
        
        // Si la tarea ya no está en la lista, fue asignada a un worker
        if (!tarea_encontrada)
        {
            pthread_mutex_unlock(&mutex_tareas);
            log_debug(data->logger, "Aging terminado: tarea %d fue asignada a un worker", data->tarea->Id);
            free(data);
            return NULL;
        }
        
        // Reducir prioridad solo si es > 0
        if (data->tarea->prioridad > 0 && data->tiempo > 0)
        {
            int prioridad_anterior = data->tarea->prioridad;
            data->tarea->prioridad -= 1;
            // Log obligatorio: Cambio de prioridad
            log_info(data->logger, "##%d Cambio de prioridad: %d - %d", data->tarea->Id, prioridad_anterior, data->tarea->prioridad);
        }
        
        pthread_mutex_unlock(&mutex_tareas);
        
        // Si llegó a prioridad 0, terminar
        if (data->tarea->prioridad == 0)
        {
            log_debug(data->logger, "Aging terminado: tarea %d alcanzó prioridad 0", data->tarea->Id);
            free(data);
            return NULL;
        }
    }

    return NULL;
}
*/

void *atender_query(t_attend_client_data *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    t_tarea *solicitud = recibir_query_request(fd_cliente);

    if (solicitud == NULL)
    {
        log_error(logger, "Error al recibir solicitud");
        close(fd_cliente);
        free(data);
        return NULL;
    }

    solicitud->Id = arg->Id;
    solicitud->PC = 0;
    solicitud->fd_socket = fd_cliente;
    solicitud->worker_reservado = -1;  // No reservada inicialmente

    // Asignar a lista y loguear DENTRO del mutex para evitar race condition en logs
    pthread_mutex_lock(&mutex_tareas);
    
    // ✅ Log obligatorio: Conexión de Query Control (dentro del mutex para orden correcto)
    log_info(logger, "## Se conecta un Query Control para ejecutar la Query %s con prioridad %d - Id asignado: %d. Nivel multiprocesamiento %d",
             solicitud->file_path,
             solicitud->prioridad,
             solicitud->Id,
             list_size(data->lista_worker));
    
    // FIFO: agregar al final | AGING: agregar al final y luego ordenar
    list_add(data->lista_tareas, solicitud);
    if (strcmp(data->algoritmo, "AGING") == 0) {
        list_sort(data->lista_tareas, prioridad_menor);
    }
    
    list_add_in_index(data->lista_query, 0, (void *)(intptr_t)fd_cliente);
    pthread_cond_signal(&cond_tareas);
    pthread_mutex_unlock(&mutex_tareas);

    log_debug(logger, "Agregada Query %d con prioridad %d a tareas",
             solicitud->Id, solicitud->prioridad);

    // COMENTADO: El aging ahora se maneja en el planificador unificado
    // if (!strcmp(data->algoritmo, "AGING"))
    // {
    //     log_debug(logger, "Iniciando aging para Query %d", solicitud->Id);
    //
    //     t_attend_client_data *data_aging = malloc(sizeof(t_attend_client_data));
    //     CHECK_NULL(data_aging, "malloc aging");
    //
    //     data_aging->tarea = solicitud;
    //     data_aging->tiempo = data->tiempo;
    //     data_aging->logger = data->logger;
    //     data_aging->lista_tareas = data->lista_tareas;
    //     data_aging->Id = solicitud->Id;
    //
    //     pthread_t thread_aging;
    //     CHECK_PTHREAD(pthread_create(&thread_aging, NULL,
    //                                  (void *(*)(void *))aging_thread, data_aging),
    //                   "pthread_create aging");
    //
    //     pthread_detach(thread_aging);
    // }
    
    log_debug(logger, "Hilo atender_query para Query ID %d terminando", solicitud->Id);
    
    free(data);
    return NULL;
}

// void *atender_worker(t_attend_client_data *arg)
// {
// 	t_attend_client_data *data = (t_attend_client_data *)arg;
// 	int fd_cliente = data->socket_cliente;
// 	t_log *logger = data->logger;
// 	// t_tarea* tarea = algoritmo_fifo();  //pido tarea fifo
// 	pthread_mutex_lock(&mutex_workers);
// 	list_add(arg->lista_worker, (void *)(intptr_t)fd_cliente);
// 	pthread_mutex_unlock(&mutex_workers);

// 	pthread_cond_signal(&cond_tareas);

// 	log_info(logger, "Se conecta el worker %d - cantidad total de workers %d", arg->workerId, list_size(data->lista_worker));

// 	char buffer[64];
// 	while (1)
// 	{
// 		int bytes = read(fd_cliente, buffer, sizeof(buffer));

// 		if (bytes == 0)
// 		{ // bytes = 0 --> cliente cerro conexion
// 			pthread_mutex_lock(&mutex_workers);
// 			list_remove_element(arg->lista_worker, (void *)(intptr_t)fd_cliente);
// 			pthread_mutex_unlock(&mutex_workers);
// 			log_info(logger, "Se desconecta el worker %d - se finaliza la Query id (falta decir que query tiene asignada), cantidad total de Workers %d", arg->workerId, list_size(data->lista_worker));
// 			close(fd_cliente); // cierra el socket
// 		}
// 		else if (bytes < 0)
// 		{												 // bytes < 0 --> hubo un error
// 			if (errno == EAGAIN || errno == EWOULDBLOCK) // Si el error es EAGAIN o EWOULDBLOCK, el socket esta en modo no bloqueante --> no hay datos
// 				continue;
// 		}
// 		else
// 		{
// 			pthread_mutex_lock(&mutex_workers);
// 			list_remove_element(arg->lista_worker, (void *)(intptr_t)fd_cliente);
// 			pthread_mutex_unlock(&mutex_workers);

// 			log_error(logger, "Error al leer al worker");
// 			close(fd_cliente);

// 			break;
// 		}
// 	}
// 	free(data);
// 	return NULL;
// }

// ✅ Versión por defecto (puede ser sobrescrita por implementaciones específicas en storage.c)
void *atender_worker_storage_default(void *arg)
{
    t_attend_client_data_storage *data = (t_attend_client_data_storage *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    log_debug(logger, "Atendiendo WORKER - Enviando block_size=%d", data->block_size);

    CHECK_NEG1(send(fd_cliente, &(data->block_size), sizeof(int), 0),
               "send block_size");

    log_debug(logger, "Worker conectado - esperando operaciones...");

    while (1)
    {
        int cod_op;
        int bytes = recv(fd_cliente, &cod_op, sizeof(int), MSG_WAITALL);

        if (bytes <= 0)
        {
            log_debug(logger, "Worker desconectado");
            break;
        }

        log_debug(logger, "Operación recibida del worker: %d", cod_op);
		
		// Reenviar el código de operación al sistema de procesamiento
		// Esto simula una nueva conexión con el código ya leído
		// PROBLEMA: Las funciones atender_* esperan recibir el cod_op también
		// SOLUCIÓN: Necesitamos llamar a las funciones directamente desde storage.c
		// Por ahora, simplemente logueamos y cerramos
		log_warning(logger, "Operación %d recibida pero no procesada (implementar en storage.c)", cod_op);
		break;  // Temporal: salir del loop hasta implementar handlers
	}
	
	CHECK_NEG1(close(fd_cliente), "close worker storage");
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
    
    int cod_op;
    
    // Loop para manejar múltiples NOTIF_READ antes del resultado final
    while (1)
    {
        log_debug(data->logger, "Esperando resultado del Worker (socket %d)...", data->socket_cliente);
        cod_op = recibir_operacion(data->socket_cliente);
        log_debug(data->logger, "Recibido cod_op=%d del Worker", cod_op);
        
        if (cod_op == -1)
        {
            log_info(data->logger, "## Se desconecta el Worker %d - Se finaliza la Query %d - Cantidad total de Workers: %d",
                     data->socket_cliente, data->tarea->Id, list_size(data->lista_worker));
            log_info(data->logger, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: DESCONEXION",
                     data->tarea->Id, data->tarea->prioridad, data->socket_cliente);

            // Notificar al QC de fallo en query por muerte de worker
            int fd_query_control = data->tarea->fd_socket;
            bool qc_desconectado = data->qc_desconectado && *data->qc_desconectado;

            if (!qc_desconectado) {
                int resp = reenviar_resultado_query(fd_query_control, MENSAJE, data->tarea);
                if (resp == 0) {
                    log_debug(data->logger, "Notificado al Query Control de la finalización de la Query %d por desconexión del Worker %d",
                              data->tarea->Id, data->socket_cliente);
                }
            }
            
            // Limpiar cualquier tarea reservada para este worker
            pthread_mutex_lock(&mutex_tareas);
            limpiar_reservas_worker(data->lista_tareas, data->socket_cliente);
            pthread_mutex_unlock(&mutex_tareas);
            
            // Remover de workers_ejecutando
            remover_worker_ejecutando(data->socket_cliente);
            
            close(data->socket_cliente);
            liberar_tarea(data->tarea);
            
            if (data->qc_desconectado) free(data->qc_desconectado);
            
            free(data);
            return NULL;
        }
        
        // Manejar NOTIF_READ
        if (cod_op == NOTIF_READ)
        {
            int query_id;
            int bytes = recv(data->socket_cliente, &query_id, sizeof(int), MSG_WAITALL);
            if (bytes <= 0) {
                log_warning(data->logger, "Error recibiendo query_id de NOTIF_READ");
                continue;
            }
            
            int len_file_tag;
            bytes = recv(data->socket_cliente, &len_file_tag, sizeof(int), MSG_WAITALL);
            if (bytes <= 0) {
                log_warning(data->logger, "Error recibiendo len_file_tag de NOTIF_READ");
                continue;
            }
            
            char *file_tag = malloc(len_file_tag + 1);
            bytes = recv(data->socket_cliente, file_tag, len_file_tag, MSG_WAITALL);
            if (bytes <= 0) {
                free(file_tag);
                continue;
            }
            file_tag[len_file_tag] = '\0';
            
            int tamanio_contenido;
            bytes = recv(data->socket_cliente, &tamanio_contenido, sizeof(int), MSG_WAITALL);
            if (bytes <= 0) {
                free(file_tag);
                continue;
            }
            
            char *contenido = malloc(tamanio_contenido + 1);
            bytes = recv(data->socket_cliente, contenido, tamanio_contenido, MSG_WAITALL);
            if (bytes <= 0) {
                free(file_tag);
                free(contenido);
                continue;
            }
            contenido[tamanio_contenido] = '\0';
            
            log_info(data->logger, "## Se envía un mensaje de lectura de la Query %d en el Worker %d al Query Control",
                     query_id, data->socket_cliente);
            
            if (data->qc_desconectado && *data->qc_desconectado) {
                free(file_tag);
                free(contenido);
                continue;
            }
            
            int fd_query_control = data->tarea->fd_socket;
            int notif_op = NOTIF_READ;
            int send_result = send(fd_query_control, &notif_op, sizeof(int), MSG_NOSIGNAL);
            
            if (send_result <= 0) {
                log_info(data->logger, "## Se desconecta un Query Control. Se finaliza la Query %d con prioridad %d. Nivel multiprocesamiento %d",
                         query_id, data->tarea->prioridad, list_size(data->lista_tareas));
                if (data->qc_desconectado) {
                    *data->qc_desconectado = true;
                }
                free(file_tag);
                free(contenido);
                continue;
            }
            
            send(fd_query_control, &query_id, sizeof(int), MSG_NOSIGNAL);
            send(fd_query_control, &len_file_tag, sizeof(int), MSG_NOSIGNAL);
            send(fd_query_control, file_tag, len_file_tag, MSG_NOSIGNAL);
            send(fd_query_control, &tamanio_contenido, sizeof(int), MSG_NOSIGNAL);
            send(fd_query_control, contenido, tamanio_contenido, MSG_NOSIGNAL);
            
            free(file_tag);
            free(contenido);
            continue;
        }
        
        // Si recibimos resultado final (PAQUETE, MENSAJE, RESPUESTA_DESALOJO), salir del loop
        break;
    }
    
    log_debug(data->logger, "Recibiendo datos de tarea...");
    t_tarea *resultado = recibir_tarea(data->socket_cliente);
    CHECK_NULL(resultado, "recibir_tarea resultado");

    int tarea_id = resultado->Id;
    int resultado_pc = resultado->PC;
    int fd_query_control = data->tarea->fd_socket;
    bool liberar_resultado = true;
    bool qc_desconectado = data->qc_desconectado && *data->qc_desconectado;
    
    // Remover de workers_ejecutando ANTES de procesar
    remover_worker_ejecutando(data->socket_cliente);
    
    if (cod_op == PAQUETE)
    {
        log_info(data->logger, "## Se terminó la Query %d en el Worker %d", tarea_id, data->socket_cliente);
        
        if (qc_desconectado)
        {
            log_debug(data->logger, "QC ya desconectado, descartando resultado de tarea %d", tarea_id);
        }
        else if (reenviar_resultado_query(fd_query_control, cod_op, resultado) != 0)
        {
            log_info(data->logger, "## Se desconecta un Query Control. Se finaliza la Query %d con prioridad %d. Nivel multiprocesamiento %d",
                     tarea_id, resultado->prioridad, list_size(data->lista_tareas));
        }
        
        liberar_resultado = true;
    }
    else if (cod_op == MENSAJE)
    {
        log_debug(data->logger, "Tarea ID %d finalizada con error", tarea_id);
        
        if (qc_desconectado)
        {
            log_debug(data->logger, "QC ya desconectado, descartando resultado de error de tarea %d", tarea_id);
        }
        else if (reenviar_resultado_query(fd_query_control, cod_op, resultado) != 0)
        {
            log_info(data->logger, "## Se desconecta un Query Control. Se finaliza la Query %d con prioridad %d. Nivel multiprocesamiento %d",
                     tarea_id, resultado->prioridad, list_size(data->lista_tareas));
        }
        
        liberar_resultado = true;
    }
    else if (cod_op == RESPUESTA_DESALOJO)
    {
        log_debug(data->logger, "Tarea ID %d fue desalojada en PC %d", tarea_id, resultado_pc);
        
        if (qc_desconectado)
        {
            log_debug(data->logger, "QC desconectado, descartando tarea desalojada %d (no se reencola)", tarea_id);
            liberar_resultado = true;
        }
        else
        {
            // Reencolar la tarea desalojada
            pthread_mutex_lock(&mutex_tareas);
            list_add(data->lista_tareas, resultado);
            pthread_mutex_unlock(&mutex_tareas);
            
            liberar_resultado = false;
            
            // Señalizar que hay una tarea en cola
            pthread_cond_signal(&cond_tareas);
        }
    }
    
    // Devolver worker a la lista de disponibles
    pthread_mutex_lock(&mutex_workers);
    list_add(data->lista_worker, (void *)(intptr_t)data->socket_cliente);
    pthread_mutex_unlock(&mutex_workers);
    
    log_debug(data->logger, "Worker liberado, workers disponibles: %d", list_size(data->lista_worker));
    
    pthread_cond_signal(&cond_tareas);
    
    if (liberar_resultado)
    {
        liberar_tarea(resultado);
    }
    
    liberar_tarea(data->tarea);
    
    if (data->qc_desconectado) free(data->qc_desconectado);
    
    free(data);
    
    return NULL;
}

// COMENTADO: desalojo_worker viejo - Ahora el desalojo se maneja en el planificador unificado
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

/*
// COMENTADO: desalojo_worker con múltiples hilos - Ahora el desalojo se maneja en el planificador unificado
void *desalojo_worker(void *arg)
{
    t_attend_client_data_desalojo *data = (t_attend_client_data_desalojo *)arg;
    
    // Verificar periódicamente, no solo una vez
    while (1)
    {
        if(data->tiempo_desalojo < 0) {
            usleep(10000); // Esperar 10ms si el tiempo de desalojo es negativo
        } else {
            usleep(data->tiempo_desalojo * 1000);
        }
        
        // Primero verificar si la tarea terminó (evita use-after-free)
        if (*data->tarea_completada)
        {
            log_debug(data->logger, "Tarea ID %d completada, terminando hilo de desalojo", data->tarea_id);
            free(data);
            return NULL;
        }
        
        // Verificar si el Query Control se desconectó
        if (data->qc_desconectado && *data->qc_desconectado)
        {
            log_debug(data->logger, "QC desconectado, enviando desalojo a Worker para Query %d", data->tarea_id);
            
            log_info(data->logger, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: DESCONEXION_QC",
                     data->tarea_id, data->tarea_prioridad, data->socket_cliente);
            
            int cod_op = DESALOJO;
            send(data->socket_cliente, &cod_op, sizeof(int), MSG_NOSIGNAL);
            
            free(data);
            return NULL;
        }
        
        // Verificar si la tarea fue reencolada (desalojada)
        pthread_mutex_lock(&mutex_tareas);
        
        bool tarea_reencolada = false;
        for (int i = 0; i < list_size(data->lista_tareas); i++)
        {
            t_tarea *t = list_get(data->lista_tareas, i);
            if (t && t->Id == data->tarea_id)
            {
                tarea_reencolada = true;
                break;
            }
        }
        
        pthread_mutex_unlock(&mutex_tareas);
        
        if (tarea_reencolada)
        {
            log_debug(data->logger, "Tarea ID %d ya fue desalojada, terminando hilo de desalojo", data->tarea_id);
            free(data);
            return NULL;
        }
        
        // Buscar una tarea con mayor prioridad
        pthread_mutex_lock(&mutex_tareas);
        
        t_tarea *tarea_mayor_prioridad = NULL;
        for (int i = 0; i < list_size(data->lista_tareas); i++)
        {
            t_tarea *t = list_get(data->lista_tareas, i);
            if (t && t->prioridad < data->tarea_prioridad)
            {
                tarea_mayor_prioridad = t;
                break;
            }
        }
        
        pthread_mutex_unlock(&mutex_tareas);
        
        if (tarea_mayor_prioridad && data->tiempo_desalojo != 0)
        {
            if (*data->tarea_completada)
            {
                log_debug(data->logger, "Tarea ID %d completó antes de desalojar, terminando hilo", data->tarea_id);
                free(data);
                return NULL;
            }
            
            log_info(data->logger, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: PRIORIDAD",
                     data->tarea_id, data->tarea_prioridad, data->socket_cliente);
            
            int cod_op = DESALOJO;
            int ret = send(data->socket_cliente, &cod_op, sizeof(int), 0);
            
            if (ret <= 0)
            {
                log_error(data->logger, "Error al enviar señal de desalojo al worker");
            }
            
            free(data);
            return NULL;
        }
        
        log_debug(data->logger, "Verificando desalojo: Tarea ID %d (prioridad %d) - sin tareas de mayor prioridad",
                 data->tarea_id, data->tarea_prioridad);
    }
    
    free(data);
    return NULL;
}
*/

// =====================================================================
// NUEVA IMPLEMENTACIÓN: Funciones auxiliares para el planificador unificado
// =====================================================================

// Registrar un worker como ejecutando una tarea
static void registrar_worker_ejecutando(int socket, int tarea_id, int tarea_prioridad, 
                                        int fd_query_control, bool *qc_desconectado) {
    if (!workers_ejecutando) {
        workers_ejecutando = list_create();
    }
    
    t_worker_ejecutando *w = malloc(sizeof(t_worker_ejecutando));
    w->socket = socket;
    w->tarea_id = tarea_id;
    w->tarea_prioridad = tarea_prioridad;
    w->fd_query_control = fd_query_control;
    w->qc_desconectado = qc_desconectado;
    w->desalojo_enviado = false;
    w->tarea_reservada_id = -1;  // Sin tarea reservada inicialmente
    
    pthread_mutex_lock(&mutex_ejecutando);
    list_add(workers_ejecutando, w);
    pthread_mutex_unlock(&mutex_ejecutando);
}

// Remover un worker de la lista de ejecutando
static void remover_worker_ejecutando(int socket) {
    if (!workers_ejecutando) return;
    
    pthread_mutex_lock(&mutex_ejecutando);
    for (int i = 0; i < list_size(workers_ejecutando); i++) {
        t_worker_ejecutando *w = list_get(workers_ejecutando, i);
        if (w && w->socket == socket) {
            list_remove(workers_ejecutando, i);
            free(w);
            break;
        }
    }
    pthread_mutex_unlock(&mutex_ejecutando);
}

// Actualizar prioridad de un worker ejecutando (cuando la tarea en cola sube)
static void actualizar_prioridad_ejecutando(int tarea_id, int nueva_prioridad) {
    if (!workers_ejecutando) return;
    
    pthread_mutex_lock(&mutex_ejecutando);
    for (int i = 0; i < list_size(workers_ejecutando); i++) {
        t_worker_ejecutando *w = list_get(workers_ejecutando, i);
        if (w && w->tarea_id == tarea_id) {
            w->tarea_prioridad = nueva_prioridad;
            break;
        }
    }
    pthread_mutex_unlock(&mutex_ejecutando);
}

// Limpiar reservas de un worker que murió (llamar con mutex_tareas tomado)
static void limpiar_reservas_worker(t_list *lista_tareas, int socket_worker) {
    if (!lista_tareas) return;
    
    for (int i = 0; i < list_size(lista_tareas); i++) {
        t_tarea *t = list_get(lista_tareas, i);
        if (t && t->worker_reservado == socket_worker) {
            t->worker_reservado = -1;  // Liberar la reserva
        }
    }
}

// =====================================================================
// NUEVA IMPLEMENTACIÓN: Enviar tarea a worker (común para FIFO y AGING)
// =====================================================================

static void *enviar_tarea_a_worker(t_attend_client_data *arg, t_tarea *tarea, int socket_worker) {
    if (enviar_tarea(socket_worker, tarea) != 0) {
        log_info(arg->logger, "## Se desconecta el Worker %d - Se finaliza la Query %d - Cantidad total de Workers: %d",
                 socket_worker, tarea->Id, list_size(arg->lista_worker));
        log_info(arg->logger, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: DESCONEXION",
                 tarea->Id, tarea->prioridad, socket_worker);
        close(socket_worker);
        
        // Reencolar la tarea
        pthread_mutex_lock(&mutex_tareas);
        list_add(arg->lista_tareas, tarea);
        pthread_mutex_unlock(&mutex_tareas);
        
        return NULL;
    }

    log_debug(arg->logger, "File de tarea enviada %s", tarea->file_path);
    log_info(arg->logger, "## Se envía la Query %d (%d) al Worker %d", tarea->Id, tarea->prioridad, socket_worker);

    // Flag compartida para indicar desconexión del QC
    bool *qc_desconectado = malloc(sizeof(bool));
    CHECK_NULL(qc_desconectado, "malloc qc_desconectado");
    *qc_desconectado = false;
    
    // Registrar worker como ejecutando
    registrar_worker_ejecutando(socket_worker, tarea->Id, tarea->prioridad, 
                                tarea->fd_socket, qc_desconectado);

    // Solo crear hilo para recibir resultado (NO hilo de desalojo)
    pthread_t hilo_resultado;
    t_attend_client_data_result *resultado_data = malloc(sizeof(t_attend_client_data_result));
    CHECK_NULL(resultado_data, "malloc resultado_data");

    resultado_data->socket_cliente = socket_worker;
    resultado_data->tarea = tarea;
    resultado_data->logger = arg->logger;
    resultado_data->lista_tareas = arg->lista_tareas;
    resultado_data->lista_worker = arg->lista_worker;
    resultado_data->tarea_completada = NULL;  // Ya no se usa
    resultado_data->qc_desconectado = qc_desconectado;
    resultado_data->tiempo = arg->tiempo;
    resultado_data->algoritmo = arg->algoritmo;

    CHECK_PTHREAD(pthread_create(&hilo_resultado, NULL, (void *)recibir_resultado, resultado_data), 
                  "pthread_create recibir_resultado");
    pthread_detach(hilo_resultado);
    
    return NULL;
}

// =====================================================================
// NUEVA IMPLEMENTACIÓN: algoritmo_fifo y algoritmo_aging simplificados
// =====================================================================

void *algoritmo_fifo(t_attend_client_data *arg)
{
    t_tarea *tarea = list_remove(arg->lista_tareas, 0);
    int socket_worker = (int)(intptr_t)list_remove(arg->lista_worker, 0);

    pthread_mutex_unlock(&mutex_workers);
    pthread_mutex_unlock(&mutex_tareas);

    return enviar_tarea_a_worker(arg, tarea, socket_worker);
}

void *algoritmo_aging(t_attend_client_data *arg)
{
    // Obtener el primer worker libre
    int socket_worker = (int)(intptr_t)list_get(arg->lista_worker, 0);
    
    // Ordenar tareas por prioridad
    list_sort(arg->lista_tareas, prioridad_menor);
    
    // Buscar tarea a asignar:
    // 1. Primero buscar si hay una tarea RESERVADA para este worker
    // 2. Si no, buscar la mejor tarea NO reservada
    t_tarea *tarea = NULL;
    int indice_tarea = -1;
    
    // Buscar tarea reservada para este worker
    for (int i = 0; i < list_size(arg->lista_tareas); i++)
    {
        t_tarea *t = list_get(arg->lista_tareas, i);
        if (t && t->worker_reservado == socket_worker)
        {
            tarea = t;
            indice_tarea = i;
            log_debug(arg->logger, "Worker %d tiene tarea %d reservada", socket_worker, t->Id);
            break;
        }
    }
    
    // Si no hay tarea reservada, buscar la mejor tarea NO reservada
    if (!tarea)
    {
        for (int i = 0; i < list_size(arg->lista_tareas); i++)
        {
            t_tarea *t = list_get(arg->lista_tareas, i);
            if (t && t->worker_reservado == -1)  // No reservada para otro worker
            {
                tarea = t;
                indice_tarea = i;
                break;
            }
        }
    }
    
    // Si todas las tareas están reservadas para OTROS workers, no asignar nada
    if (!tarea)
    {
        log_debug(arg->logger, "Worker %d: todas las tareas están reservadas para otros workers", socket_worker);
        pthread_mutex_unlock(&mutex_workers);
        pthread_mutex_unlock(&mutex_tareas);
        return NULL;
    }
    
    // Remover tarea y worker de las listas
    list_remove(arg->lista_tareas, indice_tarea);
    list_remove(arg->lista_worker, 0);
    
    // Limpiar la reserva (ya que estamos asignando)
    tarea->worker_reservado = -1;

    pthread_mutex_unlock(&mutex_workers);
    pthread_mutex_unlock(&mutex_tareas);

    return enviar_tarea_a_worker(arg, tarea, socket_worker);
}

// =====================================================================
// NUEVA IMPLEMENTACIÓN: Planificador Unificado
// =====================================================================

// =====================================================================
// FUNCIÓN AUXILIAR: Verificar desconexiones de QC
// =====================================================================
static void verificar_qc_desconectados(t_log *logger) {
    pthread_mutex_lock(&mutex_ejecutando);
    for (int i = 0; i < list_size(workers_ejecutando); i++)
    {
        t_worker_ejecutando *w = list_get(workers_ejecutando, i);
        if (w && w->qc_desconectado && *w->qc_desconectado && !w->desalojo_enviado)
        {
            log_info(logger, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: DESCONEXION_QC",
                     w->tarea_id, w->tarea_prioridad, w->socket);
            
            w->desalojo_enviado = true;
            
            int cod_op = DESALOJO;
            send(w->socket, &cod_op, sizeof(int), MSG_NOSIGNAL);
        }
    }
    pthread_mutex_unlock(&mutex_ejecutando);
}

// =====================================================================
// PLANIFICADOR FIFO (Simple y sin desalojos)
// =====================================================================
void *planificador_fifo(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    
    // Inicializar lista de workers ejecutando
    if (!workers_ejecutando) {
        workers_ejecutando = list_create();
    }
    
    log_info(data->logger, "Planificador FIFO iniciado");

    while (1)
    {
        pthread_mutex_lock(&mutex_tareas);
        pthread_mutex_lock(&mutex_workers);

        // Verificar desconexiones de QC
        verificar_qc_desconectados(data->logger);

        log_debug(data->logger, "Planificador FIFO: tareas=%d, workers=%d",
                 list_size(data->lista_tareas),
                 list_size(data->lista_worker));

        // Si no hay tareas o workers, esperar
        if (list_size(data->lista_tareas) == 0 || list_size(data->lista_worker) == 0)
        {
            pthread_mutex_unlock(&mutex_workers);
            pthread_cond_wait(&cond_tareas, &mutex_tareas);
            pthread_mutex_unlock(&mutex_tareas);
            continue;
        }

        // FIFO: sacar del principio (orden de llegada)
        algoritmo_fifo(data);
    }

    return NULL;
}

// =====================================================================
// PLANIFICADOR AGING (Con aging, desalojos y reservas)
// =====================================================================
void *planificador_aging(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    
    // Inicializar lista de workers ejecutando
    if (!workers_ejecutando) {
        workers_ejecutando = list_create();
    }
    
    log_info(data->logger, "Planificador AGING iniciado con tiempo=%d", data->tiempo);
    
    // Contador de ticks para aging periódico
    static uint64_t ticks_aging = 0;

    while (1)
    {
        pthread_mutex_lock(&mutex_tareas);
        pthread_mutex_lock(&mutex_workers);

        // =====================================================
        // PASO 1: AGING - Bajar prioridad de tareas EN COLA
        // =====================================================
        if (data->tiempo > 0)
        {
            ticks_aging++;
            
            // Cada ~TIEMPO_AGING iteraciones del loop
            if (ticks_aging % (data->tiempo / 10 + 1) == 0)
            {
                bool hubo_cambios = false;
                for (int i = 0; i < list_size(data->lista_tareas); i++)
                {
                    t_tarea *t = list_get(data->lista_tareas, i);
                    if (t && t->prioridad > 0)
                    {
                        int prio_anterior = t->prioridad;
                        t->prioridad--;
                        log_info(data->logger, "##%d Cambio de prioridad: %d - %d",
                                 t->Id, prio_anterior, t->prioridad);
                        hubo_cambios = true;
                    }
                }
                
                // Reordenar si hubo cambios de prioridad
                if (hubo_cambios) {
                    list_sort(data->lista_tareas, prioridad_menor);
                }
            }
        }

        // =====================================================
        // PASO 2: Verificar desconexiones de QC
        // =====================================================
        verificar_qc_desconectados(data->logger);

        // =====================================================
        // PASO 3: DESALOJO - Verificar si hay que desalojar workers
        // =====================================================
        if (list_size(data->lista_tareas) > 0)
        {
            // Buscar la mejor tarea NO reservada para otro worker
            // (La lista ya está ordenada por prioridad)
            t_tarea *mejor_tarea = NULL;
            for (int i = 0; i < list_size(data->lista_tareas); i++)
            {
                t_tarea *t = list_get(data->lista_tareas, i);
                if (t && t->worker_reservado == -1)  // Solo tareas no reservadas
                {
                    mejor_tarea = t;
                    break;
                }
            }
            
            if (mejor_tarea)
            {
                pthread_mutex_lock(&mutex_ejecutando);
                
                // Buscar el worker ejecutando con PEOR prioridad (mayor número)
                t_worker_ejecutando *peor_worker = NULL;
                
                for (int i = 0; i < list_size(workers_ejecutando); i++)
                {
                    t_worker_ejecutando *w = list_get(workers_ejecutando, i);
                    if (w && !w->desalojo_enviado)
                    {
                        // Si la mejor tarea en cola tiene mejor prioridad que este worker
                        if (mejor_tarea->prioridad < w->tarea_prioridad)
                        {
                            if (!peor_worker || w->tarea_prioridad > peor_worker->tarea_prioridad)
                            {
                                peor_worker = w;
                            }
                        }
                    }
                }
                
                // Si encontramos un worker para desalojar
                if (peor_worker)
                {
                    log_info(data->logger, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: PRIORIDAD",
                             peor_worker->tarea_id, peor_worker->tarea_prioridad, peor_worker->socket);
                    
                    // RESERVAR la tarea para este worker
                    mejor_tarea->worker_reservado = peor_worker->socket;
                    log_debug(data->logger, "Tarea %d reservada para Worker %d", 
                              mejor_tarea->Id, peor_worker->socket);
                    
                    // Marcar como desalojo enviado para no enviar múltiples veces
                    peor_worker->desalojo_enviado = true;
                    
                    // Enviar señal de desalojo
                    int cod_op = DESALOJO;
                    send(peor_worker->socket, &cod_op, sizeof(int), MSG_NOSIGNAL);
                }
                
                pthread_mutex_unlock(&mutex_ejecutando);
            }
        }

        // =====================================================
        // PASO 4: ASIGNACIÓN - Asignar tareas a workers libres
        // =====================================================
        log_debug(data->logger, "Planificador AGING: tareas=%d, workers=%d",
                 list_size(data->lista_tareas),
                 list_size(data->lista_worker));

        // Si no hay tareas o workers, esperar con timeout para aging periódico
        if (list_size(data->lista_tareas) == 0 || list_size(data->lista_worker) == 0)
        {
            pthread_mutex_unlock(&mutex_workers);
            
            // Esperar con timeout para poder hacer aging periódicamente
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 50000000;  // 50ms timeout
            if (ts.tv_nsec >= 1000000000) {
                ts.tv_sec++;
                ts.tv_nsec -= 1000000000;
            }
            
            pthread_cond_timedwait(&cond_tareas, &mutex_tareas, &ts);
            pthread_mutex_unlock(&mutex_tareas);
            continue;
        }

        log_debug(data->logger, "Planificador AGING asignando tarea...");

        // Asignar con prioridad y reservas
        algoritmo_aging(data);
        
        // Nota: Los mutex ya fueron liberados por algoritmo_aging
    }

    return NULL;
}

// =====================================================================
// SELECTOR DE PLANIFICADOR (wrapper para compatibilidad)
// =====================================================================
void *planificador(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    
    if (strcmp(data->algoritmo, "FIFO") == 0) {
        return planificador_fifo(arg);
    } else if (strcmp(data->algoritmo, "AGING") == 0) {
        return planificador_aging(arg);
    } else {
        log_error(data->logger, "Algoritmo desconocido: %s. Usando FIFO por defecto.", data->algoritmo);
        return planificador_fifo(arg);
    }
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

    int cod_op = TAREA;
    ret = send(socket_worker, &cod_op, sizeof(int), 0);
    CHECK_NEG1(ret, "send cod_op TAREA");

    ret = send(socket_worker, &(tarea->prioridad), sizeof(int), 0);
    CHECK_NEG1(ret, "send prioridad tarea");

    ret = send(socket_worker, &(tarea->fd_socket), sizeof(int), 0);
    CHECK_NEG1(ret, "send fd_socket tarea");

    ret = send(socket_worker, &(tarea->Id), sizeof(int), 0);
    CHECK_NEG1(ret, "send Id tarea");

    ret = send(socket_worker, &(tarea->PC), sizeof(int), 0);
    CHECK_NEG1(ret, "send PC tarea");

    int len = strlen(tarea->file_path) + 1;

    ret = send(socket_worker, &len, sizeof(int), 0);
    CHECK_NEG1(ret, "send len file_path");

    ret = send(socket_worker, tarea->file_path, len, 0);
    CHECK_NEG1(ret, "send file_path");

    return 0;
}



t_tarea *recibir_tarea(int socket_master)
{
    t_tarea *tarea = malloc(sizeof(t_tarea));
    CHECK_NULL(tarea, "malloc recibir_tarea");

    int ret;

    int cod_op;
    ret = recv(socket_master, &cod_op, sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv cod_op TAREA");

    if (cod_op != TAREA)
    {
        free(tarea);
        return NULL;
    }

    ret = recv(socket_master, &(tarea->prioridad), sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv prioridad tarea");

    ret = recv(socket_master, &(tarea->fd_socket), sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv fd_socket tarea");

    ret = recv(socket_master, &(tarea->Id), sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv Id tarea");

    ret = recv(socket_master, &(tarea->PC), sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv PC tarea");

    int len;
    ret = recv(socket_master, &len, sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv len file_path");

    if (len <= 0 || len > 1024)
    {
        free(tarea);
        return NULL;
    }

    tarea->file_path = malloc(len);
    CHECK_NULL(tarea->file_path, "malloc file_path");

    ret = recv(socket_master, tarea->file_path, len, MSG_WAITALL);
    CHECK_NEG1(ret, "recv contenido file_path");

    tarea->file_path[len - 1] = '\0';
    tarea->worker_reservado = -1;  // No reservada inicialmente

    return tarea;
}

int enviar_desalojo(int socket_worker)
{
    int cod_op = DESALOJO;

    int bytes = send(socket_worker, &cod_op, sizeof(int), 0);
    CHECK_NEG1(bytes, "send DESALOJO");

    return 0;
}


t_tarea *recibir_respuesta_desalojo(int socket_worker)
{
    return recibir_tarea(socket_worker);
}

int enviar_query_request(int socket_master, int prioridad, char *file_path)
{
    int ret;

    ret = send(socket_master, &prioridad, sizeof(int), 0);
    CHECK_NEG1(ret, "send prioridad query");

    int len = strlen(file_path) + 1;

    ret = send(socket_master, &len, sizeof(int), 0);
    CHECK_NEG1(ret, "send len file_path query");

    ret = send(socket_master, file_path, len, 0);
    CHECK_NEG1(ret, "send file_path query");

    return 0;
}



t_tarea *recibir_query_request(int socket_query)
{
    t_tarea *tarea = malloc(sizeof(t_tarea));
    CHECK_NULL(tarea, "malloc recibir_query_request");

    int ret;

    ret = recv(socket_query, &(tarea->prioridad), sizeof(int), MSG_WAITALL);
    if (ret <= 0)
    {
        free(tarea);
        return NULL;
    }

    int len;
    ret = recv(socket_query, &len, sizeof(int), MSG_WAITALL);
    if (ret <= 0)
    {
        free(tarea);
        return NULL;
    }

    tarea->file_path = malloc(len);
    CHECK_NULL(tarea->file_path, "malloc file_path query");

    ret = recv(socket_query, tarea->file_path, len, MSG_WAITALL);
    if (ret <= 0)
    {
        free(tarea->file_path);
        free(tarea);
        return NULL;
    }

    tarea->file_path[len - 1] = '\0';

    tarea->fd_socket = socket_query;
    tarea->Id = 0;
    tarea->PC = 0;

    return tarea;
}



int reenviar_resultado_query(int socket_query, int cod_op, t_tarea *tarea)
{
    int ret;

    // ✅ Usar MSG_NOSIGNAL para evitar SIGPIPE y poder detectar desconexión
    ret = send(socket_query, &cod_op, sizeof(int), MSG_NOSIGNAL);
    if (ret <= 0) return -1;

    int cod_tarea = TAREA;
    ret = send(socket_query, &cod_tarea, sizeof(int), MSG_NOSIGNAL);
    if (ret <= 0) return -1;

    ret = send(socket_query, &(tarea->prioridad), sizeof(int), MSG_NOSIGNAL);
    if (ret <= 0) return -1;

    ret = send(socket_query, &(tarea->fd_socket), sizeof(int), MSG_NOSIGNAL);
    if (ret <= 0) return -1;

    ret = send(socket_query, &(tarea->Id), sizeof(int), MSG_NOSIGNAL);
    if (ret <= 0) return -1;

    ret = send(socket_query, &(tarea->PC), sizeof(int), MSG_NOSIGNAL);
    if (ret <= 0) return -1;

    int len = strlen(tarea->file_path) + 1;
    ret = send(socket_query, &len, sizeof(int), MSG_NOSIGNAL);
    if (ret <= 0) return -1;

    ret = send(socket_query, tarea->file_path, len, MSG_NOSIGNAL);
    if (ret <= 0) return -1;

    return 0;
}


t_tarea *recibir_tarea_sin_codigo(int socket_cliente)
{
    t_tarea *tarea = malloc(sizeof(t_tarea));
    CHECK_NULL(tarea, "malloc recibir_tarea_sin_codigo");

    int ret;

    ret = recv(socket_cliente, &(tarea->prioridad), sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv prioridad tarea sin codigo");

    ret = recv(socket_cliente, &(tarea->fd_socket), sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv fd_socket tarea sin codigo");

    ret = recv(socket_cliente, &(tarea->Id), sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv Id tarea sin codigo");

    ret = recv(socket_cliente, &(tarea->PC), sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv PC tarea sin codigo");

    int len;
    ret = recv(socket_cliente, &len, sizeof(int), MSG_WAITALL);
    CHECK_NEG1(ret, "recv len file_path sin codigo");

    if (len <= 0 || len > 1024)
    {
        free(tarea);
        return NULL;
    }

    tarea->file_path = malloc(len);
    CHECK_NULL(tarea->file_path, "malloc file_path sin codigo");

    ret = recv(socket_cliente, tarea->file_path, len, MSG_WAITALL);
    CHECK_NEG1(ret, "recv contenido file_path sin codigo");

    tarea->file_path[len - 1] = '\0';
    tarea->worker_reservado = -1;  // No reservada inicialmente

    return tarea;
}


int enviar_resultado_tarea(int socket_master, t_tarea *tarea, bool exito)
{
    if (!tarea || !tarea->file_path)
    {
        printf("[enviar_resultado_tarea] ERROR: tarea o file_path NULL\n");
        return -1;
    }

    int ret;

    int cod_op = exito ? PAQUETE : MENSAJE;

    printf("[enviar_resultado_tarea] Enviando cod_op=%d (%s) por socket %d\n",
           cod_op, exito ? "PAQUETE" : "MENSAJE", socket_master);

    ret = send(socket_master, &cod_op, sizeof(int), 0);
    if (ret == -1) return -1;

    int cod_tarea = TAREA;
    printf("[enviar_resultado_tarea] Enviando cod_tarea=TAREA\n");

    ret = send(socket_master, &cod_tarea, sizeof(int), 0);
    if (ret == -1) return -1;

    printf("[enviar_resultado_tarea] Enviando prioridad=%d\n", tarea->prioridad);
    ret = send(socket_master, &(tarea->prioridad), sizeof(int), 0);
    if (ret == -1) return -1;

    printf("[enviar_resultado_tarea] Enviando fd_socket=%d\n", tarea->fd_socket);
    ret = send(socket_master, &(tarea->fd_socket), sizeof(int), 0);
    if (ret == -1) return -1;

    printf("[enviar_resultado_tarea] Enviando Id=%d\n", tarea->Id);
    ret = send(socket_master, &(tarea->Id), sizeof(int), 0);
    if (ret == -1) return -1;

    printf("[enviar_resultado_tarea] Enviando PC=%d\n", tarea->PC);
    ret = send(socket_master, &(tarea->PC), sizeof(int), 0);
    if (ret == -1) return -1;

    int len = strlen(tarea->file_path) + 1;

    printf("[enviar_resultado_tarea] Enviando len=%d\n", len);
    ret = send(socket_master, &len, sizeof(int), 0);
    if (ret == -1) return -1;

    printf("[enviar_resultado_tarea] Enviando file_path='%s'\n", tarea->file_path);
    ret = send(socket_master, tarea->file_path, len, 0);
    if (ret == -1) return -1;

    printf("[enviar_resultado_tarea] ✅ Resultado enviado OK\n");

    return 0;
}

