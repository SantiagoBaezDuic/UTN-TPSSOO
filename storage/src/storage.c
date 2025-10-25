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
#include <strings.h>
#include <dirent.h>
#include <stdbool.h>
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
    bitmap = bitarray_create_with_mode((char*)bitmap_mem, bitmap_bytes, LSB_FIRST);
    bitmap_fd = bitmap_file;
    bitmap_mmap_ptr = bitmap_mem;

    //seteo el primer bit en 0
    bitarray_set_bit(bitmap, 0);
    msync(bitmap_mmap_ptr, bitmap_bytes, MS_ASYNC);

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

    //int codigo_ok = 200;
    send(fd_cliente, &codigo_success, sizeof(int), 0);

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

    int len_nombre, len_tag, nro_bloque, tam_contenido;
    recv(fd_cliente, &len_nombre, sizeof(int), MSG_WAITALL);
    char nombre[len_nombre + 1];
    recv(fd_cliente, nombre, len_nombre, MSG_WAITALL);
    nombre[len_nombre] = '\0';

    recv(fd_cliente, &len_tag, sizeof(int), MSG_WAITALL);
    char tag[len_tag + 1];
    recv(fd_cliente, tag, len_tag, MSG_WAITALL);
    tag[len_tag] = '\0';

    recv(fd_cliente, &nro_bloque, sizeof(int), MSG_WAITALL);
    recv(fd_cliente, &tam_contenido, sizeof(int), MSG_WAITALL);

    char *contenido = malloc(tam_contenido + 1);
    recv(fd_cliente, contenido, tam_contenido, MSG_WAITALL);
    contenido[tam_contenido] = '\0';

    log_info(logger, "WRITE solicitado: %s:%s - bloque lógico %d - tamaño %d bytes",
             nombre, tag, nro_bloque, tam_contenido);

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
                log_info(logger, "##<QUERY_ID> - Bloque Físico Reservado - Número de Bloque: %d", i);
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
        log_info(logger, "##<QUERY_ID> - %s:%s Se agregó el hard link del bloque lógico %d al bloque físico %d",nombre, tag, nro_bloque, bloque_destino);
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

    write(fd, contenido, tam_contenido);
    fsync(fd);
    close(fd);

    usleep(retardo_acceso_bloque * 1000);

    log_info(logger, "##<QUERY_ID> - Bloque Lógico Escrito %s:%s - Número de Bloque: %d", nombre, tag, nro_bloque);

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
    close(fd_cliente);
    free(data);
    return NULL;
}

void *atender_read(void *arg)
{
	t_attend_client_data *data = (t_attend_client_data *)arg;
	int fd_cliente = data->socket_cliente;
	t_log *logger = data->logger;

    int len_nombre, len_tag, nro_bloque, tam_bloque;
    recv(fd_cliente, &len_nombre, sizeof(int), MSG_WAITALL);
    char nombre[len_nombre + 1];
    recv(fd_cliente, nombre, len_nombre, MSG_WAITALL);
    nombre[len_nombre] = '\0';

    recv(fd_cliente, &len_tag, sizeof(int), MSG_WAITALL);
    char tag[len_tag + 1];
    recv(fd_cliente, tag, len_tag, MSG_WAITALL);
    tag[len_tag] = '\0';

    recv(fd_cliente, &nro_bloque, sizeof(int), MSG_WAITALL);
    recv(fd_cliente, &tam_bloque, sizeof(int), MSG_WAITALL);

    log_info(logger, "READ solicitado: %s:%s - bloque lógico %d - tamaño %d bytes",nombre, tag, nro_bloque, tam_bloque);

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
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }

    int bloque_fisico = atoi(bloques[nro_bloque]);

    char path_block[512];
    snprintf(path_block, sizeof(path_block), "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);

    //leo el contenido
    int fd = open(path_block, O_RDONLY);
    if (fd == -1) {
        log_error(logger, "No se pudo abrir bloque físico %s", path_block);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }

    char *buffer = malloc(tam_bloque);
    if (!buffer) {
        log_error(logger, "No hay memoria para lectura de bloque");
        close(fd);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }

    ssize_t bytes_read = read(fd, buffer, tam_bloque);
    close(fd);

    if (bytes_read <= 0) {
        log_error(logger, "Error leyendo bloque %d (%s)", bloque_fisico, path_block);
        free(buffer);
        send(fd_cliente, &codigo_error, sizeof(int), 0);
        config_destroy(metadata);
        goto finalizar;
    }

    usleep(retardo_acceso_bloque * 1000);

    log_info(logger, "##<QUERY_ID> - Bloque Lógico Leído %s:%s - Número de Bloque: %d", nombre, tag, nro_bloque);

    int codigo_ok = codigo_success;
    send(fd_cliente, &codigo_ok, sizeof(int), 0);
    send(fd_cliente, &bytes_read, sizeof(int), 0);
    send(fd_cliente, buffer, bytes_read, 0);

    free(buffer);
    config_destroy(metadata);
    //send(data->socket_cliente, &codigo, sizeof(int), 0);
finalizar:
    close(fd_cliente);
    free(data);
	return NULL;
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
    recv(fd_cliente, &len_nombre, sizeof(int), MSG_WAITALL);
    char nombre[len_nombre + 1];
    recv(fd_cliente, nombre, len_nombre, MSG_WAITALL);
    nombre[len_nombre] = '\0';

    recv(fd_cliente, &len_tag, sizeof(int), MSG_WAITALL);
    char tag[len_tag + 1];
    recv(fd_cliente, tag, len_tag, MSG_WAITALL);
    tag[len_tag] = '\0';

    log_info(logger, "COMMIT solicitado para %s:%s", nombre, tag);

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
        log_info(logger, "Tag %s:%s ya se encuentra commitado", nombre, tag);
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

        char path_block_actual[512];
        snprintf(path_block_actual, sizeof(path_block_actual),
                 "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);

        char hash[33];
        if (calcular_hash_archivo_md5(path_block_actual, hash) != 0) {
            log_error(logger, "Error calculando hash de %s", path_block_actual);
            continue;
        }
        log_info(logger, "Bloque %d hash: %s", bloque_fisico, hash);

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
                log_info(logger, "##<QUERY_ID> - %s:%s Se eliminó el hard link del bloque lógico %d al bloque físico %d",
                         nombre, tag, i, bloque_fisico);
            } else {
                log_error(logger, "unlink falló para %s", path_logical_i);
            }

            if (link(path_block_confirmado, path_logical_i) == 0) {
                log_info(logger, "##<QUERY_ID> - %s:%s Se agregó el hard link del bloque lógico %d al bloque físico %d",
                         nombre, tag, i, bloque_confirmado);
                log_info(logger, "##<QUERY_ID> - %s:%s Bloque Lógico %d se reasigna de %d a %d",
                         nombre, tag, i, bloque_fisico, bloque_confirmado);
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
                    log_info(logger, "##<QUERY_ID> - Bloque Físico Liberado - Número de Bloque: %d", bloque_fisico);
                }
            }
        } else {
            char valor_bloque[16];
            snprintf(valor_bloque, sizeof(valor_bloque), "block%04d", bloque_fisico);
            config_set_value(hash_index, hash, valor_bloque);
            log_info(logger, "Hash nuevo agregado al índice: %s=%s", hash, valor_bloque);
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
        log_info(logger, "##<QUERY_ID> - Commit de File:Tag %s:%s", nombre, tag);
    } else {
        log_error(logger, "No se pudo abrir metadata para escribir COMMITED");
    }

    for (int i = 0; i < cant_bloques; i++) free(bloques_editables[i]);
    free(bloques_editables);

    send(fd_cliente, &codigo_success, sizeof(int), 0);
    config_destroy(metadata);

finalizar:
    close(fd_cliente);
    free(data);
    return NULL;
}


int calcular_hash_archivo_md5(const char *path, char *output_hash) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;

    void *buffer = malloc(TAMANIO_BLOQUE);
    if (!buffer) {
        close(fd);
        return -1;
    }

    ssize_t bytes_read = read(fd, buffer, TAMANIO_BLOQUE);
    if (bytes_read <= 0) {
        free(buffer);
        close(fd);
        return -1;
    }

    char *hash = crypto_md5(buffer, (size_t)bytes_read);
    if (!hash) {
        free(buffer);
        close(fd);
        return -1;
    }

    strcpy(output_hash, hash);
    free(hash);
    free(buffer);
    close(fd);
    return 0;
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

    int len_nombre, len_tag;
    recv(fd_cliente, &len_nombre, sizeof(int), MSG_WAITALL);
    char nombre[len_nombre + 1];
    recv(fd_cliente, nombre, len_nombre, MSG_WAITALL);
    nombre[len_nombre] = '\0';

    recv(fd_cliente, &len_tag, sizeof(int), MSG_WAITALL);
    char tag[len_tag + 1];
    recv(fd_cliente, tag, len_tag, MSG_WAITALL);
    tag[len_tag] = '\0';

    log_info(logger, "DELETE solicitado para %s:%s", nombre, tag);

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

     for (int i = 0; bloques[i] != NULL; i++) {
        int bloque_fisico = atoi(bloques[i]);

        char path_block_fisico[512];
        snprintf(path_block_fisico, sizeof(path_block_fisico),
                 "%s/physical_blocks/block%04d.dat", punto_montaje, bloque_fisico);

        struct stat st;
        if (stat(path_block_fisico, &st) == -1) {
            log_error(logger, "Error leyendo estado del bloque físico %s", path_block_fisico);
            continue;
        }

        if (st.st_nlink == 1 && bloque_fisico != 0) {
            bitarray_clean_bit(bitmap, bloque_fisico);
            msync(bitmap_mmap_ptr, bitmap_bytes, MS_SYNC);
            log_info(logger, "##<QUERY_ID> - Bloque Físico Liberado - Número de Bloque: %d", bloque_fisico);
        }

        log_info(logger, "##<QUERY_ID> - %s:%s Se eliminó el hard link del bloque lógico %d al bloque físico %d",
                 nombre, tag, i, bloque_fisico);
    }

    eliminar_directorio_recursivo(path_tag);
    log_info(logger, "##<QUERY_ID> - Tag Eliminado %s:%s", nombre, tag);

    config_destroy(metadata);
    send(fd_cliente, &codigo_success, sizeof(int), 0);

finalizar:
    close(fd_cliente);
    free(data);
    return NULL;
    //send(data->socket_cliente, &codigo, sizeof(int), 0);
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
