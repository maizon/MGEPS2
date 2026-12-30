#include <stdio.h>
#include <time.h>

#include "mgeps2/arena.h"
#include "mgeps2/chunk.h"
#include "mgeps2/math3d.h"
#include "mgeps2/stream.h"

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

    printf("sink=%f\n", (double)sink);
    return 0;
}
