/* MGEPS2 - Terrain Renderer reutilizavel (engine, nao demo).
 * Heightmap regular com amostragem bilinear (colisao e desenho
 * leem a MESMA fonte), normal por diferenca central, material
 * por altitude/inclinacao/umidade, LOD por distancia e geracao
 * deterministica offline (value noise multi-oitava + ridged,
 * mascara de planicie). Sem alocacao: o chamador dono do buffer.
 * Bordas: grade N x N com passo uniforme; chunks vizinhos que
 * compartilham a linha/coluna de borda tem altura identica
 * (amostragem clampada, sem crack na emenda). */
#ifndef MGEPS2_TERRAIN_H
#define MGEPS2_TERRAIN_H

#include "math3d.h"

typedef struct {
    const float *height; /* n*n alturas em metros, linha = z */
    int n;               /* vertices por lado (>=2) */
    float size;          /* lado do terreno em metros */
    float origin_x;      /* mundo do vertice (0,0) */
    float origin_z;
} mge_terrain;

typedef enum {
    MGE_TERRAIN_GRASS = 0,
    MGE_TERRAIN_DIRT,
    MGE_TERRAIN_ROCK,
    MGE_TERRAIN_SAND,
    MGE_TERRAIN_GRAVEL,
    MGE_TERRAIN_WET
} mge_terrain_material;

/* Altura bilinear clampada nas bordas (fora = borda estendida). */
float mge_terrain_height(const mge_terrain *t, float x, float z);
/* Normal unitaria por diferenca central (passo = celula). */
mge_vec3 mge_terrain_normal(const mge_terrain *t, float x, float z);
/* Inclinacao 0..1 (0 plano, 1 parede) a partir da normal. */
float mge_terrain_slope(const mge_terrain *t, float x, float z);
/* Material por altitude/inclinacao/umidade (0..1): rocha em
 * encosta forte, areia baixa e seca, cascalho em transicao,
 * terra umida em vale, grama no resto. Mistura e do chamador
 * (vertex color), aqui so classifica sem custo de fragmento. */
mge_terrain_material mge_terrain_material_at(const mge_terrain *t,
                                             float x, float z,
                                             float moisture);
/* Cor base RGB do material (p/ vertex color / tint). */
void mge_terrain_material_color(mge_terrain_material m,
                                unsigned char *r, unsigned char *g,
                                unsigned char *b);
/* LOD: passo de grade (1,2,4,8) p/ distancia da camera.
 * Grids 17/9/5/3 de um chunk 17x17 = passo 1/2/4/8. */
int mge_terrain_lod_step(float dist);
/* Geracao deterministica offline: preenche height[n*n] com
 * relevo coerente (oitavas + ridged p/ crista), amplitude em
 * metros, flat_mask 0..1 achata p/ planicie na altura base.
 * Mesma seed = mesmo terreno (streaming/chunk reproduzivel). */
void mge_terrain_generate(float *height, int n, float size,
                          unsigned int seed, float amplitude,
                          float base, float flat_mask);

/* Geracao em coordenadas de MUNDO: chunks vizinhos gerados com a
 * mesma seed/escala compartilham a borda com altura IDENTICA
 * (continuidade de streaming sem crack, sem depender de seed por
 * chunk). feature_scale = tamanho em metros da feicao base. */
void mge_terrain_generate_world(float *height, int n, float size,
                                float origin_x, float origin_z,
                                unsigned int seed, float amplitude,
                                float base, float flat_mask,
                                float feature_scale);
/* Erosao termica offline: material desce encosta acima do talude
 * (talus = desnivel maximo por celula em metros). scratch n*n do
 * chamador, sem alocacao. Suaviza picos artificiais do noise. */
void mge_terrain_erode_thermal(float *height, float *scratch, int n,
                               float talus, int iterations);
/* Pesos suaves de material (soma 1) p/ vertex color sem bandas:
 * transicao gradual rocha/cascalho/grama/terra/areia/umido. */
void mge_terrain_material_blend(const mge_terrain *t, float x, float z,
                                float moisture, float weights[6]);
/* Cor ja misturada pelos pesos (RGB 0..255). */
void mge_terrain_blended_color(const mge_terrain *t, float x, float z,
                               float moisture, unsigned char *r,
                               unsigned char *g, unsigned char *b);
/* Altura min/max num retangulo de mundo (bounds p/ culling/LOD). */
void mge_terrain_bounds(const mge_terrain *t, float x0, float z0,
                        float x1, float z1, float *out_min,
                        float *out_max);
/* Estrada acompanha o terreno: achata faixa ao longo do segmento
 * A->B com corte/aterro suave (feather), limitando a inclinacao
 * longitudinal a max_grade (m/m). scratch n*n do chamador.
 * Colisao e desenho leem o mesmo heightmap resultante. */
void mge_terrain_flatten_road(float *height, float *scratch, int n,
                              float size, float origin_x, float origin_z,
                              float ax, float az, float bx, float bz,
                              float half_width, float feather,
                              float max_grade);
/* Indices de triangle-strip do grid LOD (passo 1/2/4/8), restart
 * 0xFFFF entre linhas (convencao ADC do VU1). Retorna a contagem
 * necessaria; escreve so se couber em cap. (n-1)%step deve ser 0. */
int mge_terrain_lod_indices(int n, int step, unsigned short *out,
                            int cap);
/* Fator de geomorph 0..1: 0 = LOD fino, 1 = LOD grosso, transicao
 * suave na faixa de 25% antes da distancia de troca. */
float mge_terrain_geomorph(float dist, float lod_dist);

#endif
