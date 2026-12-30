#ifndef MGEPS2_CHUNK_H
#define MGEPS2_CHUNK_H

#include "mgeps2/math3d.h"

/*
 * O mundo e dividido numa grade de chunks quadrados no plano XZ.
 * Cada chunk tem niveis de detalhe (LOD): perto = detalhe, longe = simples,
 * muito longe = nada (so o fundo/ceu cobre).
 */
typedef enum {
    MGE_LOD_DETAIL = 0,
    MGE_LOD_SIMPLE = 1,
    MGE_LOD_HIDDEN = 2
} mge_lod;

typedef struct {
    float chunk_size;      /* metros por lado do chunk */
    float detail_radius;   /* ate aqui: detalhe */
    float simple_radius;   /* ate aqui: simples; alem: escondido */
} mge_world_grid;

/* Coordenadas do chunk que contem o ponto (pode ser negativo). */
void mge_chunk_coords(const mge_world_grid *grid, float world_x, float world_z,
                     int *out_cx, int *out_cz);

/* Caixa envolvente do chunk (altura generosa para culling). */
mge_aabb mge_chunk_aabb(const mge_world_grid *grid, int cx, int cz, float height);

/* LOD pela distancia do observador ao centro do chunk. */
mge_lod mge_chunk_lod(const mge_world_grid *grid, int cx, int cz, mge_vec3 viewer);

/*
 * Prioridade de streaming: menor = mais urgente.
 * Combina distancia com a direcao do movimento: o que esta a frente do
 * jogador chega antes do que ficou para tras.
 */
float mge_chunk_priority(const mge_world_grid *grid, int cx, int cz,
                        mge_vec3 viewer, mge_vec3 velocity);

#endif
