#ifndef WORKER_H_
#define WORKER_H_

#include <utils/hello.h>
#include <utils/utils.h>
#include <commons/log.h>
#include <stdlib.h>
#include <stdio.h>
#include "paginacion.h"

extern t_log *storage_logger;
extern t_config *storage_config;

int handle_create(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_truncate(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_write(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_read(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_tag(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_commit(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_flush(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_delete(char **tokens, int conexion_storage, t_log *worker_logger);
int handle_end(char **tokens, int conexion_storage, t_log *worker_logger);

static int command_from_string(const char *s);

#endif /* WORKER_H_ */