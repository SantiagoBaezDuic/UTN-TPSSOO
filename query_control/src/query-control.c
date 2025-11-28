#include <utils/hello.h> 
#include <utils/utils.h>

int main(int argc, char* argv[]) {
    int handshake = 0;
    t_log* logger; 
    t_config* config; 
    char* ip_master; 
    char* puerto_master; 
    int conexion; 
    char* prioridad = argv[3] < 0 ? 0 : argv[3];
    char* archivo_config = argv[1]; 
    char* archivo_query = argv[2];

    // Inicializar configuración
    config = iniciar_config(); 
    config = config_create(archivo_config); 

    if(config == NULL) {
        fprintf(stderr, "Error: no se puede abrir el archivo de configuracion\n");
        return 1;
    }

    // Inicializar logger
    logger = iniciar_logger(); 
    char* log_level = strdup(config_get_string_value(config, "LOG_LEVEL"));
    logger = log_create("query_control.log", "QUERY_LOG", 0, parse_level(log_level)); 
    free(log_level);

    // Leer configuración
    ip_master = config_get_string_value(config, "IP_MASTER"); 
    puerto_master = config_get_string_value(config, "PUERTO_MASTER");

    if(ip_master == NULL) {
        log_error(logger, "no se pudo leer la ip del master");
        config_destroy(config);
        log_destroy(logger);
        return 1;
    }
    
    if(puerto_master == NULL) {
        log_error(logger, "no se pudo leer el puerto del master");
        config_destroy(config);
        log_destroy(logger);
        return 1;
    }
    
    // Conectar al master
    conexion = crear_conexion(ip_master, puerto_master); 

    if(conexion == -1) {
        log_error(logger, "error de conexion al master");
        config_destroy(config);
        log_destroy(logger);
        return 1;
    } 

    log_info(logger, "## Conexión al Master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master);
    
    // Enviar handshake
    int bytes = send(conexion, &handshake, sizeof(int), 0);

    if(bytes <= 0) {
        log_error(logger, "error al enviar el handshake al master");
        close(conexion);
        config_destroy(config);
        log_destroy(logger);
        return 1;
    }

    // Enviar solicitud de ejecución de query
    if (enviar_query_request(conexion, atoi(prioridad), archivo_query) != 0)
    {
        log_error(logger, "Error al enviar solicitud al master");
        close(conexion);
        config_destroy(config);
        log_destroy(logger);
        return 1;
    }

    log_info(logger, "## Solicitud de ejecución de Query: %s, prioridad: %s", archivo_query, prioridad);

    // Esperar respuesta del master
    int cod_op;
    
    // ✅ Loop para manejar notificaciones de lectura antes del resultado final
    while (1)
    {
        // 1. Recibir código de operación
        cod_op = recibir_operacion(conexion);
        
        if (cod_op == -1) {
            log_error(logger, "## Query Finalizada - DESCONEXION");
            close(conexion);
            config_destroy(config);
            log_destroy(logger);
            return 1;
        }
        
        log_debug(logger, "Codigo de operacion recibido: %d", cod_op);
        
        // ✅ Manejar notificación de lectura
        if (cod_op == NOTIF_READ) {
            int query_id;
            recv(conexion, &query_id, sizeof(int), MSG_WAITALL);
            
            // Recibir file_tag
            int len_file_tag;
            recv(conexion, &len_file_tag, sizeof(int), MSG_WAITALL);
            char *file_tag = malloc(len_file_tag + 1);
            recv(conexion, file_tag, len_file_tag, MSG_WAITALL);
            file_tag[len_file_tag] = '\0';
            
            // Recibir contenido
            int tamanio_contenido;
            recv(conexion, &tamanio_contenido, sizeof(int), MSG_WAITALL);
            char *contenido = malloc(tamanio_contenido + 1);
            recv(conexion, contenido, tamanio_contenido, MSG_WAITALL);
            contenido[tamanio_contenido] = '\0';
            
            // ✅ Log obligatorio: Lectura de File
            log_info(logger, "## Lectura realizada: File %s, contenido: %s", file_tag, contenido);
            
            free(file_tag);
            free(contenido);
            continue;  // Seguir esperando más mensajes
        }
        
        // Si es PAQUETE o MENSAJE, salir del loop
        break;
    }
    
    // 2. Recibir código TAREA
    int cod_tarea = recibir_operacion(conexion);
    
    if (cod_tarea != TAREA) {
        log_error(logger, "Código inesperado, esperaba TAREA (5) pero recibió: %d", cod_tarea);
        close(conexion);
        config_destroy(config);
        log_destroy(logger);
        return 1;
    }
    
    // 3. Recibir la tarea SIN leer el código nuevamente
    t_tarea* resultado = recibir_tarea_sin_codigo(conexion);
    
    if (!resultado) {
        log_error(logger, "Error al recibir resultado de la tarea");
        close(conexion);
        config_destroy(config);
        log_destroy(logger);
        return 1;
    }
    
    // 4. Procesar según el código de operación
    if (cod_op == PAQUETE) {
        log_info(logger, "## Query Finalizada - EXITO");
    } else if (cod_op == MENSAJE) {
        log_info(logger, "## Query Finalizada - ERROR");
    } else {
        log_warning(logger, "Codigo de operacion inesperado: %d", cod_op);
    }
    
    // Liberar recursos
    liberar_tarea(resultado);
    close(conexion);
    config_destroy(config);
    log_destroy(logger);

    return 0;
}