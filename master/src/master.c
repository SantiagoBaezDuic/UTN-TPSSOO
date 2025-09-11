#include <utils/hello.h>
#include <utils/utils.h> 
#include <pthread.h> 
#include <commons/collections/list.h> 


int main(int argc, char* argv[]) {
    t_log* logger = NULL; 
    t_config* config; 
    t_paquete* paquete; 
    t_list* lista; 
    exec = create_list();
	ready = create_list();
	exit = create_list();
    int conexion; 
    int master; 
	char* algoritmo; 

    config = config_create("master.config"); 
	char* log_level = config_get_string_value(config, "LOG_LEVEL"); 
	logger = log_create("master.log", "log", 1, parse_level(log_level));
	algoritmo = config_get_string_value(config, "ALGORITMO_PLANIFICACION");
	
    

	master = iniciar_servidor(); 
	// conexion = esperar_cliente(master);	

	
	// int cod_op = recibir_operacion(conexion); //recibir_operacion(conexion);

	while (1) {
     pthread_t thread;
     int *fd_conexion_ptr = malloc(sizeof(int));
     *fd_conexion_ptr = accept(master, NULL, NULL);
	 
	 pthread_create(&thread,
				 NULL,
				 (void*) atender_cliente,
				 fd_conexion_ptr);
	 pthread_detach(thread);
     
	}

	/*
	void* atender_cliente(void* arg) {
    int fd_cliente = *((int*)arg);
    char tipo[32];
    recv(fd_cliente, tipo, sizeof(tipo), 0);
    if (strcmp(tipo, "QUERY_CONTROL") == 0) {
        // lógica para query-control
    } else if (strcmp(tipo, "WORKER") == 0) {
        // lógica para worker
    }
    // ...
    close(fd_cliente);
    free(arg);
    return NULL;
}
	*/

	/*
	switch (cod_op) {
		case MENSAJE:
			recibir_mensaje(conexion);
			break;
		case PAQUETE:
			lista = recibir_paquete(conexion);
			t_paquete* archivo = list_get(lista, 1); 
			enviar_paquete(archivo, conexion); 
			break;
		case -1:
			log_error(logger, "el cliente se desconecto. Terminando servidor");
			return EXIT_FAILURE;
		default:
			log_warning(logger,"Operacion desconocida. No quieras meter la pata");
			break;
	}
	*/
    
	// int conexion_worker; 
	
	config_destroy(config);
    
    return 0;
}

/*
void iterator(char* value) {
	log_info(logger,"%s", value);
}
*/ 