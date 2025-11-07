#include "paginacion.h"
#include "memoria.h"
#include "worker.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

t_dictionary *tablas_paginas = NULL;

void inicializar_tablas_paginas(void) {
    tablas_paginas = dictionary_create();
}

void crear_tabla_para_archivo(char* nombre_archivo) {
    t_list* tabla = list_create();
    dictionary_put(tablas_paginas, strdup(nombre_archivo), tabla);
}

t_list* obtener_tabla(char* nombre_archivo) {
    return dictionary_get(tablas_paginas, nombre_archivo);
}

entrada_pagina_t* crear_entrada_pagina(int numero_pagina, int marco, char* nombre_archivo) {
    entrada_pagina_t* entrada = malloc(sizeof(entrada_pagina_t));
    entrada->numero_pagina = numero_pagina;
    entrada->marco = marco;
    entrada->presente = 1;
    entrada->modificado = 0;
    entrada->ultimo_acceso = time(NULL);
    entrada->bit_uso = 1;
    entrada->nombre_archivo = strdup(nombre_archivo);
    return entrada;
}

void marcar_acceso_pagina(entrada_pagina_t* pagina) {
    if (pagina) {
        pagina->ultimo_acceso = time(NULL);
        pagina->bit_uso = 1;
    }
}

void marcar_modificacion_pagina(entrada_pagina_t* pagina) {
    if (pagina) {
        pagina->modificado = 1;
        marcar_acceso_pagina(pagina);
    }
}

entrada_pagina_t* buscar_pagina_en_memoria(char* nombre_archivo, int numero_pagina) {
    t_list* tabla = obtener_tabla(nombre_archivo);
    
    if (!tabla) {
        return NULL;
    }
    
    for (int i = 0; i < list_size(tabla); i++) {
        entrada_pagina_t* pagina = list_get(tabla, i);
        
        if (pagina->numero_pagina == numero_pagina && pagina->presente) {
            return pagina;
        }
    }
    
    return NULL;
}

void eliminar_tabla_archivo(char* nombre_archivo) {
    if (!tablas_paginas) {
        return;
    }
    
    // ✅ Primero obtener la tabla para liberar su contenido
    t_list* tabla = dictionary_get(tablas_paginas, nombre_archivo);
    
    if (tabla) {
        // Liberar todas las entradas de página y los marcos asociados
        for (int i = 0; i < list_size(tabla); i++) {
            entrada_pagina_t* entrada = list_get(tabla, i);
            if (entrada) {
                // Liberar el marco de memoria si la página está presente
                if (entrada->presente && memoria_worker) {
                    liberar_marco(memoria_worker, entrada->marco);
                }
                free(entrada->nombre_archivo);
                free(entrada);
            }
        }
        list_destroy(tabla);
        
        // ✅ Luego remover del diccionario (esto no devuelve la clave)
        dictionary_remove(tablas_paginas, nombre_archivo);
    }
}

void destruir_tablas_paginas(void) {
    if (!tablas_paginas) {
        return;
    }
    
    // Función auxiliar para destruir cada tabla
    void destruir_tabla(char* key, void* tabla_ptr) {
        t_list* tabla = (t_list*)tabla_ptr;
        
        // Liberar cada entrada de página
        for (int i = 0; i < list_size(tabla); i++) {
            entrada_pagina_t* entrada = list_get(tabla, i);
            if (entrada) {
                free(entrada->nombre_archivo);
                free(entrada);
            }
        }

        list_destroy(tabla);
        free(key);
    }
    
    dictionary_iterator(tablas_paginas, destruir_tabla);
    dictionary_destroy(tablas_paginas);
    tablas_paginas = NULL;
}