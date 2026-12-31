#ifndef MGEPS2_LIGHTING_H
#define MGEPS2_LIGHTING_H

#include <stdint.h>

#include "mgeps2/fx.h"
#include "mgeps2/math3d.h"
#include "mgeps2/mesh.h"

/*
 * Lighting Pipeline reutilizavel da MGEPS2.
 *
 * O GS desenha uma textura por primitiva. Por isso o caminho
 * principal para PS2 nao e um segundo passe de lightmap em toda a
 * cena: e assar irradiancia/AO/sombra em vertices (4 bytes por
 * vertice, Gouraud interpola de graca) ou em atlas de textura
 * offline. Este modulo cobre os dois caminhos e a luz dinamica
 * barata (sol hemisferico + especular + ate 8 luzes pontuais).
 *
 * Convencoes:
 * - sun_direction aponta DA superficie PARA o sol;
 * - cores de luz sao multiplicadores lineares (1.0 = neutro),
 *   nao bytes de albedo;
 * - mge_baked_light codifica 128 = 1.0 e 255 ~= 1.992;
 * - nenhuma funcao aloca memoria; buffers sao do chamador;
 * - bake com oclusores e trabalho offline/carregamento, nao de
 *   frame. Avaliar um vertice ja assado e so multiplicar.
 */

#define MGE_LIGHTING_MAX_POINT_LIGHTS 8
#define MGE_LIGHTING_BAKED_NEUTRAL 128u

typedef struct {
    float r, g, b;
} mge_light_color;

typedef struct {
    mge_vec3 sun_direction; /* para o sol, normalizada ao avaliar */
    mge_light_color sun_color;
    mge_light_color sky_color;
    mge_light_color ground_color;
    mge_light_color fog_color;
    /* Coeficientes que reproduzem o Gouraud atual CPU/VU1:
     * ambiente + hemisferio*normal.y + sol*wrap^2 + fill frio. */
    mge_light_color ambient_color;
    mge_light_color hemisphere_color;
    mge_vec3 fill_direction; /* intencionalmente nao unitario */
    mge_light_color fill_color;
    mge_light_color max_color; /* teto anti-estouro por canal */
    float wrap;                /* 0..1, suaviza o terminador */
    float fog_start;           /* metros */
    float fog_end;             /* metros, > fog_start */
    float exposure;            /* color grading, 1 = neutro */
    float saturation;          /* color grading, 1 = neutro */
    float contrast;            /* color grading, 1 = neutro */
} mge_lighting_params;

typedef struct {
    mge_vec3 position;
    mge_light_color color;
    float radius;    /* metros; fora dele a contribuicao e zero */
    float intensity; /* multiplicador */
} mge_point_light;

typedef struct {
    mge_lighting_params params;
    mge_point_light point_lights[MGE_LIGHTING_MAX_POINT_LIGHTS];
    int point_light_count;
} mge_lighting_scene;

/* Irradiancia assada por vertice + AO separado. O AO fica fora do
 * RGB para o renderer poder reutiliza-lo em contato/fade sem
 * desfazer a cor da luz. 4 bytes/vertice. */
typedef struct {
    uint8_t r, g, b;
    uint8_t ao; /* 0 = totalmente ocluso, 255 = aberto */
} mge_baked_light;

/* Caixa oclusora estatica (predio, muro, relevo simplificado).
 * opacity 1 = sombra cheia; valores menores simulam copa/grade. */
typedef struct {
    mge_aabb bounds;
    float opacity; /* 0..1 */
} mge_light_occluder;

typedef struct {
    float u, v;
} mge_light_uv;

typedef struct {
    int x, y;
    int width, height;
} mge_lightmap_rect;

/* Shelf packing deterministico para charts de lightmap. Nao guarda
 * ponteiro para pixels: o atlas de VRAM/RAM pertence ao chamador. */
typedef struct {
    int width, height;
    int padding; /* texels entre charts, p/ mip/dilatacao */
    int cursor_x, cursor_y;
    int shelf_height;
    int chart_count;
    uint32_t used_texels; /* area dos charts, sem padding */
} mge_lightmap_atlas;

/* Texel de lightmap em textura. coverage separa texel assado de
 * fundo vazio para dilatacao de costura; AO ja esta multiplicado
 * no RGB (textura nao tem canal livre no caminho RGB565). */
typedef struct {
    uint8_t r, g, b;
    uint8_t coverage; /* 0 vazio, 255 assado */
} mge_lightmap_texel;

typedef struct {
    int width, height;
    mge_lightmap_texel *pixels; /* width*height, do chamador */
} mge_lightmap_image;

/* Triangulo estatico com UV2 de lightmap (0..1 dentro do chart).
 * posicao/normal em espaco de mundo; ao por vertice 0..1. */
typedef struct {
    mge_vec3 position[3];
    mge_vec3 normal[3];
    mge_light_uv uv2[3];
    float ao[3];
} mge_lightmap_triangle;

mge_light_color mge_light_color_make(float r, float g, float b);
mge_light_color mge_light_color_from_u8(uint8_t r, uint8_t g, uint8_t b);

/* Golden hour atual da demo (sol +x/+y/+z, fog azul atmosferico),
 * com os mesmos coeficientes do shade_rgb CPU e das constantes
 * qword 8/11/12/13/14/15 do VU1. Trocar a fonte sem trocar a
 * imagem e o primeiro passo de integracao seguro. */
mge_lighting_params mge_lighting_params_golden(void);

/* Uma fonte coerente de timecycle: mge_fx_daylight_at controla
 * ceu/fog, sol, ambiente, hemisferio e fill. sun_direction e do
 * chamador (orbita do sol e decisao da cena). */
mge_lighting_params mge_lighting_params_from_daylight(
    float hour, mge_vec3 sun_direction);

int mge_lighting_params_is_valid(const mge_lighting_params *params);
void mge_lighting_scene_init(mge_lighting_scene *scene,
                             const mge_lighting_params *params);
int mge_lighting_scene_add_point_light(mge_lighting_scene *scene,
                                       const mge_point_light *light);

/* Fog smoothstep 0..1 por distancia (mesma curva CPU/VU1). */
float mge_lighting_fog_factor(const mge_lighting_params *params,
                              float distance);

/* Irradiancia difusa: ambiente + hemisferio + sol com wrap +
 * fill. ao e shadow_visibility multiplicam so a parte oclusivel
 * (ambiente tambem cai com AO, mas nunca abaixo de 25% dele:
 * interiores nao viram preto absoluto). Normal zero = sem luz
 * direcional, so ambiente (compatibilidade com geometria antiga). */
mge_light_color mge_lighting_irradiance(
    const mge_lighting_params *params, mge_vec3 normal,
    float ao, float shadow_visibility);

/* Sombreia albedo 0..1. material pode ser NULL. view_direction
 * aponta da superficie para a camera; vetor zero desliga o
 * especular (bake estatico nao deve assar especular dependente de
 * camera). Emissivo soma depois da luz; UNLIT devolve albedo +
 * emissivo. O resultado pode passar de 1 (HDR barato): quem
 * converte para byte satura em mge_lighting_to_u8. */
mge_light_color mge_lighting_shade(
    const mge_lighting_scene *scene, mge_vec3 position,
    mge_vec3 normal, mge_vec3 view_direction,
    mge_light_color albedo, const mge_material *material,
    float ao, float shadow_visibility);

void mge_lighting_to_u8(mge_light_color color,
                        uint8_t *r, uint8_t *g, uint8_t *b);

/* Exposure/contraste/saturacao baratos, sem tabela. Aplicar uma
 * vez na cor final (ou assar nos coeficientes), nunca por passe. */
mge_light_color mge_lighting_grade(const mge_lighting_params *params,
                                   mge_light_color color);

/* Visibilidade do sol: raio da superficie para o sol contra
 * AABBs oclusoras. Retorna 1 sem oclusao, 0 em sombra cheia.
 * max_distance limita o raio (0 = padrao 160 m). Bias ao longo da
 * normal evita auto-sombra da propria caixa. */
float mge_lighting_shadow_visibility(
    const mge_lighting_params *params, mge_vec3 position,
    mge_vec3 normal, const mge_light_occluder *occluders,
    int occluder_count, float max_distance);

/* AO hemisferico deterministico contra AABBs. samples e limitado
 * a 1..32 (16 e o padrao recomendado offline); radius em metros.
 * Retorna 0..1 (1 = ceu aberto). */
float mge_lighting_ambient_occlusion(
    mge_vec3 position, mge_vec3 normal,
    const mge_light_occluder *occluders, int occluder_count,
    float radius, int samples);

mge_baked_light mge_lighting_bake_encode(mge_light_color irradiance,
                                         float ao);
mge_light_color mge_lighting_bake_decode(mge_baked_light baked);
mge_light_color mge_lighting_apply_baked(mge_light_color albedo,
                                         mge_baked_light baked);

/* Assa um vertice estatico: sombra + AO (se houver oclusores) +
 * sol/hemisferio + luzes pontuais difusas. Sem especular. */
mge_baked_light mge_lighting_bake_vertex(
    const mge_lighting_scene *scene, mge_vec3 position,
    mge_vec3 normal, float authored_ao,
    const mge_light_occluder *occluders, int occluder_count);

/* Assa a malha inteira no stream paralelo out[vertex_count].
 * Posicoes sao tratadas como mundo (quem tem modelo transforma
 * antes ou assa em espaco local com oclusores locais). Material
 * UNLIT vira neutro. Retorna vertices assados ou -1 sem escrever
 * nada se a entrada for invalida/capacidade curta. */
int mge_lighting_bake_mesh(const mge_mesh *mesh,
                           const mge_lighting_scene *scene,
                           const mge_light_occluder *occluders,
                           int occluder_count,
                           mge_baked_light *out, int out_capacity);

/* --- Atlas / textura de lightmap ---------------------------------- */

int mge_lightmap_atlas_init(mge_lightmap_atlas *atlas,
                            int width, int height, int padding);
/* Aloca chart com padding ao redor. Retorna 1 e preenche out, ou
 * 0 sem alterar o atlas se nao couber. */
int mge_lightmap_atlas_alloc(mge_lightmap_atlas *atlas,
                             int width, int height,
                             mge_lightmap_rect *out);
/* Resolucao quadrada potencia de dois pela area de mundo:
 * texels_por_metro baixo (1..4) e o normal em PS2. */
int mge_lightmap_resolution_for_area(float area_m2,
                                     float texels_per_meter,
                                     int min_size, int max_size);
/* UV2 local do chart -> UV do atlas, com meio texel de margem. */
mge_light_uv mge_lightmap_atlas_uv(const mge_lightmap_atlas *atlas,
                                   const mge_lightmap_rect *rect,
                                   mge_light_uv local_uv);
/* Bytes de VRAM: bytes_per_texel 2 (RGB565) ou 4 (RGBA32),
 * com_mips soma a cadeia completa (~1/3 a mais). 0 se invalido. */
uint32_t mge_lightmap_vram_bytes(int width, int height,
                                 int bytes_per_texel, int with_mips);

int mge_lightmap_image_is_valid(const mge_lightmap_image *image);
void mge_lightmap_image_clear(mge_lightmap_image *image,
                              mge_lightmap_texel value);
/* Rasteriza o triangulo no chart e assa irradiancia por texel
 * (posicao/normal/AO interpolados). Retorna texels escritos ou
 * -1 sem escrever se triangulo/chart forem invalidos. */
int mge_lightmap_bake_triangle(
    mge_lightmap_image *image, const mge_lightmap_rect *rect,
    const mge_lightmap_triangle *triangle,
    const mge_lighting_scene *scene,
    const mge_light_occluder *occluders, int occluder_count);
/* Dilata texels assados para o fundo vazio (costura/mip sem
 * sangrar preto). scratch precisa de width*height texels.
 * Retorna texels preenchidos ou -1 se invalido. */
int mge_lightmap_dilate(mge_lightmap_image *image,
                        mge_lightmap_texel *scratch, int iterations);
/* Amostra bilinear da irradiancia (u,v 0..1 do atlas inteiro). */
mge_light_color mge_lightmap_sample(const mge_lightmap_image *image,
                                    float u, float v);

#endif
