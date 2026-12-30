#ifndef MGEPS2_VISGRID_H
#define MGEPS2_VISGRID_H

#include "mgeps2/math3d.h"

/*
 * Grade de visibilidade/oclusao para mundo aberto (estilo PS2).
 *
 * Ideia: o plano XZ e dividido em celulas quadradas (ate 64x64). Cada
 * celula guarda o topo (altura maxima) dos oclusores solidos que a cobrem
 * por completo -- tipicamente predios. Para decidir se um AABB alvo pode
 * ser pulado, marchamos a grade (DDA) do olho ate o alvo procurando uma
 * celula oclusora que comprovadamente bloqueia a visao.
 *
 * GARANTIA (conservador): mge_visgrid_visible() so retorna 0 (invisivel)
 * quando ha prova geometrica de que nenhum ponto do alvo e visivel.
 * Na duvida -- alvo ou camera fora da grade, camera dentro de celula
 * oclusora, oclusor flutuante ou cobrindo a celula so em parte, alvo
 * abaixo do chao, parametros invalidos -- retorna 1 (visivel/desenha).
 * Ou seja: pode desenhar geometria escondida a mais, nunca some com
 * geometria visivel.
 *
 * Como a prova funciona:
 *  - So contam celulas 100% cobertas em XZ pelo AABB do oclusor e com o
 *    oclusor solido desde o chao (min.y <= ground_y). Assim, todo ponto
 *    da celula entre ground_y e top esta dentro de materia opaca.
 *    Oclusor parcial/flutuante e ignorado (desenha a mais).
 *  - Basta bloquear a face superior do alvo (y = max.y): para o mesmo
 *    XZ, qualquer ponto mais baixo tem linha de visao mais baixa ou
 *    igual em todo o percurso, logo tambem esta bloqueado.
 *  - A face superior e subdividida em ate 8x8 sub-retangulos. Um
 *    sub-retangulo esta provado bloqueado se existe uma celula oclusora
 *    S tal que: (a) S esta inteiramente mais perto da camera do que o
 *    sub-retangulo; (b) o cone de visao de S (camera -> cantos de S)
 *    contem as direcoes de todos os cantos do sub-retangulo, ou seja
 *    todo raio camera->sub-retangulo atravessa S; (c) o limite superior
 *    da altura da linha de visao dentro de S (sobre todos esses raios)
 *    e menor que top(S). O alvo so e invisivel se TODOS os
 *    sub-retangulos estiverem provados bloqueados.
 *  - Os candidatos S vem da marcha DDA ao longo do raio ate o centro de
 *    cada sub-retangulo. Se a marcha nao visitar a celula que bloquearia
 *    (ex.: raio passando exatamente num canto da grade), o resultado e
 *    "visivel": perde-se culling, nunca correcao.
 *
 * Limites honestos:
 *  - Oclusao fina/parcial nao e capturada: predio menor que a celula,
 *    desalinhado da grade, com vao (janela, pilotis, ponte) ou oclusor
 *    fora da grade nao bloqueia nada aqui. Alinhe predios a grade e
 *    escolha cell_size compativel com os quarteiroes.
 *  - Alvos grandes em relacao a celula subdividem no maximo 8x8; se cada
 *    sub-retangulo ainda for angularmente maior que os oclusores, nada
 *    e culled (conservador).
 *  - E um teste por AABB a partir de um ponto (camera), sem considerar
 *    near plane alem do frustum: combine com mge_visgrid_should_draw().
 *
 * Sem alocacao dinamica: a estrutura e fixa (~20 KB com 64x64); aloque
 * static ou na arena, nao na pilha de uma thread pequena.
 */

#define MGE_VISGRID_MAX_WIDTH 64
#define MGE_VISGRID_MAX_DEPTH 64
#define MGE_VISGRID_MAX_CELLS (MGE_VISGRID_MAX_WIDTH * MGE_VISGRID_MAX_DEPTH)
#define MGE_VISGRID_MAX_SUBDIV 8

typedef struct {
    float origin_x;   /* canto minimo X da grade (mundo) */
    float origin_z;   /* canto minimo Z da grade (mundo) */
    float cell_size;  /* lado da celula em metros (> 0) */
    float ground_y;   /* chao: oclusor precisa ser solido desde aqui */
    int width;        /* celulas em X, 1..64 */
    int depth;        /* celulas em Z, 1..64 */
    float top[MGE_VISGRID_MAX_CELLS];        /* topo do oclusor; = ground_y se livre */
    unsigned char opaque[MGE_VISGRID_MAX_CELLS]; /* 1 se ha oclusor provado */
} mge_visgrid;

/* Contadores opcionais de mge_visgrid_should_draw() (podem ser NULL). */
typedef struct {
    int tested;            /* alvos testados */
    int frustum_culled;    /* pulados pelo frustum (antes da oclusao) */
    int occlusion_culled;  /* pulados pela grade de oclusao */
    int drawn;             /* aprovados para desenhar */
} mge_visgrid_stats;

/*
 * Inicializa a grade vazia. Retorna 1 se ok; 0 se parametros invalidos
 * (grid NULL, cell_size <= 0, width/depth fora de 1..64) -- nesse caso a
 * grade fica zerada e toda consulta responde "visivel".
 */
int mge_visgrid_init(mge_visgrid *grid, float origin_x, float origin_z,
                     float cell_size, int width, int depth, float ground_y);

/* Remove todos os oclusores, mantendo a configuracao da grade. */
void mge_visgrid_clear(mge_visgrid *grid);

/*
 * Marca um oclusor (predio). So celulas totalmente cobertas em XZ pelo
 * AABB e com box->min.y <= ground_y sao marcadas; o topo guardado e o
 * maximo entre os oclusores solidos da celula. Retorna quantas celulas
 * foram marcadas (0 = nada provavel: flutuante, parcial ou fora).
 */
int mge_visgrid_mark_aabb(mge_visgrid *grid, const mge_aabb *box);

/* Topo do oclusor da celula (ground_y se livre ou fora da grade). */
float mge_visgrid_cell_top(const mge_visgrid *grid, int ix, int iz);

/* 1 se a celula tem oclusor provado, 0 caso contrario/fora. */
int mge_visgrid_cell_opaque(const mge_visgrid *grid, int ix, int iz);

void mge_visgrid_stats_reset(mge_visgrid_stats *stats);

/*
 * Teste de oclusao: 1 = visivel ou nao provado (desenha),
 * 0 = provado invisivel a partir de camera_pos (pode pular).
 */
int mge_visgrid_visible(const mge_visgrid *grid, mge_vec3 camera_pos,
                        const mge_aabb *target);

/*
 * Decisao completa de desenho: frustum primeiro (6 planos na convencao
 * dot(normal, p) + d >= 0 visivel; planes == NULL pula o frustum),
 * oclusao depois (grid == NULL pula a oclusao). Retorna 1 = desenha,
 * 0 = pula. stats pode ser NULL; se nao for, e atualizado.
 * target == NULL retorna 0 (nada para desenhar).
 */
int mge_visgrid_should_draw(const mge_visgrid *grid, mge_vec3 camera_pos,
                            const mge_aabb *target,
                            const mge_plane planes[6],
                            mge_visgrid_stats *stats);

#endif
