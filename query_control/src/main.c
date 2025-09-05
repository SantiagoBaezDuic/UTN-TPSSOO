#include "utils/utils.h"
#include <commons/log.h>
#include <commons/config.h> 

int main(int argc, char* argv[]) {
    t_log* logger; 
    t_config* config; 
    char* ip_master; 
    char* puerto_master; 
    int conexion; 

    config = iniciar_config(); 
    config = config_create(argv[0]); 


    logger = iniciar_logger(); 
    ip_master = config_get_string_value(config, "IP_MASTER"); 
    puerto_master = config_get_string_value(config, "PUERTO_MASTER");
    // logger = log_create("query_control.log", "log", 1, LOG_LEVEL_INFO); 
	// log_info(logger, "log armado"); 

    conexion = crear_conexion(ip_master, puerto_master); 

    int envio_path = send(conexion, &argv[1], sizeof(argv[1]), 0);
    int envio_prioridad = send(conexion, &argv[2], sizeof(argv[2]), 0); 

    if(envio_path == -1 || envio_prioridad == -1) {
		log_info(logger, "fallo el envio");
	} else {
		log_info(logger, "## Solicitud de ejecución de Query: %s, prioridad: %s", argv[1], argv[2]); 
	}

    return 0;
}

t_log* iniciar_logger(void)
{
	t_log* nuevo_logger;

	return nuevo_logger;
} 

t_config* iniciar_config(void)
{
	t_config* nuevo_config;

	return nuevo_config;
}