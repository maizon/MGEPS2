#ifndef MGEPS2_COLLISION_H
#define MGEPS2_COLLISION_H

#include "mgeps2/math3d.h"

int mge_aabb_overlap(const mge_aabb *a, const mge_aabb *b);
int mge_sphere_aabb_overlap(mge_vec3 center, float radius, const mge_aabb *box);
/* Raio contra AABB. Retorna 1 e a distancia de entrada em *out_t. */
int mge_ray_aabb(mge_vec3 origin, mge_vec3 dir, const mge_aabb *box, float *out_t);
/* Empurra uma caixa movel para fora de uma caixa solida no plano XZ
 * (colisao de mundo aberto: paredes nao prendem o jogador). */
mge_vec3 mge_aabb_resolve_xz(mge_aabb moving, const mge_aabb *solid, int *out_hit);

#endif
