#include <math.h>
#include <stdio.h>

#include "mgeps2/race.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

static void drive_to(mge_race *race, float x, float z, float seconds)
{
    /* Avanca o tempo em passos de 1/60 parado no ponto dado. */
    int steps = (int)(seconds * 60.0f + 0.5f);
    int i;
    for (i = 0; i < steps; i++) {
        mge_race_step(race, 1.0f / 60.0f, x, z);
    }
}

int main(void)
{
    mge_race race;
    mge_race_event ev;
    int i;

    /* Contagem: 3, 2, 1, GO; tempo de volta parado ate o GO. */
    mge_race_init(&race);
    CHECK(race.phase == MGE_RACE_COUNTDOWN);
    CHECK(mge_race_countdown_number(&race) == 3);
    drive_to(&race, 0.0f, -32.0f, 1.0f);
    CHECK(mge_race_countdown_number(&race) == 2);
    drive_to(&race, 0.0f, -32.0f, 1.0f);
    CHECK(mge_race_countdown_number(&race) == 1);
    CHECK(race.lap_time == 0.0f);
    ev = MGE_RACE_EVENT_NONE;
    for (i = 0; i < 70 && ev != MGE_RACE_EVENT_GO; i++) {
        ev = mge_race_step(&race, 1.0f / 60.0f, 0.0f, -32.0f);
    }
    CHECK(ev == MGE_RACE_EVENT_GO);
    CHECK(race.phase == MGE_RACE_RUNNING);
    CHECK(mge_race_countdown_number(&race) == 0);
    CHECK(race.lap == 1 && race.next_checkpoint == 0);

    /* Fora de ordem nao conta: ir direto a chegada nao fecha. */
    drive_to(&race, 0.0f, -32.0f, 2.0f);
    CHECK(race.next_checkpoint == 0);
    CHECK(race.lap == 1);
    CHECK(race.lap_time > 1.9f && race.lap_time < 2.2f);

    /* Longe do checkpoint nao conta; dentro do raio conta. */
    CHECK(mge_race_distance_to_next(&race, 0.0f, -32.0f) > 31.0f);
    ev = mge_race_step(&race, 1.0f / 60.0f, 20.0f, -32.0f);
    CHECK(ev == MGE_RACE_EVENT_NONE);
    ev = mge_race_step(&race, 1.0f / 60.0f, 26.0f, -32.0f);
    CHECK(ev == MGE_RACE_EVENT_CHECKPOINT);
    CHECK(race.next_checkpoint == 1);

    /* Fecha a volta passando em ordem pelas esquinas e chegada. */
    drive_to(&race, 32.0f, 32.0f, 5.0f);
    CHECK(race.next_checkpoint == 2);
    drive_to(&race, -32.0f, 32.0f, 5.0f);
    CHECK(race.next_checkpoint == 3);
    drive_to(&race, -32.0f, -32.0f, 5.0f);
    CHECK(race.next_checkpoint == 4);
    ev = mge_race_step(&race, 1.0f / 60.0f, 0.0f, -32.0f);
    CHECK(ev == MGE_RACE_EVENT_LAP);
    CHECK(race.lap == 2);
    CHECK(race.next_checkpoint == 0);
    CHECK(race.last_lap > 16.0f && race.last_lap < 18.5f);
    CHECK(race.best_lap == race.last_lap);
    CHECK(race.lap_time == 0.0f);
    CHECK(race.checkpoints_hit == 5);

    /* Segunda volta mais rapida atualiza a melhor; mais lenta nao. */
    for (i = 0; i < MGE_RACE_CHECKPOINTS; i++) {
        mge_race_step(&race, 1.0f / 60.0f,
                      mge_race_checkpoint_xz[i][0],
                      mge_race_checkpoint_xz[i][1]);
    }
    CHECK(race.lap == 3);
    CHECK(race.best_lap < 1.0f);
    drive_to(&race, 0.0f, 0.0f, 10.0f); /* centro: nenhum checkpoint */
    for (i = 0; i < MGE_RACE_CHECKPOINTS; i++) {
        mge_race_step(&race, 1.0f / 60.0f,
                      mge_race_checkpoint_xz[i][0],
                      mge_race_checkpoint_xz[i][1]);
    }
    CHECK(race.lap == 4);
    CHECK(race.best_lap < 1.0f);
    CHECK(race.last_lap > 9.0f);

    /* dt invalido e NULL nao quebram nem avancam. */
    CHECK(mge_race_step(&race, 0.0f, 32.0f, -32.0f) ==
          MGE_RACE_EVENT_NONE);
    CHECK(mge_race_step(NULL, 1.0f, 0.0f, 0.0f) ==
          MGE_RACE_EVENT_NONE);
    mge_race_init(NULL);
    CHECK(mge_race_countdown_number(NULL) == 0);
    CHECK(mge_race_distance_to_next(NULL, 0.0f, 0.0f) == 0.0f);

    /* Reset volta para a contagem limpa. */
    mge_race_init(&race);
    CHECK(race.phase == MGE_RACE_COUNTDOWN);
    CHECK(race.best_lap == 0.0f && race.lap == 1);

    if (failures == 0) {
        printf("test_race: %d checks OK\n", checks);
        return 0;
    }
    printf("test_race: %d/%d FALHAS\n", failures, checks);
    return 1;
}
