#ifndef PAGINACION_H_
#define PAGINACION_H_

#include <commons/collections/dictionary.h>
#include <commons/collections/list.h>

typedef struct {
    int numero_pagina;
    int marco;
    int presente;
    int modificado;
} entrada_pagina_t;

extern t_dictionary* tablas_paginas;

void inicializar_tablas_paginas(void);
void crear_tabla_para_archivo(char* nombre_archivo);
t_list* obtener_tabla(char* nombre_archivo);
entrada_pagina_t* crear_entrada_pagina(int numero_pagina, int marco);
void destruir_tablas_paginas(void);

#endif /* PAGINACION_H_ */