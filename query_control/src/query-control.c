#include <utils/hello.h> 
#include <utils/utils.h>



int main(int argc, char* argv[]) {
    int handshake = 0;
    t_log* logger; 
    t_config* config; 
    char* ip_master; 
    char* puerto_master; 
    int conexion; 
    t_paquete* paquete_archivo; 
    t_paquete* paquete_prioridad; 
    char* prioridad = argv[3]; 
    char* archivo_config = argv[1]; 
    char* archivo_query = argv[2]; 
    t_tarea* tarea = malloc(sizeof(t_tarea)); 

    config = iniciar_config(); 
    config = config_create(archivo_config); 

    


    logger = iniciar_logger(); 
    char* log_level = strdup(config_get_string_value(config, "LOG_LEVEL"));
    logger = log_create("query_control.log", "log", 0, parse_level(log_level)); 

    ip_master = config_get_string_value(config, "IP_MASTER"); 
    puerto_master = config_get_string_value(config, "PUERTO_MASTER");

    if(config == NULL) {
        log_error(logger, "no se puede abrir el archivo de configuracion");
    } else if(ip_master == NULL) {
        log_error(logger, "no se pudo leer la ip del master"); 
    } else if(puerto_master == NULL) {
        log_error(logger, "no se pudo leer el puerto del master"); 
    }
    
    conexion = crear_conexion(ip_master, puerto_master); 

    if(conexion == -1) {
        log_info(logger, "error de conexion al master.");  	
    } 

    log_info(logger, "conexion al master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master);
    
    int bytes = send(conexion, &handshake, sizeof(int), 0);

    if(bytes == 0) {
        log_error(logger, "error al enviar el handshake al master"); 
    }

    paquete_archivo = crear_paquete(); 
    paquete_prioridad = crear_paquete(); 

    tarea->file_path = archivo_query; 
    tarea->prioridad = atoi(prioridad);
    tarea->fd_socket = conexion;

    enviar_tarea(conexion, tarea);
    free(tarea);
    /*
    agregar_a_paquete(paquete_archivo, archivo_query, sizeof(archivo_query)); 
    agregar_a_paquete(paquete_prioridad, prioridad, sizeof(prioridad)); 
    enviar_paquete(paquete_archivo, conexion); 
    enviar_paquete(paquete_prioridad, conexion); 
	*/
    // se mando a ejecutar el archivo a master 

	log_info(logger, "solicitud de ejecucion de query. %s, prioridad: %s", archivo_query, prioridad);
	

    // Queda a la espera de los mensajes del master 
    char* mensaje; 
    int resultado = recv(conexion, mensaje, sizeof(int), 0);
    /*
    while(1) {
        int cod_op = recibir_operacion(conexion); 
        switch(cod_op)
        {
            case MENSAJE: 
                recibir_mensaje(conexion); 
                break; 
            case PAQUETE: 
                recibir_paquete(conexion); 
            case -1: 
                log_info(logger,"Query finalizada - No se recibe mas informacion de master"); 
                terminar_programa(conexion, logger, config); 
                break; 
        }
    }
    */

   switch(resultado) {
        case -1: 
            log_error(logger, "se ha desconectado el master"); 
            log_destroy(logger); 
            break; 
        case 0: 
            log_info(logger, "la tarea se ha finalizado con exito");
            log_destroy(logger); 
            break;  
        default: 
            log_info(logger, mensaje); 
            log_destroy(logger); 
            break; 
   }

    config_destroy(config);

    return 0;
}
