#include "memoria.h"
#include "worker.h"

t_memoria* inicializar_memoria(int tamanio_memoria, int tamanio_pagina)
{
    t_memoria* mem = malloc(sizeof(t_memoria));  
    // malloc #1 reserva el struct que guarda toda la info de la memoria (metadatos)

    mem->tamanio_memoria = tamanio_memoria;
    mem->tamanio_pagina = tamanio_pagina;
    mem->cantidad_marcos = tamanio_memoria / tamanio_pagina;

    log_info(worker_logger, "Inicializando memoria: %d bytes, %d bytes/página, %d marcos",
             tamanio_memoria, tamanio_pagina, mem->cantidad_marcos);

    mem->espacio_usuario = malloc(tamanio_memoria);  
    // malloc #2 reserva el espacio total de memoria simulada
    memset(mem->espacio_usuario, 0, tamanio_memoria);  

    int bytes_bitmap = mem->cantidad_marcos / 8 + (mem->cantidad_marcos % 8 != 0);
    void* mem_bitmap = malloc(bytes_bitmap);  
    // malloc #3 reserva los bytes donde se guardará el bitmap (1 bit por marco)

    memset(mem_bitmap, 0, bytes_bitmap);  // todos los marcos libres

    mem->bitmap = bitarray_create_with_mode(mem_bitmap, bytes_bitmap, LSB_FIRST);

    return mem;
}

int obtener_marco_libre(t_memoria* mem)
{
    for (int i = 0; i < mem->cantidad_marcos; i++)
    {
        if (!bitarray_test_bit(mem->bitmap, i))
        {
            bitarray_set_bit(mem->bitmap, i);
            return i;
        }
    }
    return -1;
}

void liberar_marco(t_memoria* mem, int marco)
{
    if (marco >= 0 && marco < mem->cantidad_marcos)
        bitarray_clean_bit(mem->bitmap, marco);
}

void destruir_memoria(t_memoria* mem)
{
    if (!mem) return;
    if (mem->bitmap) {
        if (mem->bitmap->bitarray) {
            free(mem->bitmap->bitarray);
        }
        bitarray_destroy(mem->bitmap);
    }
    if (mem->espacio_usuario) {
        free(mem->espacio_usuario);
    }
    free(mem);
}
