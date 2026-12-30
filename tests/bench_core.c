#include <stdio.h>
#include <time.h>

#include "mgeps2/arena.h"
#include "mgeps2/chunk.h"
#include "mgeps2/math3d.h"
#include "mgeps2/ai.h"
#include "mgeps2/animation.h"
#include "mgeps2/audio.h"
#include "mgeps2/chunk_io.h"
#include "mgeps2/fmv.h"
#include "mgeps2/mesh.h"
#include "mgeps2/render_queue.h"
#include "mgeps2/stream.h"
#include "mgeps2/vehicle.h"

/* Benchmark do nucleo no PC: linha de base ECC para detectar regressao.
 * Nao prova desempenho no PS2; isso so a fase 2 mede. */

static double now_ms(void)
{
    return (double)clock() * 1000.0 / (double)CLOCKS_PER_SEC;
}

int main(void)
{
    const int iterations = 200000;
    int i;
    double start;
    volatile float sink = 0.0f;

    /* Arena: alocacoes pequenas com reset por frame. */
    {
        static unsigned char memory[256 * 1024];
        mge_arena arena;
        mge_arena_init(&arena, memory, sizeof(memory));
        start = now_ms();
        for (i = 0; i < iterations; i++) {
            void *p = mge_arena_alloc(&arena, 64, 16);
            if (p == NULL) {
                mge_arena_reset(&arena);
            }
        }
        printf("arena alloc x%d: %.2f ms\n", iterations, now_ms() - start);
    }

    /* Culling: AABB contra 6 planos. */
    {
        mge_aabb box;
        mge_plane planes[6];
        int visible = 0;
        box.min = mge_vec3_make(-16.0f, 0.0f, -16.0f);
        box.max = mge_vec3_make(16.0f, 30.0f, 16.0f);
        for (i = 0; i < 6; i++) {
            planes[i].normal = mge_vec3_make(0.0f, 0.0f, 1.0f);
            planes[i].d = 100.0f;
        }
        start = now_ms();
        for (i = 0; i < iterations; i++) {
            visible += mge_aabb_visible(&box, planes, 6);
        }
        printf("culling x%d: %.2f ms (visiveis %d)\n",
               iterations, now_ms() - start, visible);
    }

    /* Prioridade de chunk com direcao de movimento. */
    {
        mge_world_grid grid;
        mge_vec3 viewer = mge_vec3_make(0.0f, 0.0f, 0.0f);
        mge_vec3 velocity = mge_vec3_make(12.0f, 0.0f, 4.0f);
        grid.chunk_size = 32.0f;
        grid.detail_radius = 64.0f;
        grid.simple_radius = 160.0f;
        start = now_ms();
        for (i = 0; i < iterations; i++) {
            sink += mge_chunk_priority(&grid, i % 21 - 10, i % 17 - 8,
                                       viewer, velocity);
        }
        printf("chunk priority x%d: %.2f ms\n", iterations, now_ms() - start);
    }

    /* Fila de streaming: encher e esvaziar. */
    {
        mge_stream_queue queue;
        mge_stream_request out;
        int rounds = iterations / MGE_STREAM_MAX;
        int r;
        start = now_ms();
        for (r = 0; r < rounds; r++) {
            mge_stream_init(&queue);
            for (i = 0; i < MGE_STREAM_MAX; i++) {
                mge_stream_push(&queue, i, 1, (float)(MGE_STREAM_MAX - i));
            }
            while (mge_stream_pop(&queue, &out) != NULL) {
                sink += out.priority;
            }
        }
        printf("stream fill/drain x%d: %.2f ms\n", rounds, now_ms() - start);
    }

    /* Skinning CPU: 10000 vertices x 20 rodadas. */
    {
        static mge_skin_vertex verts[10000];
        static mge_vec3 out_pos[10000];
        static mge_vec3 out_norm[10000];
        mge_mat4 bones[4];
        int round;
        for (i = 0; i < 4; i++) bones[i] = mge_mat4_identity();
        for (i = 0; i < 10000; i++) {
            verts[i].position = mge_vec3_make((float)i * 0.01f, 1.0f, 0.0f);
            verts[i].normal = mge_vec3_make(0.0f, 1.0f, 0.0f);
            verts[i].bones[0] = 0; verts[i].bones[1] = 1;
            verts[i].weights[0] = 0.7f; verts[i].weights[1] = 0.3f;
            verts[i].influence_count = 2;
        }
        start = now_ms();
        for (round = 0; round < 20; round++) {
            mge_skin_transform_vertices(verts, 10000, bones, 4,
                                        out_pos, out_norm);
        }
        sink += out_pos[9999].x;
        printf("skinning 10000 verts x20: %.2f ms\n", now_ms() - start);
    }

    /* A* em grade 64x64 com parede: 200 buscas. */
    {
        static mge_ai_grid grid;
        mge_ai_cell path[512];
        mge_ai_cell from, to;
        int length = 0, found = 0;
        mge_ai_grid_init(&grid, 64, 64, 2.0f, mge_vec3_make(0, 0, 0));
        for (i = 0; i < 60; i++) mge_ai_grid_set_blocked(&grid, 32, i, 1);
        from.x = 2; from.z = 2; to.x = 61; to.z = 61;
        start = now_ms();
        for (i = 0; i < 200; i++) {
            found += mge_ai_find_path(&grid, from, to, path, 512, &length);
        }
        sink += (float)length;
        printf("astar 64x64 x200: %.2f ms (achou %d)\n",
               now_ms() - start, found);
    }

    /* Mixer: 8 canais, 1 segundo a 22050 Hz, x20. */
    {
        static short tone[22050];
        static short out[22050 * 2];
        static mge_audio_mixer mixer;
        int round;
        for (i = 0; i < 22050; i++) tone[i] = (short)(i % 2000 - 1000);
        start = now_ms();
        for (round = 0; round < 20; round++) {
            mge_audio_mixer_init(&mixer);
            for (i = 0; i < 8; i++) {
                mge_audio_play(&mixer, tone, 22050, 0.5f,
                               (float)i / 7.0f * 2.0f - 1.0f, 0);
            }
            mge_audio_mix(&mixer, out, 22050);
        }
        sink += (float)out[100];
        printf("mixer 8 canais 1s x20: %.2f ms\n", now_ms() - start);
    }

    /* Veiculo: 200000 passos fixos. */
    {
        mge_vehicle vehicle;
        mge_vehicle_input input;
        input.throttle = 1.0f; input.brake = 0.0f;
        input.steer = 0.3f; input.handbrake = 0;
        mge_vehicle_init(&vehicle, mge_vec3_make(0, 0, 0), 0.0f);
        start = now_ms();
        for (i = 0; i < iterations; i++) {
            mge_vehicle_step_fixed(&vehicle, input);
        }
        sink += vehicle.position.x;
        printf("vehicle step x%d: %.2f ms\n", iterations, now_ms() - start);
    }

    /* FMV: selecao de faixa na escada padrao dentro do orcamento DISCO. */
    {
        mge_fmv_track tracks[5];
        const mge_media_profile *disc = mge_media_profile_get(MGE_MEDIA_DISC);
        int chosen = 0;
        for (i = 0; i < mge_fmv_default_track_count(); i++) {
            tracks[i] = *mge_fmv_default_track(i);
        }
        start = now_ms();
        for (i = 0; i < iterations; i++) {
            chosen += mge_fmv_select_track(
                tracks, mge_fmv_default_track_count(),
                disc->bytes_per_second, MGE_FMV_DEFAULT_MARGIN_PERMILLE);
        }
        sink += (float)chosen;
        printf("fmv select track x%d: %.2f ms\n", iterations,
               now_ms() - start);
    }

    /* FMV: avanco do relogio de apresentacao (16 ms por passo). */
    {
        mge_fmv_player player;
        mge_fmv_open(&player, mge_fmv_default_track(0), 0, 3600000u,
                     64u * 1024u * 1024u, 1);
        mge_fmv_feed(&player, 64u * 1024u * 1024u);
        mge_fmv_mark_end_of_stream(&player); /* relogio anda sem travar */
        mge_fmv_play(&player);
        start = now_ms();
        for (i = 0; i < iterations; i++) {
            mge_fmv_update(&player, 16u);
        }
        sink += (float)mge_fmv_position_ms(&player);
        printf("fmv clock update x%d: %.2f ms\n", iterations,
               now_ms() - start);
    }

    /* Render queue: 1024 itens misturados, cull + sort + batches. */
    {
        static mge_render_queue queue;
        int round, batches = 0;
        start = now_ms();
        for (round = 0; round < 200; round++) {
            mge_render_queue_init(&queue);
            for (i = 0; i < MGE_RENDER_MAX; i++) {
                mge_draw_item item;
                item.mesh_id = i;
                item.texture_id = i % 8;
                item.material_id = i % 4;
                item.depth = (float)((i * 37) % 140);
                item.transparent = (i % 16 == 0);
                item.alpha = item.transparent ? 0x40 : 0x80;
                mge_render_queue_push(&queue, item);
            }
            mge_render_queue_cull(&queue, 0.1f, 110.0f);
            mge_render_queue_sort(&queue);
            batches += mge_render_queue_batches(&queue);
        }
        sink += (float)batches;
        printf("render queue 1024 cull/sort x200: %.2f ms (batches %d)\n",
               now_ms() - start, batches / 200);
    }

    /* Transform + fog por vertice: caixa de 24 verts x20000. */
    {
        static mge_mesh mesh;
        static mge_world_vertex out[24];
        mge_mat4 model = mge_mat4_identity();
        int round;
        mge_mesh_make_box(&mesh, 4.0f, 8.0f, 4.0f, 200, 180, 160);
        model.m[12] = 30.0f;
        start = now_ms();
        for (round = 0; round < 20000; round++) {
            mge_mesh_transform_fog(&mesh, &model,
                                   mge_vec3_make(0.0f, 2.0f, 0.0f),
                                   18.0f, 68.0f, 16, 24, 48, out, 24);
        }
        sink += out[0].fog;
        printf("transform+fog 24 verts x20000: %.2f ms\n",
               now_ms() - start);
    }

    printf("sink=%f\n", (double)sink);
    return 0;
}
