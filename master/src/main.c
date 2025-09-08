#include <utils/hello.h>
#include <utils/utils.h> 


int main(int argc, char* argv[]) {
    t_log* logger; 
    t_config* config; 
    // t_paquete* paquete; 
    t_list* lista; 
    // char* ip_master; 
    // char* puerto_master; 
    int conexion; 
    int master; 

    logger = iniciar_logger(); 
	logger = log_create("master.log", "MASTER_LOG", 1, LOG_LEVEL_DEBUG);
    config = iniciar_config(); 
    config = config_create("master.config"); 
	master = iniciar_servidor(); 
    conexion = esperar_cliente(master);
	recibir_paquete(conexion); 
    

	
    while (1) {
		int cod_op = recv(conexion, cod_op, sizeof(int), MSG_WAITALL); //recibir_operacion(conexion);
		switch (cod_op) {
		/* case 0: 
			log_info(logger, "se conecto un query\n");
			break;
		case 1: 
			log_info(logger, "se conecto un worker\n");
			break;
		*/
		case MENSAJE:
			recibir_mensaje(conexion);
			break;
		case PAQUETE:
			lista = recibir_paquete(conexion);
			log_info(logger, "Me llegaron los siguientes valores:\n");
			list_iterate(lista, (void*) iterator);
			break;
		case -1:
			log_error(logger, "el cliente se desconecto. Terminando servidor");
			return EXIT_FAILURE;
		default:
			log_warning(logger,"Operacion desconocida. No quieras meter la pata");
			break;
		}
	} 
    
	// int conexion_worker; 
	

    close(conexion); 
    saludar("master");
    
    return 0;
}

void iterator(char* value) {
	log_info(logger,"%s", value);
}