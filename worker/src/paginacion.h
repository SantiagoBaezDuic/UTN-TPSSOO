#ifndef PAGINACION_H_
#define PAGINACION_H_

#include <commons/collections/dictionary.h>
#include <commons/collections/list.h>
#include <time.h>

typedef struct {
    int numero_pagina;
    int marco;
    int presente;
    int modificado;

    time_t ultimo_acceso; //LRU
    int bit_uso; //CLOCK-M
    char* nombre_archivo;
} entrada_pagina_t;

extern t_dictionary* tablas_paginas;

void inicializar_tablas_paginas(void);
void crear_tabla_para_archivo(char* nombre_archivo);
t_list* obtener_tabla(char* nombre_archivo);
entrada_pagina_t* crear_entrada_pagina(int numero_pagina, int marco, char* nombre_archivo);
void destruir_tablas_paginas(void);

void marcar_acceso_pagina(entrada_pagina_t* pagina);
void marcar_modificacion_pagina(entrada_pagina_t* pagina);
entrada_pagina_t* buscar_pagina_en_memoria(char* nombre_archivo, int numero_pagina);
entrada_pagina_t* buscar_pagina_en_tabla(char* nombre_archivo, int numero_pagina);
void eliminar_tabla_archivo(char* nombre_archivo);

#endif /* PAGINACION_H_ */