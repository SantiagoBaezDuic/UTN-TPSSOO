#include <utils/utils.h>
#include <pthread.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <commons/bitarray.h>
#include <sys/mman.h>
#include <strings.h>
#include <dirent.h>     // para DIR, opendir(), readdir(), closedir()
#include <stdbool.h>    // para usar bool, true, false
#include <openssl/sha.h>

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
int codigo_success = 200;
int codigo_error = 500;


void crear_superblock();
t_bitarray* crear_bitmap();
void crear_blocks_hash_index();
void crear_physical_blocks();
void crear_dir_files();
int leer_superblock();


void iniciar_config_storage()
{
    storage_config = config_create("storage.config");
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
    log_info(storage_logger, "PUERTO_ESCUCHA: %s", puerto_escucha);
    log_info(storage_logger, "FRESH_START: %s", fresh_start);
    log_info(storage_logger, "PUNTO_MONTAJE: %s", punto_montaje);
    log_info(storage_logger, "RETARDO_OPERACION: %d", retardo_operacion);
    log_info(storage_logger, "RETARDO_ACCESO_BLOQUE: %d", retardo_acceso_bloque);
    log_info(storage_logger, "LOG_LEVEL: %s", log_level);
    log_info(storage_logger, "TAMANIO_BLOQUE: %d", TAMANIO_BLOQUE);
    log_info(storage_logger, "______________________________________");
};

void iniciar_directorios_archivos()
{
    mkdir(punto_montaje, 0777);
    if (strcasecmp(fresh_start, "TRUE") == 0){
        log_info(storage_logger, "Inicializando FileSystem desde cero");
        crear_superblock();
        crear_bitmap();
        crear_blocks_hash_index();
        crear_physical_blocks();
        crear_dir_files();
        log_info(storage_logger, "Storage inicializado");
    }else{
        log_info(storage_logger, "Levantando FileSystem existente");
        leer_superblock();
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
    log_info(storage_logger, "Archivo superblock creado");
};

int leer_superblock() {
    char path_archivo[256];
    snprintf(path_archivo, sizeof(path_archivo), "%s/superblock.config", punto_montaje);

    t_config* config = config_create(path_archivo);
    if (!config) {
        log_error(storage_logger, "Error al leer superblock.config");
        return;
    }

    FS_SIZE = config_get_int_value(config, "FS_SIZE");
    TAMANIO_BLOQUE = config_get_int_value(config, "BLOCK_SIZE");
    log_info(storage_logger, "Superblock leído: FS_SIZE=%d, BLOCK_SIZE=%d", FS_SIZE, TAMANIO_BLOQUE);
    config_destroy(config);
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
    t_bitarray* bitmap = bitarray_create_with_mode((char*)bitmap_mem, bitmap_bytes, LSB_FIRST);
    bitmap_fd = bitmap_file;
    bitmap_mmap_ptr = bitmap;

    //seteo el primer bit en 0
    bitarray_set_bit(bitmap, 0);

    log_info(storage_logger, "Bitmap creado con %d bloques (%zu bytes)", cantidad_bloques, bitmap_bytes);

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

    log_info(storage_logger, "block_hash_index_file creado");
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
    log_info(storage_logger, "physical_blocks creado");
    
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
        log_info(storage_logger, "Hard link creado: %s → %s", path_logical0, path_block0);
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

    log_info(storage_logger, "CREATE solicitado para el archivo: %s", nombre);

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

    log_info(logger, "CREATE recibido");

    int len_nombre, len_tag;
    char nombre[256];
    char tag[256];

    // Recibo longitud y nombre
    recv(fd_cliente, &len_nombre, sizeof(int), MSG_WAITALL);
    if (len_nombre > sizeof(nombre)) len_nombre = sizeof(nombre);
    recv(fd_cliente, nombre, len_nombre, MSG_WAITALL);

    // Recibo longitud y tag
    recv(fd_cliente, &len_tag, sizeof(int), MSG_WAITALL);
    if (len_tag > sizeof(tag)) len_tag = sizeof(tag);
    recv(fd_cliente, tag, len_tag, MSG_WAITALL);

    log_info(logger, "CREATE solicitado para el archivo: %s, tag: %s", nombre, tag);

    crear_file(nombre, tag);

    int codigo_ok = 200;
    send(fd_cliente, &codigo_ok, sizeof(int), 0);

    close(fd_cliente);
    free(data);
    return NULL;
}


void crear_file(const char *nombre_archivo, const char* tag_inicial)
{
    if (!punto_montaje || !nombre_archivo || !tag_inicial) {
        log_error(storage_logger, "crear_file() recibió punteros nulos");
        return;
    }

    log_info(storage_logger, "DEBUG: punto_montaje = %s", punto_montaje);

    char dir_file[512];
    snprintf(dir_file, sizeof(dir_file), "%s/files/%s", punto_montaje, nombre_archivo);
    mkdir(dir_file, 0755);

    char path_base[512];
    snprintf(path_base, sizeof(path_base), "%s/%s", dir_file, tag_inicial);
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
        return;
    }

    char buffer[256];
    int len = snprintf(buffer, sizeof(buffer),
                       "TAMAÑO=0\nESTADO=WORK_IN_PROGRESS\nBLOCKS=[]\n");

    if (write(fd, buffer, len) != len) {
        log_error(storage_logger, "Error escribiendo metadata de %s/%s", nombre_archivo, tag_inicial);
        close(fd);
        return;
    }

    fsync(fd);
    close(fd);

    log_info(storage_logger, "Archivo %s/%s creado correctamente", nombre_archivo, tag_inicial);
}

void *atender_truncate(void *arg)
{
    t_attend_client_data *data = (t_attend_client_data *)arg;
    int fd_cliente = data->socket_cliente;
    t_log *logger = data->logger;

    int nombre_len;
    recv(fd_cliente, &nombre_len, sizeof(int), 0);

    char nombre_archivo[nombre_len + 1];
    recv(fd_cliente, nombre_archivo, nombre_len, 0);
    nombre_archivo[nombre_len] = '\0';

    int tag_len;
    recv(fd_cliente, &tag_len, sizeof(int), 0);

    char tag[tag_len + 1];
    recv(fd_cliente, tag, tag_len, 0);
    tag[tag_len] = '\0';

    int nuevo_tamano;
    recv(fd_cliente, &nuevo_tamano, sizeof(int), 0);

    log_info(logger, "TRUNCATE solicitado para %s:%s con nuevo tamaño %d", nombre_archivo, tag, nuevo_tamano);
    // Ruta al metadata del archivo
    char path_metadata[512];
    snprintf(path_metadata, sizeof(path_metadata),"%s/files/%s/%s/metadata.config",punto_montaje, nombre_archivo, tag);

    log_info(logger, "DEBUG: nombre='%s' (len=%d) | tag='%s' (len=%d) | path='%s'",
          nombre_archivo, nombre_len, tag, tag_len, path_metadata);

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
    log_info(logger, "Bloques actuales: %d | Nuevos: %d", bloques_actuales, bloques_nuevos);

    // Crear nuevos bloques lógicos si crece
    if (bloques_nuevos > bloques_actuales) {
        for (int i = bloques_actuales; i < bloques_nuevos; i++) {
            char path_logical[512];
            snprintf(path_logical, sizeof(path_logical), "%s/files/%s/%s/logical_blocks/%06d.dat", punto_montaje, nombre_archivo, tag, i);

            char path_block0[512];
            snprintf(path_block0, sizeof(path_block0),
                     "%s/physical_blocks/block%04d.dat", punto_montaje, 0);

            if (link(path_block0, path_logical) == 0) {
                log_info(logger, "Hard link creado: %s -> block0000.dat", path_logical);
            } else {
                log_error(logger, "Error creando hard link para bloque lógico %d", i);
            }
        }
    }

    else if (bloques_nuevos < bloques_actuales) {
        for (int i = bloques_actuales - 1; i >= bloques_nuevos; i--) {
            int bloque_fisico = atoi(bloques[i]);

            char path_logical[512];
            snprintf(path_logical, sizeof(path_logical),
                     "%s/files/%s/BASE/logical_blocks/%06d.dat", punto_montaje, nombre_archivo, i);
            unlink(path_logical);
            log_info(logger, "Bloque lógico eliminado: %s", path_logical);

            // Verifico si el bloque físico sigue referenciado
            bool sigue_usado = false;

            DIR *dir_files = opendir(strcat(strdup(punto_montaje), "/files"));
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
                    config_destroy(meta_otro);
                    if (sigue_usado) break;
                }
                closedir(dir_files);
            }

            if (!sigue_usado && bloque_fisico != 0) {
                bitarray_clean_bit(bitmap, bloque_fisico);
                msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
                log_info(logger, "Bloque físico %d liberado en el bitmap", bloque_fisico);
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
    send(fd_cliente, &codigo_success, sizeof(int), 0);

finalizar:
    close(fd_cliente);
    free(data);
    return NULL;
}


void *atender_write(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
    send(data->socket_cliente, &codigo, sizeof(int), 0);
	return;
}

void *atender_read(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
    send(data->socket_cliente, &codigo, sizeof(int), 0);
	return;
}

void *atender_tag(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
    
    int nombre_len;
    recv(fd_cliente, &nombre_len, sizeof(int), 0);
    char nombre_archivo[nombre_len + 1];
    recv(fd_cliente, nombre_archivo, nombre_len, 0);
    nombre_archivo[nombre_len] = '\0';

    int tag_len_origen;
    recv(fd_cliente, &tag_len_origen, sizeof(int), 0);
    char tag_origen[tag_len_origen + 1];
    recv(fd_cliente, tag_origen, tag_len_origen, 0);
    tag_origen[tag_len_origen] = '\0';
    
    int tag_len_destino;
    recv(fd_cliente, &tag_len_destino, sizeof(int), 0);
    char tag_destino[tag_len_destino + 1];
    recv(fd_cliente, tag_destino, tag_len_destino, 0);
    tag_destino[tag_len_destino] = '\0';

    log_info(logger, "TAG solicitado para %s: %s -> %s", nombre_archivo, tag_origen, tag_destino);

    char path_org[512], path_dst[512];
    snprintf(path_org, sizeof(path_org), "%s/files/%s/%s", punto_montaje, nombre_archivo, tag_origen);
    snprintf(path_dst, sizeof(path_dst), "%s/files/%s/%s", punto_montaje, nombre_archivo, tag_destino);

    mkdir(path_dst, 0755);

    log_info(logger, "Copiando directorio %s -> %s", path_org, path_dst);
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

    send(data->socket_cliente, &codigo, sizeof(int), 0);
finalizar:
    close(fd_cliente);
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

    int len_nombre, len_tag;
    recv(fd_cliente, &len_nombre, sizeof(int), 0);
    char nombre[len_nombre + 1];
    recv(fd_cliente, nombre, len_nombre, 0);
    nombre[len_nombre] = '\0';

    recv(fd_cliente, &len_tag, sizeof(int), 0);
    char tag[len_tag + 1];
    recv(fd_cliente, tag, len_tag, 0);
    tag[len_tag] = '\0';

    log_info(logger, "COMMIT solicitado para %s:%s", nombre, tag);

    char path_meta[512];
    snprintf(path_meta, sizeof(path_meta), "%s/files/%s/%s/metadata.config", punto_montaje, nombre, tag);
    char path_hash_index[512];
    snprintf(path_hash_index, sizeof(path_hash_index), "%s/blocks_hash_index.config", punto_montaje);

    t_config *meta = config_create(path_meta);
    if (!meta) {
        log_error(logger, "No se pudo abrir metadata del tag %s:%s", nombre, tag);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        goto finalizar;
    }

    char *estado = config_get_string_value(meta, "ESTADO");
    if (strcmp(estado, "COMMITED") == 0) {
        log_info(logger, "Tag %s:%s ya se encuentra commitado", nombre, tag);
        send(fd_cliente, &codigo_success, sizeof(int), 0);
        config_destroy(meta);
        goto finalizar;
    }

    char **bloques = config_get_array_value(meta, "BLOCKS");

    t_config *hash_index = config_create(path_hash_index);
    if (!hash_index) {
        log_error(logger, "No se pudo abrir índice global de hashes: %s", path_hash_index);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(meta);
        goto finalizar;
    }

    for (int i = 0; bloques && bloques[i]; i++) {
        int bloque_fisico = atoi(bloques[i]);

        // Ruta al bloque físico real
        char path_block[512];
        snprintf(path_block, sizeof(path_block),
                 "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);

        // Calcular hash del contenido del bloque
        char hash[65];  // suficiente para SHA256
        calcular_hash_archivo(path_block, hash);  // función que te paso abajo

        // Buscar si el hash ya existe en el índice
        char *bloque_existente = config_get_string_value(hash_index, hash);
        if (bloque_existente) {
            int bloque_fisico_existente = atoi(bloque_existente);
            log_info(logger, "Hash duplicado (%s): reapuntando bloque lógico %d -> físico %d", hash, i, bloque_fisico_existente);

            // Liberar bloque actual si no es el mismo
            if (bloque_fisico != bloque_fisico_existente) {
                bitarray_clean_bit(bitmap, bloque_fisico);
                msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
            }

            // Actualizar metadata (reapuntar)
            char buffer[32];
            sprintf(buffer, "%d", bloque_fisico_existente);
            free(bloques[i]);
            bloques[i] = strdup(buffer);
        } else {
            // Nuevo hash → agregarlo al índice
            char buffer[32];
            sprintf(buffer, "%d", bloque_fisico);
            config_set_value(hash_index, hash, buffer);
            log_info(logger, "Nuevo hash registrado: %s -> bloque %d", hash, bloque_fisico);
        }
    }

    config_save(hash_index);
    config_destroy(hash_index);

    config_set_value(meta, "ESTADO", "COMMITED");

    actualizar_lista_bloques(meta, bloques);

    config_save(meta);
    config_destroy(meta);

    log_info(logger, "Tag %s:%s confirmado correctamente", nombre, tag);
    send(fd_cliente, &codigo_success, sizeof(int), 0);

finalizar:
    close(fd_cliente);
    free(data);
    return NULL;
}

void calcular_hash_archivo(const char *path, char *output_hash) {
    unsigned char buffer[4096];
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256_CTX sha256;

    int file = open(path, O_RDONLY);
    if (file < 0) return;

    SHA256_Init(&sha256);
    ssize_t bytes;
    while ((bytes = read(file, buffer, sizeof(buffer))) > 0)
        SHA256_Update(&sha256, buffer, bytes);
    SHA256_Final(hash, &sha256);
    close(file);

    for (int i = 0; i < SHA256_DIGEST_LENGTH; i++)
        sprintf(output_hash + (i * 2), "%02x", hash[i]);

    output_hash[64] = 0;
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

void *atender_delete(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
    send(data->socket_cliente, &codigo, sizeof(int), 0);
	return;
}

void *atender_end(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;
    send(data->socket_cliente, &codigo, sizeof(int), 0);
	return;
}

int main(int argc, char *argv[])
{
    iniciar_config_storage();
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

		log_info(storage_logger, "Llego una nueva conexion. Cod Op: %d", cod_op);
		switch (cod_op)
		{
		case 2:
			pthread_create(&thread,
						   NULL,
						   (void *)atender_worker_storage,
						   thread_data);
			pthread_detach(thread);
			break;
        case 20:
            pthread_create(&thread,
						   NULL,
						   (void *)atender_create,
						   thread_data);
			pthread_detach(thread);
            break;
        case 21:
            pthread_create(&thread,
						   NULL,
						   (void *)atender_truncate,
						   thread_data);
			pthread_detach(thread);
            break;
        case 22:
            pthread_create(&thread,
						   NULL,
						   (void *)atender_write,
						   thread_data);
			pthread_detach(thread);
            break;
        case 23:
            pthread_create(&thread,
						   NULL,
						   (void *)atender_read,
						   thread_data);
			pthread_detach(thread);
            break;
        case 24:
            pthread_create(&thread,
						   NULL,
						   (void *)atender_tag,
						   thread_data);
			pthread_detach(thread);
            break;
        case 25:
            pthread_create(&thread,
						   NULL,
						   (void *)atender_commit,
						   thread_data);
			pthread_detach(thread);
            break;
        case 26:
            pthread_create(&thread,
						   NULL,
						   (void *)atender_flush,
						   thread_data);
			pthread_detach(thread);
            break;
        case 27:
            pthread_create(&thread,
						   NULL,
						   (void *)atender_delete,
						   thread_data);
			pthread_detach(thread);
            break;
        case 28:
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
