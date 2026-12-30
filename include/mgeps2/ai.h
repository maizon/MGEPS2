#ifndef MGEPS2_AI_H
#define MGEPS2_AI_H

#include <stdint.h>

#include "mgeps2/math3d.h"

/* Navegacao em grade no plano XZ: celulas livres ou bloqueadas,
 * busca A* de 4 direcoes e agentes que seguem o caminho.
 * Tudo deterministico e sem alocacao dinamica. */

#define MGE_AI_GRID_MAX 64

typedef struct {
    int x, z;
} mge_ai_cell;

typedef struct {
    int width;                 /* celulas em X, 1..MGE_AI_GRID_MAX */
    int height;                /* celulas em Z, 1..MGE_AI_GRID_MAX */
    float cell_size;           /* tamanho da celula em unidades de mundo */
    mge_vec3 origin;           /* canto minimo (x,z) da celula (0,0) */
    uint8_t blocked[MGE_AI_GRID_MAX * MGE_AI_GRID_MAX];
} mge_ai_grid;

/* Dimensoes fora de 1..64 sao limitadas a faixa valida. */
void mge_ai_grid_init(mge_ai_grid *grid, int width, int height,
                      float cell_size, mge_vec3 origin);
void mge_ai_grid_clear(mge_ai_grid *grid);
void mge_ai_grid_set_blocked(mge_ai_grid *grid, int x, int z, int blocked);

/* Fora da grade conta como bloqueado. */
int mge_ai_grid_is_blocked(const mge_ai_grid *grid, int x, int z);

/* Centro da celula em coordenadas de mundo (y = origin.y). */
mge_vec3 mge_ai_cell_to_world(const mge_ai_grid *grid, mge_ai_cell cell);

/* Celula que contem o ponto; retorna 0 se o ponto estiver fora. */
int mge_ai_world_to_cell(const mge_ai_grid *grid, mge_vec3 point,
                         mge_ai_cell *out_cell);

/* A* de start ate goal (ambos livres). Escreve o caminho, incluindo
 * start e goal, no array do chamador. Retorna 1 e preenche
 * *out_length em sucesso; retorna 0 se nao houver caminho, se start
 * ou goal estiverem bloqueados/fora, ou se o array for pequeno
 * demais (nesse caso *out_length recebe o tamanho necessario). */
int mge_ai_find_path(const mge_ai_grid *grid, mge_ai_cell start,
                     mge_ai_cell goal, mge_ai_cell *out_path,
                     int out_capacity, int *out_length);

/* Agente que segue um caminho de celulas em linha reta entre centros. */
typedef struct {
    mge_vec3 position;
    float speed;                   /* unidades de mundo por segundo */
    const mge_ai_grid *grid;       /* grade dona do caminho */
    const mge_ai_cell *path;       /* caminho do chamador, nao copiado */
    int path_length;
    int path_index;                /* proxima celula alvo */
    int arrived;                   /* 1 quando alcancou o fim */
} mge_ai_agent;

void mge_ai_agent_init(mge_ai_agent *agent, mge_vec3 position, float speed);

/* Aponta o agente para um caminho novo. Se o agente ja estiver no
 * centro da primeira celula, ela e pulada. */
void mge_ai_agent_set_path(mge_ai_agent *agent, const mge_ai_grid *grid,
                           const mge_ai_cell *path, int path_length);

/* Avanca dt segundos em direcao a proxima celula. Retorna 1 se ja
 * chegou ao destino final (inclusive se nao houver caminho). */
int mge_ai_agent_update(mge_ai_agent *agent, float dt);

/* Pedestre/trafego minimo: anda em direcao ao alvo desviando de
 * celula bloqueada adjacente. Se o passo direto entrar numa celula
 * bloqueada, tenta girar 90 graus para a esquerda, depois para a
 * direita (ordem fixa, deterministica); se tudo estiver bloqueado,
 * fica parado neste tick. Nao usa A*: serve para fundo de cena. */
typedef struct {
    mge_vec3 position;
    mge_vec3 target;
    float speed;                   /* unidades de mundo por segundo */
    int arrived;
} mge_ai_walker;

void mge_ai_walker_init(mge_ai_walker *walker, mge_vec3 position,
                        mge_vec3 target, float speed);
void mge_ai_walker_set_target(mge_ai_walker *walker, mge_vec3 target);

/* Avanca dt segundos. Retorna 1 se chegou ao alvo (distancia menor
 * que um passo), 0 caso contrario. */
int mge_ai_walker_update(mge_ai_walker *walker, const mge_ai_grid *grid,
                         float dt);

#endif
