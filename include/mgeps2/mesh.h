#ifndef MGEPS2_MESH_H
#define MGEPS2_MESH_H

#include "mgeps2/camera.h"
#include "mgeps2/math3d.h"

/* Malha indexada simples + projecao CPU de referencia.
 * E o caminho que o VU1 vai acelerar depois: mesma matematica,
 * provada primeiro no PC com testes. */

#define MGE_MESH_MAX_VERTICES 4096
#define MGE_MESH_MAX_INDICES 12288

typedef struct {
    mge_vec3 position;
    float u, v;
    unsigned char r, g, b;
} mge_vertex;

typedef struct {
    mge_vertex vertices[MGE_MESH_MAX_VERTICES];
    unsigned short indices[MGE_MESH_MAX_INDICES];
    int vertex_count;
    int index_count;
} mge_mesh;

void mge_mesh_init(mge_mesh *mesh);
int mge_mesh_add_vertex(mge_mesh *mesh, mge_vertex vertex);
int mge_mesh_add_triangle(mge_mesh *mesh, int a, int b, int c);
/* Cubo de teste gerado por codigo (sem asset): 24 vertices, 36 indices. */
int mge_mesh_make_cube(mge_mesh *mesh, float size);
mge_aabb mge_mesh_bounds(const mge_mesh *mesh);

/* Fator de fog linear: 0 perto, 1 na distancia maxima. */
float mge_fog_factor(float distance, float fog_start, float fog_end);
/* Mistura cor com a cor do fog pelo fator. */
void mge_fog_apply(unsigned char *r, unsigned char *g, unsigned char *b,
                   float factor, unsigned char fr, unsigned char fg,
                   unsigned char fb);

/* Textura procedural xadrez RGBA32 para provar upload a VRAM. */
void mge_texture_checker(unsigned char *rgba, int width, int height,
                         int cell, unsigned char r1, unsigned char g1,
                         unsigned char b1, unsigned char r2,
                         unsigned char g2, unsigned char b2);

/* Projeta vertice do mundo para tela. Retorna 0 se atras da camera. */
int mge_project_vertex(const mge_mat4 *view_projection, mge_vec3 world,
                       float screen_w, float screen_h,
                       float *out_x, float *out_y, float *out_depth);

#endif
