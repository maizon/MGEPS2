#ifndef MGEPS2_CLIP_H
#define MGEPS2_CLIP_H

#include "mgeps2/math3d.h"

/* Clipping geometrico reutilizavel (Sutherland-Hodgman) contra um
 * conjunto arbitrario de planos, tipicamente os 6 do frustum
 * (mge_frustum_from_view_projection) em espaco de mundo, ou planos
 * equivalentes em outro espaco em que a posicao seja afim (a
 * interpolacao linear dos atributos vale em qualquer espaco afim;
 * NAO vale apos divisao por w -- recorte antes de projetar).
 *
 * Complementa mge_clip_project_triangle (mesh.h), que recorta so
 * near/far e ja projeta para a tela: este modulo nao projeta, nao
 * conhece camera e serve a qualquer emissor (mundo, HUD 3D, sombras,
 * volumes) que precise do poligono recortado com atributos.
 *
 * Convencao de plano (a mesma de mge_plane): dot(normal, p) + d >= 0
 * e o lado visivel; ponto exatamente sobre o plano conta como dentro.
 * A normal nao precisa ser unitaria (a distancia so e usada em
 * razoes), mas nao pode ser zero.
 *
 * Ordem (winding) e preservada. O poligono resultante se desenha em
 * leque: (0, i, i+1) para i = 1..n-2. Sem alocacao dinamica. */

#define MGE_GCLIP_MAX_INPUT 16
/* Cada plano adiciona no maximo 1 vertice a um poligono convexo;
 * 16 de entrada + 16 planos cabem com folga. Entrada nao convexa
 * pode gerar mais: nesse caso retorna -1 em vez de truncar. */
#define MGE_GCLIP_MAX_OUTPUT 32

typedef struct {
    mge_vec3 position;
    mge_vec3 normal; /* normal Gouraud, interpolada no mesmo t do corte */
    float u, v;
    float r, g, b, a; /* escala do chamador (ex.: 0..255); linear */
    float fog;        /* 0 perto, 1 totalmente na cor do fog */
} mge_gclip_vertex;

typedef struct {
    int vertices_in;
    int vertices_out;
    int cut_vertices;  /* vertices criados sobre planos */
    int planes_clipped; /* planos que cortaram algo */
    int fully_inside;  /* nenhum plano cortou */
    int fully_outside; /* resultado vazio por estar fora */
} mge_gclip_stats;

/* Recorta o poligono `in` (count vertices, 3..MGE_GCLIP_MAX_INPUT)
 * contra `planes` (plane_count >= 0; 0 = copia atraves) e escreve o
 * resultado em `out` (capacidade MGE_GCLIP_MAX_OUTPUT).
 *
 * Retorna o numero de vertices escritos: 0 se totalmente fora ou se
 * o resultado degenera para menos de 3 vertices distintos (vertices
 * consecutivos duplicados sao removidos); -1 em entrada invalida,
 * sem escrever resultado utilizavel: ponteiro NULL, count fora da
 * faixa, qualquer componente nao finita (NaN/inf) em vertice ou
 * plano, plano com normal zero, ou estouro de MGE_GCLIP_MAX_OUTPUT.
 * `stats` pode ser NULL; se nao for, e preenchido tambem no retorno
 * 0 (e zerado no retorno -1). */
int mge_gclip_polygon(const mge_plane *planes, int plane_count,
                      const mge_gclip_vertex *in, int count,
                      mge_gclip_vertex out[MGE_GCLIP_MAX_OUTPUT],
                      mge_gclip_stats *stats);

/* Atalho para triangulo: in[3], out de ate 3 + plane_count vertices
 * (6 planos de frustum -> no maximo 9). Mesmas regras de retorno. */
int mge_gclip_triangle(const mge_plane *planes, int plane_count,
                       const mge_gclip_vertex tri[3],
                       mge_gclip_vertex out[MGE_GCLIP_MAX_OUTPUT],
                       mge_gclip_stats *stats);

/* Classificacao rapida sem recortar (para o emissor decidir o
 * caminho barato): 1 = triangulo totalmente dentro de todos os
 * planos, 0 = totalmente fora de algum plano, 2 = cruza algum
 * plano (precisa recortar), -1 = entrada invalida (NULL, nao
 * finito, normal zero, plane_count < 0). */
int mge_gclip_classify_triangle(const mge_plane *planes, int plane_count,
                                const mge_gclip_vertex tri[3]);

#endif
