#include "mgeps2/entity.h"

#include <stddef.h>
#include <string.h>

void mge_entity_pool_init(mge_entity_pool *pool)
{
    memset(pool, 0, sizeof(*pool));
}

mge_entity_handle mge_entity_spawn(mge_entity_pool *pool, int kind, mge_vec3 position)
{
    mge_entity_handle handle;
    int i;
    handle.index = -1;
    handle.generation = 0;
    for (i = 0; i < MGE_ENTITY_MAX; i++) {
        if (!pool->items[i].alive) {
            pool->items[i].alive = 1;
            pool->items[i].kind = kind;
            pool->items[i].position = position;
            pool->items[i].velocity = mge_vec3_make(0.0f, 0.0f, 0.0f);
            pool->items[i].generation++;
            pool->alive_count++;
            handle.index = i;
            handle.generation = pool->items[i].generation;
            return handle;
        }
    }
    return handle;
}

mge_entity *mge_entity_get(mge_entity_pool *pool, mge_entity_handle handle)
{
    if (handle.index < 0 || handle.index >= MGE_ENTITY_MAX) return NULL;
    if (!pool->items[handle.index].alive) return NULL;
    if (pool->items[handle.index].generation != handle.generation) return NULL;
    return &pool->items[handle.index];
}

int mge_entity_kill(mge_entity_pool *pool, mge_entity_handle handle)
{
    mge_entity *entity = mge_entity_get(pool, handle);
    if (entity == NULL) return 0;
    entity->alive = 0;
    pool->alive_count--;
    return 1;
}

void mge_entity_integrate(mge_entity_pool *pool, float dt_seconds)
{
    int i;
    for (i = 0; i < MGE_ENTITY_MAX; i++) {
        if (pool->items[i].alive) {
            pool->items[i].position = mge_vec3_add(
                pool->items[i].position,
                mge_vec3_scale(pool->items[i].velocity, dt_seconds));
        }
    }
}
