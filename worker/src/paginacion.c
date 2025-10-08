#include "paginacion.h"
#include <stdlib.h>
#include <string.h>

t_dictionary *tablas_paginas = NULL;

void inicializar_tablas_paginas(void) {
    tablas_paginas = dictionary_create();
}

void crear_tabla_para_archivo(char* nombre_archivo) {
    t_list* tabla = list_create();
    // strdup: duplicamos el string porque dictionary_put no hace copia propia
    dictionary_put(tablas_paginas, strdup(nombre_archivo), tabla);
}

t_list* obtener_tabla(char* nombre_archivo) {
    return dictionary_get(tablas_paginas, nombre_archivo);
}

entrada_pagina_t* crear_entrada_pagina(int numero_pagina, int marco) {
    entrada_pagina_t* entrada = malloc(sizeof(entrada_pagina_t));
    entrada->numero_pagina = numero_pagina;
    entrada->marco = marco;
    entrada->presente = 1;
    entrada->modificado = 0;
    return entrada;
}

void destruir_tablas_paginas(void) {
    void destruir_tabla(void* tabla) {
        list_destroy_and_destroy_elements((t_list*)tabla, free);
    }
    dictionary_destroy_and_destroy_elements(tablas_paginas, destruir_tabla);
}
