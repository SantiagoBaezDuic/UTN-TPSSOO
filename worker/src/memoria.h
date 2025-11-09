#ifndef MEMORIA_H_
#define MEMORIA_H_

#include <commons/bitarray.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int tamanio_memoria;
    int tamanio_pagina;
    int cantidad_marcos;
    void* espacio_usuario;
    t_bitarray* bitmap;
} t_memoria;

t_memoria* inicializar_memoria(int tamanio_memoria, int tamanio_pagina);
int obtener_marco_libre(t_memoria* mem);
void liberar_marco(t_memoria* mem, int marco);
void destruir_memoria(t_memoria* mem);

#endif
