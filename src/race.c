#include "mgeps2/race.h"

#include <math.h>
#include <stddef.h>

const float mge_race_checkpoint_xz[MGE_RACE_CHECKPOINTS][2] = {
    {32.0f, -32.0f},  /* esquina sudeste */
    {32.0f, 32.0f},   /* esquina nordeste */
    {-32.0f, 32.0f},  /* esquina noroeste */
    {-32.0f, -32.0f}, /* esquina sudoeste */
    {0.0f, -32.0f}    /* chegada: spawn na rua sul */
};

void mge_race_init(mge_race *race)
{
    if (race == NULL) {
        return;
    }
    race->phase = MGE_RACE_COUNTDOWN;
    race->countdown_left = MGE_RACE_COUNTDOWN_SECONDS;
    race->lap_time = 0.0f;
    race->best_lap = 0.0f;
    race->last_lap = 0.0f;
    race->lap = 1;
    race->next_checkpoint = 0;
    race->checkpoints_hit = 0;
}

float mge_race_distance_to_next(const mge_race *race,
                                float pos_x, float pos_z)
{
    float dx, dz;
    if (race == NULL) {
        return 0.0f;
    }
    dx = mge_race_checkpoint_xz[race->next_checkpoint][0] - pos_x;
    dz = mge_race_checkpoint_xz[race->next_checkpoint][1] - pos_z;
    return sqrtf(dx * dx + dz * dz);
}

int mge_race_countdown_number(const mge_race *race)
{
    int n;
    if (race == NULL || race->phase != MGE_RACE_COUNTDOWN) {
        return 0;
    }
    /* Epsilon: somar 1/60 sessenta vezes nao da 1.0 exato. */
    n = (int)ceilf(race->countdown_left - 0.001f);
    if (n < 1) {
        n = 1;
    }
    if (n > 3) {
        n = 3;
    }
    return n;
}

mge_race_event mge_race_step(mge_race *race, float dt,
                             float pos_x, float pos_z)
{
    if (race == NULL || dt <= 0.0f) {
        return MGE_RACE_EVENT_NONE;
    }
    if (race->phase == MGE_RACE_COUNTDOWN) {
        race->countdown_left -= dt;
        if (race->countdown_left <= 0.0f) {
            race->countdown_left = 0.0f;
            race->phase = MGE_RACE_RUNNING;
            race->lap_time = 0.0f;
            return MGE_RACE_EVENT_GO;
        }
        return MGE_RACE_EVENT_NONE;
    }

    race->lap_time += dt;
    if (mge_race_distance_to_next(race, pos_x, pos_z) >
        MGE_RACE_CHECKPOINT_RADIUS) {
        return MGE_RACE_EVENT_NONE;
    }

    race->checkpoints_hit++;
    if (race->next_checkpoint == MGE_RACE_CHECKPOINTS - 1) {
        /* Linha de chegada: fecha a volta e recomeca o circuito. */
        race->last_lap = race->lap_time;
        if (race->best_lap <= 0.0f ||
            race->lap_time < race->best_lap) {
            race->best_lap = race->lap_time;
        }
        race->lap++;
        race->lap_time = 0.0f;
        race->next_checkpoint = 0;
        return MGE_RACE_EVENT_LAP;
    }
    race->next_checkpoint++;
    return MGE_RACE_EVENT_CHECKPOINT;
}
