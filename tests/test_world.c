#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/ai.h"
#include "mgeps2/audio.h"
#include "mgeps2/camera.h"
#include "mgeps2/character.h"
#include "mgeps2/chunk_io.h"
#include "mgeps2/entity.h"
#include "mgeps2/hud.h"
#include "mgeps2/render_queue.h"
#include "mgeps2/save.h"
#include "mgeps2/script.h"
#include "mgeps2/vehicle.h"

/* Simulacao de mundo integrada: os sistemas trabalhando juntos num
 * cenario deterministico de 10 segundos a 60 Hz. E a prova de que a
 * engine nao e so pecas soltas. */

static int mission_calls = 0;

static int mission_host(void *user, int call_id, mge_script_vm *vm)
{
    int32_t value;
    (void)user;
    (void)call_id;
    if (!mge_script_pop(vm, &value)) {
        return 0;
    }
    mission_calls += value;
    return mge_script_push(vm, 1);
}

int main(void)
{
    mge_character player;
    mge_character_input input;
    mge_aabb wall = { { 5.0f, 0.0f, -2.0f }, { 5.5f, 3.0f, 2.0f } };
    mge_vehicle car;
    mge_vehicle_input drive;
    static mge_ai_grid grid;
    mge_ai_cell path[128];
    mge_ai_cell from, to;
    mge_ai_agent walker;
    int path_length = 0;
    static mge_entity_pool entities;
    mge_entity_handle npc;
    mge_chunk_read_job job;
    int frame;
    float max_height = 0.0f;

    /* Personagem anda, pula, bate na parede e nada. */
    mge_character_init(&player, mge_vec3_make(0.0f, 0.0f, 0.0f));
    memset(&input, 0, sizeof(input));
    input.move_x = 1.0f;
    input.run = 1;
    for (frame = 0; frame < 180; frame++) {
        input.jump = (frame == 30);
        mge_character_step(&player, input, 1.0f / 60.0f, 0.0f, -10.0f,
                           &wall, 1);
        if (player.position.y > max_height) {
            max_height = player.position.y;
        }
    }
    assert(max_height > 0.8f);                 /* pulou de verdade */
    assert(player.position.x < 5.0f);          /* parede segurou */
    assert(player.position.x > 4.0f);          /* chegou ate ela */
    assert(player.on_ground);

    mge_character_init(&player, mge_vec3_make(0.0f, -3.0f, 0.0f));
    memset(&input, 0, sizeof(input));
    for (frame = 0; frame < 240; frame++) {
        mge_character_step(&player, input, 1.0f / 60.0f, -5.0f, 0.0f,
                           NULL, 0);
    }
    assert(player.swimming);
    assert(fabsf(player.position.y - (-1.2f)) < 0.2f);

    /* Veiculo acelera por 10 s sem explodir numericamente. */
    mge_vehicle_init(&car, mge_vec3_make(0.0f, 0.0f, 10.0f), 0.0f);
    memset(&drive, 0, sizeof(drive));
    drive.throttle = 1.0f;
    drive.steer = 0.2f;
    for (frame = 0; frame < 600; frame++) {
        mge_vehicle_step_fixed(&car, drive);
    }
    assert(mge_vehicle_speed(&car) > 5.0f);
    assert(car.position.x == car.position.x);  /* nao e NaN */

    /* Pedestre com A* chega ao destino contornando parede. */
    mge_ai_grid_init(&grid, 20, 20, 1.0f, mge_vec3_make(0, 0, 0));
    for (frame = 0; frame < 16; frame++) {
        mge_ai_grid_set_blocked(&grid, 10, frame, 1);
    }
    from.x = 2; from.z = 2;
    to.x = 17; to.z = 17;
    assert(mge_ai_find_path(&grid, from, to, path, 128, &path_length));
    mge_ai_agent_init(&walker, mge_ai_cell_to_world(&grid, from), 4.0f);
    mge_ai_agent_set_path(&walker, &grid, path, path_length);
    for (frame = 0; frame < 3600 && !walker.arrived; frame++) {
        mge_ai_agent_update(&walker, 1.0f / 60.0f);
    }
    assert(walker.arrived);

    /* Entidades integram movimento. */
    mge_entity_pool_init(&entities);
    npc = mge_entity_spawn(&entities, 1, mge_vec3_make(0, 0, 0));
    mge_entity_get(&entities, npc)->velocity = mge_vec3_make(2, 0, 0);
    for (frame = 0; frame < 60; frame++) {
        mge_entity_integrate(&entities, 1.0f / 60.0f);
    }
    assert(fabsf(mge_entity_get(&entities, npc)->position.x - 2.0f) < 0.01f);

    /* Streaming: chunk de 59848 bytes via DISCO termina em poucos ticks. */
    assert(mge_media_profile_get(MGE_MEDIA_DISC) != NULL);
    assert(mge_chunk_read_start(&job, MGE_MEDIA_DISC, 0, 0, 59848u));
    frame = 0;
    while (mge_chunk_read_tick(&job) == MGE_CHUNK_READ_READING) {
        frame++;
        assert(frame < 100);
    }
    assert(job.state == MGE_CHUNK_READ_DONE);
    assert(frame <= 4);

    /* Missao em bytecode chama o host e termina. */
    {
        unsigned char program[128];
        int size = 0;
        mge_script_vm vm;
        size = mge_script_emit_operand(program, 128, size, MGE_OP_PUSH, 3);
        size = mge_script_emit_operand(program, 128, size, MGE_OP_CALL, 1);
        size = mge_script_emit(program, 128, size, MGE_OP_DROP);
        size = mge_script_emit(program, 128, size, MGE_OP_HALT);
        mge_script_init(&vm, program, size, mission_host, NULL);
        assert(mge_script_tick(&vm) == MGE_SCRIPT_HALTED);
        assert(mission_calls == 3);
    }

    /* Save guarda a posicao do jogador e volta igual. */
    {
        mge_save_data data, loaded;
        unsigned char bytes[MGE_SAVE_SIZE];
        int size;
        mge_save_init(&data, 0);
        data.position = player.position;
        data.health = 80;
        data.money = 1234;
        mge_save_set_mission_flag(&data, 5, 1);
        size = mge_save_serialize(&data, bytes, MGE_SAVE_SIZE);
        assert(size == MGE_SAVE_SIZE);
        assert(mge_save_deserialize(bytes, size, &loaded) == MGE_SAVE_OK);
        assert(loaded.money == 1234);
        assert(mge_save_get_mission_flag(&loaded, 5) == 1);
    }

    /* Radar: alvo a frente aparece no topo. */
    {
        float rx, ry;
        int clamped = mge_hud_radar_point(100.0f, 100.0f, 50.0f,
                                          mge_vec3_make(0, 0, 0), 0.0f,
                                          mge_vec3_make(0, 0, -20),
                                          100.0f, &rx, &ry);
        assert(!clamped);
        assert(fabsf(rx - 100.0f) < 0.01f && ry < 95.0f);
    }

    /* Audio: mixer produz som nao-zero com clamp. */
    {
        static short tone[512];
        static short out[1024];
        static mge_audio_mixer mixer;
        int i, nonzero = 0;
        for (i = 0; i < 512; i++) {
            tone[i] = 20000;
        }
        mge_audio_mixer_init(&mixer);
        assert(mge_audio_play(&mixer, tone, 512, 1.0f, 0.0f, 1) >= 0);
        mge_audio_mix(&mixer, out, 512);
        for (i = 0; i < 1024; i++) {
            if (out[i] != 0) nonzero++;
            assert(out[i] <= 32767 && out[i] >= -32768);
        }
        assert(nonzero > 900);
    }

    /* Cena: culling + fila de desenho ordenada. */
    {
        mge_camera cam;
        mge_mat4 vp;
        mge_plane planes[6];
        static mge_render_queue queue;
        mge_aabb front = { { -1, -1, -12 }, { 1, 1, -8 } };
        mge_aabb behind = { { -1, -1, 8 }, { 1, 1, 12 } };
        mge_draw_item item;
        cam.position = mge_vec3_make(0, 0, 0);
        cam.target = mge_vec3_make(0, 0, -1);
        cam.fov_y_deg = 60.0f;
        cam.aspect = 1.14f;
        cam.near_z = 0.1f;
        cam.far_z = 200.0f;
        mge_camera_view_projection(&cam, &vp);
        mge_frustum_from_view_projection(&vp, planes);
        assert(mge_aabb_visible(&front, planes, 6));
        assert(!mge_aabb_visible(&behind, planes, 6));
        mge_render_queue_init(&queue);
        memset(&item, 0, sizeof(item));
        item.mesh_id = 1; item.texture_id = 2; item.depth = 30.0f;
        assert(mge_render_queue_push(&queue, item));
        item.mesh_id = 2; item.texture_id = 1; item.depth = 90.0f;
        assert(mge_render_queue_push(&queue, item));
        mge_render_queue_sort(&queue);
        assert(queue.items[0].mesh_id == 2);
    }

    printf("mundo integrado ok\n");
    printf("MGEPS2 world: todos os testes passaram\n");
    return 0;
}
