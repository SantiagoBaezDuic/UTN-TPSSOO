#ifndef REEMPLAZO_H_
#define REEMPLAZO_H_

#include "paginacion.h"
#include "memoria.h"
#include <commons/collections/list.h>

extern int puntero_clock;
extern t_list* paginas_en_memoria;

// ✅ Funciones de inicialización y destrucción
void inicializar_reemplazo(void);
void destruir_reemplazo(void);

// ✅ Funciones de reemplazo
entrada_pagina_t* seleccionar_victima_lru(void);
entrada_pagina_t* seleccionar_victima_clock_m(void);
entrada_pagina_t* seleccionar_victima(char* algoritmo);

// ✅ Flush de página víctima a Storage
int flush_pagina_a_storage(entrada_pagina_t* pagina, int conexion_storage);

#endif /* REEMPLAZO_H_ */