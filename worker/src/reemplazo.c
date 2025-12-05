#include "reemplazo.h"
#include "worker.h"  // Para worker_logger
#include <stdlib.h>
#include <time.h>
#include <sys/socket.h>
#include <string.h>

int puntero_clock = 0;
t_list* paginas_en_memoria = NULL;

void inicializar_reemplazo(void) {
    paginas_en_memoria = list_create();
    puntero_clock = 0;
}

// IMPLEMENTACIÓN: destruir estructura de reemplazo
void destruir_reemplazo(void) {
    if (paginas_en_memoria) {
        // ⚠️ IMPORTANTE: NO liberar las entradas aquí
        // porque ya se liberan en destruir_tablas_paginas()
        // Esta lista solo contiene referencias
        list_destroy(paginas_en_memoria);
        paginas_en_memoria = NULL;
    }
    puntero_clock = 0;
}

entrada_pagina_t* seleccionar_victima_lru(void) {
    if (!paginas_en_memoria || list_is_empty(paginas_en_memoria)) {
        return NULL;
    }
    
    entrada_pagina_t* victima = list_get(paginas_en_memoria, 0);
    
    // ✅ Validar que la primera entrada no sea NULL
    if (!victima) {
        return NULL;
    }
    
    for (int i = 1; i < list_size(paginas_en_memoria); i++) {
        entrada_pagina_t* candidata = list_get(paginas_en_memoria, i);
        
        // ✅ Validar cada candidata
        if (!candidata) {
            continue;
        }
        
        if (candidata->ultimo_acceso < victima->ultimo_acceso) {
            victima = candidata;
        }
    }
    
    return victima;
}

entrada_pagina_t* seleccionar_victima_clock_m(void) {
    if (!paginas_en_memoria || list_is_empty(paginas_en_memoria)) {
        return NULL;
    }
    
    int tamanio = list_size(paginas_en_memoria);
    
    // Asegurar que puntero_clock esté en rango válido
    if (puntero_clock >= tamanio || puntero_clock < 0) {
        puntero_clock = 0;
    }
    
    int inicio = puntero_clock;
    
    // PRIMERA VUELTA: Buscar (U=0, M=0) SIN resetear U
    for (int i = 0; i < tamanio; i++) {
        // int idx = (inicio + i) % tamanio;
        entrada_pagina_t* pagina = list_get(paginas_en_memoria, puntero_clock);
        
        if (!pagina) continue;
        
        if (pagina->bit_uso == 0 && pagina->modificado == 0) {
            puntero_clock = (puntero_clock + i) % tamanio;
            return pagina;
        }
    }
    
    // SEGUNDA VUELTA: Buscar (U=0, M=1) SIN resetear U
    for (int i = 0; i < tamanio; i++) {
        // int idx = (inicio + i) % tamanio;
        entrada_pagina_t* pagina = list_get(paginas_en_memoria, puntero_clock);
        
        if (!pagina) continue;
        
        if (pagina->bit_uso == 0 && pagina->modificado == 1) {
            puntero_clock = (puntero_clock + i) % tamanio;
            return pagina;
        }
        // ❌ ELIMINAR: NO resetear U aquí
    }
    
    // TERCERA VUELTA: Buscar (U=0, M=0) y AHORA SÍ resetear U en el camino
    for (int i = 0; i < tamanio; i++) {
        // int idx = (inicio + i) % tamanio;
        entrada_pagina_t* pagina = list_get(paginas_en_memoria, puntero_clock);
        
        if (!pagina) continue;
        
        if (pagina->bit_uso == 0 && pagina->modificado == 0) {
            puntero_clock = (puntero_clock + i) % tamanio;
            return pagina;
        }
        
        // ✅ Resetear U=1 a U=0 AQUÍ (en la tercera vuelta)
        pagina->bit_uso = 0;
    }
    
    // CUARTA VUELTA: Buscar (U=0, M=1) - ahora todos tienen U=0
    for (int i = 0; i < tamanio; i++) {
        // int idx = (inicio + i) % tamanio;
        entrada_pagina_t* pagina = list_get(paginas_en_memoria, puntero_clock);
        
        if (!pagina) continue;
        
        if (pagina->bit_uso == 0 && pagina->modificado == 1) {
            puntero_clock = (puntero_clock + i) % tamanio;
            return pagina;
        }
    }
    
    // Caso extremo: devolver primera (no debería pasar)
    puntero_clock = (inicio + 1) % tamanio;
    return list_get(paginas_en_memoria, inicio);
}

entrada_pagina_t* seleccionar_victima(char* algoritmo) {
    if (strcmp(algoritmo, "LRU") == 0) {
        return seleccionar_victima_lru();
    } else if (strcmp(algoritmo, "CLOCK_M") == 0 || strcmp(algoritmo, "CLOCK-M") == 0) {
        return seleccionar_victima_clock_m();
    }
    return seleccionar_victima_lru(); // Default
}

int flush_pagina_a_storage(entrada_pagina_t* pagina, int conexion_storage) {
    // ✅ Validaciones defensivas
    if (!pagina) {
        return -1;
    }
    
    if (!pagina->modificado) {
        return 0; // No hace falta escribir
    }
    
    if (!pagina->nombre_archivo) {
        return -1;
    }
    
    // ✅ Validar que el marco sea válido
    extern t_memoria* memoria_worker;
    if (!memoria_worker || !memoria_worker->espacio_usuario) {
        return -1;
    }
    
    if (pagina->marco < 0 || pagina->marco >= memoria_worker->cantidad_marcos) {
        return -1;
    }
    log_debug(worker_logger, "[DEBUG] Enviando WRITE a Storage: file=%s, pagina=%d", 
              pagina->nombre_archivo, pagina->numero_pagina);
    // Enviar código WRITE al Storage
    int cod_op = WRITE;
    if (send(conexion_storage, &cod_op, sizeof(int), 0) <= 0) {
        log_error(worker_logger, "[DEBUG] Error en send cod_op WRITE (errno=%d: %s)", 
                  errno, strerror(errno));
        return -1;
    }
    
    // ✅ Enviar query_id primero
    int query_id = obtener_query_id();
    send(conexion_storage, &query_id, sizeof(int), 0);
    
    // Enviar nombre_archivo (File:Tag)
    int len_nombre = strlen(pagina->nombre_archivo) + 1;
    send(conexion_storage, &len_nombre, sizeof(int), 0);
    send(conexion_storage, pagina->nombre_archivo, len_nombre, 0);
    
    // Enviar número de página (= número de bloque lógico)
    send(conexion_storage, &(pagina->numero_pagina), sizeof(int), 0);
    
    // Enviar contenido del marco
    void* contenido = memoria_worker->espacio_usuario + 
                     (pagina->marco * memoria_worker->tamanio_pagina);
    
    send(conexion_storage, contenido, memoria_worker->tamanio_pagina, 0);
    
    // Esperar respuesta del Storage
        log_debug(worker_logger, "[DEBUG] Esperando respuesta de Storage...");
    int respuesta;
    if (recv(conexion_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(worker_logger, "[DEBUG] Error en recv respuesta (errno=%d: %s)", 
                  errno, strerror(errno));
        // ✅ Verificar si fue por desalojo
        if (!debe_continuar_ejecutando()) {
            return -2;  // Código especial para desalojo
        }
        return -1;
    }
    
    log_debug(worker_logger, "[DEBUG] Storage respondió: %d", respuesta);


    if (respuesta == 0) {
        pagina->modificado = 0; // Marcar como sincronizada
        return 0;
    }

        log_error(worker_logger, "[DEBUG] Storage rechazó WRITE con código %d", respuesta);
    
    return -1;
}