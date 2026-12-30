#include "mgeps2/arena.h"

#include <stdint.h>

void mge_arena_init(mge_arena *arena, void *memory, size_t capacity)
{
    arena->base = (unsigned char *)memory;
    arena->capacity = capacity;
    arena->used = 0;
    arena->peak = 0;
}

void *mge_arena_alloc(mge_arena *arena, size_t size, size_t alignment)
{
    uintptr_t start;
    uintptr_t aligned;
    size_t offset;

    if (alignment == 0) {
        alignment = 1;
    }

    start = (uintptr_t)(arena->base + arena->used);
    aligned = (start + (alignment - 1)) & ~(uintptr_t)(alignment - 1);
    offset = (size_t)(aligned - (uintptr_t)arena->base);

    if (offset + size > arena->capacity) {
        return NULL;
    }

    arena->used = offset + size;
    if (arena->used > arena->peak) {
        arena->peak = arena->used;
    }
    return arena->base + offset;
}

void mge_arena_reset(mge_arena *arena)
{
    arena->used = 0;
}

size_t mge_arena_remaining(const mge_arena *arena)
{
    return arena->capacity - arena->used;
}
