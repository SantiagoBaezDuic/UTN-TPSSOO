// Aca dejaremos los utils correspondientes para poder realizar el tp

#ifndef UTILS_H_
#define UTILS_H_

#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netdb.h>
#include <string.h>
#include <commons/log.h>
#include <commons/config.h>
#include <assert.h>
#include <commons/collections/list.h>
#include <commons/collections/queue.h>

typedef enum
{
	MENSAJE,
	PAQUETE,
	TAM_BLOQUE,
} op_code;

typedef enum
{
	QUERY_CONTROL = 0,
	WORKER = 1,
	DESALOJO = 2,
	QUERY_ERROR = 3,
	QUERY_END = 4,
} HANDSHAKE;

typedef enum
{
	CREATE = 20,
	TRUNCATE = 21,
	WRITE = 22,
	READ = 23,
	TAG = 24,
	COMMIT = 25,
	FLUSH = 26,
	DELETE = 27,
	END = 28
} INSTRUCTIONS; // Arranco en 20 para no pisar el enum de handshakes (utils.c)

typedef struct
{
	int size;
	void *stream;
} t_buffer;

typedef struct
{
	op_code codigo_operacion;
	t_buffer *buffer;
} t_paquete;

typedef struct {
	int prioridad;
	int fd_socket;
	char* file_path;
	int pc;
} t_tarea;

typedef struct {
    int fd_socket;
    bool disponible;
} t_worker;

t_log *iniciar_logger(void);
t_config *iniciar_config(void);
void terminar_programa(int conexion, t_log *logger, t_config *config);
int crear_conexion(char *ip, char *puerto);
void paquete(int conexion);
void enviar_mensaje(char *mensaje, int socket_cliente);
t_paquete *crear_paquete(void);
void agregar_a_paquete(t_paquete *paquete, void *valor, int tamanio);
void enviar_paquete(t_paquete *paquete, int socket_cliente);
void liberar_conexion(int socket_cliente);
void eliminar_paquete(t_paquete *paquete);

// parte server

#define PUERTO "9001" // PUERTO HARDCODEADO !!!

extern t_log *logger;

void *recibir_buffer(int *, int);
int iniciar_servidor(char *puerto);
int esperar_cliente(int);
t_list *recibir_paquete(int);
void recibir_mensaje(int);
int recibir_operacion(int);
void iterator(char *value);

// serealizacion

void *serializar_paquete(t_paquete *paquete, int bytes);

// log_level

t_log_level parse_level(char *level_str);

// atender_cliente

typedef struct
{
	int socket_cliente;
	t_log *logger;
	t_list* lista_tareas; 
	t_list* lista_worker;
	t_list* lista_query;
	int tiempo; 
	char* algoritmo; 
} t_attend_client_data;

typedef struct
{
	int socket_cliente;
	t_log *logger;
	int block_size;
} t_attend_client_data_storage;

void *atender_query(void *arg);
void *atender_worker(void *arg);
void *atender_worker_storage(void *arg);

// tareas
int enviar_tarea(int socket_fd, t_tarea* tarea);
t_tarea* recibir_tarea(int socket_fd); 

void* planificador(void* arg); 

#endif /* UTILS_H_ */