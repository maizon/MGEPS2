#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/camera.h"
#include "mgeps2/collision.h"
#include "mgeps2/entity.h"
#include "mgeps2/input.h"
#include "mgeps2/mesh.h"
#include "mgeps2/profiler.h"
#include "mgeps2/render_queue.h"
#include "mgeps2/vram.h"

static int near(float a, float b) { return fabsf(a - b) < 0.001f; }

static void test_camera(void)
{
    mge_camera cam;
    mge_mat4 vp;
    mge_plane planes[6];
    mge_vec3 ndc;
    mge_aabb front, behind;

    cam.position = mge_vec3_make(0.0f, 0.0f, 0.0f);
    cam.target = mge_vec3_make(0.0f, 0.0f, -1.0f);
    cam.fov_y_deg = 60.0f;
    cam.aspect = 4.0f / 3.0f;
    cam.near_z = 0.1f;
    cam.far_z = 200.0f;
    mge_camera_view_projection(&cam, &vp);

    assert(mge_mat4_transform_point(&vp, mge_vec3_make(0, 0, -10), &ndc));
    assert(near(ndc.x, 0.0f) && near(ndc.y, 0.0f));
    assert(ndc.z > -1.0f && ndc.z < 1.0f);

    mge_frustum_from_view_projection(&vp, planes);
    front.min = mge_vec3_make(-1, -1, -12);
    front.max = mge_vec3_make(1, 1, -8);
    behind.min = mge_vec3_make(-1, -1, 8);
    behind.max = mge_vec3_make(1, 1, 12);
    assert(mge_aabb_visible(&front, planes, 6));
    assert(!mge_aabb_visible(&behind, planes, 6));
    printf("camera ok\n");
}

static void test_collision(void)
{
    mge_aabb wall = { { 2, 0, -1 }, { 3, 3, 1 } };
    mge_aabb player = { { 1.8f, 0, -0.3f }, { 2.2f, 1.8f, 0.3f } };
    float t = 0.0f;
    int hit = 0;
    mge_vec3 push;

    assert(mge_aabb_overlap(&player, &wall));
    assert(mge_sphere_aabb_overlap(mge_vec3_make(1.5f, 1, 0), 0.6f, &wall));
    assert(!mge_sphere_aabb_overlap(mge_vec3_make(0, 1, 0), 0.5f, &wall));
    assert(mge_ray_aabb(mge_vec3_make(0, 1, 0), mge_vec3_make(1, 0, 0), &wall, &t));
    assert(near(t, 2.0f));
    assert(!mge_ray_aabb(mge_vec3_make(0, 5, 0), mge_vec3_make(1, 0, 0), &wall, &t));

    push = mge_aabb_resolve_xz(player, &wall, &hit);
    assert(hit && push.x < 0.0f && near(push.z, 0.0f));
    printf("collision ok\n");
}

static void test_render_queue(void)
{
    static mge_render_queue queue;
    mge_draw_item item;
    memset(&item, 0, sizeof(item));
    mge_render_queue_init(&queue);

    item.mesh_id = 1; item.texture_id = 7; item.depth = 50; item.transparent = 0;
    assert(mge_render_queue_push(&queue, item));
    item.mesh_id = 2; item.texture_id = 3; item.depth = 90;
    assert(mge_render_queue_push(&queue, item));
    item.mesh_id = 3; item.texture_id = 7; item.depth = 10;
    assert(mge_render_queue_push(&queue, item));
    item.mesh_id = 4; item.texture_id = 1; item.depth = 5; item.transparent = 1;
    assert(mge_render_queue_push(&queue, item));

    mge_render_queue_sort(&queue);
    assert(queue.items[0].mesh_id == 2); /* textura 3 primeiro */
    assert(queue.items[1].mesh_id == 3); /* textura 7, mais perto */
    assert(queue.items[2].mesh_id == 1);
    assert(queue.items[3].mesh_id == 4); /* transparente por ultimo */
    printf("render queue ok\n");
}

static void test_vram(void)
{
    static mge_vram vram;
    int start;
    mge_vram_init(&vram);
    assert(mge_vram_free_bytes(&vram) == MGE_VRAM_TOTAL_BYTES);

    start = mge_vram_allocate(&vram, 1, 512 * 1024);
    assert(start == 0);
    assert(mge_vram_allocate(&vram, 2, 4 * 1024 * 1024) == -1);
    assert(mge_vram_allocate(&vram, 2, 1024 * 1024) > 0);
    mge_vram_free(&vram, 1);
    assert(mge_vram_largest_free_bytes(&vram) >= 2 * 1024 * 1024);
    printf("vram ok\n");
}

static void test_input(void)
{
    mge_input input;
    mge_input_init(&input);
    mge_input_update(&input, MGE_BTN_CROSS, 0.05f, -1.0f, 0.0f, 0.0f);
    assert(mge_input_pressed(&input, MGE_BTN_CROSS));
    assert(mge_input_held(&input, MGE_BTN_CROSS));
    assert(near(input.lx, 0.0f));   /* zona morta */
    assert(near(input.ly, -1.0f));
    mge_input_update(&input, MGE_BTN_CROSS, 0.0f, 0.0f, 0.0f, 0.0f);
    assert(!mge_input_pressed(&input, MGE_BTN_CROSS));
    mge_input_update(&input, 0, 0.0f, 0.0f, 0.0f, 0.0f);
    assert(mge_input_released(&input, MGE_BTN_CROSS));
    printf("input ok\n");
}

static void test_profiler(void)
{
    mge_profiler profiler;
    mge_profiler_init(&profiler);
    mge_profiler_record(&profiler, "render", 10.0f);
    mge_profiler_record(&profiler, "render", 14.0f);
    mge_profiler_record(&profiler, "stream", 4.0f);
    assert(near(mge_profiler_total_average_ms(&profiler), 16.0f));
    assert(!mge_profiler_over_budget(&profiler));
    mge_profiler_record(&profiler, "fisica", 30.0f);
    assert(mge_profiler_over_budget(&profiler));
    printf("profiler ok\n");
}

static void test_entity(void)
{
    static mge_entity_pool pool;
    mge_entity_handle a, b;
    mge_entity *entity;
    mge_entity_pool_init(&pool);

    a = mge_entity_spawn(&pool, 1, mge_vec3_make(0, 0, 0));
    assert(a.index >= 0 && pool.alive_count == 1);
    entity = mge_entity_get(&pool, a);
    assert(entity != NULL);
    entity->velocity = mge_vec3_make(10.0f, 0.0f, 0.0f);
    mge_entity_integrate(&pool, 0.5f);
    assert(near(mge_entity_get(&pool, a)->position.x, 5.0f));

    assert(mge_entity_kill(&pool, a));
    assert(mge_entity_get(&pool, a) == NULL);
    b = mge_entity_spawn(&pool, 2, mge_vec3_make(1, 1, 1));
    assert(mge_entity_get(&pool, a) == NULL); /* handle velho nao revive */
    assert(mge_entity_get(&pool, b) != NULL);
    printf("entity ok\n");
}

static void test_mesh(void)
{
    static mge_mesh cube;
    mge_aabb bounds;
    unsigned char tex[64 * 64 * 4];
    unsigned char r = 200, g = 0, b = 0;
    mge_camera cam;
    mge_mat4 vp;
    float sx, sy, depth;

    assert(mge_mesh_make_cube(&cube, 2.0f));
    assert(cube.vertex_count == 24 && cube.index_count == 36);
    bounds = mge_mesh_bounds(&cube);
    assert(near(bounds.min.x, -1.0f) && near(bounds.max.z, 1.0f));
    assert(!mge_mesh_add_triangle(&cube, 0, 1, 999));

    assert(near(mge_fog_factor(0.0f, 4.0f, 9.0f), 0.0f));
    assert(near(mge_fog_factor(20.0f, 4.0f, 9.0f), 1.0f));
    mge_fog_apply(&r, &g, &b, 1.0f, 10, 20, 30);
    assert(r == 10 && g == 20 && b == 30);

    mge_texture_checker(tex, 64, 64, 8, 255, 255, 255, 0, 0, 0);
    assert(tex[0] == 255 && tex[8 * 4] == 0);

    cam.position = mge_vec3_make(0, 0, 5);
    cam.target = mge_vec3_make(0, 0, 0);
    cam.fov_y_deg = 55.0f;
    cam.aspect = 512.0f / 448.0f;
    cam.near_z = 0.1f;
    cam.far_z = 100.0f;
    mge_camera_view_projection(&cam, &vp);
    assert(mge_project_vertex(&vp, mge_vec3_make(0, 0, 0),
                              512, 448, &sx, &sy, &depth));
    assert(near(sx, 256.0f) && near(sy, 224.0f));
    assert(!mge_project_vertex(&vp, mge_vec3_make(0, 0, 10),
                               512, 448, &sx, &sy, &depth));
    printf("mesh ok\n");
}

int main(void)
{
    test_camera();
    test_collision();
    test_render_queue();
    test_vram();
    test_input();
    test_profiler();
    test_entity();
    test_mesh();
    printf("MGEPS2 systems: todos os testes passaram\n");
    return 0;
}
