#include <utils/utils.h>
#include <pthread.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <commons/bitarray.h>

// Definición de variables globales

t_config *storage_config = NULL;

t_log *storage_logger = NULL;

char *puerto_escucha;
char *fresh_start;
char *punto_montaje;
int retardo_operacion;
int retardo_acceso_bloque;
char *log_level;

int TAMANIO_BLOQUE;

int storage_server;

typedef struct {
    int fs_size;
    int block_size;
} Superblock;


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
};

void generar_directorios_archivos()
{
	crear_superblock(4096,128);
	crear_bitmap();
	crear_blockhash();
	crear_directorio_physical_blocks();
	crear_directorio_files();
};

//Creo el archivo superblock y le inserto data
void crear_superblock(int fs_size, int block_size){ 
	char path_archivo[256];
	sprintf(path_archivo, "%s/%s", punto_montaje, "superblock.config");
	int superblock_file = open(path_archivo, O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
	if(superblock_file == -1){
		log_error(storage_logger, "Error al crear el archivo superblock.config");
		return;
	};

	char buffer[128];
	int len = snprintf(buffer, sizeof(buffer), "FS_SIZE=%d\nBLOCK_SIZE=%d\n", fs_size, block_size);
	if(write(superblock_file, buffer, len) == -1){
		log_error(storage_logger, "Error al escribir en superblock.config");
        close(superblock_file);
        return;
	}
	close(superblock_file);
    log_info(storage_logger, "Archivo superblock.config creado correctamente en %s", path_archivo);
};

int leer_superblock(Superblock *superblock) {
    char path_superblock[256];
    snprintf(path_superblock, sizeof(path_superblock), "%s/%s", punto_montaje, "superblock.config");

    FILE *superblock_file = fopen(path_superblock, "r");
    if (!superblock_file) {
        log_error(storage_logger, "Error al abrir superblock.config");
        return -1;
    }

    superblock->fs_size = 0;
    superblock->block_size = 0;
    char line[128];
    while (fgets(line, sizeof(line), superblock_file)) {
        if (strncmp(line, "FS_SIZE=", 8) == 0) {
            superblock->fs_size = atoi(line + 8);
        } else if (strncmp(line, "BLOCK_SIZE=", 11) == 0) {
            superblock->block_size = atoi(line + 11);
        }
    }
    fclose(superblock_file);

    if (superblock->fs_size <= 0 || superblock->block_size <= 0) {
        log_error(storage_logger, "Valores inválidos en superblock.config (FS_SIZE=%d, BLOCK_SIZE=%d)",
                  superblock->fs_size, superblock->block_size);
        return -1;
    }

    return 0;
}

t_bitarray crear_bitmap(){
	char path_archivo[256];
	sprintf(path_archivo, "%s/%s", punto_montaje, "bitmap.bin");
	int bitmap_file = open(path_archivo, O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
	if(bitmap_file == -1){
		log_error(storage_logger, "Error al crear el archivo bitmap.bin");
	};
};
/*
// crea o sobreescribe bitmap.bin inicializándolo en 0 (todos libres)
t_bitarray* crear_bitmap(const char *path, size_t cantidad_bloques) {
    size_t bytes = (cantidad_bloques + 7) / 8;
    int fd = open(path, O_CREAT | O_RDWR | O_TRUNC, S_IRUSR | S_IWUSR);
    if (fd == -1) {
        log_error(storage_logger, "Error al crear %s: %s", path);
        return NULL;
    }

	//Ajusto el tamaño fisico del archivo a la cantidad de bytes
    if (ftruncate(fd, bytes) == -1) {
        log_error(storage_logger, "ftruncate fallo en %s: %s", path);
        close(fd);
        return NULL;
    }

    void *buffer = calloc(1, bytes);
    if (!buffer) {
        log_error(storage_logger, "No hay memoria para bitmap");
        close(fd);
        return NULL;
    }

    if (pwrite(fd, buffer, bytes, 0) != (ssize_t)bytes) {
        log_error(storage_logger, "Error escribiendo bitmap a %s: %s", path);
        free(buffer);
        close(fd);
        return NULL;
    }
    fsync(fd);

    // crear t_bitarray usando LSB_FIRST (u otro que uses consistentemente)
    t_bitarray *bitarray = bitarray_create_with_mode(buffer, bytes, LSB_FIRST);

    // NOTA: bitarray->bitarray apunta a buffer; bitarray_destroy(bitmap) NO debe liberar buffer si querés
    // mantener buffer vivo. Para simplificar: guardá el buffer en una estructura que administre su vida.
    // Acá devolvemos el bitarray *con* buffer asociado. Recordá free(buffer) cuando destruyas bitarray.

    close(fd);
    log_info(storage_logger, "Bitmap creado en %s con %zu bloques (%zu bytes)", path, cantidad_bloques, bytes);
    return bitarray;
}
*/

void crear_block_hash_index(){
	char path_archivo[256];
	sprintf(path_archivo, "%s/%s", punto_montaje, "block_hash_index.config");
	int bitmap_file = open(path_archivo, O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
	if(bitmap_file == -1){
		log_error(storage_logger, "Error al crear el archivo block_hash_index.config");
	};
};

//TODO Crear la funcion para agregar el hach con crypto_md5()
void agregar_bloque_hash_index(char *contenido, size_t tamano_contenido, char *nombre_bloque){
	char path_archivo[256];
    sprintf(path_archivo, "%s/%s", punto_montaje, "block_hash_index.config");
	char *hash = crypto_md5(contenido, tamano_contenido);
	if(hash == NULL){
		log_error(storage_logger, "Error al calcular el hash MD5", nombre_bloque);
	}
	int fd = open(path_archivo, O_WRONLY | O_APPEND | O_CREAT, S_IRUSR | S_IWUSR);
    if (fd == -1) {
        log_error(storage_logger, "Error al abrir el archivo block_hash_index.config");
        free(hash);
        return;
    }
	char linea[256];
    snprintf(linea, sizeof(linea), "%s=%s\n", hash, nombre_bloque);
	if (write(fd, linea, strlen(linea)) == -1) {
        log_error(storage_logger, "Error al escribir en el archivo block_hash_index.config");
    }
	close(fd);
    free(hash);
};

void crear_directorio_physical_blocks(){
	char path_directorio[256];
	sprintf(path_directorio, "%s/%s", punto_montaje, "physical_blocks");
	if(mkdir(path_directorio, S_IRWXU) == -1){
		log_error(storage_logger, "Error al crear el directorio physical_blocks");
	}else{
		printf("Directorio creado");
	}
};

void crear_physucal_block(){

	Superblock superblock;
	if(leer_superblock(&superblock) != 0){
		return;
	}

	int cantidad_bloques = superblock.fs_size / superblock.block_size;
	if (superblock.fs_size % superblock.block_size != 0) {
        log_warning(storage_logger, "FS_SIZE no es múltiplo de BLOCK_SIZE, se ignorarán bytes sobrantes");
    }
	char path_directorio[256];
    snprintf(path_directorio, sizeof(path_directorio), "%s/%s", punto_montaje, "physical_blocks");
    if (mkdir(path_directorio, S_IRWXU) == -1) {
        log_error(storage_logger, "Error al crear el directorio physical_blocks");
        return;
    }
	char *buffer = calloc(1, superblock.block_size); // Buffer de ceros para llenar los archivos
    if (!buffer) {
        log_error(storage_logger, "Error al asignar memoria para el buffer");
        return;
    }
	for (int i = 0; i < cantidad_bloques; i++) {
        char nombre_bloque[256];
        snprintf(nombre_bloque, sizeof(nombre_bloque), "%s/block%04d.dat", path_directorio, i);

        int fd = open(nombre_bloque, O_CREAT | O_WRONLY | O_TRUNC, S_IRUSR | S_IWUSR);
        if (fd == -1) {
            log_error(storage_logger, "Error al crear el archivo %s", nombre_bloque);
            continue;
        }

        if (write(fd, buffer, superblock.block_size) != superblock.block_size) {
            log_error(storage_logger, "Error al escribir en el archivo %s", nombre_bloque);
        }

        close(fd);
        log_info(storage_logger, "Creado bloque %s", nombre_bloque);
    }
	free(buffer);
    log_info(storage_logger, "Creación de %d bloques físicos completada", cantidad_bloques);
};

void crear_directorio_files(){
	char path_directorio[256];
	sprintf(path_directorio, "%s/%s", punto_montaje, "files");
	if(mkdir(path_directorio, S_IRWXU) == -1){
		log_error(storage_logger, "Error al crear el directorio physical_blocks");
	}else{
		printf("Directorio creado");
	}
};

int main(int argc, char *argv[])
{
    iniciar_config_storage();
    iniciar_logger_storage();
    leer_config();
	generar_directorios_archivos();
    // logear_config();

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
