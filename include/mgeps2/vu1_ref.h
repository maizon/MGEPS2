#ifndef MGEPS2_VU1_REF_H
#define MGEPS2_VU1_REF_H

#include "mgeps2/mesh.h"

/* Modelo de referencia em C (host) do calculo numerico do
 * microprograma VU1 proprio (src/platform/ps2/vu1_transform.vsm)
 * alimentado por vu1_draw_cube em src/platform/ps2/main.c.
 *
 * Objetivo: equivalencia VU1 x CPU testavel no PC, sem declarar
 * prova no alvo. O modelo reproduz o contrato numerico:
 *
 *   clip  = MVP * (x, y, z, 1)      MVP column-major, acumulado
 *                                   coluna a coluna como no VU1
 *   q     = 1 / clip.w              reciproco (div Q no VU1)
 *   ndc   = clip.xyz * q            multiplicacao pelo reciproco,
 *                                   nao divisao (mulq no VU1)
 *   gs    = ndc * escala + offset   escala (320, -256, -8388608),
 *                                   offset (2048, 2048, 8388608)
 *                                   para tela 640x512
 *   XYZ2  x/y em 12.4 fixed (ftoi4: trunca gs*16), z inteiro
 *         (ftoi0: trunca gs_z), z de 24 bits
 *   STQ   s = u/w, t = v/w, q = 1/w (montado no EE, VU1 nao toca)
 *   RGBAQ r/g/b inteiros ja com fog aplicado no EE, a = 128,
 *         Q = 1/w nos 32 bits altos do registrador
 *
 * Diferencas honestas em relacao ao hardware/programa atual:
 * - O VU1 nao faz clamp: ftoi4/ftoi0 gravam o inteiro cru e o GS
 *   le os bits baixos (x/y 16 bits, z 24 bits), ou seja, valor
 *   fora da faixa "gira" (wrap). O modelo expoe o inteiro cru
 *   (raw_*) E a versao saturada (xyz2_*) com flag `clamped`,
 *   para o chamador decidir; a saturacao e do modelo, nao do VU1.
 * - No plano near exato, gs_z = 16777216 (2^24): o cru nao cabe
 *   em 24 bits e giraria para 0 no GS. Saturado vira 16777215,
 *   igual ao caminho CPU ((1-depth) * 16777215).
 * - Rejeicao: o EE so chama o VU1 se todo w > 0.2 (senao fallback
 *   CPU no frame inteiro); nao ha clipping near/far no VU1. O
 *   caminho CPU (mge_project_vertex) aceita w pequeno positivo,
 *   mas rejeita ndc.z fora de [-1, 1]. Os dominios de aceitacao
 *   diferem nas bordas; mge_vu1_ref_compare_cpu classifica isso.
 */

#define MGE_VU1_SCREEN_W 640
#define MGE_VU1_SCREEN_H 512
#define MGE_VU1_GS_ORIGIN 2048.0f
#define MGE_VU1_Z_SCALE 8388608.0f /* 2^23 */
#define MGE_VU1_XYZ2_XY_MAX 65535u /* 12.4: 4095.9375 */
#define MGE_VU1_XYZ2_Z_MAX 16777215u /* 24 bits */
#define MGE_VU1_ALPHA 128u
/* Guarda do EE em vu1_draw_cube: w <= isto nao vai para o VU1. */
#define MGE_VU1_W_MIN 0.2f

typedef enum {
    MGE_VU1_OK = 0,
    MGE_VU1_ERR_NULL = 1,      /* ponteiro obrigatorio NULL */
    MGE_VU1_ERR_PARAMS = 2,    /* escala/offset/w_min invalidos */
    MGE_VU1_ERR_NONFINITE = 3, /* entrada ou resultado nao finito */
    MGE_VU1_ERR_BEHIND = 4     /* w <= w_min: atras/perto demais */
} mge_vu1_status;

/* Escala/offset de tela enviados ao VU1 (qwords 4 e 5 do bloco).
 * scale_y e scale_z sao negativos na convencao da engine. */
typedef struct {
    float scale_x, scale_y, scale_z;
    float offset_x, offset_y, offset_z;
    float w_min;
} mge_vu1_params;

/* Parametros da tela padrao 640x512 do main.c. */
mge_vu1_params mge_vu1_params_default(void);
/* Parametros para uma tela qualquer: escala (w/2, -h/2, -2^23),
 * offset (2048, 2048, 2^23). Dimensao invalida degrada para o
 * padrao 640x512 naquele eixo. */
mge_vu1_params mge_vu1_params_for_screen(float screen_w, float screen_h);

/* Saida de um vertice: valores intermediarios (para teste/erro),
 * inteiros crus do ftoi, XYZ2 saturado e empacotado, STQ e RGBAQ
 * empacotados como registradores GS de 64 bits. */
typedef struct {
    float clip_w;
    float ndc_x, ndc_y, ndc_z;
    float gs_x, gs_y, gs_z;
    int raw_x16, raw_y16, raw_z; /* ftoi4/ftoi0 crus, sem clamp */
    unsigned int xyz2_x, xyz2_y, xyz2_z; /* saturados p/ o GS */
    int clamped; /* 1 se algum raw_* saiu da faixa do registrador */
    float s, t, q; /* STQ: u/w, v/w, 1/w */
    unsigned int rgbaq_lo; /* r | g<<8 | b<<16 | a<<24 */
    float rgbaq_q;         /* Q = 1/w */
    unsigned long long rgbaq; /* rgbaq_lo | bits(Q) << 32 */
    unsigned long long xyz2;  /* x | y<<16 | z<<32, altos zerados */
} mge_vu1_vertex_out;

/* ftoi4/ftoi0 do VU1 modelados: truncamento em direcao a zero de
 * v*16 / v. Entrada nao finita vira 0; magnitude absurda satura
 * em INT_MAX/INT_MIN em vez de estourar a conversao (o modelo
 * nunca invoca comportamento indefinido). */
int mge_vu1_ref_ftoi4(float v);
int mge_vu1_ref_ftoi0(float v);

/* Empacota RGBAQ (cor inteira ja com fog do EE + Q). */
unsigned long long mge_vu1_ref_pack_rgbaq(unsigned char r,
                                          unsigned char g,
                                          unsigned char b,
                                          unsigned char a, float q);

/* Transforma um vertice local pela MVP como o VU1 faria.
 * `params` NULL usa o padrao 640x512. A cor de `in` ja deve vir
 * com fog aplicado (trabalho do EE, igual nos dois caminhos).
 * Em erro, `out` (se nao NULL) e zerado. */
mge_vu1_status mge_vu1_ref_transform(const mge_mat4 *mvp,
                                     const mge_vu1_params *params,
                                     const mge_vertex *in,
                                     mge_vu1_vertex_out *out);

/* Lote como vu1_draw_cube: ou transforma todos, ou rejeita o lote
 * inteiro (primeiro erro encontrado) sem prometer saida parcial.
 * Retorna MGE_VU1_OK ou o erro; count < 0 ou capacity < count e
 * MGE_VU1_ERR_PARAMS. */
mge_vu1_status mge_vu1_ref_transform_batch(const mge_mat4 *mvp,
                                           const mge_vu1_params *params,
                                           const mge_vertex *in,
                                           int count,
                                           mge_vu1_vertex_out *out,
                                           int capacity);

/* Comparacao com o caminho CPU existente (mge_project_vertex +
 * quantizacao de batch_vertex em main.c: (origem_gs + tela) * 16
 * truncado, z = (1 - depth) * 16777215 truncado).
 *
 * `local_in` e o vertice no espaco da MVP (VU1); `world` e o mesmo
 * vertice no mundo, projetado pela view-projection `vp` (CPU).
 * Erros medidos em pixels (x/y, apos quantizacao 12.4 dos dois
 * lados), contagens de z (24 bits) e uv reconstruido (s/q e t/q
 * do VU1 contra u/v crus do CPU, que usa Q = 1). */
typedef struct {
    mge_vu1_status vu_status;
    int cpu_ok;
    /* 1 = os dois aceitam e erros dentro da tolerancia;
     * 0 = divergem (aceitacao diferente ou erro acima). */
    int equivalent;
    float err_x_px, err_y_px;
    int err_z_counts;
    float err_u, err_v;
    mge_vu1_vertex_out vu;
    float cpu_x, cpu_y, cpu_depth; /* tela CPU, se cpu_ok */
} mge_vu1_compare;

/* Retorna 1 se a comparacao foi feita (mesmo que divergente),
 * 0 em entrada invalida (NULL, tela invalida, tolerancia < 0).
 * Tela derivada de params: w = 2*scale_x, h = -2*scale_y. */
int mge_vu1_ref_compare_cpu(const mge_mat4 *mvp, const mge_mat4 *vp,
                            mge_vec3 world, const mge_vertex *local_in,
                            const mge_vu1_params *params,
                            float tol_px, int tol_z_counts,
                            mge_vu1_compare *out);

#endif
