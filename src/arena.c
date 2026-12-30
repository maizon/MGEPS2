#include "mgeps2/arena.h"

#include <stdint.h>

void mge_arena_init(mge_arena *arena, void *memory, size_t capacity)
{
    if (arena == NULL) {
        return;
    }
    /* Sem memoria nao ha arena: capacidade forcada a zero para
       nenhuma alocacao "caber" num ponteiro nulo. */
    arena->base = (unsigned char *)memory;
    arena->capacity = memory != NULL ? capacity : 0;
    arena->used = 0;
    arena->peak = 0;
}

void *mge_arena_alloc(mge_arena *arena, size_t size, size_t alignment)
{
    size_t remaining;
    size_t misalignment;
    size_t padding;
    size_t offset;

    if (arena == NULL || arena->base == NULL ||
        arena->used > arena->capacity) {
        return NULL;
    }
    if (alignment == 0) {
        alignment = 1;
    }
    /* Contrato do header: alinhamento e potencia de dois. Fora
       disso a mascara classica alinharia errado em silencio. */
    if ((alignment & (alignment - 1)) != 0) {
        return NULL;
    }

    /*
     * Padding calculado so com offsets, sem somar alinhamento ao
     * ponteiro: start + alignment - 1 estoura uintptr_t com
     * alinhamento gigante e offset + size estoura size_t com size
     * perto de SIZE_MAX, nos dois casos "cabendo" por wrap.
     * (base % alignment + used % alignment) % alignment e o
     * desalinhamento do proximo byte livre sem somar nada grande.
     */
    /* Mascara (alinhamento e potencia de dois): os bits baixos
       de base+used sao o desalinhamento, sem modulo caro. */
    misalignment = (size_t)(((uintptr_t)arena->base + arena->used) &
                            (alignment - 1));
    padding = misalignment == 0 ? 0 : alignment - misalignment;
    remaining = arena->capacity - arena->used;
    if (padding > remaining || size > remaining - padding) {
        return NULL;
    }

    offset = arena->used + padding;
    arena->used = offset + size;
    if (arena->used > arena->peak) {
        arena->peak = arena->used;
    }
    return arena->base + offset;
}

void mge_arena_reset(mge_arena *arena)
{
    if (arena == NULL) {
        return;
    }
    arena->used = 0;
}

size_t mge_arena_remaining(const mge_arena *arena)
{
    if (arena == NULL || arena->used > arena->capacity) {
        return 0;
    }
    return arena->capacity - arena->used;
}
