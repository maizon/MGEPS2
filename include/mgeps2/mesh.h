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
/* Caixa generica centrada na origem, cor unica com sombreamento por
 * face (topo claro, lados escuros): predio, veiculo, pedestre. */
int mge_mesh_make_box(mge_mesh *mesh, float sx, float sy, float sz,
                      unsigned char r, unsigned char g, unsigned char b);
/* Cilindro baixo (torre, poste, roda): `sides` entre 3 e 32,
 * com tampas. UV enrolando a lateral. */
int mge_mesh_make_cylinder(mge_mesh *mesh, float radius, float height,
                           int sides,
                           unsigned char r, unsigned char g,
                           unsigned char b);
mge_aabb mge_mesh_bounds(const mge_mesh *mesh);

/* Vertice ja transformado para o mundo e com fog aplicado: e a
 * saida do caminho CPU de referencia (o VU1 faz o mesmo no alvo). */
typedef struct {
    mge_vec3 position;
    float u, v;
    unsigned char r, g, b;
    float fog; /* 0 perto, 1 totalmente na cor do fog */
} mge_world_vertex;

/* Transforma todos os vertices por `model`, aplica fog por vertice
 * pela distancia a `camera_pos` e escreve em `out` (capacidade
 * `capacity`). Retorna quantos vertices escreveu, ou -1 sem escrever
 * nada em `out` se nao couber, se algum ponteiro for NULL, se a
 * malha tiver vertex_count fora de [0,MGE_MESH_MAX_VERTICES] ou se a
 * transformacao for invalida (matriz/camera/fog nao finitos, w ~ 0
 * ou resultado nao finito). Nunca devolve a coordenada local como
 * se fosse a de mundo. */
int mge_mesh_transform_fog(const mge_mesh *mesh, const mge_mat4 *model,
                           mge_vec3 camera_pos,
                           float fog_start, float fog_end,
                           unsigned char fr, unsigned char fg,
                           unsigned char fb,
                           mge_world_vertex *out, int capacity);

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

/* Projeta vertice do mundo para tela. Retorna 0 se atras da camera,
 * fora de [near,far], com ponteiro NULL, tela invalida ou resultado
 * nao finito. Nao recorta: para triangulo cruzando o near/far use
 * mge_clip_project_triangle. */
int mge_project_vertex(const mge_mat4 *view_projection, mge_vec3 world,
                       float screen_w, float screen_h,
                       float *out_x, float *out_y, float *out_depth);

/* --- Clipping geometrico de triangulo (near + far) ------------------ */

/* Triangulo recortado contra 2 planos ganha no maximo 1 vertice por
 * plano: 3 -> 4 -> 5. */
#define MGE_CLIP_MAX_VERTICES 5

/* Vertice ja recortado e projetado: posicao de tela, profundidade
 * 0 (near) .. 1 (far), atributos interpolados no ponto de corte e a
 * posicao de mundo interpolada (para fog/distancia de quem desenha).
 * x/y podem cair fora da tela: so near/far sao recortados aqui. */
typedef struct {
    float x, y;
    float depth;
    mge_vec3 world;
    float u, v;
    unsigned char r, g, b;
} mge_clipped_vertex;

/* Recorta o triangulo de mundo `tri` contra os planos near e far
 * (Sutherland-Hodgman no espaco homogeneo, antes da divisao por w)
 * e projeta o poligono resultante para a tela, preservando a ordem
 * (winding) e interpolando u/v/cor/mundo nos cortes. Retorna o
 * numero de vertices escritos em `out` (0 se totalmente fora de
 * [near,far] ou entrada invalida; senao 3..MGE_CLIP_MAX_VERTICES,
 * para desenhar em leque: (0,i,i+1) para i=1..n-2). Triangulo
 * totalmente dentro devolve os 3 vertices identicos aos de
 * mge_project_vertex. */
int mge_clip_project_triangle(const mge_mat4 *view_projection,
                              const mge_vertex tri[3],
                              float screen_w, float screen_h,
                              mge_clipped_vertex out[MGE_CLIP_MAX_VERTICES]);

#endif
