#ifndef MGEPS2_CHARACTER_H
#define MGEPS2_CHARACTER_H

#include "mgeps2/collision.h"
#include "mgeps2/math3d.h"

/* Controlador de personagem a pe: gravidade, pulo, chao e colisao
 * XZ contra solidos AABB do chunk. Deterministico, passo fixo. */

typedef struct {
    mge_vec3 position;   /* pes do personagem */
    mge_vec3 velocity;
    float radius;
    float height;
    float walk_speed;
    float run_speed;
    float jump_speed;
    int on_ground;
    int swimming;
} mge_character;

typedef struct {
    float move_x;        /* -1..1 no plano XZ (ja no espaco do mundo) */
    float move_z;
    int run;
    int jump;
} mge_character_input;

void mge_character_init(mge_character *character, mge_vec3 position);
/* ground_y e a altura do chao sob o personagem; water_y < ground_y
 * desliga a agua. solids pode ser NULL com solid_count 0. */
void mge_character_step(mge_character *character,
                        mge_character_input input, float dt,
                        float ground_y, float water_y,
                        const mge_aabb *solids, int solid_count);
mge_aabb mge_character_bounds(const mge_character *character);

#endif
