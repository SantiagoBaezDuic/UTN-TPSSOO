#ifndef STORAGE_H_
#define STORAGE_H_

#include <utils/utils.h>
#include <commons/log.h>

// Funciones principales de Storage
void crear_file(const char *nombre_archivo, const char* tag_inicial);
void copiar_archivo(const char *src, const char *dst, t_log *logger);
void copiar_directorio(const char *src, const char *dst, t_log *logger);
int calcular_hash_archivo_md5(const char *path, char *output_hash);
void actualizar_lista_bloques(t_config *meta, char **bloques);
void eliminar_directorio_recursivo(const char *path);

// Handlers de operaciones
void *atender_create(void *arg);
void *atender_truncate(void *arg);
void *atender_write(void *arg);
void *atender_read(void *arg);
void *atender_tag(void *arg);
void *atender_commit(void *arg);
void *atender_flush(void *arg);
void *atender_delete(void *arg);
void *atender_end(void *arg);

#endif /* STORAGE_H_ */
