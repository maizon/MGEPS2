#ifndef MGEPS2_REBIRTH_H
#define MGEPS2_REBIRTH_H

#include "mgeps2/math3d.h"

/* REBIRTH: nucleo grafico novo do MGEPS2 (2026-12-31).
 *
 * Contrato geometrico rigoroso, independente do renderer legacy:
 * - Vertice carrega TODOS os atributos que o clipping interpola
 *   (posicao, normal, uv, rgba, ao). Nada e recalculado depois
 *   do corte com valor de outro vertice.
 * - Clipping geometrico verdadeiro (Sutherland-Hodgman) contra
 *   planos arbitrarios em espaco afim (mundo): near, far, laterais
 *   e guard-band expandida. Triangulo parcialmente visivel NUNCA
 *   e descartado inteiro nem deformado por clamp: vira poligono
 *   recortado emitido em leque.
 * - Coletor com capacidade explicita: estouro e ERRO retornado,
 *   nunca descarte silencioso de geometria.
 * - Iluminacao/fog de referencia identicos a formula CPU
 *   (shade_rgb + fog smoothstep 15-70 m), para o microprograma
 *   VU1 REBIRTH ser provado contra ela termo a termo.
 * - Estatisticas por frame: processados/recortados/descartados,
 *   para instrumentacao de performance sem chute.
 *
 * Este modulo e host-testavel (sem PS2SDK) e nao conhece GS/VIF:
 * a camada de plataforma consome os lotes e emite GIF/VU1. */

#define RB_MAX_PLANES 12
#define RB_CLIP_MAX_OUT 16

typedef struct {
    mge_vec3 pos;    /* mundo */
    mge_vec3 normal; /* Gouraud */
    float u, v;
    float r, g, b, a; /* 0..255 (a: 128 opaco) */
    float ao;         /* 0..1 */
} rb_vertex;

typedef struct {
    long triangles_in;
    long triangles_out;
    long triangles_clipped;   /* cruzaram algum plano e foram recortados */
    long triangles_discarded; /* totalmente fora */
    long vertices_out;
    long overflow_errors;
} rb_stats;

/* Iluminacao de referencia (identica a shade_rgb do legacy):
 * ambiente hemisferico + difuso wrap^2 + fill frio, tint, caps,
 * AO antes do clamp final, truncamento por etapa. */
void rb_shade_rgb(float r, float g, float b,
                  float nx, float ny, float nz, float ao,
                  unsigned char *out_r, unsigned char *out_g,
                  unsigned char *out_b);

/* Fator de fog smoothstep 15-70 m a partir da distancia ao
 * quadrado (sem sqrt): 0 perto, 1 totalmente na cor do fog. */
float rb_fog_factor(float dist_sq);

/* Aplica fog sobre RGB ja sombreado, truncando como o CPU. */
void rb_apply_fog(unsigned char *r, unsigned char *g, unsigned char *b,
                  float fog);

/* Classifica triangulo contra planos: 1 dentro, 0 fora, 2 cruza,
 * -1 invalido (NULL/nao finito/plano degenerado). */
int rb_classify_triangle(const mge_plane *planes, int plane_count,
                         const rb_vertex tri[3]);

/* Recorta triangulo contra planos interpolando todos os
 * atributos. Retorna vertices do poligono (0 = fora/degenerado,
 * -1 = invalido). out tem capacidade RB_CLIP_MAX_OUT. */
int rb_clip_triangle(const mge_plane *planes, int plane_count,
                     const rb_vertex tri[3],
                     rb_vertex out[RB_CLIP_MAX_OUT]);

/* Coletor de lote: vertices ja recortados, prontos p/ plataforma.
 * O chamador fornece o armazenamento (sem alocacao dinamica). */
typedef struct {
    rb_vertex *verts;
    int capacity;
    int count;
    int material; /* id opaco do chamador */
    int pass;     /* 0 opaco, 1 alpha, 2 sombra, 3 glow */
    rb_stats stats;
} rb_batch;

void rb_batch_init(rb_batch *batch, rb_vertex *storage, int capacity,
                   int material, int pass);
void rb_batch_reset(rb_batch *batch);

/* Emite triangulo pelo contrato: classifica, recorta se cruza,
 * descarta se fora, anexa em leque. Retorna triangulos emitidos
 * (>=0) ou -1 em erro (invalido ou estouro de capacidade — nesse
 * caso NADA do triangulo e anexado e stats.overflow_errors++). */
int rb_batch_triangle(rb_batch *batch, const mge_plane *planes,
                      int plane_count, const rb_vertex tri[3]);

/* Ordena triangulos de um lote transparente de tras para frente
 * pela distancia ao quadrado do centroide a camera (painter).
 * Lote opaco nao precisa (Z-buffer resolve). Retorna 0 ok, -1
 * invalido. Ordenacao estavel o bastante p/ determinismo. */
int rb_batch_sort_transparent(rb_batch *batch, mge_vec3 cam_pos);

/* Percentil (0..100) de amostras de frame time (ms), sem
 * modificar a entrada. Retorna -1 se invalido. */
float rb_frame_percentile(const float *samples_ms, int count,
                          float percentile);

#endif
