#include <utils/hello.h> 
#include <utils/utils.h>

int main(int argc, char* argv[]) {
    int handshake = 0;
    t_log* logger; 
    t_config* config; 
    char* ip_master; 
    char* puerto_master; 
    int conexion; 
    char* prioridad = argv[3]; 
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
    logger = log_create("query_control.log", "log", 0, parse_level(log_level)); 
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

    log_info(logger, "conexion al master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master);
    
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

    log_info(logger, "solicitud de ejecucion de query. %s, prioridad: %s", archivo_query, prioridad);

    // Esperar respuesta del master
    
    // 1. Recibir código de operación (PAQUETE o MENSAJE)
    int cod_op = recibir_operacion(conexion);
    
    if (cod_op == -1) {
        log_error(logger, "se ha desconectado el master");
        close(conexion);
        config_destroy(config);
        log_destroy(logger);
        return 1;
    }
    
    log_info(logger, "Codigo de operacion recibido: %d", cod_op);
    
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
        log_info(logger, "Tarea %d finalizada con exito. Query: %s", resultado->Id, resultado->file_path);
    } else if (cod_op == MENSAJE) {
        log_error(logger, "Tarea %d finalizada con error en PC: %d. Query: %s", 
                  resultado->Id, resultado->PC, resultado->file_path);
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