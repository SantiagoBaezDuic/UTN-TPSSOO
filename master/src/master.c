#include <utils/hello.h>
#include <utils/utils.h>
#include <pthread.h>
#include <commons/collections/list.h>
#include <commons/collections/queue.h>

int main(int argc, char *argv[])
{
    t_log *logger = NULL;
    t_config *config;
    t_list* querys = NULL; 
    t_list* workers = NULL; 
    t_list* ready = list_create(); 
    int conexion;
    int master;
    char *algoritmo;
    int queryId = 0;
    int workerId = 0;

    config = config_create("master.config");
    char *log_level = config_get_string_value(config, "LOG_LEVEL");
    logger = log_create("master.log", "log", 1, parse_level(log_level));
    algoritmo = config_get_string_value(config, "ALGORITMO_PLANIFICACION");
    querys = list_create();
    workers = list_create();
    int tiempo_aging = config_get_int_value(config, "TIEMPO_AGING");

    master = iniciar_servidor(NULL);
    pthread_t thread;
    pthread_t thread_planificador;
    
    // ✅ Data del planificador (solo una vez)
    t_attend_client_data *planificador_data = malloc(sizeof(t_attend_client_data));
    planificador_data->logger = logger;
    planificador_data->lista_tareas = ready;
    planificador_data->algoritmo = algoritmo;
    planificador_data->lista_query = querys;
    planificador_data->lista_worker = workers;
    planificador_data->tiempo = tiempo_aging;

    pthread_create(&thread_planificador,
                   NULL,
                   (void *)planificador,
                   planificador_data);
    
    while (1)
    {
        // ✅ CREAR UN NUEVO thread_data PARA CADA CONEXIÓN
        t_attend_client_data *thread_data = malloc(sizeof(t_attend_client_data));
        
        if (!thread_data)
        {
            log_error(logger, "Error al asignar memoria para thread_data");
            continue;
        }
        
        thread_data->socket_cliente = accept(master, NULL, NULL);

        if (thread_data->socket_cliente == -1)
        {
            log_error(logger, "Error al aceptar conexión");
            free(thread_data);
            continue;
        }
        
        thread_data->logger = logger;
        thread_data->lista_tareas = ready;
        thread_data->lista_query = querys; 
        thread_data->lista_worker = workers; 
        thread_data->Id = queryId;
        thread_data->tiempo = tiempo_aging;
        thread_data->algoritmo = algoritmo; 
        
        int cod_op;
        int bytes_recibidos = recv(thread_data->socket_cliente, &cod_op, sizeof(int), 0);

        if (bytes_recibidos <= 0)
        {
            log_error(logger, "Error al recibir código de operación");
            close(thread_data->socket_cliente);
            free(thread_data);
            continue;
        }

        log_info(logger, "Llego una nueva conexion. Cod Op: %d", cod_op);
        
        switch (cod_op)
        {
        case 0:  // Query Control
            thread_data->workerId = 0;  // No aplica para queries
            queryId++;
            
            pthread_create(&thread,
                           NULL,
                           (void *)atender_query,
                           thread_data);
            pthread_detach(thread);
            break;
            
        case 1:  // Worker
            thread_data->workerId = workerId;
            thread_data->Id = 0;  // No aplica para workers
            workerId++;
            
            // Agregar worker a la lista
            pthread_mutex_lock(&mutex_workers);
            list_add(workers, (void *)(intptr_t)thread_data->socket_cliente);
            pthread_mutex_unlock(&mutex_workers);
            
            log_info(logger, "Se conecta el worker %d - cantidad total de workers %d", 
                     thread_data->workerId, list_size(workers));
            
            // Señalizar que hay un worker disponible
            pthread_cond_signal(&cond_tareas);
            
            // ✅ Liberar thread_data porque no se usa en ningún hilo
            free(thread_data);
            break;
            
        default:
            log_warning(logger, "Código de operación desconocido: %d", cod_op);
            close(thread_data->socket_cliente);
            free(thread_data);
            break;
        }
    }
    
    // ❌ Este código nunca se alcanza (while infinito)
    // pero lo dejo por si en el futuro agregas una condición de salida
    free(planificador_data);
    log_destroy(logger);
    config_destroy(config);

    return 0;
}