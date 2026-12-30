#include "mgeps2/character.h"

#include <math.h>

#define MGE_GRAVITY 22.0f

void mge_character_init(mge_character *character, mge_vec3 position)
{
    character->position = position;
    character->velocity = mge_vec3_make(0.0f, 0.0f, 0.0f);
    character->radius = 0.35f;
    character->height = 1.8f;
    character->walk_speed = 3.0f;
    character->run_speed = 6.5f;
    character->jump_speed = 7.5f;
    character->on_ground = 0;
    character->swimming = 0;
}

mge_aabb mge_character_bounds(const mge_character *character)
{
    mge_aabb box;
    box.min = mge_vec3_make(character->position.x - character->radius,
                            character->position.y,
                            character->position.z - character->radius);
    box.max = mge_vec3_make(character->position.x + character->radius,
                            character->position.y + character->height,
                            character->position.z + character->radius);
    return box;
}

void mge_character_step(mge_character *character,
                        mge_character_input input, float dt,
                        float ground_y, float water_y,
                        const mge_aabb *solids, int solid_count)
{
    float len = sqrtf(input.move_x * input.move_x +
                      input.move_z * input.move_z);
    float speed = input.run ? character->run_speed : character->walk_speed;
    int i;

    if (dt <= 0.0f) {
        return;
    }
    if (len > 1.0f) {
        input.move_x /= len;
        input.move_z /= len;
        len = 1.0f;
    }

    character->swimming = character->position.y + 1.0f < water_y;
    if (character->swimming) {
        speed *= 0.45f;
    }

    character->velocity.x = input.move_x * speed;
    character->velocity.z = input.move_z * speed;

    if (character->swimming) {
        /* Flutua em direcao a superficie, sem gravidade cheia. */
        float surface = water_y - 1.2f;
        character->velocity.y = (surface - character->position.y) * 3.0f;
        character->on_ground = 0;
    } else {
        if (input.jump && character->on_ground) {
            character->velocity.y = character->jump_speed;
            character->on_ground = 0;
        }
        character->velocity.y -= MGE_GRAVITY * dt;
        if (character->velocity.y < -30.0f) {
            character->velocity.y = -30.0f;
        }
    }

    character->position.x += character->velocity.x * dt;
    character->position.z += character->velocity.z * dt;
    character->position.y += character->velocity.y * dt;

    if (character->position.y <= ground_y) {
        character->position.y = ground_y;
        if (character->velocity.y < 0.0f) {
            character->velocity.y = 0.0f;
        }
        character->on_ground = 1;
    } else if (!character->swimming) {
        character->on_ground = 0;
    }

    for (i = 0; i < solid_count; i++) {
        int hit = 0;
        mge_vec3 push = mge_aabb_resolve_xz(mge_character_bounds(character),
                                            &solids[i], &hit);
        if (hit) {
            character->position.x += push.x;
            character->position.z += push.z;
        }
    }
}
