#ifndef MGEPS2_ENTITY_H
#define MGEPS2_ENTITY_H

#include "mgeps2/math3d.h"

/* Pool de entidades com handles geracionais: handle velho nao aponta
 * para entidade nova que reusou o slot. Sem alocacao dinamica. */

#define MGE_ENTITY_MAX 512

typedef struct {
    int index;
    unsigned int generation;
} mge_entity_handle;

typedef struct {
    mge_vec3 position;
    mge_vec3 velocity;
    int kind;
    int alive;
    unsigned int generation;
} mge_entity;

typedef struct {
    mge_entity items[MGE_ENTITY_MAX];
    int alive_count;
} mge_entity_pool;

void mge_entity_pool_init(mge_entity_pool *pool);
mge_entity_handle mge_entity_spawn(mge_entity_pool *pool, int kind, mge_vec3 position);
mge_entity *mge_entity_get(mge_entity_pool *pool, mge_entity_handle handle);
int mge_entity_kill(mge_entity_pool *pool, mge_entity_handle handle);
void mge_entity_integrate(mge_entity_pool *pool, float dt_seconds);

#endif
