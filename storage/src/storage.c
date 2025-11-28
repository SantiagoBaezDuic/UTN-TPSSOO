//#define _XOPEN_SOURCE 500
//#include <ftw.h>
#include <utils/utils.h>
#include <pthread.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <commons/bitarray.h>
#include <sys/mman.h>
#include <signal.h>
#include <strings.h>
#include <dirent.h>
#include <stdbool.h>
#include <commons/string.h>
#include <errno.h>
//#include <openssl/md5.h>
#include <commons/crypto.h>

#define HASH_HEX_LENGTH 32


t_config *storage_config = NULL;

t_log *storage_logger = NULL;

char *puerto_escucha;
char *fresh_start;
char *punto_montaje;
int retardo_operacion;
int retardo_acceso_bloque;
char *log_level;

int TAMANIO_BLOQUE;
int FS_SIZE;

int storage_server;

typedef struct {
    int fs_size;
    int block_size;
} Superblock;

t_bitarray* bitmap = NULL;
void* bitmap_mmap_ptr = NULL;
size_t bitmap_bytes = 0;
int bitmap_fd = -1;
int codigo = 200;
int codigo_success = 0;     // ✅ Cambiar a 0 para que Worker lo interprete como éxito
int codigo_error = 500;

// ✅ Contador de workers conectados
int cantidad_workers_conectados = 0;
int worker_id_counter = 0;
pthread_mutex_t mutex_workers_storage = PTHREAD_MUTEX_INITIALIZER;


void crear_superblock();
t_bitarray* crear_bitmap();
void cargar_bitmap_existente();
void crear_blocks_hash_index();
void crear_physical_blocks();
void crear_dir_files();
int leer_superblock();


void iniciar_config_storage(char* ruta_config)
{
    storage_config = config_create(ruta_config);
    if (storage_config == NULL)
    {
        perror("No se pudo generar config");
        exit(EXIT_FAILURE);
    }
};

void iniciar_logger_storage()
{
    log_level = config_get_string_value(storage_config, "LOG_LEVEL");
    storage_logger = log_create("storage.log", "STORAGE_LOG", 1, parse_level(log_level));
    if (storage_logger == NULL)
    {
        perror("No se pudo crear el log");
        exit(EXIT_FAILURE);
    };
};

void leer_config()
{
    puerto_escucha = config_get_string_value(storage_config, "PUERTO_ESCUCHA");
    fresh_start = config_get_string_value(storage_config, "FRESH_START");
    punto_montaje = config_get_string_value(storage_config, "PUNTO_MONTAJE");
    retardo_operacion = config_get_int_value(storage_config, "RETARDO_OPERACION");
    retardo_acceso_bloque = config_get_int_value(storage_config, "RETARDO_ACCESO_BLOQUE");
    log_level = config_get_string_value(storage_config, "LOG_LEVEL");
    TAMANIO_BLOQUE = config_get_int_value(storage_config, "TAMANIO_BLOQUE");
    FS_SIZE = config_get_int_value(storage_config, "FS_SIZE");
};

void logear_config()
{
    log_debug(storage_logger, "PUERTO_ESCUCHA: %s", puerto_escucha);
    log_debug(storage_logger, "FRESH_START: %s", fresh_start);
    log_debug(storage_logger, "PUNTO_MONTAJE: %s", punto_montaje);
    log_debug(storage_logger, "RETARDO_OPERACION: %d", retardo_operacion);
    log_debug(storage_logger, "RETARDO_ACCESO_BLOQUE: %d", retardo_acceso_bloque);
    log_debug(storage_logger, "LOG_LEVEL: %s", log_level);
    log_debug(storage_logger, "TAMANIO_BLOQUE: %d", TAMANIO_BLOQUE);
    log_debug(storage_logger, "______________________________________");
};

void iniciar_directorios_archivos()
{
    mkdir(punto_montaje, 0777);
    if (strcasecmp(fresh_start, "TRUE") == 0){
        log_debug(storage_logger, "Inicializando FileSystem desde cero");
        //Elimino fs anterior
        char cmd[600];
        snprintf(cmd, sizeof(cmd), "rm -rf %s/*", punto_montaje);
        system(cmd);
        log_debug(storage_logger, "fs anterior eliminado");

        crear_superblock();
        crear_bitmap();
        crear_blocks_hash_index();
        crear_physical_blocks();
        crear_dir_files();
        log_debug(storage_logger, "Storage inicializado");
    }else{
        log_debug(storage_logger, "Levantando FileSystem existente");
        leer_superblock();
        cargar_bitmap_existente();
    }
};

//Creo el archivo superblock y le inserto data
void crear_superblock(){ 
    char path_archivo[256];
    snprintf(path_archivo, sizeof(path_archivo), "%s/superblock.config", punto_montaje);
	int superblock_file = open(path_archivo, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
    if(superblock_file == -1){
        log_error(storage_logger, "Error al crear el superblock");
        return;
    }

    char buffer[128];
    int len = snprintf(buffer, sizeof(buffer), "FS_SIZE=%d\nBLOCK_SIZE=%d\n", FS_SIZE, TAMANIO_BLOQUE);
    if(write(superblock_file, buffer, len) == -1){
        log_error(storage_logger, "Error al escribir en el superblock.config");
        close(superblock_file);
        return;
    }
    fsync(superblock_file);
    close(superblock_file);
    log_debug(storage_logger, "Archivo superblock creado");
};

int leer_superblock() {
    char path_archivo[256];
    snprintf(path_archivo, sizeof(path_archivo), "%s/superblock.config", punto_montaje);

    log_debug(storage_logger, "Intentando leer superblock desde: %s", path_archivo);
    
    t_config* config = config_create(path_archivo);
    if (!config) {
        log_error(storage_logger, "Error al leer superblock.config");
        return -1;
    }

    FS_SIZE = config_get_int_value(config, "FS_SIZE");
    TAMANIO_BLOQUE = config_get_int_value(config, "BLOCK_SIZE");
    log_debug(storage_logger, "Superblock leído: FS_SIZE=%d, BLOCK_SIZE=%d", FS_SIZE, TAMANIO_BLOQUE);
    config_destroy(config);
    return 0;
}

// Cargar bitmap existente cuando FRESH_START=FALSE
void cargar_bitmap_existente() {
    char path_archivo[256];
    snprintf(path_archivo, sizeof(path_archivo), "%s/bitmap.bin", punto_montaje);

    log_debug(storage_logger, "Cargando bitmap existente. FS_SIZE=%d, TAMANIO_BLOQUE=%d", FS_SIZE, TAMANIO_BLOQUE);
    
    if (FS_SIZE <= 0 || TAMANIO_BLOQUE <= 0) {
        log_error(storage_logger, "ERROR: FS_SIZE o TAMANIO_BLOQUE no inicializados!");
        return;
    }
    
    int cantidad_bloques = FS_SIZE / TAMANIO_BLOQUE;
    bitmap_bytes = (cantidad_bloques + 7) / 8;
    
    log_debug(storage_logger, "Bitmap: cantidad_bloques=%d, bitmap_bytes=%zu", cantidad_bloques, bitmap_bytes);

    int bitmap_file = open(path_archivo, O_RDWR);
    if (bitmap_file == -1) {
        log_error(storage_logger, "Error al abrir bitmap.bin existente (errno=%d: %s)", errno, strerror(errno));
        return;
    }

    void* bitmap_mem = mmap(NULL, bitmap_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, bitmap_file, 0);
    if (bitmap_mem == MAP_FAILED) {
        log_error(storage_logger, "Error en mmap de bitmap existente (errno=%d: %s)", errno, strerror(errno));
        close(bitmap_file);
        return;
    }

    // Crear el bitarray sobre el mmap (NO hacemos memset, mantenemos los datos existentes)
    bitmap = bitarray_create_with_mode((char*)bitmap_mem, bitmap_bytes, LSB_FIRST);
    bitmap_fd = bitmap_file;
    bitmap_mmap_ptr = bitmap_mem;

    // Contar bloques ocupados para verificar
    int bloques_ocupados = 0;
    for (size_t i = 0; i < (size_t)cantidad_bloques; i++) {
        if (bitarray_test_bit(bitmap, i)) {
            bloques_ocupados++;
        }
    }

    log_debug(storage_logger, "Bitmap cargado: %d bloques totales, %d ocupados, %d libres", 
             cantidad_bloques, bloques_ocupados, cantidad_bloques - bloques_ocupados);
}

//t_bitarray* crear_bitmap(const char* punto_montaje, int fs_size, int block_size){
t_bitarray* crear_bitmap(){
	char path_archivo[256];
	//sprintf(path_archivo, "%s/%s", punto_montaje, "bitmap.bin");
    snprintf(path_archivo, sizeof(path_archivo), "%s/bitmap.bin", punto_montaje);

    int cantidad_bloques = FS_SIZE / TAMANIO_BLOQUE;
    bitmap_bytes = (cantidad_bloques + 7) / 8;

	int bitmap_file = open(path_archivo, O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
	if(bitmap_file == -1){
		log_error(storage_logger, "Error al crear el archivo bitmap.bin");
        return NULL;
    }

    //aca seteo el tamaño del bitmap
    if(ftruncate(bitmap_file, bitmap_bytes) == -1){
        log_error(storage_logger, "Error al setear el tamaño del bitmap");
        close(bitmap_file);
        return NULL;
    }

    void* bitmap_mem = mmap(NULL, bitmap_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, bitmap_file, 0);
    if (bitmap_mem == MAP_FAILED) {
        log_error(storage_logger, "Error en mmap de birmap");
        close(bitmap_file);
        return NULL;
    }

    memset(bitmap_mem, 0, bitmap_bytes);//pongo todos los bloques en 0
    msync(bitmap_mem, bitmap_bytes, MS_SYNC);//actualizo en disco

    //creo el bitmap sobre el mmap
    bitmap = bitarray_create_with_mode((char*)bitmap_mem, bitmap_bytes, LSB_FIRST);
    bitmap_fd = bitmap_file;
    bitmap_mmap_ptr = bitmap_mem;

    //seteo el primer bit en 0
    bitarray_set_bit(bitmap, 0);
    msync(bitmap_mmap_ptr, bitmap_bytes, MS_ASYNC);

    log_debug(storage_logger, "Bitmap creado con %d bloques (%zu bytes)", cantidad_bloques, bitmap_bytes);

    return bitmap;
};

void crear_blocks_hash_index(){
    char path_archivo[256];
    snprintf(path_archivo, sizeof(path_archivo), "%s/blocks_hash_index.config", punto_montaje);

    int block_hash_index_file = open(path_archivo, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
    if(block_hash_index_file == -1){
        log_error(storage_logger, "Error al crear el block_hash_index");
        return NULL;
    }

    fsync(block_hash_index_file);
    close(block_hash_index_file);

    log_debug(storage_logger, "block_hash_index_file creado");
}

void crear_physical_blocks(){
    char dir_path[256];
    snprintf(dir_path, sizeof(dir_path), "%s/physical_blocks", punto_montaje);
    mkdir(dir_path, 0755);//que es el 0755

    int cant_bloques = FS_SIZE / TAMANIO_BLOQUE;

    //Inicializo el buffer en 0
    char* buffer = calloc(1, TAMANIO_BLOQUE);
    for (int i = 0; i < cant_bloques; i++){
        char file_path[256];
        snprintf(file_path, sizeof(file_path), "%s/block%04d.dat", dir_path, i);

        int file = open(file_path, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
        if (file == -1){
            log_error(storage_logger, "Error creando %s", file_path);
            continue;
        }

        if(write(file, buffer, TAMANIO_BLOQUE) != TAMANIO_BLOQUE){
            log_error(storage_logger, "Error inicializando %s", file_path);
        }

        close(file);
    }

    free(buffer);
    log_debug(storage_logger, "physical_blocks creado");
    
}

void crear_dir_files(){
    char path_files[256];
    snprintf(path_files, sizeof(path_files), "%s/files", punto_montaje);
    mkdir(path_files, 0755);

    char path_initial[512];
    snprintf(path_initial, sizeof(path_initial), "%s/initial_file", path_files);
    mkdir(path_initial, 0755);

    char path_base_dir[512];
    snprintf(path_base_dir, sizeof(path_base_dir), "%s/BASE", path_initial);
    mkdir(path_base_dir, 0755);

    char path_logical[512];
    snprintf(path_logical, sizeof(path_logical), "%s/logical_blocks", path_base_dir);
    mkdir(path_logical, 0755);

    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata), "%s/metadata.config", path_base_dir);

    int fd = open(path_metadata, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
    if (fd == -1) {
        log_error(storage_logger, "Error creando metadata.config");
        return;
    }

    char buffer[256];
    int len = snprintf(buffer, sizeof(buffer),
        "TAMAÑO=%d\nESTADO=WORK_IN_PROGRESS\nBLOCKS=[0]\n", TAMANIO_BLOQUE);

    if (write(fd, buffer, len) != len) {
        log_error(storage_logger, "Error escribiendo metadata.config");
        close(fd);
        return;
    }

    fsync(fd);
    close(fd);

    char path_block0[512];
    snprintf(path_block0, sizeof(path_block0),
             "%s/physical_blocks/block%04d.dat", punto_montaje, 0);

    char path_logical0[512];
    snprintf(path_logical0, sizeof(path_logical0),
             "%s/000000.dat", path_logical);

    if (link(path_block0, path_logical0) != 0) {
        log_error(storage_logger, "Error creando hard link a block0000.dat");
    } else {
        log_debug(storage_logger, "Hard link creado: %s → %s", path_logical0, path_block0);
    }
}

/*void *atender_create(void *arg)
{   
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;

    char nombre[128];
    char tag[128];
    //int nombre_len;
    
    recv(fd_cliente, nombre, sizeof(nombre), 0);
    recv(fd_cliente, tag, sizeof(tag), 0);


    //char nombre_archivo[nombre_len + 1];
    //if (recv(fd_cliente, nombre_archivo, nombre_len, 0) <= 0) {
    //    log_error(logger, "Error recibiendo nombre del archivo");
    //    goto finalizar;
    //}
    //nombre_archivo[nombre_len] = '\0';

    log_debug(storage_logger, "CREATE solicitado para el archivo: %s", nombre);

    crear_file(nombre, tag);

    send(data->socket_cliente, &codigo_success, sizeof(int), 0);
    
finalizar:
    close(fd_cliente);
    free(data);
    return NULL;
}*/

void *atender_create(void *arg)
{
    t_attend_client_data_storage *data = (t_attend_client_data_storage *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    log_debug(logger, "CREATE recibido - parseando paquete");

    // El Worker envió: [codigo_op ya leído][buffer_size][query_id][len][string]
    // Leer buffer_size
    int buffer_size;
    if (recv(fd_cliente, &buffer_size, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(logger, "CREATE: Error al recibir buffer_size");
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    log_debug(logger, "CREATE: buffer_size = %d", buffer_size);

    // Leer el buffer completo
    void* buffer = malloc(buffer_size);
    if (recv(fd_cliente, buffer, buffer_size, MSG_WAITALL) <= 0) {
        log_error(logger, "CREATE: Error al recibir buffer");
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(buffer);
        free(data);
        return NULL;
    }

    // Parsear: [len_qid][query_id][len_file_tag][file_tag]
    int desplazamiento = 0;
    
    // ✅ Leer query_id primero
    int len_qid;
    memcpy(&len_qid, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);
    
    int query_id;
    memcpy(&query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);
    
    // Leer file_tag
    int len_file_tag;
    memcpy(&len_file_tag, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    char file_tag[256];
    memcpy(file_tag, buffer + desplazamiento, len_file_tag);
    file_tag[len_file_tag] = '\0';

    log_debug(logger, "CREATE: query_id=%d, file_tag='%s'", query_id, file_tag);

    // Separar file:tag usando split
    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1]) {
        log_error(logger, "CREATE: Formato inválido en file:tag = '%s'", file_tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(buffer);
        free(data);
        if (parts) string_array_destroy(parts);
        return NULL;
    }

    char* nombre = parts[0];
    char* tag = parts[1];

    log_debug(logger, "CREATE solicitado para el archivo: %s, tag: %s", nombre, tag);

    int resultado = crear_file(nombre, tag);

    if (resultado == 1) {
        // Archivo ya existe
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        log_error(logger, "CREATE fallido: %s:%s ya existe", nombre, tag);
    } else if (resultado == 0) {
        send(fd_cliente, &codigo_success, sizeof(int), 0);
        // ✅ Log obligatorio: File Creado
        log_info(logger, "## %d - File Creado %s:%s", query_id, nombre, tag);
    } else {
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        log_error(logger, "CREATE fallido: error interno");
    }

    string_array_destroy(parts);
    free(buffer);
    free(data);
    return NULL;
}


int crear_file(const char *nombre_archivo, const char* tag_inicial)
{
    if (!punto_montaje || !nombre_archivo || !tag_inicial) {
        log_error(storage_logger, "crear_file() recibió punteros nulos");
        return -1;
    }

    log_debug(storage_logger, "DEBUG: punto_montaje = %s", punto_montaje);

    char dir_file[512];
    snprintf(dir_file, sizeof(dir_file), "%s/files/%s", punto_montaje, nombre_archivo);
    mkdir(dir_file, 0755);

    char path_base[512];
    snprintf(path_base, sizeof(path_base), "%s/%s", dir_file, tag_inicial);
    
    // Verificar si el tag ya existe
    struct stat st;
    if (stat(path_base, &st) == 0) {
        log_error(storage_logger, "Archivo %s/%s ya existe", nombre_archivo, tag_inicial);
        return 1; // Ya existe
    }
    
    mkdir(path_base, 0755);

    char logical_path[512];
    snprintf(logical_path, sizeof(logical_path), "%s/logical_blocks", path_base);
    mkdir(logical_path, 0755);

    // Metadata dentro del path del archivo
    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata), "%s/metadata.config", path_base);

    int fd = open(path_metadata, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
    if (fd == -1) {
        log_error(storage_logger, "Error creando metadata de %s/%s", nombre_archivo, tag_inicial);
        return -1;
    }

    char buffer[256];
    int len = snprintf(buffer, sizeof(buffer),
                       "TAMAÑO=0\nESTADO=WORK_IN_PROGRESS\nBLOCKS=[]\n");

    if (write(fd, buffer, len) != len) {
        log_error(storage_logger, "Error escribiendo metadata de %s/%s", nombre_archivo, tag_inicial);
        close(fd);
        return -1;
    }

    fsync(fd);
    close(fd);

    log_debug(storage_logger, "Archivo %s/%s creado correctamente", nombre_archivo, tag_inicial);
    return 0; // Éxito
}

void *atender_truncate(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    log_debug(logger, "TRUNCATE recibido - parseando paquete");

    // Recibir tamaño del buffer
    int buffer_size;
    if (recv(fd_cliente, &buffer_size, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(logger, "TRUNCATE: Error al recibir buffer_size");
        free(data);
        return NULL;
    }

    log_debug(logger, "TRUNCATE: buffer_size = %d", buffer_size);

    // Recibir buffer completo
    void* buffer = malloc(buffer_size);
    if (recv(fd_cliente, buffer, buffer_size, MSG_WAITALL) <= 0) {
        log_error(logger, "TRUNCATE: Error al recibir buffer");
        free(buffer);
        free(data);
        return NULL;
    }

    // Parsear buffer: [len_qid][query_id][len_file_tag][file_tag][len_size][size]
    int desplazamiento = 0;

    // ✅ 0. Leer query_id primero
    int len_qid;
    memcpy(&len_qid, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);
    
    int query_id;
    memcpy(&query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    // 1. Leer file_tag
    int len_file_tag;
    memcpy(&len_file_tag, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    char* file_tag = malloc(len_file_tag);
    memcpy(file_tag, buffer + desplazamiento, len_file_tag);
    desplazamiento += len_file_tag;

    log_debug(logger, "TRUNCATE: query_id=%d, file_tag='%s'", query_id, file_tag);

    // 2. Leer size
    int len_size;
    memcpy(&len_size, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    int nuevo_tamano;
    memcpy(&nuevo_tamano, buffer + desplazamiento, sizeof(int));

    // Separar file_tag en nombre y tag
    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1]) {
        log_error(logger, "TRUNCATE: Formato inválido en FILE:TAG");
        if (parts) string_array_destroy(parts);
        free(file_tag);
        free(buffer);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    char* nombre_archivo = parts[0];
    char* tag = parts[1];

    log_debug(logger, "TRUNCATE solicitado para %s:%s con nuevo tamaño %d", nombre_archivo, tag, nuevo_tamano);
    
    // Ruta al metadata del archivo
    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata),"%s/files/%s/%s/metadata.config",punto_montaje, nombre_archivo, tag);

    log_debug(logger, "DEBUG: nombre='%s' | tag='%s' | path='%s'",
          nombre_archivo, tag, path_metadata);

    t_config *metadata = config_create(path_metadata);
    if (!metadata) {
        log_error(logger, "No se pudo abrir metadata.config para %s", nombre_archivo);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    int tamano_actual = config_get_int_value(metadata, "TAMAÑO");
    char **bloques = config_get_array_value(metadata, "BLOCKS");

    int bloques_actuales = 0;
    while (bloques && bloques[bloques_actuales]) bloques_actuales++;

    int bloques_nuevos = (nuevo_tamano + TAMANIO_BLOQUE - 1) / TAMANIO_BLOQUE; //CAlculo cantidad de bloques
    log_debug(logger, "Bloques actuales: %d | Nuevos: %d", bloques_actuales, bloques_nuevos);

    // Crear nuevos bloques lógicos si crece
    if (bloques_nuevos > bloques_actuales) {
        // ✅ VERIFICAR que el directorio logical_blocks existe
        char path_logical_dir[512];
        snprintf(path_logical_dir, sizeof(path_logical_dir), 
                 "%s/files/%s/%s/logical_blocks", punto_montaje, nombre_archivo, tag);
        
        struct stat st;
        if (stat(path_logical_dir, &st) != 0) {
            log_error(logger, "TRUNCATE: Directorio logical_blocks NO EXISTE: %s", path_logical_dir);
            log_debug(logger, "TRUNCATE: Intentando crear directorio: %s", path_logical_dir);
            if (mkdir(path_logical_dir, 0755) != 0) {
                log_error(logger, "TRUNCATE: No se pudo crear directorio: %s (errno=%d: %s)", 
                          path_logical_dir, errno, strerror(errno));
                send(fd_cliente, &codigo_error, sizeof(int), 0);
                goto finalizar;
            }
            log_debug(logger, "TRUNCATE: Directorio creado exitosamente: %s", path_logical_dir);
        }

        for (int i = bloques_actuales; i < bloques_nuevos; i++) {
            char path_logical[512];
            snprintf(path_logical, sizeof(path_logical), "%s/files/%s/%s/logical_blocks/%06d.dat", punto_montaje, nombre_archivo, tag, i);

            char path_block0[512];
            snprintf(path_block0, sizeof(path_block0),
                     "%s/physical_blocks/block%04d.dat", punto_montaje, 0);

            // ✅ VERIFICAR SI EL ARCHIVO YA EXISTE antes de crear el hard link
            if (access(path_logical, F_OK) == 0) {
                // El bloque lógico ya existe, no hacer nada
                log_debug(logger, "TRUNCATE: Bloque lógico %d ya existe, saltando", i);
                continue;
            }
            
            // ✅ Verificar que block0 existe
            if (access(path_block0, F_OK) != 0) {
                log_error(logger, "TRUNCATE: block0000.dat NO EXISTE: %s (errno=%d: %s)", 
                          path_block0, errno, strerror(errno));
                send(fd_cliente, &codigo_error, sizeof(int), 0);
                goto finalizar;
            }

            log_debug(logger, "TRUNCATE: Creando hard link %s -> %s", path_logical, path_block0);

            if (link(path_block0, path_logical) == 0) {
                log_debug(logger, "Hard link creado: %s -> block0000.dat", path_logical);
            } else {
                // ✅ Si falla por EEXIST, no es error crítico
                if (errno == EEXIST) {
                    log_debug(logger, "TRUNCATE: Bloque lógico %d ya existía (EEXIST)), continuando", i);
                    continue;
                }
                log_error(logger, "Error creando hard link para bloque lógico %d (errno=%d: %s)", 
                          i, errno, strerror(errno));
                send(fd_cliente, &codigo_error, sizeof(int), 0);
                goto finalizar;
            }
        }
    }

    else if (bloques_nuevos < bloques_actuales) {
        for (int i = bloques_actuales - 1; i >= bloques_nuevos; i--) {
            int bloque_fisico = atoi(bloques[i]);

            char path_logical[512];
            snprintf(path_logical, sizeof(path_logical),
            "%s/files/%s/%s/logical_blocks/%06d.dat",
            punto_montaje, nombre_archivo, tag, i);

            unlink(path_logical);
            log_debug(logger, "Bloque lógico eliminado: %s", path_logical); 

            // Verifico si el bloque físico sigue referenciado
            bool sigue_usado = false;

            // ✅ FIX: Construir path correctamente sin memory leak
            char path_dir_files[512];
            snprintf(path_dir_files, sizeof(path_dir_files), "%s/files", punto_montaje);
            
            DIR *dir_files = opendir(path_dir_files);
            if (dir_files) {
                struct dirent *entry;
                while ((entry = readdir(dir_files)) != NULL) {
                    if (entry->d_name[0] == '.') continue;
                    char otro_meta[512];
                    snprintf(otro_meta, sizeof(otro_meta), "%s/files/%s/BASE/metadata.config", punto_montaje, entry->d_name);
                    t_config *meta_otro = config_create(otro_meta);
                    if (!meta_otro) continue;
                    char **bloques_otro = config_get_array_value(meta_otro, "BLOCKS");
                    for (int j = 0; bloques_otro && bloques_otro[j]; j++) {
                        if (atoi(bloques_otro[j]) == bloque_fisico) {
                            sigue_usado = true;
                            break;
                        }
                    }
                    config_destroy(meta_otro);  // ✅ FIX: Liberar el config para evitar memory leak
                    if (sigue_usado) break;
                }
                closedir(dir_files);
            }

            if (!sigue_usado && bloque_fisico != 0) {
                bitarray_clean_bit(bitmap, bloque_fisico);
                msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
                // ✅ Log obligatorio: Bloque Físico Liberado
                log_info(logger, "##%d - Bloque Físico Liberado - Número de Bloque: %d", query_id, bloque_fisico);
            }
        }
    }

    // Reescribo metadata actualizada
    int fd = open(path_metadata, O_WRONLY | O_TRUNC);
    if (fd != -1) {
        dprintf(fd, "TAMAÑO=%d\nESTADO=WORK_IN_PROGRESS\nBLOCKS=[", nuevo_tamano);
        for (int i = 0; i < bloques_nuevos; i++) {
            dprintf(fd, "%d%s", 0, (i < bloques_nuevos - 1) ? "," : "");
        }
        dprintf(fd, "]\n");
        close(fd);
    }

    config_destroy(metadata);
    // ✅ Log obligatorio: File Truncado
    log_info(logger, "##%d - File Truncado %s:%s - Tamaño: %d", query_id, nombre_archivo, tag, nuevo_tamano);
    send(fd_cliente, &codigo_success, sizeof(int), 0);

finalizar:
    // Liberar memoria
    if (parts) string_array_destroy(parts);
    free(file_tag);
    free(buffer);
    // NO cerrar - manejado por atender_worker_storage
    // close(fd_cliente);
    free(data);
    return NULL;
}


void *atender_write(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;

    // Worker envía: [query_id][len_file][file_tag][nro_bloque][contenido(TAMANIO_BLOQUE)]
    int query_id;
    if (recv(fd_cliente, &query_id, sizeof(int), MSG_WAITALL) <= 0) {
        log_debug(logger, "WRITE: Worker desconectado al recibir query_id");
        free(data);
        return NULL;
    }

    int len_file_tag;
    if (recv(fd_cliente, &len_file_tag, sizeof(int), MSG_WAITALL) <= 0) {
        log_debug(logger, "WRITE: Worker desconectado al recibir len_file_tag");
        free(data);
        return NULL;
    }
    
    char* file_tag = malloc(len_file_tag);
    if (recv(fd_cliente, file_tag, len_file_tag, MSG_WAITALL) <= 0) {
        log_debug(logger, "WRITE: Worker desconectado al recibir file_tag");
        free(file_tag);
        free(data);
        return NULL;
    }

    int nro_bloque;
    if (recv(fd_cliente, &nro_bloque, sizeof(int), MSG_WAITALL) <= 0) {
        log_debug(logger, "WRITE: Worker desconectado al recibir nro_bloque");
        free(file_tag);
        free(data);
        return NULL;
    }

    char *contenido = malloc(TAMANIO_BLOQUE);
    if (recv(fd_cliente, contenido, TAMANIO_BLOQUE, MSG_WAITALL) <= 0) {
        log_debug(logger, "WRITE: Worker desconectado al recibir contenido");
        free(file_tag);
        free(contenido);
        free(data);
        return NULL;
    }

    log_debug(logger, "WRITE solicitado: %s - bloque lógico %d", file_tag, nro_bloque);

    // Parsear file_tag en nombre:tag
    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1]) {
        log_error(logger, "WRITE: Formato inválido en FILE:TAG");
        if (parts) string_array_destroy(parts);
        free(file_tag);
        free(contenido);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    char* nombre = parts[0];
    char* tag = parts[1];

    log_debug(logger, "WRITE: %s:%s - bloque %d - tamaño %d bytes",
             nombre, tag, nro_bloque, TAMANIO_BLOQUE);

    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata), "%s/files/%s/%s/metadata.config", punto_montaje, nombre, tag);

    char path_logical_dir[512];
    snprintf(path_logical_dir, sizeof(path_logical_dir), "%s/files/%s/%s/logical_blocks", punto_montaje, nombre, tag);

    t_config *metadata = config_create(path_metadata);
    if (!metadata) {
        log_error(logger, "No se pudo abrir metadata de %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(contenido);
        goto finalizar;
    }

    //verifico el estado
    char *estado = config_get_string_value(metadata, "ESTADO");
    if (strcmp(estado, "COMMITED") == 0) {
        log_error(logger, "Escritura no permitida: %s:%s está COMMITED", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        free(contenido);
        goto finalizar;
    }

    //obtengl el bloque fisico actual
    char **bloques = config_get_array_value(metadata, "BLOCKS");
    int cant_bloques = 0;
    while (bloques[cant_bloques]) cant_bloques++;

    if (nro_bloque >= cant_bloques) {
        log_error(logger, "Bloque logico %d fuera de rango (%d)", nro_bloque, cant_bloques);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        free(contenido);
        goto finalizar;
    }

    int bloque_fisico = atoi(bloques[nro_bloque]);

    char path_block_fisico[512];
    snprintf(path_block_fisico, sizeof(path_block_fisico), "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);

    char path_logical_block[512];
    snprintf(path_logical_block, sizeof(path_logical_block), "%s/%06d.dat", path_logical_dir, nro_bloque);

    //verifico si lo usa mas de un tag
    struct stat st;
    if (stat(path_block_fisico, &st) == -1) {
        log_error(logger, "Error leyendo estado del bloque físico %s", path_block_fisico);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        free(contenido);
        goto finalizar;
    }

    bool bloque_unico = (st.st_nlink == 1);

    int bloque_destino = bloque_fisico;
    if (!bloque_unico) {
        int cantidad_bloques = FS_SIZE / TAMANIO_BLOQUE;
        for (int i = 0; i < cantidad_bloques; i++) {
            if (!bitarray_test_bit(bitmap, i)) {
                bloque_destino = i;
                bitarray_set_bit(bitmap, i);
                msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
                // ✅ Log obligatorio: Bloque Físico Reservado
                log_info(logger, "##%d - Bloque Físico Reservado - Número de Bloque: %d", query_id, i);
                break;
            }
        }

        if (bloque_destino == bloque_fisico) {
            log_error(logger, "NO hay espacio libre para duplicar bloque");
            send(fd_cliente, &codigo_error, sizeof(int), 0);
            config_destroy(metadata);
            free(contenido);
            goto finalizar;
        }

        // creo el nuevo archivo físico
        char path_block_nuevo[512];
        snprintf(path_block_nuevo, sizeof(path_block_nuevo), "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_destino);

        int fd_new = open(path_block_nuevo, O_CREAT | O_RDWR | O_TRUNC, 0666);
        if (fd_new == -1) {
            log_error(logger, "No se pudo crear %s", path_block_nuevo);
            send(fd_cliente, &codigo_error, sizeof(int), 0);
            config_destroy(metadata);
            free(contenido);
            goto finalizar;
        }
        close(fd_new);

        unlink(path_logical_block);
        link(path_block_nuevo, path_logical_block);
        // ✅ Log obligatorio: Hard Link Agregado
        log_info(logger, "##%d - %s:%s Se agregó el hard link del bloque lógico %d al bloque físico %d", query_id, nombre, tag, nro_bloque, bloque_destino);
    }

    char path_final[512];
    snprintf(path_final, sizeof(path_final),
             "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_destino);

    int fd = open(path_final, O_WRONLY | O_TRUNC);
    if (fd == -1) {
        log_error(logger, "Error abriendo %s para escritura", path_final);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        free(contenido);
        goto finalizar;
    }

    write(fd, contenido, TAMANIO_BLOQUE);
    fsync(fd);
    close(fd);

    usleep(retardo_acceso_bloque * 1000);

    // ✅ Log obligatorio: Bloque Lógico Escrito
    log_info(logger, "##%d - Bloque Lógico Escrito %s:%s - Número de Bloque: %d", query_id, nombre, tag, nro_bloque);

    if (bloque_destino != bloque_fisico) {
        bloques[nro_bloque] = NULL;
        int fd_meta = open(path_metadata, O_WRONLY | O_TRUNC);
        if (fd_meta != -1) {
            int tam = config_get_int_value(metadata, "TAMAÑO");
            dprintf(fd_meta, "TAMAÑO=%d\nESTADO=%s\nBLOCKS=[", tam, estado);
            for (int i = 0; i < cant_bloques; i++) {
                if (i == nro_bloque)
                    dprintf(fd_meta, "%d", bloque_destino);
                else
                    dprintf(fd_meta, "%s", bloques[i]);
                if (i < cant_bloques - 1) dprintf(fd_meta, ",");
            }
            dprintf(fd_meta, "]\n");
            close(fd_meta);
        }
    }

    send(fd_cliente, &codigo_success, sizeof(int), 0);
	config_destroy(metadata);
    free(contenido);
finalizar:
    // Liberar memoria
    if (parts) string_array_destroy(parts);
    free(file_tag);
    // NO cerrar - manejado por atender_worker_storage
    // close(fd_cliente);
    free(data);
    return NULL;
}

void *atender_read(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;

    // Worker envía: [query_id][len_file][file_tag][numero_pagina]
    int query_id;
    if (recv(fd_cliente, &query_id, sizeof(int), MSG_WAITALL) <= 0) {
        log_debug(logger, "READ: Worker desconectado al recibir query_id");
        free(data);
        return NULL;
    }

    int len_file_tag;
    if (recv(fd_cliente, &len_file_tag, sizeof(int), MSG_WAITALL) <= 0) {
        log_debug(logger, "READ: Worker desconectado al recibir len_file_tag");
        free(data);
        return NULL;
    }
    
    char* file_tag = malloc(len_file_tag);
    if (recv(fd_cliente, file_tag, len_file_tag, MSG_WAITALL) <= 0) {
        log_debug(logger, "READ: Worker desconectado al recibir file_tag");
        free(file_tag);
        free(data);
        return NULL;
    }

    int nro_bloque;
    if (recv(fd_cliente, &nro_bloque, sizeof(int), MSG_WAITALL) <= 0) {
        log_debug(logger, "READ: Worker desconectado al recibir nro_bloque");
        free(file_tag);
        free(data);
        return NULL;
    }

    log_debug(logger, "READ solicitado: %s - bloque lógico %d", file_tag, nro_bloque);

    // Parsear file_tag en nombre:tag
    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1]) {
        log_error(logger, "READ: Formato inválido en FILE:TAG");
        if (parts) string_array_destroy(parts);
        free(file_tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    char* nombre = parts[0];
    char* tag = parts[1];

    log_debug(logger, "READ: %s:%s - bloque %d", nombre, tag, nro_bloque);

    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata),
             "%s/files/%s/%s/metadata.config", punto_montaje, nombre, tag);

    t_config *metadata = config_create(path_metadata);
    if (!metadata) {
        log_error(logger, "No se pudo abrir metadata de %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    char **bloques = config_get_array_value(metadata, "BLOCKS");
    if (!bloques) {
        log_error(logger, "No se pudo leer BLOCKS en metadata de %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }

    int cant_bloques = 0;
    while (bloques[cant_bloques]) cant_bloques++;

    if (nro_bloque >= cant_bloques) {
        log_error(logger, "Bloque lógico %d fuera de rango (%d)", nro_bloque, cant_bloques);
        int resultado = -1;
        send(fd_cliente, &resultado, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }

    int bloque_fisico = atoi(bloques[nro_bloque]);

    char path_block[512];
    snprintf(path_block, sizeof(path_block), "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);

    //leo el contenido del bloque
    int fd = open(path_block, O_RDONLY);
    if (fd == -1) {
        log_error(logger, "No se pudo abrir bloque físico %s", path_block);
        config_destroy(metadata);
        goto finalizar;
    }

    // Usar TAMANIO_BLOQUE global en lugar de tam_bloque
    char *buffer = malloc(TAMANIO_BLOQUE);
    if (!buffer) {
        log_error(logger, "No hay memoria para lectura de bloque");
        close(fd);
        config_destroy(metadata);
        goto finalizar;
    }

    ssize_t bytes_read = read(fd, buffer, TAMANIO_BLOQUE);
    close(fd);

    if (bytes_read < 0) {
        log_error(logger, "Error leyendo bloque %d (%s)", bloque_fisico, path_block);
        free(buffer);
        config_destroy(metadata);
        goto finalizar;
    }

    usleep(retardo_acceso_bloque * 1000);

    // ✅ Log obligatorio: Bloque Lógico Leído
    log_info(logger, "##%d - Bloque Lógico Leído %s:%s - Número de Bloque: %d", query_id, nombre, tag, nro_bloque);

    // Enviar código de resultado (0 = OK) antes de los datos
    int resultado = 0;
    send(fd_cliente, &resultado, sizeof(int), 0);
    
    // Worker espera solo el contenido del bloque (TAMANIO_BLOQUE bytes)
    send(fd_cliente, buffer, TAMANIO_BLOQUE, 0);

    free(buffer);
    config_destroy(metadata);
    
finalizar:
    // Liberar memoria
    if (parts) string_array_destroy(parts);
    free(file_tag);
    // NO cerrar - manejado por atender_worker_storage
    // close(fd_cliente);
    free(data);
	return NULL;
}

void *atender_tag(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;

    log_debug(logger, "TAG recibido - parseando paquete");

    // Recibir tamaño del buffer
    int buffer_size;
    if (recv(fd_cliente, &buffer_size, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(logger, "TAG: Error al recibir buffer_size");
        free(data);
        return NULL;
    }

    // Recibir buffer completo
    void* buffer = malloc(buffer_size);
    if (recv(fd_cliente, buffer, buffer_size, MSG_WAITALL) <= 0) {
        log_error(logger, "TAG: Error al recibir buffer");
        free(buffer);
        free(data);
        return NULL;
    }

    // Parsear buffer: [tam_query_id][query_id][tam_origen][origen][tam_destino][destino]
    int desplazamiento = 0;

    // 0. Leer query_id (primero su tamaño, luego el valor)
    int tam_query_id;
    memcpy(&tam_query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    int query_id;
    memcpy(&query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    // 1. Leer origen (formato File:Tag)
    int len_origen;
    memcpy(&len_origen, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    char* file_tag_origen = malloc(len_origen);
    memcpy(file_tag_origen, buffer + desplazamiento, len_origen);
    desplazamiento += len_origen;

    // 2. Leer destino (formato File:Tag)
    int len_destino;
    memcpy(&len_destino, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    char* file_tag_destino = malloc(len_destino);
    memcpy(file_tag_destino, buffer + desplazamiento, len_destino);

    log_debug(logger, "TAG: origen='%s', destino='%s'", file_tag_origen, file_tag_destino);

    // Parsear origen: nombre_archivo:tag_origen
    char **parts_origen = string_split(file_tag_origen, ":");
    if (!parts_origen || !parts_origen[0] || !parts_origen[1]) {
        log_error(logger, "TAG: Formato inválido en origen");
        if (parts_origen) string_array_destroy(parts_origen);
        free(file_tag_origen);
        free(file_tag_destino);
        free(buffer);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    // Parsear destino: nombre_archivo:tag_destino
    char **parts_destino = string_split(file_tag_destino, ":");
    if (!parts_destino || !parts_destino[0] || !parts_destino[1]) {
        log_error(logger, "TAG: Formato inválido en destino");
        string_array_destroy(parts_origen);
        if (parts_destino) string_array_destroy(parts_destino);
        free(file_tag_origen);
        free(file_tag_destino);
        free(buffer);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    char* nombre_archivo = parts_origen[0];
    char* tag_origen = parts_origen[1];
    char* tag_destino = parts_destino[1];

    log_debug(logger, "TAG solicitado para %s: %s -> %s", nombre_archivo, tag_origen, tag_destino);

    char path_org[512], path_dst[512];
    snprintf(path_org, sizeof(path_org), "%s/files/%s/%s", punto_montaje, nombre_archivo, tag_origen);
    snprintf(path_dst, sizeof(path_dst), "%s/files/%s/%s", punto_montaje, nombre_archivo, tag_destino);

    // Verificar si el tag destino ya existe
    struct stat st;
    if (stat(path_dst, &st) == 0) {
        log_error(logger, "TAG fallido: %s:%s ya existe", nombre_archivo, tag_destino);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    mkdir(path_dst, 0755);

    log_debug(logger, "Copiando directorio %s -> %s", path_org, path_dst);
    copiar_directorio(path_org, path_dst, logger);

    char path_meta[512];
    snprintf(path_meta, sizeof(path_meta), "%s/metadata.config", path_dst);

    t_config *meta = config_create(path_meta);
    if (meta) {
        config_set_value(meta, "ESTADO", "WORK_IN_PROGRESS");
        config_save(meta);
        config_destroy(meta);
    } else {
        log_error(logger, "No se pudo abrir metadata de destino: %s", path_meta);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    // ✅ Log obligatorio: Tag creado
    log_info(logger, "##%d - Tag creado %s:%s", query_id, nombre_archivo, tag_destino);
    send(fd_cliente, &codigo_success, sizeof(int), 0);
finalizar:
    // Liberar memoria
    string_array_destroy(parts_origen);
    string_array_destroy(parts_destino);
    free(file_tag_origen);
    free(file_tag_destino);
    free(buffer);
    // NO cerrar - manejado por atender_worker_storage
    // close(fd_cliente);
    free(data);
    return NULL;
}

void copiar_archivo(const char *src, const char *dst, t_log *logger) {
    int in = open(src, O_RDONLY);
    if (in < 0) {
        log_error(logger, "Error abriendo archivo origen: %s (%s)", src);
        return;
    }

    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        log_error(logger, "Error creando archivo destino: %s (%s)", dst);
        close(in);
        return;
    }

    char buffer[4096];
    ssize_t bytes;
    while ((bytes = read(in, buffer, sizeof(buffer))) > 0) {
        write(out, buffer, bytes);
    }

    close(in);
    close(out);
}


void copiar_directorio(const char *src, const char *dst, t_log *logger) {
    DIR *dir = opendir(src);
    if (!dir) {
        log_error(logger, "Error abriendo directorio origen: %s (%s)", src);
        return;
    }

    mkdir(dst, 0755);

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;

        char path_src[512];
        char path_dst[512];
        snprintf(path_src, sizeof(path_src), "%s/%s", src, entry->d_name);
        snprintf(path_dst, sizeof(path_dst), "%s/%s", dst, entry->d_name);

        struct stat st;
        stat(path_src, &st);

        if (S_ISDIR(st.st_mode)) {
            copiar_directorio(path_src, path_dst, logger);
        } else if (S_ISREG(st.st_mode)) {
            copiar_archivo(path_src, path_dst, logger);
        }
    }

    closedir(dir);
}

void *atender_commit(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    log_debug(logger, "COMMIT recibido - parseando paquete");

    // Recibir tamaño del buffer
    int buffer_size;
    if (recv(fd_cliente, &buffer_size, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(logger, "COMMIT: Error al recibir buffer_size");
        free(data);
        return NULL;
    }

    // Recibir buffer completo
    void* buffer = malloc(buffer_size);
    if (recv(fd_cliente, buffer, buffer_size, MSG_WAITALL) <= 0) {
        log_error(logger, "COMMIT: Error al recibir buffer");
        free(buffer);
        free(data);
        return NULL;
    }

    // Parsear buffer: [tam_query_id][query_id][tam_file_tag][file_tag]
    int desplazamiento = 0;

    // 0. Leer query_id (primero su tamaño, luego el valor)
    int tam_query_id;
    memcpy(&tam_query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    int query_id;
    memcpy(&query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    // 1. Leer file_tag (primero su tamaño, luego el valor)
    int len_file_tag;
    memcpy(&len_file_tag, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    char* file_tag = malloc(len_file_tag);
    memcpy(file_tag, buffer + desplazamiento, len_file_tag);

    log_debug(logger, "COMMIT: file_tag='%s'", file_tag);

    // Parsear file_tag en nombre:tag
    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1]) {
        log_error(logger, "COMMIT: Formato inválido en FILE:TAG");
        if (parts) string_array_destroy(parts);
        free(file_tag);
        free(buffer);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    char* nombre = parts[0];
    char* tag = parts[1];

    log_debug(logger, "COMMIT solicitado para %s:%s", nombre, tag);

    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata),
             "%s/files/%s/%s/metadata.config", punto_montaje, nombre, tag);

    t_config *metadata = config_create(path_metadata);
    if (!metadata) {
        log_error(logger, "No se pudo abrir metadata del tag %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    char *estado = config_get_string_value(metadata, "ESTADO");
    if (estado && strcmp(estado, "COMMITED") == 0) {
        log_debug(logger, "Tag %s:%s ya se encuentra commitado", nombre, tag);
        send(fd_cliente, &codigo_success, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }

    char **bloques = config_get_array_value(metadata, "BLOCKS");
    if (!bloques) {
        log_error(logger, "No se pudo leer BLOCKS de %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }

    int cant_bloques = 0;
    while (bloques[cant_bloques]) cant_bloques++;

    char **bloques_editables = calloc(cant_bloques + 1, sizeof(char*));
    if (!bloques_editables) {
        log_error(logger, "Sin memoria para bloques_editables");
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }
    for (int i = 0; i < cant_bloques; i++) bloques_editables[i] = strdup(bloques[i]);

    char path_hash_index[512];
    snprintf(path_hash_index, sizeof(path_hash_index),
             "%s/blocks_hash_index.config", punto_montaje);

    t_config *hash_index = config_create(path_hash_index);
    if (!hash_index) {
        log_error(logger, "No se pudo abrir %s", path_hash_index);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        for (int i = 0; i < cant_bloques; i++) free(bloques_editables[i]);
        free(bloques_editables);
        config_destroy(metadata);
        goto finalizar;
    }
    char path_logical_dir[512];
    snprintf(path_logical_dir, sizeof(path_logical_dir),
             "%s/files/%s/%s/logical_blocks", punto_montaje, nombre, tag);

    for (int i = 0; i < cant_bloques; i++) {
        int bloque_fisico = atoi(bloques[i]);
        
        log_debug(logger, "COMMIT: Procesando bloque %d/%d - bloque físico %d", i+1, cant_bloques, bloque_fisico);

        char path_block_actual[512];
        snprintf(path_block_actual, sizeof(path_block_actual),
                 "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);

        log_debug(logger, "COMMIT: Calculando hash de %s", path_block_actual);
        
        char hash[33];
        if (calcular_hash_archivo_md5(path_block_actual, hash) != 0) {
            log_error(logger, "Error calculando hash de %s", path_block_actual);
            continue;
        }
        log_debug(logger, "Bloque %d hash: %s", bloque_fisico, hash);

        if (config_has_property(hash_index, hash)) {
            const char *valor = config_get_string_value(hash_index, hash);
            int bloque_confirmado = atoi(valor + 5);

            if (bloque_confirmado == bloque_fisico) {
                continue;
            }

            char path_block_confirmado[512];
            snprintf(path_block_confirmado, sizeof(path_block_confirmado),
                     "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_confirmado);

            char path_logical_i[512];
            snprintf(path_logical_i, sizeof(path_logical_i),
                     "%s/%06d.dat", path_logical_dir, i);

            if (unlink(path_logical_i) == 0) {
                // ✅ Log obligatorio: Hard Link Eliminado
                log_info(logger, "##%d - %s:%s Se eliminó el hard link del bloque lógico %d al bloque físico %d",
                         query_id, nombre, tag, i, bloque_fisico);
            } else {
                log_error(logger, "unlink falló para %s", path_logical_i);
            }

            if (link(path_block_confirmado, path_logical_i) == 0) {
                // ✅ Log obligatorio: Hard Link Agregado
                log_info(logger, "##%d - %s:%s Se agregó el hard link del bloque lógico %d al bloque físico %d",
                         query_id, nombre, tag, i, bloque_confirmado);
                // ✅ Log obligatorio: Deduplicación de Bloque
                log_info(logger, "##%d - %s:%s Bloque Lógico %d se reasigna de %d a %d",
                         query_id, nombre, tag, i, bloque_fisico, bloque_confirmado);
            } else {
                log_error(logger, "link(%s -> %s) falló", path_block_confirmado, path_logical_i);
            }

            free(bloques_editables[i]);
            char nuevo_num[16];
            snprintf(nuevo_num, sizeof(nuevo_num), "%d", bloque_confirmado);
            bloques_editables[i] = strdup(nuevo_num);

            struct stat st;
            if (stat(path_block_actual, &st) == 0) {
                if (st.st_nlink == 1 && bloque_fisico != 0) {
                    bitarray_clean_bit(bitmap, bloque_fisico);
                    msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
                    // ✅ Log obligatorio: Bloque Físico Liberado
                    log_info(logger, "##%d - Bloque Físico Liberado - Número de Bloque: %d", query_id, bloque_fisico);
                }
            }
        } else {
            char valor_bloque[16];
            snprintf(valor_bloque, sizeof(valor_bloque), "block%04d", bloque_fisico);
            config_set_value(hash_index, hash, valor_bloque);
            log_debug(logger, "Hash nuevo agregado al índice: %s=%s", hash, valor_bloque);
        }
    }

    config_save(hash_index);
    config_destroy(hash_index);

    int tamano = config_get_int_value(metadata, "TAMAÑO");
    int fd = open(path_metadata, O_WRONLY | O_TRUNC);
    if (fd != -1) {
        dprintf(fd, "TAMAÑO=%d\nESTADO=COMMITED\nBLOCKS=[", tamano);
        for (int i = 0; i < cant_bloques; i++) {
            dprintf(fd, "%s%s", bloques_editables[i], (i < cant_bloques - 1) ? "," : "");
        }
        dprintf(fd, "]\n");
        close(fd);
        // ✅ Log obligatorio: Commit de Tag
        log_info(logger, "##%d - Commit de File:Tag %s:%s", query_id, nombre, tag);
    } else {
        log_error(logger, "No se pudo abrir metadata para escribir COMMITED");
    }

    for (int i = 0; i < cant_bloques; i++) free(bloques_editables[i]);
    free(bloques_editables);

    send(fd_cliente, &codigo_success, sizeof(int), 0);
    config_destroy(metadata);

finalizar:
    // Liberar memoria
    if (parts) string_array_destroy(parts);
    free(file_tag);
    free(buffer);
    // NO cerrar - manejado por atender_worker_storage
    // close(fd_cliente);
    free(data);
    return NULL;
}

//TODO modificar aca
int calcular_hash_archivo_md5(const char *path, char *output_hash) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        log_error(storage_logger, "calcular_hash: No se pudo abrir %s", path);
        return -1;
    }

    unsigned char *buffer = malloc(TAMANIO_BLOQUE);
    if (!buffer) {
        log_error(storage_logger, "calcular_hash: Sin memoria para buffer");
        close(fd);
        return -1;
    }

    ssize_t bytes_read = read(fd, buffer, TAMANIO_BLOQUE);
    close(fd);
    
    if (bytes_read < 0) {
        log_error(storage_logger, "calcular_hash: Error leyendo archivo %s", path);
        free(buffer);
        return -1;
    }

    log_debug(storage_logger, "calcular_hash: Leídos %zd bytes de %s", bytes_read, path);

    char *hash = crypto_md5(buffer, (size_t)bytes_read);
    free(buffer);

    if (!hash) {
        log_error(storage_logger, "calcular_hash: crypto_md5 devolvió NULL");
        return -1;
    }

    strcpy(output_hash, hash);

    free(hash);

    return 0;

    /*unsigned char hash_bytes[MD5_DIGEST_LENGTH];
    MD5(buffer, bytes_read, hash_bytes);
    
    free(buffer);
    
    for (int i = 0; i < MD5_DIGEST_LENGTH; i++) {
        sprintf(output_hash + (i * 2), "%02x", hash_bytes[i]);
    }
    output_hash[32] = '\0';
    
    log_debug(storage_logger, "calcular_hash: Hash MD5 calculado: %s", output_hash);
    
    return 0;*/
}

void actualizar_lista_bloques(t_config *meta, char **bloques) {
    if (!meta || !bloques) return;

    char *lista_bloques = string_new();
    string_append(&lista_bloques, "[");

    for (int i = 0; bloques[i] != NULL; i++) {
        string_append(&lista_bloques, bloques[i]);
        if (bloques[i + 1] != NULL)
            string_append(&lista_bloques, ",");
    }

    string_append(&lista_bloques, "]");

    config_set_value(meta, "BLOCKS", lista_bloques);

    free(lista_bloques);
}

void *atender_flush(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
    send(data->socket_cliente, &codigo, sizeof(int), 0);
	return;
}

/*
int remover_callback(const char *fpath, const structs stat *sb, int typeflag, struct FTW *ftwbuf) {
    remove(fpath);
    return 0;
}

void eliminar_directorio_recursivo(const char *path) {
    nftw(path, remover_callback, 64, FTW_DEPTH | FTW_PHYS);
}*/

void eliminar_directorio_recursivo(const char *path) {
    char comando[600];
    snprintf(comando, sizeof(comando), "rm -rf %s", path);
    system(comando);
}

void *atender_delete(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;

    log_debug(logger, "DELETE recibido - parseando paquete");

    // Recibir tamaño del buffer
    int buffer_size;
    if (recv(fd_cliente, &buffer_size, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(logger, "DELETE: Error al recibir buffer_size");
        free(data);
        return NULL;
    }

    // Recibir buffer completo
    void* buffer = malloc(buffer_size);
    if (!buffer) {
        log_error(logger, "DELETE: Sin memoria para buffer");
        free(data);
        return NULL;
    }
    if (recv(fd_cliente, buffer, buffer_size, MSG_WAITALL) <= 0) {
        log_error(logger, "DELETE: Error al recibir buffer");
        free(buffer);
        free(data);
        return NULL;
    }

    // Parsear buffer: [tam_query_id][query_id][tam_file_tag][file_tag]
    int desplazamiento = 0;

    // 0. Leer query_id (primero su tamaño, luego el valor)
    int tam_query_id;
    memcpy(&tam_query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    int query_id;
    memcpy(&query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    // 1. Leer file_tag (primero su tamaño, luego el valor)
    int len_file_tag;
    memcpy(&len_file_tag, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    char* file_tag = malloc(len_file_tag + 1); //aseguro desplazamiento
    memcpy(file_tag, buffer + desplazamiento, len_file_tag);

    log_debug(logger, "DELETE: file_tag='%s'", file_tag);

    // Parsear file_tag en nombre:tag
    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1]) {
        log_error(logger, "DELETE: Formato inválido en FILE:TAG");
        if (parts) string_array_destroy(parts);
        free(file_tag);
        free(buffer);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    char* nombre = parts[0];
    char* tag = parts[1];

    log_debug(logger, "DELETE solicitado para %s:%s", nombre, tag);

    char path_tag[512];
    snprintf(path_tag, sizeof(path_tag), "%s/files/%s/%s", punto_montaje, nombre, tag);

    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata),
             "%s/metadata.config", path_tag);

    t_config *metadata = config_create(path_metadata);
    if (!metadata) {
        log_error(logger, "No se pudo abrir metadata del tag %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    char **bloques = config_get_array_value(metadata, "BLOCKS");
    if (!bloques) {
        log_error(logger, "No se pudieron leer los bloques del metadata de %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }

    //obtengo el directorio de bloques fisicos de ese tag
    char path_logical_dir[512];
    snprintf(path_logical_dir, sizeof(path_logical_dir), "%s/logical_blocks", path_tag);

     for (int i = 0; bloques[i] != NULL; i++) {
        int bloque_fisico = atoi(bloques[i]);

        char path_logical_block[512];
        snprintf(path_logical_block, sizeof(path_logical_block),
                 "%s/%06d.dat", path_logical_dir, i);

        if (unlink(path_logical_block) == 0) {
            // ✅ Log obligatorio: Hard Link Eliminado
            log_info(logger, "##%d - %s:%s Se eliminó el hard link del bloque lógico %d al bloque físico %d", query_id, nombre, tag, i, bloque_fisico);
        } else {
            log_error(logger, "DELETE: No se pudo unlinkear %s", path_logical_block);
        }

        char path_block_fisico[512];
        snprintf(path_block_fisico, sizeof(path_block_fisico), "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);
        struct stat st;
        if (stat(path_block_fisico, &st) == -1) {
            log_error(logger, "Error leyendo estado del bloque físico %s", path_block_fisico);
            continue;
        }

        //si es 1, solo lo referencia el archivo fisico
        if (st.st_nlink == 1 && bloque_fisico != 0) {
            bitarray_clean_bit(bitmap, bloque_fisico);
            msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
            // ✅ Log obligatorio: Bloque Físico Liberado
            log_info(logger, "##%d - Bloque Físico Liberado - Número de Bloque: %d", query_id, bloque_fisico);
        }
    }

    config_destroy(metadata);

    eliminar_directorio_recursivo(path_tag);
    // ✅ Log obligatorio: Tag Eliminado
    log_info(logger, "##%d - Tag Eliminado %s:%s", query_id, nombre, tag);

    send(fd_cliente, &codigo_success, sizeof(int), 0);

finalizar:
    // Liberar memoria
    if (parts) string_array_destroy(parts);
    free(file_tag);
    free(buffer);
    // NO cerrar - manejado por atender_worker_storage
    // close(fd_cliente);
    free(data);
    return NULL;
}

void *atender_end(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
    send(data->socket_cliente, &codigo, sizeof(int), 0);
	return;
}

// ✅ IMPLEMENTACIÓN LOCAL de atender_worker_storage que sobrescribe la de utils.c
void *atender_worker_storage(void *arg)
{
	t_attend_client_data_storage *data = (t_attend_client_data_storage *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = storage_logger;  // Usar logger global de storage
	
	// ✅ Log obligatorio: Conexión de Worker
	pthread_mutex_lock(&mutex_workers_storage);
	int mi_worker_id = ++worker_id_counter;
	cantidad_workers_conectados++;
	log_info(logger, "## Se conecta el Worker %d - Cantidad de Workers: %d", mi_worker_id, cantidad_workers_conectados);
	pthread_mutex_unlock(&mutex_workers_storage);
	
	// Enviar tamaño de bloque (handshake inicial)
	log_debug(logger, "Enviando tamaño de bloque al Worker %d: %d", mi_worker_id, TAMANIO_BLOQUE);
	int bytes = send(fd_cliente, &TAMANIO_BLOQUE, sizeof(int), 0);
	if (bytes == -1)
	{
		log_error(logger, "Fallo el envio del tamaño de bloque");
		pthread_mutex_lock(&mutex_workers_storage);
		cantidad_workers_conectados--;
		log_info(logger, "## Se desconecta el Worker %d - Cantidad de Workers: %d", mi_worker_id, cantidad_workers_conectados);
		pthread_mutex_unlock(&mutex_workers_storage);
		close(fd_cliente);
		free(data);
		return NULL;
	}
	
	// Loop para procesar operaciones del Worker en la misma conexión
	log_debug(logger, "Worker %d conectado - esperando operaciones...", mi_worker_id);
	
	while (1)
	{
		int cod_op;
		bytes = recv(fd_cliente, &cod_op, sizeof(int), MSG_WAITALL);
		
		if (bytes <= 0)
		{
			log_debug(logger, "Worker %d desconectado (recv)", mi_worker_id);
			break;
		}
		
		log_debug(logger, "Worker %d - Operación recibida: %d", mi_worker_id, cod_op);
		
		// Crear data para los handlers (NO la liberamos, ellos lo hacen)
		t_attend_client_data_storage *handler_data = malloc(sizeof(t_attend_client_data_storage));
		handler_data->socket_cliente = fd_cliente;
		handler_data->logger = logger;
		handler_data->block_size = TAMANIO_BLOQUE;
		
		// Procesar según el código de operación
		switch (cod_op)
		{
		case 20:  // CREATE
			atender_create(handler_data);
			break;
		case 21:  // TRUNCATE
			atender_truncate(handler_data);
			break;
		case 22:  // WRITE
			atender_write(handler_data);
			break;
		case 23:  // READ
			atender_read(handler_data);
			break;
		case 24:  // TAG
			atender_tag(handler_data);
			break;
		case 25:  // COMMIT
			atender_commit(handler_data);
			break;
		case 26:  // FLUSH
			atender_flush(handler_data);
			break;
		case 27:  // DELETE
			atender_delete(handler_data);
			break;
		case 28:  // END
			atender_end(handler_data);
			log_debug(logger, "Worker %d envió END, cerrando conexión", mi_worker_id);
			goto finalizar;
		default:
			log_warning(logger, "Código de operación desconocido del Worker %d: %d", mi_worker_id, cod_op);
			free(handler_data);
			break;
		}
	}
	
finalizar:
	// ✅ Log obligatorio: Desconexión de Worker
	pthread_mutex_lock(&mutex_workers_storage);
	cantidad_workers_conectados--;
	log_info(logger, "## Se desconecta el Worker %d - Cantidad de Workers: %d", mi_worker_id, cantidad_workers_conectados);
	pthread_mutex_unlock(&mutex_workers_storage);
	
	close(fd_cliente);
	free(data);
	return NULL;
}

int main(int argc, char *argv[])
{
    // Ignorar SIGPIPE para evitar crash cuando un Worker se desconecta abruptamente
    signal(SIGPIPE, SIG_IGN);
    
    iniciar_config_storage(argv[1]);
    iniciar_logger_storage();
    leer_config();
    logear_config();
	iniciar_directorios_archivos();

    storage_server = iniciar_servidor(puerto_escucha);

    while (1)
	{
		pthread_t thread;

		t_attend_client_data_storage *thread_data = malloc(sizeof(t_attend_client_data_storage));
		thread_data->socket_cliente = accept(storage_server, NULL, NULL);

		if (thread_data->socket_cliente == -1)
		{
			log_error(storage_logger, "Error al aceptar conexión");
			free(thread_data);
			continue;
		}
		thread_data->logger = storage_logger;
        thread_data->block_size = TAMANIO_BLOQUE;

		int cod_op;
		int bytes_recibidos = recv(thread_data->socket_cliente, &cod_op, sizeof(int), 0);

		if (bytes_recibidos <= 0)
		{
			log_error(storage_logger, "Error al recibir código de operación");
			close(thread_data->socket_cliente);
			free(thread_data);
			continue;
		}

		log_debug(storage_logger, "Llego una nueva conexion. Cod Op: %d", cod_op);
		switch (cod_op)
		{
		case 2:  // TAM_BLOQUE - Worker handshake
			pthread_create(&thread,
						   NULL,
						   (void *)atender_worker_storage,
						   thread_data);
			pthread_detach(thread);
			break;
			
		case 20:  // CREATE
            pthread_create(&thread,
						   NULL,
						   (void *)atender_create,
						   thread_data);
			pthread_detach(thread);
            break;
            
        case 21:  // TRUNCATE
            pthread_create(&thread,
						   NULL,
						   (void *)atender_truncate,
						   thread_data);
			pthread_detach(thread);
            break;
            
        case 22:  // WRITE
            pthread_create(&thread,
						   NULL,
						   (void *)atender_write,
						   thread_data);
			pthread_detach(thread);
            break;
            
        case 23:  // READ
            pthread_create(&thread,
						   NULL,
						   (void *)atender_read,
						   thread_data);
			pthread_detach(thread);
            break;
            
        case 24:  // TAG
            pthread_create(&thread,
						   NULL,
						   (void *)atender_tag,
						   thread_data);
			pthread_detach(thread);
            break;
            
        case 25:  // COMMIT
            pthread_create(&thread,
						   NULL,
						   (void *)atender_commit,
						   thread_data);
			pthread_detach(thread);
            break;
            
        case 26:  // FLUSH
            pthread_create(&thread,
						   NULL,
						   (void *)atender_flush,
						   thread_data);
			pthread_detach(thread);
            break;
            
        case 27:  // DELETE
            pthread_create(&thread,
						   NULL,
						   (void *)atender_delete,
						   thread_data);
			pthread_detach(thread);
            break;
            
        case 28:  // END
            pthread_create(&thread,
						   NULL,
						   (void *)atender_end,
						   thread_data);
			pthread_detach(thread);
            break;
			
		default:
			log_warning(storage_logger, "Código de operación desconocido: %d", cod_op);
			close(thread_data->socket_cliente);
			free(thread_data);
			break;
		}
	}

    config_destroy(storage_config);

    return 0;
}
