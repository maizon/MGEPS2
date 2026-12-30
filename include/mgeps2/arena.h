#ifndef MGEPS2_ARENA_H
#define MGEPS2_ARENA_H

#include <stddef.h>

/*
 * Arena allocator: um bloco grande, alocacoes em sequencia, reset de uma vez.
 * No PS2 nao queremos malloc/free durante o gameplay: fragmenta e custa tempo.
 * Cada sistema (mundo, entidades, frame) tem sua arena com teto conhecido.
 */
typedef struct {
    unsigned char *base;
    size_t capacity;
    size_t used;
    size_t peak;
} mge_arena;

void mge_arena_init(mge_arena *arena, void *memory, size_t capacity);

/* Retorna NULL se nao couber, se a arena/memoria for NULL ou se
   alignment nao for potencia de dois (0 conta como 1). Tamanhos e
   alinhamentos gigantes sao recusados sem overflow. */
void *mge_arena_alloc(mge_arena *arena, size_t size, size_t alignment);

/* Libera tudo de uma vez (ex.: fim do frame, troca de area). */
void mge_arena_reset(mge_arena *arena);

size_t mge_arena_remaining(const mge_arena *arena);

#endif
