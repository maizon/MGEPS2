#ifndef MGEPS2_MESH_H
#define MGEPS2_MESH_H

#include "mgeps2/camera.h"
#include "mgeps2/math3d.h"

/* Malha indexada simples + projecao CPU de referencia.
 * E o caminho que o VU1 vai acelerar depois: mesma matematica,
 * provada primeiro no PC com testes. */

#define MGE_MESH_MAX_VERTICES 4096
#define MGE_MESH_MAX_INDICES 12288
#define MGE_MESH_MAX_SUBMESHES 32
#define MGE_MESH_MAX_MATERIALS 32

/* Vertice: 24 bytes, INALTERADO. A normal nao entra aqui de
 * proposito: (1) codigo existente que monta mge_vertex campo a
 * campo continuaria compilando mas passaria a carregar bytes nao
 * inicializados (e quebra com -Werror=uninitialized); (2) como
 * stream paralelo na malha (SoA, mge_mesh.normals), o upload ao
 * VU1 so paga a normal quando ha luz, e os caminhos de clip/VU1
 * que recebem mge_vertex solto nao mudam em nada.
 * Preco: a normal nao viaja junto num mge_vertex copiado; quem
 * precisa dela le de mge_mesh.normals[i] / mge_mesh_vertex_normal. */
typedef struct {
    mge_vec3 position;
    float u, v;
    unsigned char r, g, b;
} mge_vertex;

/* Normal por vertice quantizada em int8 (nx/127, ny/127, nz/127),
 * nao float: float custaria 12 bytes/vertice (+48 KiB por
 * mge_mesh, que ja tem ~120 KiB e vive estatico no PS2, e banda
 * de upload ao VU1); int8 custa 4 bytes com o alfa e o passo de
 * 1/127 da erro angular maximo ~0,5 grau, invisivel em Gouraud
 * no GS. (0,0,0) = normal nao definida (caminho antigo, sem luz).
 * `a` e o alfa no padrao GS (0x80 = opaco); o renderer atual
 * ignora, os geradores abaixo ja preenchem 0x80.
 * Use mge_normal_pack/mge_normal_unpack em vez dos bytes na mao. */
typedef struct {
    signed char nx, ny, nz;
    unsigned char a;
} mge_packed_normal;

/* --- Materiais, submeshes e bounds ---------------------------------- */

/* texture_id == MGE_MATERIAL_NO_TEXTURE: sem textura (so albedo). */
#define MGE_MATERIAL_NO_TEXTURE (-1)

#define MGE_MATERIAL_ENV_MAP     (1u << 0) /* reflexo esferico (envmap) */
#define MGE_MATERIAL_FOG         (1u << 1) /* sofre fog da cena */
#define MGE_MATERIAL_TRANSPARENT (1u << 2) /* desenhar na passada alfa */
#define MGE_MATERIAL_DOUBLE_SIDED (1u << 3) /* sem culling de verso */
#define MGE_MATERIAL_UNLIT       (1u << 4) /* ignora luz/normal */

/* Material reutilizavel: um slot pode ser referenciado por varias
 * submeshes (e copiado entre malhas). Os ids batem com os da fila
 * de desenho (render_queue.h): texture_id e o indice do slot na
 * malha como material_id. */
typedef struct {
    unsigned char albedo_r, albedo_g, albedo_b;
    unsigned char alpha;      /* padrao GS: 0x80 = opaco */
    int texture_id;           /* MGE_MATERIAL_NO_TEXTURE ou >= 0 */
    float specular;           /* forca do especular, 0..1 */
    float shininess;          /* expoente especular, > 0 */
    unsigned char emissive_r, emissive_g, emissive_b;
    unsigned char flags;      /* MGE_MATERIAL_* */
} mge_material;

/* Bounds de um conjunto de vertices: AABB + esfera envolvente
 * (centro = centro da AABB, raio = maior distancia a um vertice
 * do conjunto; exata para esse centro, nao a esfera minima). */
typedef struct {
    mge_aabb aabb;
    mge_vec3 sphere_center;
    float sphere_radius;
} mge_bounds;

/* Faixa contigua de indices com um material so: e a unidade de
 * desenho (um pacote de estado GS + triangulos). index_count e
 * multiplo de 3; material_id e slot em mge_mesh.materials ou -1
 * (sem material: cor de vertice pura, comportamento antigo). */
typedef struct {
    int index_start;
    int index_count;
    int material_id;
    mge_bounds bounds; /* valido apos add_submesh/compute_bounds */
} mge_submesh;

typedef struct {
    mge_vertex vertices[MGE_MESH_MAX_VERTICES];
    unsigned short indices[MGE_MESH_MAX_INDICES];
    int vertex_count;
    int index_count;
    /* --- aditivo: malha antiga sem normal/submesh/material
     * continua valida (normais zeradas = sem luz; contagens 0 =
     * desenha tudo de uma vez, como antes). Adicionar
     * vertice/triangulo depois de criar submesh nao atualiza as
     * faixas: quem edita gerencia ou recria. --- */
    mge_packed_normal normals[MGE_MESH_MAX_VERTICES]; /* paralelo a vertices */
    mge_submesh submeshes[MGE_MESH_MAX_SUBMESHES];
    int submesh_count;
    mge_material materials[MGE_MESH_MAX_MATERIALS];
    int material_count;
    mge_bounds bounds; /* cache; valido apos compute_bounds/geradores */
} mge_mesh;

void mge_mesh_init(mge_mesh *mesh);
int mge_mesh_add_vertex(mge_mesh *mesh, mge_vertex vertex);
int mge_mesh_add_triangle(mge_mesh *mesh, int a, int b, int c);
/* Os tres geradores abaixo ja preenchem normal por vertice e
 * fecham a malha com 1 material padrao + 1 submesh cobrindo todos
 * os indices + bounds calculados. */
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

/* --- Normais, materiais, submeshes, bounds, validacao --------------- */

/* Quantiza `normal` (nao precisa ser unitaria; vetor nulo ou nao
 * finito vira (0,0,0) = indefinida) com alfa `alpha` (GS: 0x80
 * opaco). */
mge_packed_normal mge_normal_pack(mge_vec3 normal, unsigned char alpha);
/* Decodifica a normal; (0,0,0) se indefinida. Nao renormaliza:
 * o comprimento sai ~1 (erro de quantizacao < 0,01). */
mge_vec3 mge_normal_unpack(mge_packed_normal packed);
/* Atalhos por indice na malha. set retorna 0 se indice fora de
 * [0,vertex_count) (preserva o alfa ja gravado); get devolve
 * (0,0,0) se fora. */
int mge_mesh_set_vertex_normal(mge_mesh *mesh, int vertex_index,
                               mge_vec3 normal);
mge_vec3 mge_mesh_vertex_normal(const mge_mesh *mesh, int vertex_index);

/* Layout dos streams para quem empacota p/ VU1/DMA sem depender
 * de offsetof na mao: stride e offset de cada atributo. NORMAL e
 * ALPHA vivem no stream de normais, nao no de vertices (offset
 * -1 no stream errado). */
enum {
    MGE_ATTRIB_POSITION = 0,
    MGE_ATTRIB_UV,
    MGE_ATTRIB_COLOR,  /* r,g,b contiguos no stream de vertices */
    MGE_ATTRIB_NORMAL, /* nx,ny,nz contiguos no stream de normais */
    MGE_ATTRIB_ALPHA   /* byte `a` no stream de normais */
};
int mge_vertex_stride(void);
int mge_vertex_attribute_offset(int attribute);
int mge_normal_stride(void);
int mge_normal_attribute_offset(int attribute);

/* Material padrao: albedo branco opaco, sem textura, sem
 * especular/emissivo, fog ligado. */
void mge_material_default(mge_material *material);
/* 1 se o material e utilizavel (specular 0..1 finito, shininess
 * > 0 finito, texture_id >= -1, flags so bits conhecidos). */
int mge_material_is_valid(const mge_material *material);
/* Copia o material para um slot livre; retorna o slot
 * (material_id das submeshes) ou -1 (cheio, NULL ou invalido). */
int mge_mesh_add_material(mge_mesh *mesh, const mge_material *material);

/* Registra submesh sobre indices [index_start, +index_count) ja
 * existentes (multiplo de 3, dentro de index_count) com
 * material_id -1 ou slot valido, e ja calcula os bounds dela.
 * Retorna o indice da submesh ou -1 sem alterar a malha. */
int mge_mesh_add_submesh(mge_mesh *mesh, int index_start,
                         int index_count, int material_id);

/* Normais suaves: soma a normal de cada triangulo ponderada pela
 * area (cross sem normalizar) nos 3 vertices e normaliza. Vertice
 * duplicado por face (cubo/caixa) recebe a normal da face;
 * vertice compartilhado (cilindro, grade) suaviza. Triangulo
 * degenerado nao contribui; vertice sem contribuicao fica com
 * normal indefinida (0,0,0). Retorna quantos vertices ganharam
 * normal, ou -1 se a malha estiver estruturalmente invalida
 * (contagens/indice fora/posicao nao finita) sem escrever nada.
 * Sem alocacao e sem scratch grande: acumula em blocos de
 * vertices varrendo os triangulos (custo de carga, nao de frame). */
int mge_mesh_compute_smooth_normals(mge_mesh *mesh);

/* Bounds dos vertices referenciados por indices
 * [index_start, +index_count). Faixa vazia gera bounds zerados.
 * Retorna 0 (sem escrever) se faixa/indice/posicao invalido. */
int mge_mesh_bounds_range(const mge_mesh *mesh, int index_start,
                          int index_count, mge_bounds *out);
/* Recalcula mesh->bounds (todos os vertices) e os bounds de cada
 * submesh. Retorna 0 se algo estiver invalido (bounds antigos
 * ficam como estavam). */
int mge_mesh_compute_bounds(mge_mesh *mesh);

/* Mascara de problemas de mge_mesh_validate. DEGENERATE e aviso
 * (triangulo de area zero: costura legitima as vezes), os demais
 * sao erro estrutural; MGE_MESH_ERROR_MASK separa os dois. */
#define MGE_MESH_ERR_NULL       (1u << 0)
#define MGE_MESH_ERR_COUNTS     (1u << 1) /* contagem fora do limite/%3 */
#define MGE_MESH_ERR_INDEX      (1u << 2) /* indice >= vertex_count */
#define MGE_MESH_ERR_NONFINITE  (1u << 3) /* posicao/uv NaN ou inf */
#define MGE_MESH_ERR_NORMAL     (1u << 4) /* normal nem zero nem ~unitaria */
#define MGE_MESH_ERR_SUBMESH    (1u << 5) /* faixa/material da submesh */
#define MGE_MESH_ERR_MATERIAL   (1u << 6) /* material invalido */
#define MGE_MESH_WARN_DEGENERATE (1u << 7)
#define MGE_MESH_ERROR_MASK \
    (MGE_MESH_ERR_NULL | MGE_MESH_ERR_COUNTS | MGE_MESH_ERR_INDEX | \
     MGE_MESH_ERR_NONFINITE | MGE_MESH_ERR_NORMAL | \
     MGE_MESH_ERR_SUBMESH | MGE_MESH_ERR_MATERIAL)

/* Valida a malha inteira (sem submesh/material tambem vale: e o
 * formato antigo). Retorna 0 se perfeita, senao a mascara acima.
 * Normal (0,0,0) nao e erro (indefinida, caminho antigo). */
unsigned mge_mesh_validate(const mge_mesh *mesh);

/* Cache de vertices FIFO simulado sobre a ordem atual dos indices
 * (cache_size entre 4 e 64): retorna misses por triangulo (ACMR;
 * 3,0 = nenhum reuso, ~0,5-1,0 = bom), ou -1 se invalido. */
float mge_mesh_vertex_cache_acmr(const mge_mesh *mesh, int cache_size);
/* Reordena os triangulos para reusar vertices recentes no cache
 * FIFO de `cache_size` (guloso: a cada passo escolhe, entre os
 * restantes, o triangulo com mais vertices ja no cache). So
 * permuta triangulos dentro de cada submesh (sem submesh, a malha
 * toda); nao muda geometria, material nem bounds. Custo O(T^2) no
 * numero de triangulos da faixa: ferramenta de carga/build, nao
 * de frame. Retorna o ACMR resultante, ou -1 sem reordenar se a
 * malha/cache for invalido. */
float mge_mesh_optimize_vertex_cache(mge_mesh *mesh, int cache_size);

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
