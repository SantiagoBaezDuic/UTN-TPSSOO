// #define _XOPEN_SOURCE 500
// #include <ftw.h>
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

typedef struct
{
    int fs_size;
    int block_size;
} Superblock;

t_bitarray *bitmap = NULL;
void *bitmap_mmap_ptr = NULL;
size_t bitmap_bytes = 0;
int bitmap_fd = -1;
int codigo = 200;
int codigo_success = 0; // ✅ Cambiar a 0 para que Worker lo interprete como éxito
int codigo_error = -1;

// ✅ Contador de workers conectados
int cantidad_workers_conectados = 0;
int worker_id_counter = 0;
pthread_mutex_t mutex_workers_storage = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_bitmap = PTHREAD_MUTEX_INITIALIZER;

void crear_superblock();
t_bitarray *crear_bitmap();
void cargar_bitmap_existente();
void crear_blocks_hash_index();
void crear_physical_blocks();
void crear_dir_files();
int leer_superblock();

pthread_mutex_t mutex_create = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_truncate = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_write = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_read = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_tag = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_commit = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_flush = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_delete = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_end = PTHREAD_MUTEX_INITIALIZER;

void iniciar_config_storage(char *ruta_config)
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
    if (strcasecmp(fresh_start, "TRUE") == 0)
    {
        log_debug(storage_logger, "Inicializando FileSystem desde cero");
        // Elimino fs anterior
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
    }
    else
    {
        log_debug(storage_logger, "Levantando FileSystem existente");
        if (leer_superblock() != 0)
        {
            log_error(storage_logger, "No se pudo leer un superblock válido. Saliendo.");
            exit(EXIT_FAILURE);
        }
        cargar_bitmap_existente();
    }
};

// Creo el archivo superblock y le inserto data
void crear_superblock()
{
    char path_archivo[256];
    snprintf(path_archivo, sizeof(path_archivo), "%s/superblock.config", punto_montaje);
    int superblock_file = open(path_archivo, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
    if (superblock_file == -1)
    {
        log_error(storage_logger, "Error al crear el superblock");
        return;
    }

    char buffer[128];
    int len = snprintf(buffer, sizeof(buffer), "FS_SIZE=%d\nBLOCK_SIZE=%d\n", FS_SIZE, TAMANIO_BLOQUE);
    if (write(superblock_file, buffer, len) == -1)
    {
        log_error(storage_logger, "Error al escribir en el superblock.config");
        close(superblock_file);
        return;
    }
    fsync(superblock_file);
    close(superblock_file);
    log_debug(storage_logger, "Archivo superblock creado");
};

int leer_superblock()
{
    char path_archivo[256];
    snprintf(path_archivo, sizeof(path_archivo), "%s/superblock.config", punto_montaje);

    log_debug(storage_logger, "Intentando leer superblock desde: %s", path_archivo);

    t_config *config = config_create(path_archivo);
    if (!config)
    {
        log_error(storage_logger, "Error al leer superblock.config");
        return -1;
    }

    if (!config_has_property(config, "FS_SIZE") ||
        !config_has_property(config, "BLOCK_SIZE"))
    {
        log_error(storage_logger, "superblock.config inválido: faltan FS_SIZE o BLOCK_SIZE");
        config_destroy(config);
        return -1;
    }

    int fs_size = config_get_int_value(config, "FS_SIZE");
    int block_size = config_get_int_value(config, "BLOCK_SIZE");

    if (fs_size <= 0 || block_size <= 0 || fs_size % block_size != 0)
    {
        log_error(storage_logger,
                  "superblock.config inconsistente: FS_SIZE=%d, BLOCK_SIZE=%d. "
                  "FS_SIZE debe ser >0, BLOCK_SIZE >0 y FS_SIZE múltiplo de BLOCK_SIZE.",
                  fs_size, block_size);
        config_destroy(config);
        return -1;
    }

    FS_SIZE = fs_size;
    TAMANIO_BLOQUE = block_size;

    log_debug(storage_logger, "Superblock leído: FS_SIZE=%d, BLOCK_SIZE=%d", FS_SIZE, TAMANIO_BLOQUE);
    config_destroy(config);
    return 0;
}

// Cargar bitmap existente cuando FRESH_START=FALSE
void cargar_bitmap_existente()
{
    char path_archivo[256];
    snprintf(path_archivo, sizeof(path_archivo), "%s/bitmap.bin", punto_montaje);

    log_debug(storage_logger, "Cargando bitmap existente. FS_SIZE=%d, TAMANIO_BLOQUE=%d", FS_SIZE, TAMANIO_BLOQUE);

    if (FS_SIZE <= 0 || TAMANIO_BLOQUE <= 0)
    {
        log_error(storage_logger, "ERROR: FS_SIZE o TAMANIO_BLOQUE no inicializados! Superblock corrupto.");
        // Acá es preferible terminar el proceso, porque el FS está corrupto
        exit(EXIT_FAILURE);
    }

    int cantidad_bloques = FS_SIZE / TAMANIO_BLOQUE;
    bitmap_bytes = (cantidad_bloques + 7) / 8;

    log_debug(storage_logger, "Bitmap: cantidad_bloques=%d, bitmap_bytes=%zu", cantidad_bloques, bitmap_bytes);

    // ✅ Validar tamaño real del archivo
    struct stat st;
    if (stat(path_archivo, &st) == -1)
    {
        log_error(storage_logger, "Error al hacer stat de bitmap.bin (errno=%d: %s)", errno, strerror(errno));
        exit(EXIT_FAILURE);
    }

    if ((size_t)st.st_size < bitmap_bytes)
    {
        log_error(storage_logger,
                  "bitmap.bin tiene tamaño %ld bytes y se esperaban %zu bytes. FS inconsistente. "
                  "Probablemente cambiaste FS_SIZE o BLOCK_SIZE. Usá FRESH_START=TRUE para reformatear.",
                  st.st_size, bitmap_bytes);
        exit(EXIT_FAILURE);
    }

    int bitmap_file = open(path_archivo, O_RDWR);
    if (bitmap_file == -1)
    {
        log_error(storage_logger, "Error al abrir bitmap.bin existente (errno=%d: %s)", errno, strerror(errno));
        exit(EXIT_FAILURE);
    }

    void *bitmap_mem = mmap(NULL, bitmap_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, bitmap_file, 0);
    if (bitmap_mem == MAP_FAILED)
    {
        log_error(storage_logger, "Error en mmap de bitmap existente (errno=%d: %s)", errno, strerror(errno));
        close(bitmap_file);
        exit(EXIT_FAILURE);
    }

    // ✅ NO hacemos memset: mantenemos el bitmap del disco
    bitmap = bitarray_create_with_mode((char *)bitmap_mem, bitmap_bytes, LSB_FIRST);
    bitmap_fd = bitmap_file;
    bitmap_mmap_ptr = bitmap_mem;

    // Contar bloques ocupados para verificar
    int bloques_ocupados = 0;
    for (int i = 0; i < cantidad_bloques; i++)
    {
        if (bitarray_test_bit(bitmap, i))
        {
            bloques_ocupados++;
        }
    }

    log_debug(storage_logger, "Bitmap cargado: %d bloques totales, %d ocupados, %d libres",
              cantidad_bloques, bloques_ocupados, cantidad_bloques - bloques_ocupados);
}

// t_bitarray* crear_bitmap(const char* punto_montaje, int fs_size, int block_size){
t_bitarray *crear_bitmap()
{
    char path_archivo[256];
    // sprintf(path_archivo, "%s/%s", punto_montaje, "bitmap.bin");
    snprintf(path_archivo, sizeof(path_archivo), "%s/bitmap.bin", punto_montaje);

    int cantidad_bloques = FS_SIZE / TAMANIO_BLOQUE;
    bitmap_bytes = (cantidad_bloques + 7) / 8;

    int bitmap_file = open(path_archivo, O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
    if (bitmap_file == -1)
    {
        log_error(storage_logger, "Error al crear el archivo bitmap.bin");
        return NULL;
    }

    // aca seteo el tamaño del bitmap
    if (ftruncate(bitmap_file, bitmap_bytes) == -1)
    {
        log_error(storage_logger, "Error al setear el tamaño del bitmap");
        close(bitmap_file);
        return NULL;
    }

    void *bitmap_mem = mmap(NULL, bitmap_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, bitmap_file, 0);
    if (bitmap_mem == MAP_FAILED)
    {
        log_error(storage_logger, "Error en mmap de birmap");
        close(bitmap_file);
        return NULL;
    }

    memset(bitmap_mem, 0, bitmap_bytes);      // pongo todos los bloques en 0
    msync(bitmap_mem, bitmap_bytes, MS_SYNC); // actualizo en disco

    // creo el bitmap sobre el mmap
    bitmap = bitarray_create_with_mode((char *)bitmap_mem, bitmap_bytes, LSB_FIRST);
    bitmap_fd = bitmap_file;
    bitmap_mmap_ptr = bitmap_mem;

    // seteo el primer bit en 0
    bitarray_set_bit(bitmap, 0);
    msync(bitmap_mmap_ptr, bitmap_bytes, MS_ASYNC);

    log_debug(storage_logger, "Bitmap creado con %d bloques (%zu bytes)", cantidad_bloques, bitmap_bytes);

    return bitmap;
};

void crear_blocks_hash_index()
{
    char path_archivo[256];
    snprintf(path_archivo, sizeof(path_archivo), "%s/blocks_hash_index.config", punto_montaje);

    int block_hash_index_file = open(path_archivo, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
    if (block_hash_index_file == -1)
    {
        log_error(storage_logger, "Error al crear el block_hash_index");
        return;
    }

    fsync(block_hash_index_file);
    close(block_hash_index_file);

    log_debug(storage_logger, "block_hash_index_file creado");
}

void crear_physical_blocks()
{
    char dir_path[256];
    snprintf(dir_path, sizeof(dir_path), "%s/physical_blocks", punto_montaje);
    mkdir(dir_path, 0755); // que es el 0755

    int cant_bloques = FS_SIZE / TAMANIO_BLOQUE;

    // Inicializo el buffer en 0
    char *buffer = calloc(1, TAMANIO_BLOQUE);
    for (int i = 0; i < cant_bloques; i++)
    {
        char file_path[256];
        snprintf(file_path, sizeof(file_path), "%s/block%04d.dat", dir_path, i);

        int file = open(file_path, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
        if (file == -1)
        {
            log_error(storage_logger, "Error creando %s", file_path);
            continue;
        }

        if (write(file, buffer, TAMANIO_BLOQUE) != TAMANIO_BLOQUE)
        {
            log_error(storage_logger, "Error inicializando %s", file_path);
        }

        close(file);
    }

    free(buffer);
    log_debug(storage_logger, "physical_blocks creado");
}

void crear_dir_files()
{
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
    if (fd == -1)
    {
        log_error(storage_logger, "Error creando metadata.config");
        return;
    }

    char buffer[256];
    int len = snprintf(buffer, sizeof(buffer),
                       "TAMAÑO=%d\nESTADO=COMMITED\nBLOCKS=[]\n", TAMANIO_BLOQUE);

    if (write(fd, buffer, len) != len)
    {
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

    if (link(path_block0, path_logical0) != 0)
    {
        log_error(storage_logger, "Error creando hard link a block0000.dat");
    }
    else
    {
        log_debug(storage_logger, "Hard link creado: %s → %s", path_logical0, path_block0);
    }
}

void *atender_create(void *arg)
{
    t_attend_client_data_storage *data = (t_attend_client_data_storage *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    log_debug(logger, "CREATE recibido - parseando paquete");

    // --- 1) Leer buffer_size ---
    int buffer_size;
    if (recv(fd_cliente, &buffer_size, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_error(logger, "CREATE: Error al recibir buffer_size");
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    if (buffer_size <= 0)
    {
        log_error(logger, "CREATE: buffer_size inválido (%d)", buffer_size);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    // --- 2) Recibir buffer completo ---
    void *buffer = malloc(buffer_size);
    if (!buffer)
    {
        log_error(logger, "CREATE: sin memoria para buffer");
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    if (recv(fd_cliente, buffer, buffer_size, MSG_WAITALL) <= 0)
    {
        log_error(logger, "CREATE: Error al recibir buffer");
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(buffer);
        free(data);
        return NULL;
    }

    // --- 3) Parseo del buffer ---
    int desplazamiento = 0;

    // query_id
    int tam_qid;
    memcpy(&tam_qid, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    int query_id;
    memcpy(&query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    // file_tag
    int len_file_tag;
    memcpy(&len_file_tag, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    if (len_file_tag <= 0 || len_file_tag >= 256)
    {
        log_error(logger, "CREATE: tamaño invalido para file_tag (%d)", len_file_tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(buffer);
        free(data);
        return NULL;
    }

    // VALIDAR que no nos pasemos del buffer
    if (desplazamiento + len_file_tag > buffer_size) {
        log_error(logger, "TAG: buffer overflow detectado");
        free(buffer);
        free(data);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        return NULL;
    }

    char file_tag[256];
    memcpy(file_tag, buffer + desplazamiento, len_file_tag);
    file_tag[len_file_tag] = '\0';

    if (len_file_tag > 0 && file_tag[len_file_tag - 1] != '\0') {
        file_tag[len_file_tag] = '\0';
    }
    desplazamiento += len_file_tag;

    log_debug(logger, "CREATE: query_id=%d, file_tag='%s'", query_id, file_tag);

    // --- 4) Separar file:tag ---
    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1])
    {
        log_error(logger, "CREATE: Formato inválido en file:tag = '%s'", file_tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        if (parts)
            string_array_destroy(parts);
        free(buffer);
        free(data);
        return NULL;
    }

    char *nombre = parts[0];
    char *tag = parts[1];

    log_debug(logger, "CREATE solicitado: nombre=%s, tag=%s", nombre, tag);

    // --- 5) Crear archivo ---
    int resultado = crear_file(nombre, tag);

    if (resultado == 0)
    {
        send(fd_cliente, &codigo_success, sizeof(int), 0);
        log_info(logger, "##%d - File Creado %s:%s", query_id, nombre, tag);
    }
    else if (resultado == 1)
    {
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        log_error(logger, "##%d - No se puede crear %s:%s - FILE ya existente", query_id, nombre, tag);
        // log_error(logger, "##%d - CREATE fallido: %s:%s ya existe", query_id, nombre, tag);
    }
    else
    {
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        log_error(logger, "##%d - CREATE fallido: error interno creando %s:%s", query_id, nombre, tag);
    }

    // --- 6) Liberar memoria ---
    string_array_destroy(parts);
    free(buffer);
    free(data);

    return NULL;
}

int crear_file(const char *nombre_archivo, const char *tag_inicial)
{
    if (!punto_montaje || !nombre_archivo || !tag_inicial)
    {
        log_error(storage_logger, "crear_file() recibió punteros nulos");
        return -1;
    }

    // Creo carpeta del archivo
    char path_file[512];
    snprintf(path_file, sizeof(path_file), "%s/files/%s", punto_montaje, nombre_archivo);

    mkdir(path_file, 0755); // Si existe, sigue

    // Creo carpeta del TAG
    char path_tag[512];
    snprintf(path_tag, sizeof(path_tag), "%s/%s", path_file, tag_inicial);

    struct stat st;
    if (stat(path_tag, &st) == 0)
    {
        log_error(storage_logger, "No se puede crear %s:%s - FILE ya existente", nombre_archivo, tag_inicial);
        // log_error(storage_logger, "El file:tag %s:%s ya existe", nombre_archivo, tag_inicial);
        return 1; // ya existe
    }

    if (mkdir(path_tag, 0755) != 0)
    {
        log_error(storage_logger, "Error creando directorio del tag %s/%s", nombre_archivo, tag_inicial);
        return -1;
    }

    // Creo logical_blocks
    char path_logical[512];
    snprintf(path_logical, sizeof(path_logical), "%s/logical_blocks", path_tag);

    if (mkdir(path_logical, 0755) != 0)
    {
        log_error(storage_logger, "Error creando logical_blocks para %s:%s", nombre_archivo, tag_inicial);
        return -1;
    }

    // Crear metadata inicial
    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata), "%s/metadata.config", path_tag);

    int fd = open(path_metadata, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd == -1)
    {
        log_error(storage_logger, "Error creando metadata.config de %s:%s", nombre_archivo, tag_inicial);
        return -1;
    }

    char buffer[256];
    int len = snprintf(buffer, sizeof(buffer),
                       "TAMAÑO=0\n"
                       "ESTADO=WORK_IN_PROGRESS\n"
                       "BLOCKS=[]\n");

    write(fd, buffer, len);
    fsync(fd);
    close(fd);

    // Crear el bloque lógico inicial (000000.dat)
    char path_logical0[512];
    snprintf(path_logical0, sizeof(path_logical0),
             "%s/000000.dat", path_logical);

    char path_block0[512];
    snprintf(path_block0, sizeof(path_block0),
             "%s/physical_blocks/block0000.dat", punto_montaje);

    if (link(path_block0, path_logical0) != 0)
    {
        log_error(storage_logger,
                  "Error creando hard link inicial %s -> %s",
                  path_logical0, path_block0);
        return -1;
    }

    log_debug(storage_logger, "crear_file: Creado %s:%s correctamente", nombre_archivo, tag_inicial);
    return 0;
}

static int contar_bloques(char **bloques)
{
    if (!bloques)
        return 0;
    int c = 0;
    while (bloques[c] != NULL)
        c++;
    return c;
}

static int *copiar_bloques_a_int(char **bloques, int cantidad)
{
    if (cantidad == 0)
        return NULL;
    int *vec = malloc(sizeof(int) * cantidad);
    if (!vec)
        return NULL;

    for (int i = 0; i < cantidad; i++)
    {
        vec[i] = atoi(bloques[i]);
    }
    return vec;
}

static bool asegurar_directorio_logical_blocks(const char *nombre_archivo,
                                               const char *tag,
                                               t_log *logger)
{
    char path_logical_dir[512];
    snprintf(path_logical_dir, sizeof(path_logical_dir),
             "%s/files/%s/%s/logical_blocks", punto_montaje, nombre_archivo, tag);

    struct stat st;
    if (stat(path_logical_dir, &st) == 0)
    {
        if (S_ISDIR(st.st_mode))
        {
            return true;
        }
        else
        {
            log_error(logger, "TRUNCATE: %s existe pero no es un directorio", path_logical_dir);
            return false;
        }
    }

    // No existe, lo creo
    if (mkdir(path_logical_dir, 0755) != 0)
    {
        log_error(logger, "TRUNCATE: No se pudo crear directorio: %s (errno=%d: %s)",
                  path_logical_dir, errno, strerror(errno));
        return false;
    }

    log_debug(logger, "TRUNCATE: Directorio creado exitosamente: %s", path_logical_dir);
    return true;
}

// Crea el hardlink de un bloque lógico i → block0000.dat
static bool crear_logical_block_a_block0(const char *nombre_archivo,
                                         const char *tag,
                                         int indice_bloque,
                                         t_log *logger)
{
    char path_logical[512];
    snprintf(path_logical, sizeof(path_logical),
             "%s/files/%s/%s/logical_blocks/%06d.dat",
             punto_montaje, nombre_archivo, tag, indice_bloque);

    char path_block0[512];
    snprintf(path_block0, sizeof(path_block0),
             "%s/physical_blocks/block%04d.dat", punto_montaje, 0);

    // Si el lógico ya existe, no hago nada
    if (access(path_logical, F_OK) == 0)
    {
        log_debug(logger, "TRUNCATE: Bloque lógico %d ya existe, saltando", indice_bloque);
        return true;
    }

    // Verifico que exista block0000.dat
    if (access(path_block0, F_OK) != 0)
    {
        log_error(logger, "TRUNCATE: block0000.dat NO EXISTE: %s (errno=%d: %s)",
                  path_block0, errno, strerror(errno));
        return false;
    }

    log_debug(logger, "TRUNCATE: Creando hard link %s -> %s", path_logical, path_block0);

    if (link(path_block0, path_logical) != 0)
    {
        if (errno == EEXIST)
        {
            log_debug(logger, "TRUNCATE: Bloque lógico %d ya existía (EEXIST), continuando",
                      indice_bloque);
            return true;
        }
        log_error(logger, "TRUNCATE: Error creando hard link para bloque lógico %d (errno=%d: %s)",
                  indice_bloque, errno, strerror(errno));
        return false;
    }

    log_debug(logger, "TRUNCATE: Hard link creado: %s -> block0000.dat", path_logical);
    return true;
}

// Recorre TODO el FS (files/*/*/metadata.config) para ver si algún otro file:tag usa ese bloque_fisico
static bool bloque_fisico_sigue_usado_por_otro(int bloque_fisico,
                                               const char *nombre_actual,
                                               const char *tag_actual)
{
    if (bloque_fisico == 0)
    {
        // El bloque 0 nunca se libera
        return true;
    }

    char path_dir_files[512];
    snprintf(path_dir_files, sizeof(path_dir_files), "%s/files", punto_montaje);

    DIR *dir_files = opendir(path_dir_files);
    if (!dir_files)
        return false;

    struct dirent *entry_file;
    while ((entry_file = readdir(dir_files)) != NULL)
    {
        if (entry_file->d_name[0] == '.')
            continue;

        // Directorio de un "nombre_archivo"
        char path_archivo[512];
        snprintf(path_archivo, sizeof(path_archivo),
                 "%s/files/%s", punto_montaje, entry_file->d_name);

        DIR *dir_tags = opendir(path_archivo);
        if (!dir_tags)
            continue;

        struct dirent *entry_tag;
        while ((entry_tag = readdir(dir_tags)) != NULL)
        {
            if (entry_tag->d_name[0] == '.')
                continue;

            // Evitar contarnos a nosotros mismos
            if (strcmp(entry_file->d_name, nombre_actual) == 0 &&
                strcmp(entry_tag->d_name, tag_actual) == 0)
            {
                continue;
            }

            char path_meta[512];
            snprintf(path_meta, sizeof(path_meta),
                     "%s/files/%s/%s/metadata.config",
                     punto_montaje, entry_file->d_name, entry_tag->d_name);

            t_config *meta_otro = config_create(path_meta);
            if (!meta_otro)
                continue;

            char **bloques_otro = NULL;
            bloques_otro = config_get_array_value(meta_otro, "BLOCKS");
            if (bloques_otro)
            {
                for (int j = 0; bloques_otro[j] != NULL; j++)
                {
                    if (atoi(bloques_otro[j]) == bloque_fisico)
                    {
                        config_destroy(meta_otro);
                        closedir(dir_tags);
                        closedir(dir_files);
                        return true;
                    }
                }
            }
            if (bloques_otro)
                string_array_destroy(bloques_otro);
            config_destroy(meta_otro);
        }
        closedir(dir_tags);
    }
    closedir(dir_files);
    return false;
}

void escribir_metadata_truncate(
    const char *path_metadata,
    int nuevo_tamano,
    int *bloques_int,
    int cant_bloques)
{
    // Reabrimos la metadata y la leemos para conservar el ESTADO actual
    t_config *metadata_vieja = config_create(path_metadata);
    const char *estado = "WORK_IN_PROGRESS";

    if (metadata_vieja)
    {
        char *estado_cfg = config_get_string_value(metadata_vieja, "ESTADO");
        if (estado_cfg != NULL)
        {
            estado = estado_cfg;
        }
    }

    int fd = open(path_metadata, O_WRONLY | O_TRUNC);
    if (fd == -1)
    {
        // Si falla, al menos logueá en otro lado
        if (metadata_vieja)
            config_destroy(metadata_vieja);
        return;
    }

    // TAMAÑO
    dprintf(fd, "TAMAÑO=%d\n", nuevo_tamano);

    // ESTADO
    dprintf(fd, "ESTADO=%s\n", estado);

    // BLOCKS
    dprintf(fd, "BLOCKS=[");
    for (int i = 0; i < cant_bloques; i++)
    {
        dprintf(fd, "%d", bloques_int[i]);
        if (i < cant_bloques - 1)
            dprintf(fd, ",");
    }
    dprintf(fd, "]\n");

    close(fd);
    if (metadata_vieja)
        config_destroy(metadata_vieja);
}

void *atender_truncate(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    log_debug(logger, "TRUNCATE recibido");

    // ====== 1. Recibir paquete ======
    int buffer_size;
    if (recv(fd_cliente, &buffer_size, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_error(logger, "TRUNCATE: error recibiendo buffer_size");
        free(data);
        return NULL;
    }

    void *buffer = malloc(buffer_size);
    if (!buffer)
    {
        log_error(logger, "TRUNCATE: sin memoria para buffer");
        free(data);
        return NULL;
    }

    if (recv(fd_cliente, buffer, buffer_size, MSG_WAITALL) <= 0)
    {
        log_error(logger, "TRUNCATE: error recibiendo buffer");
        free(buffer);
        free(data);
        return NULL;
    }

    int desp = 0;

    int len_qid;
    memcpy(&len_qid, buffer + desp, 4);
    desp += 4;
    int query_id;
    memcpy(&query_id, buffer + desp, 4);
    desp += 4;

    int len_file_tag;
    memcpy(&len_file_tag, buffer + desp, 4);
    desp += 4;
    char *file_tag = malloc(len_file_tag + 1);
    if (!file_tag)
    {
        log_error(logger, "TRUNCATE: sin memoria para file_tag");
        free(buffer);
        free(data);
        return NULL;
    }
    memcpy(file_tag, buffer + desp, len_file_tag);
    file_tag[len_file_tag] = '\0';
    desp += len_file_tag;

    int len_size;
    memcpy(&len_size, buffer + desp, 4);
    desp += 4;
    int nuevo_tamano;
    memcpy(&nuevo_tamano, buffer + desp, 4);

    log_debug(logger, "TRUNCATE: query_id=%d, file_tag=%s, nuevo_tamano=%d",
              query_id, file_tag, nuevo_tamano);

    // ====== 2. Parsear nombre:tag ======
    char **parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1])
    {
        log_error(logger, "TRUNCATE: formato inválido FILE:TAG");
        if (parts)
            string_array_destroy(parts);
        free(file_tag);
        free(buffer);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    char *nombre = parts[0];
    char *tag = parts[1];

    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata),
             "%s/files/%s/%s/metadata.config",
             punto_montaje, nombre, tag);

    t_config *metadata = config_create(path_metadata);
    if (!metadata)
    {
        log_error(logger, "TRUNCATE: no existe metadata para %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto end;
    }

    int tam_actual = config_get_int_value(metadata, "TAMAÑO");
    char **bloques = config_get_array_value(metadata, "BLOCKS");

    int bloques_actuales = 0;
    if (bloques != NULL)
    {
        while (bloques[bloques_actuales])
            bloques_actuales++;
    }

    int bloques_nuevos = (nuevo_tamano + TAMANIO_BLOQUE - 1) / TAMANIO_BLOQUE;

    log_debug(logger,
              "TRUNCATE: tam_actual=%d, bloques_actuales=%d, bloques_nuevos=%d",
              tam_actual, bloques_actuales, bloques_nuevos);

    // ==== 3. Armar vector nuevo de bloques ====
    int *bloques_int = NULL;
    if (bloques_nuevos > 0)
    {
        bloques_int = malloc(sizeof(int) * bloques_nuevos);
        if (!bloques_int)
        {
            log_error(logger, "TRUNCATE: sin memoria para bloques_int");
            config_destroy(metadata);
            send(fd_cliente, &codigo_error, sizeof(int), 0);
            goto end;
        }

        // copiar los bloques que siguen existiendo
        int hasta = (bloques_actuales < bloques_nuevos)
                        ? bloques_actuales
                        : bloques_nuevos;

        for (int i = 0; i < hasta; i++)
        {
            bloques_int[i] = atoi(bloques[i]);
        }
        // inicializar el resto (si agrandamos)
        for (int i = hasta; i < bloques_nuevos; i++)
        {
            bloques_int[i] = 0;
        }
    }

    // ====== 4. Agrandar (si hace falta) ======
    if (bloques_nuevos > bloques_actuales)
    {

        if (!asegurar_directorio_logical_blocks(nombre, tag, logger))
        {
            log_error(logger, "TRUNCATE: error asegurando logical_blocks");
            if (bloques_int)
                free(bloques_int);
            config_destroy(metadata);
            send(fd_cliente, &codigo_error, sizeof(int), 0);
            goto end;
        }

        for (int i = bloques_actuales; i < bloques_nuevos; i++)
        {
            if (!crear_logical_block_a_block0(nombre, tag, i, logger))
            {
                log_error(logger, "TRUNCATE: error creando logical_block %d -> block0", i);
                if (bloques_int)
                    free(bloques_int);
                config_destroy(metadata);
                send(fd_cliente, &codigo_error, sizeof(int), 0);
                goto end;
            }
            bloques_int[i] = 0; // todos apuntan inicialmente a block0
        }
    }

    // ====== 5. Achicar (si hace falta) ======
    if (bloques_nuevos < bloques_actuales)
    {

        for (int i = bloques_actuales - 1; i >= bloques_nuevos; i--)
        {

            int bloque_fisico = atoi(bloques[i]);

            char path_logical[512];
            snprintf(path_logical, sizeof(path_logical),
                     "%s/files/%s/%s/logical_blocks/%06d.dat",
                     punto_montaje, nombre, tag, i);

            unlink(path_logical);
            log_debug(logger, "TRUNCATE: logical_block eliminado %s", path_logical);

            // Si el bloque físico ya no lo usa nadie más, lo libero
            if (bloque_fisico != 0 &&
                !bloque_fisico_sigue_usado_por_otro(bloque_fisico, nombre, tag))
            {

                // liberar físico si corresponde
                if (bloque_fisico != 0)
                {
                    pthread_mutex_lock(&mutex_bitmap);
                    bitarray_clean_bit(bitmap, bloque_fisico);
                    msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
                    pthread_mutex_unlock(&mutex_bitmap);
                    log_info(logger, "##%d - Bloque Físico Liberado - Número de Bloque: %d",
                             query_id, bloque_fisico);
                }
            }
        }
    }
    // ====== 6. Reescribir metadata (tamaño + blocks) ======
    escribir_metadata_truncate(
        path_metadata,
        nuevo_tamano,
        bloques_int,
        bloques_nuevos);

    log_info(logger, "##%d - File Truncado %s:%s - Tamaño: %d",
             query_id, nombre, tag, nuevo_tamano);

    send(fd_cliente, &codigo_success, sizeof(int), 0);

    if (bloques_int)
        free(bloques_int);
    config_destroy(metadata);

end:
    if (bloques)
        string_array_destroy(bloques);
    if (parts)
        string_array_destroy(parts);
    free(file_tag);
    free(buffer);
    free(data);
    return NULL;
}

int reservar_bloque_fisico_libre(int query_id, t_log *logger)
{
    int cantidad_bloques = FS_SIZE / TAMANIO_BLOQUE;

    // Bloque 0 reservado para initial_file:BASE
    for (int i = 1; i < cantidad_bloques; i++)
    {
        pthread_mutex_lock(&mutex_bitmap);
        
        if (!bitarray_test_bit(bitmap, i))
        {
            bitarray_set_bit(bitmap, i);
            msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
            pthread_mutex_unlock(&mutex_bitmap);

            log_info(storage_logger,
                     "##%d - Bloque Físico Reservado - Número de Bloque: %d",
                     query_id, i);

            return i;
        }
        
        pthread_mutex_unlock(&mutex_bitmap);
    }

    log_error(logger, "No hay bloques físicos libres disponibles");
    return -1;
}

void *atender_write(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    // Worker envía: [query_id][len_file][file_tag][nro_bloque][contenido(TAMANIO_BLOQUE)]
    int query_id;
    if (recv(fd_cliente, &query_id, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_debug(logger, "WRITE: Worker desconectado al recibir query_id");
        free(data);
        return NULL;
    }

    int len_file_tag;
    if (recv(fd_cliente, &len_file_tag, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_debug(logger, "WRITE: Worker desconectado al recibir len_file_tag");
        free(data);
        return NULL;
    }

    char *file_tag = NULL;
    char *contenido = NULL;
    char **parts = NULL;
    t_config *metadata = NULL;
    char *estado = NULL;
    char **bloques = NULL;

    file_tag = malloc(len_file_tag);
    if (!file_tag)
    {
        log_error(logger, "WRITE: sin memoria para file_tag");
        free(data);
        return NULL;
    }

    if (recv(fd_cliente, file_tag, len_file_tag, MSG_WAITALL) <= 0)
    {
        log_debug(logger, "WRITE: Worker desconectado al recibir file_tag");
        free(file_tag);
        free(data);
        return NULL;
    }

    int nro_bloque;
    if (recv(fd_cliente, &nro_bloque, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_debug(logger, "WRITE: Worker desconectado al recibir nro_bloque");
        free(file_tag);
        free(data);
        return NULL;
    }

    contenido = malloc(TAMANIO_BLOQUE);
    if (!contenido)
    {
        log_error(logger, "WRITE: sin memoria para contenido");
        free(file_tag);
        free(data);
        return NULL;
    }

    if (recv(fd_cliente, contenido, TAMANIO_BLOQUE, MSG_WAITALL) <= 0)
    {
        log_debug(logger, "WRITE: Worker desconectado al recibir contenido");
        free(file_tag);
        free(contenido);
        free(data);
        return NULL;
    }

    log_debug(logger, "WRITE solicitado: %s - bloque lógico %d", file_tag, nro_bloque);

    // Parsear file_tag en nombre:tag
    parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1])
    {
        log_error(logger, "WRITE: Formato inválido en FILE:TAG");
        if (parts)
            string_array_destroy(parts);
        free(file_tag);
        free(contenido);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    char *nombre = parts[0];
    char *tag = parts[1];

    log_debug(logger, "WRITE: %s:%s - bloque %d - tamaño %d bytes",
              nombre, tag, nro_bloque, TAMANIO_BLOQUE);

    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata),
             "%s/files/%s/%s/metadata.config", punto_montaje, nombre, tag);

    char path_logical_dir[512];
    snprintf(path_logical_dir, sizeof(path_logical_dir),
             "%s/files/%s/%s/logical_blocks", punto_montaje, nombre, tag);

    metadata = config_create(path_metadata);
    if (!metadata)
    {
        log_error(logger, "No se pudo abrir metadata de %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    // Verifico el estado
    estado = config_get_string_value(metadata, "ESTADO");
    if (strcmp(estado, "COMMITED") == 0)
    {
        //log_error(logger, "Escritura no permitida: %s:%s está COMMITED", file, tag);
        //int resultado = -1;
        log_debug(logger, "Enviando resultado -1 al Worker");
        int resultado = -1;
        send(fd_cliente, &resultado, sizeof(int), 0);
        //log_debug(logger, "Bytes enviados: %d", bytes_enviados);

        goto finalizar;
    }

    // ⭐ FIX: chequear que BLOCKS exista
    bloques = config_get_array_value(metadata, "BLOCKS");
    if (!bloques)
    {
        log_error(logger, "WRITE: No se pudo leer BLOCKS en metadata de %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    int cant_bloques = 0;
    while (bloques[cant_bloques])
        cant_bloques++;

    if (nro_bloque >= cant_bloques)
    {
        log_error(logger, "Bloque lógico %d fuera de rango (%d)", nro_bloque, cant_bloques);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    int bloque_fisico = atoi(bloques[nro_bloque]);

    char path_block_fisico[512];
    snprintf(path_block_fisico, sizeof(path_block_fisico),
             "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);

    char path_logical_block[512];
    snprintf(path_logical_block, sizeof(path_logical_block),
             "%s/%06d.dat", path_logical_dir, nro_bloque);

    // Verifico si lo usa más de un tag
    struct stat st;
    if (stat(path_block_fisico, &st) == -1)
    {
        log_error(logger, "Error leyendo estado del bloque físico %s", path_block_fisico);
        send(fd_cliente, &codigo_error, sizeof(int), 0);

        goto finalizar;
    }

    bool bloque_unico = (st.st_nlink == 1);

    int bloque_destino = bloque_fisico;

    // ⭐ Si está compartido, reservar un nuevo bloque físico
    if (!bloque_unico)
    {
        bloque_destino = reservar_bloque_fisico_libre(query_id, logger);
        if (bloque_destino == -1)
        {
            // Ya se logueó el error en el helper
            send(fd_cliente, &codigo_error, sizeof(int), 0);

            goto finalizar;
        }

        // creo el nuevo archivo físico
        char path_block_nuevo[512];
        snprintf(path_block_nuevo, sizeof(path_block_nuevo),
                 "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_destino);

        int fd_new = open(path_block_nuevo, O_CREAT | O_RDWR | O_TRUNC, 0666);
        if (fd_new == -1)
        {
            log_error(logger, "No se pudo crear %s", path_block_nuevo);
            send(fd_cliente, &codigo_error, sizeof(int), 0);
            goto finalizar;
        }
        close(fd_new);

        unlink(path_logical_block);
        if (link(path_block_nuevo, path_logical_block) != 0)
        {
            log_error(logger, "Error creando hard link %s -> %s", path_logical_block, path_block_nuevo);
            send(fd_cliente, &codigo_error, sizeof(int), 0);

            goto finalizar;
        }

        log_info(logger,
                 "##%d - %s:%s Se agregó el hard link del bloque lógico %d al bloque físico %d",
                 query_id, nombre, tag, nro_bloque, bloque_destino);

        // ⭐ Actualizar metadata en disco con el nuevo bloque físico
        int fd_meta = open(path_metadata, O_WRONLY | O_TRUNC);
        if (fd_meta != -1)
        {
            int tam = config_get_int_value(metadata, "TAMAÑO");
            dprintf(fd_meta, "TAMAÑO=%d\nESTADO=%s\nBLOCKS=[", tam, estado);
            for (int i = 0; i < cant_bloques; i++)
            {
                int valor = (i == nro_bloque)
                                ? bloque_destino
                                : atoi(bloques[i]);

                dprintf(fd_meta, "%d%s",
                        valor,
                        (i < cant_bloques - 1) ? "," : "");
            }
            dprintf(fd_meta, "]\n");
            close(fd_meta);
        }
    }

    char path_final[512];
    snprintf(path_final, sizeof(path_final),
             "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_destino);

    int fd = open(path_final, O_WRONLY | O_TRUNC);
    if (fd == -1)
    {
        log_error(logger, "Error abriendo %s para escritura", path_final);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    write(fd, contenido, TAMANIO_BLOQUE);
    fsync(fd);
    close(fd);

    usleep(retardo_acceso_bloque * 1000);

    log_info(logger,
             "##%d - Bloque Lógico Escrito %s:%s - Número de Bloque: %d",
             query_id, nombre, tag, nro_bloque);

    send(fd_cliente, &codigo_success, sizeof(int), 0);

finalizar:
    log_debug(logger, "[DEBUG] atender_write finalizar: liberando recursos");
    if (file_tag)
        free(file_tag);
    if (contenido)
        free(contenido);
    if (metadata)
        config_destroy(metadata);
    if (parts)
        string_array_destroy(parts);
    if (bloques)
        string_array_destroy(bloques);
    if (data)
        free(data);
    log_debug(logger, "[DEBUG] atender_write: recursos liberados, retornando");
    return NULL;
}

void *atender_read(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    char *buffer = NULL;
    char **parts = NULL;
    char *file_tag = NULL;
    t_config *metadata = NULL;
    char **bloques = NULL;

    int query_id;
    if (recv(fd_cliente, &query_id, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_debug(logger, "READ: Worker desconectado al recibir query_id");
        free(data);
        return NULL;
    }

    int len_file_tag;
    if (recv(fd_cliente, &len_file_tag, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_debug(logger, "READ: Worker desconectado al recibir len_file_tag");
        free(data);
        return NULL;
    }

    // Reservo +1 para garantizar terminación en '\0'
    file_tag = malloc(len_file_tag + 1);
    if (!file_tag)
    {
        log_error(logger, "READ: sin memoria para file_tag");
        int resultado = -1;
        send(fd_cliente, &resultado, sizeof(int), 0);
        free(data);
        return NULL;
    }

    if (recv(fd_cliente, file_tag, len_file_tag, MSG_WAITALL) <= 0)
    {
        log_debug(logger, "READ: Worker desconectado al recibir file_tag");
        free(file_tag);
        free(data);
        return NULL;
    }
    file_tag[len_file_tag] = '\0';

    int nro_bloque;
    if (recv(fd_cliente, &nro_bloque, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_debug(logger, "READ: Worker desconectado al recibir nro_bloque");
        free(file_tag);
        free(data);
        return NULL;
    }

    log_debug(logger, "READ solicitado: %s - bloque lógico %d", file_tag, nro_bloque);

    // Parsear FILE:TAG
    parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1])
    {
        log_error(logger, "READ: Formato inválido en FILE:TAG");

        int resultado = -1;
        send(fd_cliente, &resultado, sizeof(int), 0);

        if (parts)
            string_array_destroy(parts);
        free(file_tag);
        free(data);
        return NULL;
    }

    char *nombre = parts[0];
    char *tag = parts[1];

    log_debug(logger, "READ: %s:%s - bloque %d", nombre, tag, nro_bloque);

    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata),
             "%s/files/%s/%s/metadata.config",
             punto_montaje, nombre, tag);

    metadata = config_create(path_metadata);
    if (!metadata)
    {
        log_error(logger, "READ: No se pudo abrir metadata de %s:%s", nombre, tag);
        int resultado = -1;
        send(fd_cliente, &resultado, sizeof(int), 0);
        goto finalizar;
    }

    bloques = config_get_array_value(metadata, "BLOCKS");
    if (!bloques)
    {
        log_error(logger, "READ: No se pudo leer BLOCKS en metadata de %s:%s", nombre, tag);

        int resultado = -1;
        send(fd_cliente, &resultado, sizeof(int), 0);

        config_destroy(metadata);
        goto finalizar;
    }

    int cant_bloques = 0;
    while (bloques[cant_bloques])
        cant_bloques++;

    if (nro_bloque < 0 || nro_bloque >= cant_bloques)
    {
        log_error(logger, "READ: Bloque lógico %d fuera de rango (0..%d)",
                  nro_bloque, cant_bloques - 1);

        int resultado = -1;
        send(fd_cliente, &resultado, sizeof(int), 0);

        config_destroy(metadata);
        goto finalizar;
    }

    int bloque_fisico = atoi(bloques[nro_bloque]);

    char path_block[512];
    snprintf(path_block, sizeof(path_block),
             "%s/physical_blocks/block%04d.dat",
             punto_montaje, bloque_fisico);

    int fd = open(path_block, O_RDONLY);
    if (fd == -1)
    {
        log_error(logger, "READ: No se pudo abrir bloque físico %s", path_block);

        int resultado = -1;
        send(fd_cliente, &resultado, sizeof(int), 0);

        config_destroy(metadata);
        goto finalizar;
    }

    buffer = malloc(TAMANIO_BLOQUE);
    if (!buffer)
    {
        log_error(logger, "READ: No hay memoria para lectura de bloque");

        int resultado = -1;
        send(fd_cliente, &resultado, sizeof(int), 0);

        close(fd);
        config_destroy(metadata);
        goto finalizar;
    }

    memset(buffer, 0, TAMANIO_BLOQUE);

    ssize_t bytes_read = read(fd, buffer, TAMANIO_BLOQUE);
    close(fd);

    if (bytes_read < 0)
    {
        log_error(logger, "READ: Error leyendo bloque %d (%s)",
                  bloque_fisico, path_block);

        int resultado = -1;
        send(fd_cliente, &resultado, sizeof(int), 0);

        free(buffer);
        config_destroy(metadata);
        goto finalizar;
    }

    usleep(retardo_acceso_bloque * 1000);

    // Log obligatorio: bloque lógico leído
    log_info(logger,
             "##%d - Bloque Lógico Leído %s:%s - Número de Bloque: %d",
             query_id, nombre, tag, nro_bloque);

    // Enviar código de resultado (0 = OK) antes de los datos
    int resultado = 0;
    send(fd_cliente, &resultado, sizeof(int), 0);

    // ✅ Enviar el buffer con los datos (SOLO en caso exitoso)
    send(fd_cliente, buffer, TAMANIO_BLOQUE, 0);

    config_destroy(metadata);

finalizar:
    if (buffer)
        free(buffer);
    if (bloques)
        string_array_destroy(bloques);
    if (parts)
        string_array_destroy(parts);
    if (file_tag)
        free(file_tag);
    free(data);
    return NULL;
}

int crear_tag_desde_metadata(const char *nombre_archivo,
                             const char *tag_origen,
                             const char *tag_destino,
                             int query_id,
                             t_log *logger)
{
    char path_src_meta[512];
    char path_dst_dir[512];
    char path_dst_logical[512];
    char path_dst_meta[512];

    // Metadata origen
    snprintf(path_src_meta, sizeof(path_src_meta),
             "%s/files/%s/%s/metadata.config", punto_montaje, nombre_archivo, tag_origen);

    t_config *meta_origen = NULL;
    meta_origen = config_create(path_src_meta);
    if (!meta_origen)
    {
        log_error(logger, "TAG: no se pudo abrir metadata origen: %s", path_src_meta);
        return -1;
    }

    int tamanio = config_get_int_value(meta_origen, "TAMAÑO");
    char **bloques = NULL;
    bloques = config_get_array_value(meta_origen, "BLOCKS");

    int cant_bloques = 0;
    while (bloques && bloques[cant_bloques])
    {
        cant_bloques++;
    }

    // Crear dirs destino: /files/<nombre>/<tag_destino>/logical_blocks
    snprintf(path_dst_dir, sizeof(path_dst_dir),
             "%s/files/%s/%s", punto_montaje, nombre_archivo, tag_destino);
    if (mkdir(path_dst_dir, 0755) != 0)
    {
        log_error(logger, "TAG: no se pudo crear directorio destino %s (errno=%d: %s)",
                  path_dst_dir, errno, strerror(errno));
        if (bloques)
            string_array_destroy(bloques);
        config_destroy(meta_origen);
        return -1;
    }

    snprintf(path_dst_logical, sizeof(path_dst_logical),
             "%s/logical_blocks", path_dst_dir);
    if (mkdir(path_dst_logical, 0755) != 0)
    {
        log_error(logger, "TAG: no se pudo crear logical_blocks en destino %s (errno=%d: %s)",
                  path_dst_logical, errno, strerror(errno));
        if (bloques)
            string_array_destroy(bloques);
        config_destroy(meta_origen);
        return -1;
    }

    // Crear metadata destino
    snprintf(path_dst_meta, sizeof(path_dst_meta),
             "%s/metadata.config", path_dst_dir);

    int fd_meta = open(path_dst_meta, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
    if (fd_meta == -1)
    {
        log_error(logger, "TAG: no se pudo crear metadata destino %s", path_dst_meta);
        if (bloques)
            string_array_destroy(bloques);
        config_destroy(meta_origen);
        return -1;
    }

    dprintf(fd_meta, "TAMAÑO=%d\n", tamanio);
    dprintf(fd_meta, "ESTADO=WORK_IN_PROGRESS\n");
    dprintf(fd_meta, "BLOCKS=[");

    for (int i = 0; i < cant_bloques; i++)
    {
        dprintf(fd_meta, "%s%s",
                bloques[i],
                (i < cant_bloques - 1) ? "," : "");
    }

    dprintf(fd_meta, "]\n");
    fsync(fd_meta);
    close(fd_meta);

    // Crear hard links para cada bloque lógico
    for (int i = 0; i < cant_bloques; i++)
    {
        int bloque_fisico = atoi(bloques[i]);

        char path_block_fisico[512];
        snprintf(path_block_fisico, sizeof(path_block_fisico),
                 "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);

        char path_logical_destino[512];
        snprintf(path_logical_destino, sizeof(path_logical_destino),
                 "%s/%06d.dat", path_dst_logical, i);

        if (link(path_block_fisico, path_logical_destino) != 0)
        {
            log_error(logger,
                      "TAG: error creando hard link %s -> %s (errno=%d: %s)",
                      path_logical_destino, path_block_fisico, errno, strerror(errno));
            if (bloques)
                string_array_destroy(bloques);
            config_destroy(meta_origen);
            return -1;
        }
    }

    log_debug(logger,
              "TAG: creado destino %s:%s con %d bloques y tamaño %d",
              nombre_archivo, tag_destino, cant_bloques, tamanio);

    if (bloques)
        string_array_destroy(bloques);
    if (meta_origen)
        config_destroy(meta_origen);
    return 0;
}

void *atender_tag(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    log_debug(logger, "TAG recibido - parseando paquete");

    // Recibir tamaño del buffer
    int buffer_size;
    if (recv(fd_cliente, &buffer_size, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_error(logger, "TAG: Error al recibir buffer_size");
        free(data);
        return NULL;
    }

    void *buffer = malloc(buffer_size);
    if (!buffer)
    {
        log_error(logger, "TAG: sin memoria para buffer");
        free(data);
        return NULL;
    }

    if (recv(fd_cliente, buffer, buffer_size, MSG_WAITALL) <= 0)
    {
        log_error(logger, "TAG: Error al recibir buffer");
        free(buffer);
        free(data);
        return NULL;
    }

    // Parsear buffer: [tam_query_id][query_id][tam_origen][origen][tam_destino][destino]
    int desplazamiento = 0;

    int tam_query_id;
    memcpy(&tam_query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    int query_id;
    memcpy(&query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    int len_origen;
    memcpy(&len_origen, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    // ✅ VALIDAR len_origen
    if (len_origen <= 0 || len_origen > 256) {
        log_error(logger, "TAG: len_origen inválido (%d)", len_origen);
        free(buffer);
        free(data);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        return NULL;
    }

    // ✅ VALIDAR que no nos pasemos del buffer
    if (desplazamiento + len_origen > buffer_size) {
        log_error(logger, "TAG: buffer overflow detectado");
        free(buffer);
        free(data);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        return NULL;
    }

    char *file_tag_origen = malloc(len_origen);
    if (!file_tag_origen)
    {
        log_error(logger, "TAG: sin memoria para file_tag_origen");
        free(buffer);
        free(data);
        return NULL;
    }
    memcpy(file_tag_origen, buffer + desplazamiento, len_origen);
    desplazamiento += len_origen;

    int len_destino;
    memcpy(&len_destino, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    char *file_tag_destino = malloc(len_destino);
    if (!file_tag_destino)
    {
        log_error(logger, "TAG: sin memoria para file_tag_destino");
        free(file_tag_origen);
        free(buffer);
        free(data);
        return NULL;
    }
    memcpy(file_tag_destino, buffer + desplazamiento, len_destino);

    log_debug(logger, "TAG: origen='%s', destino='%s'", file_tag_origen, file_tag_destino);

    // Parsear origen
    char **parts_origen = string_split(file_tag_origen, ":");
    if (!parts_origen || !parts_origen[0] || !parts_origen[1])
    {
        log_error(logger, "TAG: Formato inválido en origen");
        if (parts_origen)
            string_array_destroy(parts_origen);
        free(file_tag_origen);
        free(file_tag_destino);
        free(buffer);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    // Parsear destino
    char **parts_destino = string_split(file_tag_destino, ":");
    if (!parts_destino || !parts_destino[0] || !parts_destino[1])
    {
        log_error(logger, "TAG: Formato inválido en destino");
        string_array_destroy(parts_origen);
        if (parts_destino)
            string_array_destroy(parts_destino);
        free(file_tag_origen);
        free(file_tag_destino);
        free(buffer);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    // Deben ser mismo archivo, distinto tag
    char *nombre_archivo = parts_origen[0];
    char *tag_origen = parts_origen[1];
    char *nombre_destino = parts_destino[0];
    char *tag_destino = parts_destino[1];

    if (strcmp(nombre_archivo, nombre_destino) != 0)
    {
        log_error(logger, "TAG: origen y destino tienen distinto FILE (%s vs %s)",
                  nombre_archivo, nombre_destino);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    log_debug(logger, "TAG solicitado para %s: %s -> %s",
              nombre_archivo, tag_origen, tag_destino);

    // Verificar si el tag destino ya existe
    char path_dst[512];
    snprintf(path_dst, sizeof(path_dst),
             "%s/files/%s/%s", punto_montaje, nombre_archivo, tag_destino);

    struct stat st;
    if (stat(path_dst, &st) == 0)
    {
        log_error(logger, "No se puede crear %s:%s - TAG existente", nombre_archivo, tag_destino);
        // log_error(logger, "TAG fallido: %s:%s ya existe", nombre_archivo, tag_destino);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    // Crear tag a partir de metadata origen
    if (crear_tag_desde_metadata(nombre_archivo, tag_origen, tag_destino, query_id, logger) != 0)
    {
        log_error(logger, "TAG: error creando tag destino %s:%s", nombre_archivo, tag_destino);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    // ✅ Log obligatorio
    log_info(logger, "##%d - Tag creado %s:%s", query_id, nombre_archivo, tag_destino);
    send(fd_cliente, &codigo_success, sizeof(int), 0);

finalizar:
    if (parts_origen)
        string_array_destroy(parts_origen);
    if (parts_destino)
        string_array_destroy(parts_destino);
    free(file_tag_origen);
    free(file_tag_destino);
    free(buffer);
    free(data);
    return NULL;
}

// TODO NO se usa
void copiar_archivo(const char *src, const char *dst, t_log *logger)
{
    int in = open(src, O_RDONLY);
    if (in < 0)
    {
        log_error(logger, "Error abriendo archivo origen: %s (%s)", src);
        return;
    }

    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0)
    {
        log_error(logger, "Error creando archivo destino: %s (%s)", dst);
        close(in);
        return;
    }

    char buffer[4096];
    ssize_t bytes;
    while ((bytes = read(in, buffer, sizeof(buffer))) > 0)
    {
        write(out, buffer, bytes);
    }

    close(in);
    close(out);
}

void copiar_directorio_tags(const char *src, const char *dst, const char *nombre, const char *tag_origen, const char *tag_destino, t_log *logger)
{
    // Crear directorio destino
    mkdir(dst, 0755);

    // Copiar metadata.config
    char path_meta_src[512];
    char path_meta_dst[512];

    snprintf(path_meta_src, sizeof(path_meta_src), "%s/metadata.config", src);
    snprintf(path_meta_dst, sizeof(path_meta_dst), "%s/metadata.config", dst);

    // Copiar metadata común
    FILE *in = fopen(path_meta_src, "r");
    FILE *out = fopen(path_meta_dst, "w");

    if (!in || !out)
    {
        log_error(logger, "TAG: no se pudo copiar metadata %s", path_meta_src);
        if (in)
            fclose(in);
        if (out)
            fclose(out);
        return;
    }

    char linea[256];
    while (fgets(linea, sizeof(linea), in))
    {
        if (strncmp(linea, "ESTADO=", 7) == 0)
        {
            fprintf(out, "ESTADO=WORK_IN_PROGRESS\n");
        }
        else
        {
            fputs(linea, out);
        }
    }

    fclose(in);
    fclose(out);

    // Crear logical_blocks
    char src_logical[512], dst_logical[512];
    snprintf(src_logical, sizeof(src_logical), "%s/logical_blocks", src);
    snprintf(dst_logical, sizeof(dst_logical), "%s/logical_blocks", dst);

    mkdir(dst_logical, 0755);

    DIR *dir = opendir(src_logical);
    if (!dir)
    {
        log_error(logger, "TAG: no se pudo abrir logical_blocks en %s", src_logical);
        return;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL)
    {
        if (entry->d_name[0] == '.')
            continue;

        // Nombre del archivo lógico: 000003.dat
        char path_src_block[512];
        char path_dst_block[512];

        snprintf(path_src_block, sizeof(path_src_block), "%s/%s", src_logical, entry->d_name);
        snprintf(path_dst_block, sizeof(path_dst_block), "%s/%s", dst_logical, entry->d_name);

        // Averiguar bloque físico apuntado
        char real_fisico[512];
        ssize_t len = readlink(path_src_block, real_fisico, sizeof(real_fisico) - 1);

        if (len <= 0)
        {
            log_error(logger, "TAG: %s NO es un hard link válido", path_src_block);
            continue;
        }

        real_fisico[len] = '\0';

        // Recrear hard link
        link(real_fisico, path_dst_block);
    }

    closedir(dir);
}

/*bool bloque_fisico_sigue_usado_por_otro(int bloque, const char* except_nombre, const char* except_tag) {
    char path_files[512];
    snprintf(path_files, sizeof(path_files), "%s/files", punto_montaje);

    DIR *dir = opendir(path_files);
    if (!dir) return false;

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        char path_tag[512];
        snprintf(path_tag, sizeof(path_tag), "%s/files/%s", punto_montaje, entry->d_name);

        DIR *dir_tags = opendir(path_tag);
        if (!dir_tags) continue;

        struct dirent *tag_dir;
        while ((tag_dir = readdir(dir_tags)) != NULL) {
            if (tag_dir->d_name[0] == '.') continue;

            // saltar si es el mismo file:tag
            if (strcmp(entry->d_name, except_nombre) == 0 &&
                strcmp(tag_dir->d_name, except_tag) == 0)
                continue;

            char meta_path[512];
            snprintf(meta_path, sizeof(meta_path),
                     "%s/files/%s/%s/metadata.config",
                     punto_montaje, entry->d_name, tag_dir->d_name);

            t_config* meta = config_create(meta_path);
            if (!meta) continue;

            char** arr = config_get_array_value(meta, "BLOCKS");
            if (arr) {
                for (int i = 0; arr[i]; i++) {
                    if (atoi(arr[i]) == bloque) {
                        config_destroy(meta);
                        closedir(dir_tags);
                        closedir(dir);
                        return true;
                    }
                }
            }
            config_destroy(meta);
        }
        closedir(dir_tags);
    }
    closedir(dir);
    return false;
}*/

void escribir_metadata_commit(const char *path, int tamanio, char **bloques, int cantidad)
{
    int fd = open(path, O_WRONLY | O_TRUNC);
    if (fd == -1)
        return;

    dprintf(fd, "TAMAÑO=%d\nESTADO=COMMITED\nBLOCKS=[", tamanio);
    for (int i = 0; i < cantidad; i++)
    {
        dprintf(fd, "%s%s", bloques[i], (i < cantidad - 1) ? "," : "");
    }
    dprintf(fd, "]\n");
    close(fd);
}

void *atender_commit(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    int buffer_size;
    if (recv(fd_cliente, &buffer_size, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_error(logger, "COMMIT: Error recibiendo tamaño");
        free(data);
        return NULL;
    }

    void *buffer = NULL;

    buffer = malloc(buffer_size);
    if (recv(fd_cliente, buffer, buffer_size, MSG_WAITALL) <= 0)
    {
        log_error(logger, "COMMIT: Error recibiendo buffer");
        free(buffer);
        free(data);
        return NULL;
    }

    int desp = 0;

    int len_qid;
    memcpy(&len_qid, buffer + desp, sizeof(int));
    desp += sizeof(int);

    int query_id;
    memcpy(&query_id, buffer + desp, sizeof(int));
    desp += sizeof(int);

    int len_file_tag;
    memcpy(&len_file_tag, buffer + desp, sizeof(int));
    desp += sizeof(int);

    char *file_tag = malloc(len_file_tag);
    memcpy(file_tag, buffer + desp, len_file_tag);

    char **parts = NULL;
    t_config *metadata = NULL;
    t_config *hash_index = NULL;
    char **bloques_editables = NULL;
    char **bloques = NULL;

    parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1])
    {
        log_error(logger, "COMMIT: Formato inválido");
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(file_tag);
        free(buffer);
        free(data);
        return NULL;
    }

    char *nombre = parts[0];
    char *tag = parts[1];

    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata),
             "%s/files/%s/%s/metadata.config", punto_montaje, nombre, tag);

    metadata = config_create(path_metadata);
    if (!metadata)
    {
        log_error(logger, "COMMIT: no se pudo abrir metadata");
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    int tamanio = config_get_int_value(metadata, "TAMAÑO");
    bloques = config_get_array_value(metadata, "BLOCKS");
    if (!bloques)
    {
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    int cant_bloques = 0;
    while (bloques[cant_bloques])
        cant_bloques++;

    // Crear copia modificable
    bloques_editables = calloc(cant_bloques + 1, sizeof(char *));
    for (int i = 0; i < cant_bloques; i++)
        bloques_editables[i] = strdup(bloques[i]);

    char path_hash[512];
    snprintf(path_hash, sizeof(path_hash),
             "%s/blocks_hash_index.config", punto_montaje);

    hash_index = config_create(path_hash);
    if (!hash_index)
    {
        log_error(logger, "No se pudo abrir blocks_hash_index");
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    for (int i = 0; i < cant_bloques; i++)
    {
        int fis = atoi(bloques[i]);

        char path_bfis[512];
        snprintf(path_bfis, sizeof(path_bfis),
                 "%s/physical_blocks/block%04d.dat",
                 punto_montaje, fis);

        // Calcular hash
        char hash[33];
        if (calcular_hash_archivo_md5(path_bfis, hash) != 0)
        {
            log_error(logger, "No se pudo calcular hash, se omite bloque");
            continue;
        }

        // ¿Ya existe hash en índice?
        if (config_has_property(hash_index, hash))
        {

            int fis_confirmado = atoi(config_get_string_value(hash_index, hash));

            if (fis_confirmado != fis)
            {

                // Reenlazar
                char path_logical[512];
                snprintf(path_logical, sizeof(path_logical),
                         "%s/files/%s/%s/logical_blocks/%06d.dat",
                         punto_montaje, nombre, tag, i);

                unlink(path_logical);
                log_info(logger, "##%d - %s:%s Se eliminó el hard link del bloque lógico %d al bloque físico %d",
                         query_id, nombre, tag, i, fis);
                char path_confirmado[512];
                snprintf(path_confirmado, sizeof(path_confirmado),
                         "%s/physical_blocks/block%04d.dat",
                         punto_montaje, fis_confirmado);

                link(path_confirmado, path_logical);
                log_info(logger, "##%d - %s:%s Se agregó el hard link del bloque lógico %d al bloque físico %d", query_id, nombre, tag, i, fis_confirmado);
                log_info(logger, "##%d - %s:%s Bloque Lógico %d se reasigna de %d a %d", query_id, nombre, tag, i, fis, fis_confirmado);

                free(bloques_editables[i]);
                char buff[16];
                snprintf(buff, sizeof(buff), "%d", fis_confirmado);
                bloques_editables[i] = strdup(buff);

                if (!bloque_fisico_sigue_usado_por_otro(fis, nombre, tag) && fis != 0)
                {
                    pthread_mutex_lock(&mutex_bitmap);
                    bitarray_clean_bit(bitmap, fis);
                    msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
                    pthread_mutex_unlock(&mutex_bitmap);
                    // log_bloque_liberado(logger, query_id, fis);
                    log_info(logger, "##%d - Bloque Físico Liberado - Número de Bloque: %d", query_id, fis);
                }
            }
        }
        else
        {
            // Insertar hash nuevo → valor = número de bloque
            char buff[16];
            snprintf(buff, sizeof(buff), "%d", fis);
            config_set_value(hash_index, hash, buff);
        }
    }

    // Guardar índice
    config_save(hash_index);

    escribir_metadata_commit(path_metadata, tamanio, bloques_editables, cant_bloques);

    log_info(logger, "##%d - Commit de File:Tag %s:%s", query_id, nombre, tag);

    send(fd_cliente, &codigo_success, sizeof(int), 0);

finalizar:
    if (metadata)
        config_destroy(metadata);
    if (hash_index)
        config_destroy(hash_index);
    if (bloques)
        string_array_destroy(bloques);
    if (bloques_editables)
    {
        for (int i = 0; i < cant_bloques; i++)
            if (bloques_editables[i])
                free(bloques_editables[i]);
        if (bloques_editables)
            free(bloques_editables);
    }

    if (parts)
        string_array_destroy(parts);
    if (file_tag)
        free(file_tag);
    if (buffer)
        free(buffer);
    free(data);
    return NULL;
}

// TODO modificar aca
int calcular_hash_archivo_md5(const char *path, char *output_hash)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        log_error(storage_logger, "calcular_hash: No se pudo abrir %s", path);
        return -1;
    }

    unsigned char *buffer = malloc(TAMANIO_BLOQUE);
    if (!buffer)
    {
        log_error(storage_logger, "calcular_hash: Sin memoria para buffer");
        close(fd);
        return -1;
    }

    ssize_t bytes_read = read(fd, buffer, TAMANIO_BLOQUE);
    close(fd);

    if (bytes_read < 0)
    {
        log_error(storage_logger, "calcular_hash: Error leyendo archivo %s", path);
        free(buffer);
        return -1;
    }

    log_debug(storage_logger, "calcular_hash: Leídos %zd bytes de %s", bytes_read, path);

    char *hash = crypto_md5(buffer, (size_t)bytes_read);
    free(buffer);

    if (!hash)
    {
        log_error(storage_logger, "calcular_hash: crypto_md5 devolvió NULL");
        return -1;
    }

    strcpy(output_hash, hash);

    free(hash);

    return 0;
}
// TODO NO se usa
void actualizar_lista_bloques(t_config *meta, char **bloques)
{
    if (!meta || !bloques)
        return;

    char *lista_bloques = string_new();
    string_append(&lista_bloques, "[");

    for (int i = 0; bloques[i] != NULL; i++)
    {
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

    log_debug(logger, "FLUSH recibido - simulando retardo de acceso");

    usleep(retardo_acceso_bloque * 1000);

    send(fd_cliente, &codigo_success, sizeof(int), 0);

    log_debug(logger, "FLUSH finalizado - respuesta enviada");

    free(data);
    return NULL;
}

/*void eliminar_directorio_recursivo(const char *path) {
    char comando[600];
    snprintf(comando, sizeof(comando), "rm -rf %s", path);
    system(comando);
}*/

void eliminar_directorio_recursivo(const char *path, t_log *logger)
{
    DIR *dir = opendir(path);
    if (!dir)
    {
        // Si no existe, no es error grave
        if (errno != ENOENT)
        {
            log_error(logger, "DELETE: No se pudo abrir directorio %s (errno=%d: %s)",
                      path, errno, strerror(errno));
        }
        return;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL)
    {
        // Saltar . y ..
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;

        char child_path[512];
        snprintf(child_path, sizeof(child_path), "%s/%s", path, entry->d_name);

        struct stat st;
        if (lstat(child_path, &st) == -1)
        {
            log_error(logger, "DELETE: Error en lstat(%s) (errno=%d: %s)",
                      child_path, errno, strerror(errno));
            continue;
        }

        if (S_ISDIR(st.st_mode))
        {
            // Recursivo para subdirectorios
            eliminar_directorio_recursivo(child_path, logger);
        }
        else
        {
            // Archivos regulares / links: unlink
            if (unlink(child_path) != 0)
            {
                log_error(logger, "DELETE: No se pudo eliminar archivo %s (errno=%d: %s)",
                          child_path, errno, strerror(errno));
            }
        }
    }

    closedir(dir);

    // Por último, eliminar el directorio en sí
    if (rmdir(path) != 0)
    {
        log_error(logger, "DELETE: No se pudo eliminar directorio %s (errno=%d: %s)",
                  path, errno, strerror(errno));
    }
}
/*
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
}*/

void *atender_delete(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    log_debug(logger, "DELETE recibido - parseando paquete");

    // Recibir tamaño del buffer
    int buffer_size;
    if (recv(fd_cliente, &buffer_size, sizeof(int), MSG_WAITALL) <= 0)
    {
        log_error(logger, "DELETE: Error al recibir buffer_size");
        free(data);
        return NULL;
    }

    void *buffer = NULL;

    // Recibir buffer completo
    buffer = malloc(buffer_size);
    if (!buffer)
    {
        log_error(logger, "DELETE: Sin memoria para buffer");
        free(data);
        return NULL;
    }
    if (recv(fd_cliente, buffer, buffer_size, MSG_WAITALL) <= 0)
    {
        log_error(logger, "DELETE: Error al recibir buffer");
        free(buffer);
        free(data);
        return NULL;
    }

    // Parsear buffer: [tam_query_id][query_id][tam_file_tag][file_tag]
    int desplazamiento = 0;

    int tam_query_id;
    memcpy(&tam_query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    int query_id;
    memcpy(&query_id, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    // Leer file_tag
    int len_file_tag;
    memcpy(&len_file_tag, buffer + desplazamiento, sizeof(int));
    desplazamiento += sizeof(int);

    char *file_tag = NULL;
    file_tag = malloc(len_file_tag + 1);
    if (!file_tag)
    {
        log_error(logger, "DELETE: Sin memoria para file_tag");
        free(buffer);
        free(data);
        return NULL;
    }

    memcpy(file_tag, buffer + desplazamiento, len_file_tag);
    // Aseguramos terminación
    file_tag[len_file_tag] = '\0';
    desplazamiento += len_file_tag;

    log_debug(logger, "DELETE: query_id=%d, file_tag='%s'", query_id, file_tag);

    char **parts = NULL;
    // Parsear file_tag en nombre:tag
    parts = string_split(file_tag, ":");
    if (!parts || !parts[0] || !parts[1])
    {
        log_error(logger, "DELETE: Formato inválido en FILE:TAG");
        if (parts)
            string_array_destroy(parts);
        free(file_tag);
        free(buffer);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        free(data);
        return NULL;
    }

    char *nombre = parts[0];
    char *tag = parts[1];

    log_debug(logger, "DELETE solicitado para %s:%s", nombre, tag);

    char path_tag[512];
    snprintf(path_tag, sizeof(path_tag),
             "%s/files/%s/%s", punto_montaje, nombre, tag);

    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata),
             "%s/metadata.config", path_tag);

    t_config *metadata = NULL;
    metadata = config_create(path_metadata);
    if (!metadata)
    {
        log_error(logger, "No se pudo abrir metadata del tag %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    char **bloques = NULL;
    bloques = config_get_array_value(metadata, "BLOCKS");
    if (!bloques)
    {
        log_error(logger, "No se pudieron leer los bloques del metadata de %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }

    // Directorio de bloques lógicos
    char path_logical_dir[512];
    snprintf(path_logical_dir, sizeof(path_logical_dir),
             "%s/logical_blocks", path_tag);

    // Recorro todos los bloques lógicos del tag
    for (int i = 0; bloques[i] != NULL; i++)
    {
        int bloque_fisico = atoi(bloques[i]);

        char path_logical_block[512];
        snprintf(path_logical_block, sizeof(path_logical_block),
                 "%s/%06d.dat", path_logical_dir, i);

        if (unlink(path_logical_block) == 0)
        {
            log_info(logger,
                     "##%d - %s:%s Se eliminó el hard link del bloque lógico %d al bloque físico %d",
                     query_id, nombre, tag, i, bloque_fisico);
        }
        else
        {
            log_error(logger, "DELETE: No se pudo unlinkear %s (errno=%d: %s)",
                      path_logical_block, errno, strerror(errno));
        }

        char path_block_fisico[512];
        snprintf(path_block_fisico, sizeof(path_block_fisico),
                 "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);

        struct stat st;
        if (stat(path_block_fisico, &st) == -1)
        {
            log_error(logger, "Error leyendo estado del bloque físico %s (errno=%d: %s)",
                      path_block_fisico, errno, strerror(errno));
            continue;
        }

        // Si st_nlink == 1, sólo lo referencia el propio archivo físico
        if (st.st_nlink == 1 && bloque_fisico != 0)
        {
            pthread_mutex_lock(&mutex_bitmap);
            bitarray_clean_bit(bitmap, bloque_fisico);
            msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
            pthread_mutex_unlock(&mutex_bitmap);
            log_info(logger,
                     "##%d - Bloque Físico Liberado - Número de Bloque: %d",
                     query_id, bloque_fisico);
        }
    }

    config_destroy(metadata);

    // Eliminar el directorio del tag completo (metadata, logical_blocks, etc)
    eliminar_directorio_recursivo(path_tag, logger);
    log_info(logger, "##%d - Tag Eliminado %s:%s", query_id, nombre, tag);

    send(fd_cliente, &codigo_success, sizeof(int), 0);

finalizar:
    if (parts)
        string_array_destroy(parts);
    if (bloques)
        string_array_destroy(bloques);
    if (file_tag)
        free(file_tag);
    if (buffer)
        free(buffer);
    if (data)
        free(data);
    return NULL;
}

void *atender_end(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    send(data->socket_cliente, &codigo, sizeof(int), 0);
    free(data);
    return NULL;
}

/*void *atender_worker_storage(void *arg)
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
}*/

void *atender_worker_storage(void *arg)
{
    t_attend_client_data_storage *data = (t_attend_client_data_storage *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = storage_logger;

    pthread_mutex_lock(&mutex_workers_storage);
    int mi_worker_id = ++worker_id_counter;
    cantidad_workers_conectados++;
    log_info(logger, "## Se conecta el Worker %d - Cantidad de Workers: %d",
             mi_worker_id, cantidad_workers_conectados);
    pthread_mutex_unlock(&mutex_workers_storage);

    int bytes = send(fd_cliente, &TAMANIO_BLOQUE, sizeof(int), 0);
    if (bytes == -1)
    {
        log_error(logger, "Fallo el envio del tamaño de bloque");
        goto desconectar;
    }

    log_debug(logger, "Worker %d conectado - esperando operaciones...", mi_worker_id);    log_debug(logger, "Worker %d conectado - esperando operaciones...", mi_worker_id);
    log_debug(logger, "[DEBUG] Worker %d: Entrando al loop de recv operaciones", mi_worker_id);

    while (1)
    {
        log_debug(logger, "[DEBUG] Worker %d: Esperando recibir cod_op...", mi_worker_id);
        int cod_op;
        bytes = recv(fd_cliente, &cod_op, sizeof(int), MSG_WAITALL);

        if (bytes <= 0)
        {
            log_debug(logger, "[DEBUG] Worker %d: recv retornó %d (errno=%d: %s)", 
                  mi_worker_id, bytes, errno, strerror(errno));
            log_debug(logger, "Worker %d desconectado (recv <= 0)", mi_worker_id);
            break;
        }

        t_attend_client_data_storage *handler_data = malloc(sizeof(t_attend_client_data_storage));
        handler_data->socket_cliente = fd_cliente;
        handler_data->logger = logger;
        handler_data->block_size = TAMANIO_BLOQUE;

        log_debug(logger, "Worker %d - Operación recibida: %d", mi_worker_id, cod_op);

        switch (cod_op)
        {
        case 20:
        {
            pthread_mutex_lock(&mutex_create);
            atender_create(handler_data);
            pthread_mutex_unlock(&mutex_create);
        }
        break;
        case 21:
        {
            pthread_mutex_lock(&mutex_truncate);
            atender_truncate(handler_data);
            pthread_mutex_unlock(&mutex_truncate);
        }
        break;
        case 22:
        {
            log_debug(logger, "[DEBUG] Worker %d: Procesando WRITE...", mi_worker_id);
            pthread_mutex_lock(&mutex_write);
            atender_write(handler_data);
            pthread_mutex_unlock(&mutex_write);
            log_debug(logger, "[DEBUG] Worker %d: WRITE completado, volviendo al loop", mi_worker_id);
        }
        break;
        case 23:
        {
            pthread_mutex_lock(&mutex_read);
            atender_read(handler_data);
            pthread_mutex_unlock(&mutex_read);
        }
        break;
        case 24:
        {
            pthread_mutex_lock(&mutex_tag);
            atender_tag(handler_data);
            pthread_mutex_unlock(&mutex_tag);
        }
        break;
        case 25:
        {
            pthread_mutex_lock(&mutex_commit);
            atender_commit(handler_data);
            pthread_mutex_unlock(&mutex_commit);
        }
        break;
        case 26:
        {
            pthread_mutex_lock(&mutex_flush);
            atender_flush(handler_data);
            pthread_mutex_unlock(&mutex_flush);
        }
        break;
        case 27:
        {
            pthread_mutex_lock(&mutex_delete);
            atender_delete(handler_data);
            pthread_mutex_unlock(&mutex_delete);
        }
        break;

        case 28:
            pthread_mutex_lock(&mutex_end);
            atender_end(handler_data);
            pthread_mutex_unlock(&mutex_end);
            log_debug(logger, "Worker %d envió END, cerrando conexión", mi_worker_id);
            goto desconectar;

        default:
                        log_warning(logger, "[DEBUG] Worker %d envió opcode desconocido: %d → cerrando conexión",
                mi_worker_id, cod_op);
    log_debug(logger, "[DEBUG] Hexadecimal: 0x%08X", cod_op);
            free(handler_data);
            goto desconectar;
        }
    }

desconectar:
    pthread_mutex_lock(&mutex_workers_storage);
    cantidad_workers_conectados--;
    log_info(logger, "## Se desconecta el Worker %d - Cantidad de Workers: %d",
             mi_worker_id, cantidad_workers_conectados);
    pthread_mutex_unlock(&mutex_workers_storage);

    close(fd_cliente);
    free(data);
    return NULL;
}

/*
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
}*/

int main(int argc, char *argv[])
{
    // Ignorar SIGPIPE
    signal(SIGPIPE, SIG_IGN);

    iniciar_config_storage(argv[1]);
    iniciar_logger_storage();
    leer_config();
    logear_config();
    iniciar_directorios_archivos();

    storage_server = iniciar_servidor(puerto_escucha);
    log_info(storage_logger, "Servidor de Storage iniciado en el puerto %s", puerto_escucha);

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
        int bytes_recibidos = recv(thread_data->socket_cliente, &cod_op, sizeof(int), MSG_WAITALL);

        if (bytes_recibidos <= 0)
        {
            log_error(storage_logger, "Error al recibir código de operación");
            close(thread_data->socket_cliente);
            free(thread_data);
            continue;
        }

        log_debug(storage_logger, "Nueva conexión. Cod Op recibido: %d", cod_op);

        if (cod_op == 2)
        {
            pthread_create(&thread,
                           NULL,
                           (void *)atender_worker_storage,
                           thread_data);
            pthread_detach(thread);
        }
        else
        {
            // ❌ Se rechaza cualquier otro cliente externo
            log_warning(storage_logger,
                        "Codifo de operacion desconocido: %d",
                        cod_op);

            close(thread_data->socket_cliente);
            free(thread_data);
        }
    }

    config_destroy(storage_config);
    log_destroy(storage_logger);

    return 0;
}
