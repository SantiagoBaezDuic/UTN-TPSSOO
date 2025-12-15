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
    // ✅ Verificar si ya existe una tabla para este archivo
    if (dictionary_has_key(tablas_paginas, nombre_archivo)) {
        // Limpiar la tabla existente antes de crear una nueva
        eliminar_tabla_archivo(nombre_archivo);
    }
    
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
        // NO marcar acceso (U=1) en escritura, solo en lectura
        pagina->ultimo_acceso = time(NULL);  // Para LRU
    }
}

entrada_pagina_t* buscar_pagina_en_memoria(char* nombre_archivo, int numero_pagina) {
    t_list* tabla = obtener_tabla(nombre_archivo);
    
    if (!tabla) {
        return NULL;
    }
    
    for (int i = 0; i < list_size(tabla); i++) {
        entrada_pagina_t* pagina = list_get(tabla, i);
        
        // ✅ Validar que la página no sea NULL
        if (pagina && pagina->numero_pagina == numero_pagina && pagina->presente) {
            return pagina;
        }
    }
    
    return NULL;
}

// Buscar página en tabla (sin importar si está presente o no)
entrada_pagina_t* buscar_pagina_en_tabla(char* nombre_archivo, int numero_pagina) {
    t_list* tabla = obtener_tabla(nombre_archivo);
    
    if (!tabla) {
        return NULL;
    }
    
    for (int i = 0; i < list_size(tabla); i++) {
        entrada_pagina_t* pagina = list_get(tabla, i);
        
        // Buscar por número de página sin verificar presente
        if (pagina && pagina->numero_pagina == numero_pagina) {
            return pagina;
        }
    }
    
    return NULL;
}

void eliminar_tabla_archivo(char* nombre_archivo) {
    if (!tablas_paginas) {
        return;
    }
    
    // ⚠️ PRIMERO remover del diccionario, LUEGO destruir
    // Esto evita que el diccionario tenga punteros a memoria liberada
    t_list* tabla = dictionary_remove(tablas_paginas, nombre_archivo);

    if (tabla) {
        for (int i = 0; i < list_size(tabla); i++) {
            entrada_pagina_t* entrada = list_get(tabla, i);
            if (entrada) {
                if (entrada->presente && memoria_worker) {
                    liberar_marco(memoria_worker, entrada->marco);
                }

                // ✅ Remover de paginas_en_memoria si está presente allí
                if (paginas_en_memoria) {
                    list_remove_element(paginas_en_memoria, entrada);
                }

                if (entrada->nombre_archivo) {
                    free(entrada->nombre_archivo);
                }
                free(entrada);
            }
        }
        list_destroy(tabla);
    }
    
    // Nota: dictionary_remove ya no devuelve la key en la versión actual de so-commons
    // Si lo hiciera, habría que liberarla aquí
}


// Función auxiliar para destruir una entrada de página
static void destruir_entrada_pagina(entrada_pagina_t* entrada) {
    if (entrada) {
        if (entrada->nombre_archivo) {
            free(entrada->nombre_archivo);
        }
        free(entrada);
    }
}

// Función auxiliar para destruir una tabla de páginas (valor del diccionario)
static void destruir_tabla_wrapper(void* tabla_ptr) {
    t_list* tabla = (t_list*)tabla_ptr;
    if (tabla) {
        for (int i = 0; i < list_size(tabla); i++) {
            entrada_pagina_t* entrada = list_get(tabla, i);
            destruir_entrada_pagina(entrada);
        }
        list_destroy(tabla);
    }
}

void destruir_tablas_paginas(void) {
    if (!tablas_paginas) {
        return;
    }
    
    // Usar dictionary_destroy_and_destroy_elements para destruir correctamente
    // Esto libera las keys (asumiendo que fueron duplicadas) y llama al destructor para valores
    dictionary_destroy_and_destroy_elements(tablas_paginas, destruir_tabla_wrapper);
    tablas_paginas = NULL;
}