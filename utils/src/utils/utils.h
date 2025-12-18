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
#include <stdbool.h>

typedef enum
{
	MENSAJE,
	PAQUETE,
	TAM_BLOQUE,
	DESALOJO,
	RESPUESTA_DESALOJO,
	TAREA,
	NOTIF_READ,  // Notificación de lectura de Worker a Master
} op_code;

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
	int Id;
	int PC;
	int worker_reservado;  // Socket del worker para el que está reservada (-1 si no reservada)
} t_tarea;

typedef struct {
    int fd_socket;
    bool disponible;
	int tarea_id_ejecutando;
} t_worker;

// Estructura para trackear workers en ejecución (para el planificador unificado)
typedef struct {
    int socket;
    int tarea_id;
    int tarea_prioridad;
    int fd_query_control;
    bool *qc_desconectado;      // Flag para detectar desconexión del QC
    bool desalojo_enviado;       // Flag para no enviar múltiples desalojos
    int tarea_reservada_id;      // ID de la tarea reservada para este worker (-1 si ninguna)
} t_worker_ejecutando;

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
	t_tarea* tarea;
	int Id;
	int workerId;
	int tiempo; 
	char* algoritmo; 
} t_attend_client_data;

typedef struct
{
	int socket_cliente;
	t_log *logger;
	t_tarea* tarea; 
	t_list* lista_tareas; 
	t_list* lista_worker;
	bool *tarea_completada; // Flag para notificar al hilo de desalojo
	bool *qc_desconectado;  // ✅ Flag para indicar que el QC se desconectó
	int tiempo;             // Tiempo de aging
	char* algoritmo;        // Algoritmo de planificación
} t_attend_client_data_result;

typedef struct
{
	int socket_cliente;
	t_log *logger;
	int tarea_id;           // Solo guardar el ID, no el puntero
	int tarea_prioridad;    // Copia de la prioridad
	t_list* lista_tareas; 
	t_list* lista_worker;
	int tiempo_desalojo;
	bool *tarea_completada; // Flag compartida para indicar que terminó
	bool *qc_desconectado;  // ✅ Flag compartida para indicar desconexión del QC
} t_attend_client_data_desalojo;

typedef struct
{
	int socket_cliente;
	t_log *logger;
	int block_size;
} t_attend_client_data_storage;

void *atender_query(t_attend_client_data *arg);
void *atender_worker(t_attend_client_data *arg);
void *atender_worker_storage(void *arg);

// tareas
int enviar_tarea(int socket_fd, t_tarea* tarea);
t_tarea* recibir_tarea(int socket_fd);
t_tarea *recibir_tarea_sin_codigo(int socket_fd);
void liberar_tarea(t_tarea* tarea);

void* planificador(void* arg);

int enviar_desalojo(int socket_worker);
t_tarea* recibir_respuesta_desalojo(int socket_worker);

int enviar_query_request(int socket_master, int prioridad, char* file_path);
t_tarea* recibir_query_request(int socket_query);

int enviar_resultado_tarea(int socket_master, t_tarea* tarea, bool exito);

// Variables globales de sincronización (declaradas en utils.c)
extern pthread_mutex_t mutex_tareas;
extern pthread_mutex_t mutex_workers;
extern pthread_mutex_t mutex_queries;
extern pthread_mutex_t mutex_ejecutando;  // Nuevo: para workers_ejecutando
extern pthread_cond_t cond_tareas;

// Lista de workers en ejecución (declarada en utils.c)
extern t_list *workers_ejecutando;

int reenviar_resultado_query(int socket_query, int cod_op, t_tarea* tarea);

// VERIFICACION DE SYSCALLS

#include <errno.h>
#include <string.h>

#define CHECK_NEG1(x, msg) \
    do { \
        if ((x) == -1) { \
            perror(msg); \
            exit(EXIT_FAILURE); \
        } \
    } while (0)

#define CHECK_NULL(x, msg) \
    do { \
        if ((x) == NULL) { \
            perror(msg); \
            exit(EXIT_FAILURE); \
        } \
    } while (0)

#define CHECK_PTHREAD(x, msg) \
    do { \
        if ((x) != 0) { \
            fprintf(stderr, "%s: %s\n", msg, strerror(x)); \
            exit(EXIT_FAILURE); \
        } \
    } while (0)


#endif /* UTILS_H_ */