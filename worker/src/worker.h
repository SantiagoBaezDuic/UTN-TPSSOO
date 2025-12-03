#ifndef WORKER_H_
#define WORKER_H_

#include <utils/hello.h>
#include <utils/utils.h>
#include <commons/log.h>
#include <stdlib.h>
#include <stdio.h>
#include "paginacion.h"
#include "memoria.h"
#include "reemplazo.h"

extern t_log *worker_logger;
extern t_config *worker_config;
extern t_memoria *memoria_worker;

#include <pthread.h>
#include <stdbool.h>

// ← NUEVA estructura para contexto de ejecución
typedef struct {
    pthread_mutex_t mutex;
    bool ejecutando;
    bool desalojo_pendiente;
    bool end_success;
    bool end_error;
    bool master_desconectado;   // ✅ Para señalizar al main loop que Master cayó
    bool storage_desconectado;  // ✅ Para señalizar al main loop que Storage cayó
    int program_counter;
    t_tarea *tarea_actual;
    int conexion_master;
    int conexion_storage;
    FILE *archivo_actual;
    pthread_t thread_ejecutor;  // ✅ Para poder cancelar el hilo si es necesario
} t_contexto_ejecucion;

// ← NUEVAS funciones
void inicializar_contexto(int conexion_master, int conexion_storage);
void destruir_contexto(void);
bool debe_continuar_ejecutando(void);
void solicitar_desalojo(void);
void enviar_respuesta_desalojo(void);
void enviar_notificacion_read(const char* file_tag, const char* contenido, int tamanio);  // ✅ Notificar a Master cuando se hace READ
void *hilo_escucha_master(void *arg);
void *hilo_ejecutor(void *arg);
int obtener_query_id(void);  // ✅ Para usar en reemplazo.c

int handle_create(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_truncate(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_write(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_read(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_tag(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_commit(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_flush(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_delete(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_end(char **tokens, int conexion_storage, t_log *worker_logger);

int flush_file_tag(char* file_tag, int conexion_storage, t_log* logger);

void marcar_storage_desconectado(void);
void marcar_master_desconectado(void);

#endif /* WORKER_H_ */