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
    config = iniciar_config(); 
    config = config_create("master.config"); 

    master = iniciar_servidor(); 
    conexion = esperar_cliente(master);

	
    while (1) {
		int cod_op = recibir_operacion(conexion);
		switch (cod_op) {
		case MENSAJE:
			char* message = recibir_mensaje(conexion);
			log_info(logger, "Se recibio un MENSAJE del cliente"); //log para asegurarnos que se recibio un mensaje (log no obligatorio).
			log_info(logger, "El MENSAJE contenia:  %s", msg);     //para ver el contenido del mensaje recibido (log no obligatorio).
			free(msg);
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
    

    
    saludar("master");
    
    return 0;
}

void iterator(char* value) {
	log_info(logger,"%s", value);
}