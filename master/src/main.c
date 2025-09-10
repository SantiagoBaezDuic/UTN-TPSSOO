#include <utils/hello.h>
#include <utils/utils.h> 


int main(int argc, char* argv[]) {
    t_log* logger; 
    t_config* config; 
    t_paquete* paquete; 
    t_list* lista; 
    // char* ip_master; 
    // char* puerto_master; 
    int conexion; 
    int master; 

    config = iniciar_config(); 
    config = config_create("master.config"); 
	char* log_level = config_get_string_value(config, "LOG_LEVEL"); 
    logger = iniciar_logger(); 
	logger = log_create("master.log", "log", 1, parse_level(log_level));
	
    

	master = iniciar_servidor(); 
	conexion = esperar_cliente(master);	
		int cod_op = recibir_operacion(conexion); //recibir_operacion(conexion);
		switch (cod_op) {
		case MENSAJE:
			recibir_mensaje(conexion);
			break;
		case PAQUETE:
			lista = recibir_paquete(conexion);
			log_info(logger, "Me llegaron los siguientes valores:\n");
			// t_paquete* archivo = list_get(lista, 1); 
			log_info(logger, "archivo a ejecutar: %s", lista); 
			break;
		case -1:
			log_error(logger, "el cliente se desconecto. Terminando servidor");
			return EXIT_FAILURE;
		default:
			log_warning(logger,"Operacion desconocida. No quieras meter la pata");
			break;
		}
	
    
	// int conexion_worker; 
	

    close(conexion); 
    
    return 0;
}

/*
void iterator(char* value) {
	log_info(logger,"%s", value);
}
*/ 