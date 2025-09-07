#include <utils/hello.h>
#include <utils/utils.h> 


int main(int argc, char* argv[]) {
    t_log* logger; 
    t_config* config; 
    t_paquete* paquete; 
    char* ip_master; 
    char* puerto_master; 
    int conexion; 
    int master; 

    logger = iniciar_logger(); 
    config = iniciar_config(); 
    config = config_create("master.config"); 

    master = iniciar_servidor(); 
    conexion = esperar_cliente(master);
    while (1) {
		int cod_op = recibir_operacion(cliente_fd);
		switch (cod_op) {
		case MENSAJE:
			recibir_mensaje(cliente_fd);
			break;
		case PAQUETE:
			lista = recibir_paquete(cliente_fd);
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


    
    saludar("master");
    
    return 0;
}
