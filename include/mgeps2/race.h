#ifndef MGEPS2_RACE_H
#define MGEPS2_RACE_H

/* Mini-game de corrida do carrinho: checkpoints em ordem, volta
 * cronometrada e contagem de largada. Logica pura, sem alocacao,
 * testavel no PC; o ELF so desenha o estado e toca os sons.
 *
 * Circuito padrao (ruas do mundo de teste, spawn em (0,-32)
 * olhando para +X): 4 esquinas + linha de chegada no spawn.
 * O checkpoint so conta em ordem e dentro do raio; fechar a
 * volta registra o tempo e a melhor volta. */

#define MGE_RACE_CHECKPOINTS 5
#define MGE_RACE_COUNTDOWN_SECONDS 3.0f
#define MGE_RACE_CHECKPOINT_RADIUS 8.0f

typedef enum {
    MGE_RACE_COUNTDOWN = 0, /* 3..2..1..GO: carro segurado */
    MGE_RACE_RUNNING = 1
} mge_race_phase;

typedef enum {
    MGE_RACE_EVENT_NONE = 0,
    MGE_RACE_EVENT_GO = 1,         /* contagem acabou */
    MGE_RACE_EVENT_CHECKPOINT = 2, /* passou num checkpoint */
    MGE_RACE_EVENT_LAP = 3         /* fechou a volta */
} mge_race_event;

typedef struct {
    mge_race_phase phase;
    float countdown_left; /* segundos ate o GO (fase COUNTDOWN) */
    float lap_time;       /* segundos da volta atual */
    float best_lap;       /* melhor volta; 0 = nenhuma ainda */
    float last_lap;       /* ultima volta fechada; 0 = nenhuma */
    int lap;              /* volta atual, comecando em 1 */
    int next_checkpoint;  /* indice 0..MGE_RACE_CHECKPOINTS-1 */
    int checkpoints_hit;  /* total de checkpoints na sessao */
} mge_race;

/* Posicoes XZ dos checkpoints do circuito padrao, em ordem.
 * O ultimo e a linha de chegada (spawn). */
extern const float mge_race_checkpoint_xz[MGE_RACE_CHECKPOINTS][2];

void mge_race_init(mge_race *race);

/* Avanca a corrida um passo. pos_x/pos_z = posicao do carro.
 * Na contagem o tempo de volta nao corre; retorna o evento do
 * passo (GO/checkpoint/volta) para HUD e som. dt <= 0 nao faz
 * nada. Passar fora de ordem ou longe nao conta. */
mge_race_event mge_race_step(mge_race *race, float dt,
                             float pos_x, float pos_z);

/* Distancia XZ do carro ate o proximo checkpoint (metros). */
float mge_race_distance_to_next(const mge_race *race,
                                float pos_x, float pos_z);

/* Numero da contagem para a tela: 3, 2 ou 1 na fase COUNTDOWN,
 * 0 quando ja esta correndo (o "GO" quem mostra e o HUD pelo
 * evento/tempo). */
int mge_race_countdown_number(const mge_race *race);

#endif
