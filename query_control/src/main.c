#include <utils/hello.h> 
#include <utils/utils.h>

int main(int argc, char* argv[]) {
    t_log* logger; 
    t_config* config; 
    char* ip_master; 
    char* puerto_master; 
    int conexion; 
    t_paquete* paquete; 
    char* prioridad = argv[3]; 
    char* archivo_config = argv[1]; 
    char* archivo_query = argv[2]; 

    config = iniciar_config(); 
    config = config_create(archivo_config); 


    logger = iniciar_logger(); 
    ip_master = config_get_string_value(config, "IP_MASTER"); 
    puerto_master = config_get_string_value(config, "PUERTO_MASTER");
    logger = log_create("query_control.log", "log", 1, LOG_LEVEL_INFO); 
    
    conexion = crear_conexion(ip_master, puerto_master); 

    if(conexion != NULL) {
        log_info(logger, "conexion al master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master); 	
    } else {
        log_info(logger, "error de conexion al master."); 
    } 

    paquete = crear_paquete(); 

    agregar_a_paquete(paquete, &archivo_config, sizeof(&archivo_config)); 
    agregar_a_paquete(paquete, &archivo_query, sizeof(&archivo_query)); 

    int envio_paquete = send(conexion, &paquete, sizeof(paquete), 0);
    int envio_prioridad = send(conexion, &prioridad, sizeof(prioridad), 0); 

    if(envio_paquete == -1 || envio_prioridad == -1) {
		log_info(logger, "fallo el envio");
	} else {
		log_info(logger, "solicitud de ejecucion de query. %s, prioridad: %s", archivo_query, prioridad);
	}

    


    return 0;
}
