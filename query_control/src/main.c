#include "utils.h"
#include <commons/log.h>
#include <commons/config.h> 

int main(int argc, char* argv[], unsigned int prioridad) {
    t_log* logger; 
    t_config* config; 

    config = iniciar_config(); 
    config = config_create("query_control.config"); 


    logger = iniciar_logger(); 
    logger = log_create("query_control.log", "log", 1, LOG_LEVEL_INFO); 
	log_info(logger, "log armado"); 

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