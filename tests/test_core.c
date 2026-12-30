#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/arena.h"
#include "mgeps2/chunk.h"
#include "mgeps2/math3d.h"
#include "mgeps2/stream.h"

static void test_arena(void)
{
    static unsigned char memory[1024];
    mge_arena arena;
    void *a;
    void *b;

    mge_arena_init(&arena, memory, sizeof(memory));
    a = mge_arena_alloc(&arena, 100, 16);
    b = mge_arena_alloc(&arena, 200, 16);
    assert(a != NULL && b != NULL);
    assert(((uintptr_t)a % 16) == 0);
    assert(((uintptr_t)b % 16) == 0);
    assert(mge_arena_alloc(&arena, 4096, 8) == NULL);
    assert(arena.peak >= 300);

    mge_arena_reset(&arena);
    assert(arena.used == 0);
    assert(mge_arena_remaining(&arena) == sizeof(memory));
    printf("arena ok\n");
}

static void test_math_and_culling(void)
{
    mge_vec3 a = mge_vec3_make(1.0f, 0.0f, 0.0f);
    mge_vec3 b = mge_vec3_make(0.0f, 1.0f, 0.0f);
    mge_vec3 c = mge_vec3_cross(a, b);
    mge_aabb box;
    mge_plane planes[1];

    assert(c.z == 1.0f);
    assert(mge_vec3_dot(a, b) == 0.0f);

    box.min = mge_vec3_make(-1.0f, 0.0f, -1.0f);
    box.max = mge_vec3_make(1.0f, 2.0f, 1.0f);

    /* Plano z >= -5: caixa visivel. */
    planes[0].normal = mge_vec3_make(0.0f, 0.0f, 1.0f);
    planes[0].d = 5.0f;
    assert(mge_aabb_visible(&box, planes, 1) == 1);

    /* Plano z >= 5: caixa fora. */
    planes[0].d = -5.0f;
    assert(mge_aabb_visible(&box, planes, 1) == 0);
    printf("math/culling ok\n");
}

static void test_chunks(void)
{
    mge_world_grid grid;
    int cx, cz;
    mge_vec3 viewer = mge_vec3_make(0.0f, 0.0f, 0.0f);
    mge_vec3 moving_east = mge_vec3_make(10.0f, 0.0f, 0.0f);
    float ahead;
    float behind;

    grid.chunk_size = 32.0f;
    grid.detail_radius = 64.0f;
    grid.simple_radius = 160.0f;

    mge_chunk_coords(&grid, 40.0f, -10.0f, &cx, &cz);
    assert(cx == 1 && cz == -1);

    assert(mge_chunk_lod(&grid, 0, 0, viewer) == MGE_LOD_DETAIL);
    assert(mge_chunk_lod(&grid, 3, 0, viewer) == MGE_LOD_SIMPLE);
    assert(mge_chunk_lod(&grid, 20, 0, viewer) == MGE_LOD_HIDDEN);

    ahead = mge_chunk_priority(&grid, 3, 0, viewer, moving_east);
    behind = mge_chunk_priority(&grid, -4, 0, viewer, moving_east);
    assert(ahead < behind);
    printf("chunks ok\n");
}

static void test_stream(void)
{
    mge_stream_queue queue;
    mge_stream_request out;

    mge_stream_init(&queue);
    assert(mge_stream_push(&queue, 10, 1, 50.0f) == 1);
    assert(mge_stream_push(&queue, 11, 1, 10.0f) == 1);
    assert(mge_stream_push(&queue, 11, 1, 5.0f) == 1); /* duplicado */
    assert(queue.count == 2);

    assert(mge_stream_pop(&queue, &out) != NULL);
    assert(out.id == 11);
    assert(mge_stream_pop(&queue, &out) != NULL);
    assert(out.id == 10);
    assert(mge_stream_pop(&queue, &out) == NULL);
    printf("stream ok\n");
}

int main(void)
{
    test_arena();
    test_math_and_culling();
    test_chunks();
    test_stream();
    printf("MGEPS2 core: todos os testes passaram\n");
    return 0;
}
