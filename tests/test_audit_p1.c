/* Regressao da auditoria P1 do nucleo: clipping near/far, camera
 * invalida, heap do A*, transform invalido e fila cheia.
 * Compilar: cc -std=c99 -Wall -Wextra -Werror -O2 -Iinclude
 *   tests/test_audit_p1.c src/camera.c src/mesh.c src/ai.c
 *   src/math3d.c src/render_queue.c -lm -o /tmp/test_audit_p1 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/ai.h"
#include "mgeps2/camera.h"
#include "mgeps2/mesh.h"
#include "mgeps2/render_queue.h"

static int near(float a, float b) { return fabsf(a - b) < 0.001f; }

static int mat_finite(const mge_mat4 *m)
{
    int i;
    for (i = 0; i < 16; i++) {
        if (!isfinite(m->m[i])) return 0;
    }
    return 1;
}

/* Tolerancia pequena: o compilador pode dobrar tanf de constante em
 * tempo de compilacao num lado e nao no outro (diferenca de ulps). */
static int mat_equal(const mge_mat4 *a, const mge_mat4 *b)
{
    int i;
    for (i = 0; i < 16; i++) {
        float scale = fabsf(a->m[i]) > 1.0f ? fabsf(a->m[i]) : 1.0f;
        if (fabsf(a->m[i] - b->m[i]) > 0.00001f * scale) return 0;
    }
    return 1;
}

static mge_vertex vtx(float x, float y, float z, float u, float v,
                      unsigned char r, unsigned char g, unsigned char b)
{
    mge_vertex out;
    out.position = mge_vec3_make(x, y, z);
    out.u = u;
    out.v = v;
    out.r = r;
    out.g = g;
    out.b = b;
    return out;
}

/* Camera na origem olhando -Z, fov 90, aspect 1, near 1, far 10. */
static mge_mat4 test_vp(void)
{
    mge_camera cam;
    mge_mat4 vp;
    cam.position = mge_vec3_make(0.0f, 0.0f, 0.0f);
    cam.target = mge_vec3_make(0.0f, 0.0f, -1.0f);
    cam.fov_y_deg = 90.0f;
    cam.aspect = 1.0f;
    cam.near_z = 1.0f;
    cam.far_z = 10.0f;
    mge_camera_view_projection(&cam, &vp);
    return vp;
}

static void test_clip_inside_identical(void)
{
    mge_mat4 vp = test_vp();
    mge_vertex tri[3];
    mge_clipped_vertex out[MGE_CLIP_MAX_VERTICES];
    int n, i;
    tri[0] = vtx(-1.0f, -1.0f, -2.0f, 0.0f, 0.0f, 255, 0, 0);
    tri[1] = vtx(1.0f, -1.0f, -2.0f, 1.0f, 0.0f, 0, 255, 0);
    tri[2] = vtx(0.0f, 1.0f, -2.0f, 0.5f, 1.0f, 0, 0, 255);
    n = mge_clip_project_triangle(&vp, tri, 600.0f, 600.0f, out);
    assert(n == 3);
    for (i = 0; i < 3; i++) {
        float sx, sy, depth;
        assert(mge_project_vertex(&vp, tri[i].position, 600.0f, 600.0f,
                                  &sx, &sy, &depth));
        /* Identico ao caminho antigo, bit a bit. */
        assert(out[i].x == sx && out[i].y == sy && out[i].depth == depth);
        assert(out[i].world.x == tri[i].position.x);
        assert(out[i].world.y == tri[i].position.y);
        assert(out[i].world.z == tri[i].position.z);
        assert(out[i].u == tri[i].u && out[i].v == tri[i].v);
        assert(out[i].r == tri[i].r && out[i].g == tri[i].g &&
               out[i].b == tri[i].b);
    }
    printf("clip dentro identico ok\n");
}

static void test_clip_crossing_near(void)
{
    mge_mat4 vp = test_vp();
    mge_vertex tri[3];
    mge_clipped_vertex out[MGE_CLIP_MAX_VERTICES];
    int n, i, clipped = 0;
    /* C esta a 0.5 da camera, dentro do near=1: as arestas A-C e
     * B-C cortam o plano z=-1 em t=2/3 a partir de A/B, nos pontos
     * (-1/3,1/3,-1) e (1/3,1/3,-1), tela (200,200) e (400,200). */
    tri[0] = vtx(-1.0f, -1.0f, -2.0f, 0.0f, 0.0f, 255, 0, 0);
    tri[1] = vtx(1.0f, -1.0f, -2.0f, 1.0f, 0.0f, 0, 255, 0);
    tri[2] = vtx(0.0f, 1.0f, -0.5f, 0.5f, 1.0f, 0, 0, 255);
    n = mge_clip_project_triangle(&vp, tri, 600.0f, 600.0f, out);
    assert(n == 4); /* antes: triangulo inteiro sumia */
    for (i = 0; i < n; i++) {
        assert(out[i].depth >= 0.0f && out[i].depth <= 1.0f);
        assert(out[i].world.z <= -0.999f);
        if (out[i].depth < 0.001f) {
            clipped++;
            assert(near(out[i].world.z, -1.0f));
            assert(near(out[i].world.y, 1.0f / 3.0f));
            assert(near(out[i].y, 200.0f));
            assert(near(out[i].v, 2.0f / 3.0f));
            if (out[i].world.x < 0.0f) {
                assert(near(out[i].world.x, -1.0f / 3.0f));
                assert(near(out[i].x, 200.0f));
                assert(near(out[i].u, 1.0f / 3.0f));
                assert(out[i].r == 85 && out[i].g == 0 && out[i].b == 170);
            } else {
                assert(near(out[i].world.x, 1.0f / 3.0f));
                assert(near(out[i].x, 400.0f));
                assert(near(out[i].u, 2.0f / 3.0f));
                assert(out[i].r == 0 && out[i].g == 85 && out[i].b == 170);
            }
        }
    }
    assert(clipped == 2);
    printf("clip cruzando near ok (4 vertices, atributos interpolados)\n");
}

static void test_clip_crossing_far_and_both(void)
{
    mge_mat4 vp = test_vp();
    mge_vertex tri[3];
    mge_clipped_vertex out[MGE_CLIP_MAX_VERTICES];
    int n, i, clipped = 0;
    /* C alem do far=10: cortes em z=-10 com depth 1. */
    tri[0] = vtx(-1.0f, -1.0f, -2.0f, 0.0f, 0.0f, 255, 0, 0);
    tri[1] = vtx(1.0f, -1.0f, -2.0f, 1.0f, 0.0f, 0, 255, 0);
    tri[2] = vtx(0.0f, 10.0f, -20.0f, 0.5f, 1.0f, 0, 0, 255);
    n = mge_clip_project_triangle(&vp, tri, 600.0f, 600.0f, out);
    assert(n == 4);
    for (i = 0; i < n; i++) {
        assert(out[i].world.z >= -10.001f);
        if (out[i].depth > 0.999f) {
            clipped++;
            assert(near(out[i].world.z, -10.0f));
        }
    }
    assert(clipped == 2);

    /* Um vertice antes do near, um dentro, um alem do far: 5. */
    tri[0] = vtx(-1.0f, -1.0f, -0.5f, 0.0f, 0.0f, 255, 0, 0);
    tri[1] = vtx(1.0f, -1.0f, -2.0f, 1.0f, 0.0f, 0, 255, 0);
    tri[2] = vtx(0.0f, 1.0f, -20.0f, 0.5f, 1.0f, 0, 0, 255);
    n = mge_clip_project_triangle(&vp, tri, 600.0f, 600.0f, out);
    assert(n == 5);
    for (i = 0; i < n; i++) {
        assert(out[i].depth >= 0.0f && out[i].depth <= 1.0f);
        assert(out[i].world.z <= -0.999f && out[i].world.z >= -10.001f);
    }
    printf("clip cruzando far e near+far ok (4 e 5 vertices)\n");
}

static void test_clip_outside_and_behind(void)
{
    mge_mat4 vp = test_vp();
    mge_vertex tri[3];
    mge_clipped_vertex out[MGE_CLIP_MAX_VERTICES];
    int n, i;
    /* Totalmente atras da camera. */
    tri[0] = vtx(-1.0f, -1.0f, 2.0f, 0.0f, 0.0f, 1, 2, 3);
    tri[1] = vtx(1.0f, -1.0f, 2.0f, 1.0f, 0.0f, 1, 2, 3);
    tri[2] = vtx(0.0f, 1.0f, 2.0f, 0.5f, 1.0f, 1, 2, 3);
    assert(mge_clip_project_triangle(&vp, tri, 600.0f, 600.0f, out) == 0);
    /* Totalmente antes do near e totalmente alem do far. */
    tri[0].position.z = tri[1].position.z = tri[2].position.z = -0.5f;
    assert(mge_clip_project_triangle(&vp, tri, 600.0f, 600.0f, out) == 0);
    tri[0].position.z = tri[1].position.z = tri[2].position.z = -20.0f;
    assert(mge_clip_project_triangle(&vp, tri, 600.0f, 600.0f, out) == 0);
    /* Um vertice atras da camera, dois na frente: sobra poligono. */
    tri[0] = vtx(-1.0f, -1.0f, -2.0f, 0.0f, 0.0f, 255, 0, 0);
    tri[1] = vtx(1.0f, -1.0f, -2.0f, 1.0f, 0.0f, 0, 255, 0);
    tri[2] = vtx(0.0f, 1.0f, 1.0f, 0.5f, 1.0f, 0, 0, 255);
    n = mge_clip_project_triangle(&vp, tri, 600.0f, 600.0f, out);
    assert(n == 4);
    for (i = 0; i < n; i++) {
        assert(out[i].world.z <= -0.999f);
        assert(isfinite(out[i].x) && isfinite(out[i].y));
    }
    /* Entrada invalida. */
    assert(mge_clip_project_triangle(NULL, tri, 600.0f, 600.0f, out) == 0);
    assert(mge_clip_project_triangle(&vp, NULL, 600.0f, 600.0f, out) == 0);
    assert(mge_clip_project_triangle(&vp, tri, 0.0f, 600.0f, out) == 0);
    assert(mge_clip_project_triangle(&vp, tri, 600.0f, -1.0f, out) == 0);
    printf("clip fora/atras/invalido ok\n");
}

static void test_camera_perspective_invalid(void)
{
    mge_mat4 a, b;
    /* aspect 0/negativo/NaN/inf vira 1. */
    a = mge_mat4_perspective(60.0f, 1.0f, 0.1f, 100.0f);
    b = mge_mat4_perspective(60.0f, 0.0f, 0.1f, 100.0f);
    assert(mat_equal(&a, &b));
    b = mge_mat4_perspective(60.0f, -2.0f, 0.1f, 100.0f);
    assert(mat_equal(&a, &b));
    b = mge_mat4_perspective(60.0f, NAN, 0.1f, 100.0f);
    assert(mat_equal(&a, &b));
    b = mge_mat4_perspective(60.0f, INFINITY, 0.1f, 100.0f);
    assert(mat_equal(&a, &b));
    /* near <= 0 ou nao finito vira 0.1. */
    b = mge_mat4_perspective(60.0f, 1.0f, 0.0f, 100.0f);
    assert(mat_equal(&a, &b));
    b = mge_mat4_perspective(60.0f, 1.0f, -5.0f, 100.0f);
    assert(mat_equal(&a, &b));
    b = mge_mat4_perspective(60.0f, 1.0f, INFINITY, 100.0f);
    assert(mat_equal(&a, &b));
    /* far <= near ou nao finito vira near*100. */
    a = mge_mat4_perspective(60.0f, 1.0f, 2.0f, 200.0f);
    b = mge_mat4_perspective(60.0f, 1.0f, 2.0f, 2.0f);
    assert(mat_equal(&a, &b));
    b = mge_mat4_perspective(60.0f, 1.0f, 2.0f, 1.0f);
    assert(mat_equal(&a, &b));
    b = mge_mat4_perspective(60.0f, 1.0f, 2.0f, NAN);
    assert(mat_equal(&a, &b));
    /* fov fora da faixa e limitado; nao finito vira 60. */
    a = mge_mat4_perspective(1.0f, 1.0f, 0.1f, 100.0f);
    b = mge_mat4_perspective(0.0f, 1.0f, 0.1f, 100.0f);
    assert(mat_equal(&a, &b));
    b = mge_mat4_perspective(-30.0f, 1.0f, 0.1f, 100.0f);
    assert(mat_equal(&a, &b));
    a = mge_mat4_perspective(179.0f, 1.0f, 0.1f, 100.0f);
    b = mge_mat4_perspective(180.0f, 1.0f, 0.1f, 100.0f);
    assert(mat_equal(&a, &b));
    b = mge_mat4_perspective(360.0f, 1.0f, 0.1f, 100.0f);
    assert(mat_equal(&a, &b));
    a = mge_mat4_perspective(60.0f, 1.0f, 0.1f, 100.0f);
    b = mge_mat4_perspective(NAN, 1.0f, 0.1f, 100.0f);
    assert(mat_equal(&a, &b));
    /* Extremos finitos nao geram inf/NaN. */
    a = mge_mat4_perspective(60.0f, 1.0e-30f, 1.0e30f, 1.0e32f);
    assert(mat_finite(&a));
    a = mge_mat4_perspective(60.0f, 1.0e30f, 1.0e-30f, 1.0e30f);
    assert(mat_finite(&a));
    /* Caso valido continua o de sempre: near -> depth 0, far -> 1. */
    {
        float sx, sy, depth;
        a = mge_mat4_perspective(90.0f, 1.0f, 1.0f, 10.0f);
        assert(near(a.m[0], 1.0f) && near(a.m[5], 1.0f));
        assert(mge_project_vertex(&a, mge_vec3_make(0, 0, -1),
                                  600.0f, 600.0f, &sx, &sy, &depth));
        assert(near(depth, 0.0f) && near(sx, 300.0f) && near(sy, 300.0f));
        /* Quase no far (exatamente nele o arredondamento pode por o
         * ndc um ulp alem de 1, e a projecao simples rejeita). */
        assert(mge_project_vertex(&a, mge_vec3_make(0, 0, -9.99f),
                                  600.0f, 600.0f, &sx, &sy, &depth));
        assert(depth > 0.999f && depth <= 1.0f);
    }
    printf("camera perspectiva invalida ok\n");
}

static void assert_orthonormal(const mge_mat4 *m)
{
    mge_vec3 right = mge_vec3_make(m->m[0], m->m[4], m->m[8]);
    mge_vec3 up = mge_vec3_make(m->m[1], m->m[5], m->m[9]);
    mge_vec3 back = mge_vec3_make(m->m[2], m->m[6], m->m[10]);
    assert(mat_finite(m));
    assert(near(mge_vec3_length_sq(right), 1.0f));
    assert(near(mge_vec3_length_sq(up), 1.0f));
    assert(near(mge_vec3_length_sq(back), 1.0f));
    assert(near(mge_vec3_dot(right, up), 0.0f));
    assert(near(mge_vec3_dot(right, back), 0.0f));
    assert(near(mge_vec3_dot(up, back), 0.0f));
}

static void test_camera_look_at_invalid(void)
{
    mge_mat4 a, b;
    mge_vec3 eye = mge_vec3_make(1.0f, 2.0f, 3.0f);
    mge_vec3 up_y = mge_vec3_make(0.0f, 1.0f, 0.0f);
    /* eye == target: mesmo que olhar para -Z. */
    a = mge_mat4_look_at(eye, eye, up_y);
    b = mge_mat4_look_at(eye, mge_vec3_make(1.0f, 2.0f, 2.0f), up_y);
    assert(mat_equal(&a, &b));
    assert_orthonormal(&a);
    /* up paralelo (olhar para cima/baixo) e antiparalelo. */
    a = mge_mat4_look_at(mge_vec3_make(0, 0, 0), mge_vec3_make(0, 10, 0),
                         up_y);
    assert_orthonormal(&a);
    assert(near(a.m[6], -1.0f)); /* back = -fwd = (0,-1,0) */
    a = mge_mat4_look_at(mge_vec3_make(0, 0, 0), mge_vec3_make(0, -10, 0),
                         up_y);
    assert_orthonormal(&a);
    assert(near(a.m[6], 1.0f));
    /* up zero e up nao finito. */
    a = mge_mat4_look_at(mge_vec3_make(0, 0, 5), mge_vec3_make(0, 0, 0),
                         mge_vec3_make(0, 0, 0));
    assert_orthonormal(&a);
    a = mge_mat4_look_at(mge_vec3_make(0, 0, 5), mge_vec3_make(0, 0, 0),
                         mge_vec3_make(NAN, INFINITY, 0));
    assert_orthonormal(&a);
    /* eye/target nao finitos: matriz finita. */
    a = mge_mat4_look_at(mge_vec3_make(NAN, 0, 0),
                         mge_vec3_make(0, INFINITY, 0), up_y);
    assert(mat_finite(&a));
    /* view-projection olhando reto para cima e NULL sem crash. */
    {
        mge_camera cam;
        mge_mat4 vp;
        cam.position = mge_vec3_make(0, 0, 0);
        cam.target = mge_vec3_make(0, 10, 0);
        cam.fov_y_deg = 60.0f;
        cam.aspect = 0.0f; /* invalido de proposito */
        cam.near_z = 0.0f;
        cam.far_z = -1.0f;
        mge_camera_view_projection(&cam, &vp);
        assert(mat_finite(&vp));
        mge_camera_view_projection(NULL, &vp);
        mge_camera_view_projection(&cam, NULL);
    }
    printf("camera look_at invalido ok\n");
}

static void test_transform_fog_invalid(void)
{
    static mge_mesh mesh;
    static mge_world_vertex out[64];
    mge_mat4 model = mge_mat4_identity();
    int n;
    assert(mge_mesh_make_box(&mesh, 4.0f, 4.0f, 4.0f, 255, 255, 255));
    /* Sentinela: em erro, out nao pode ser tocado. */
    out[0].position = mge_vec3_make(12345.0f, 0.0f, 0.0f);
    out[0].fog = 7.0f;
    /* w = 0 para todo vertice: antes devolvia a coordenada local
     * como se fosse a de mundo, com retorno de sucesso. */
    model.m[15] = 0.0f;
    n = mge_mesh_transform_fog(&mesh, &model, mge_vec3_make(0, 0, 0),
                               18.0f, 68.0f, 0, 0, 0, out, 64);
    assert(n == -1);
    assert(out[0].position.x == 12345.0f && out[0].fog == 7.0f);
    /* Matriz com NaN. */
    model = mge_mat4_identity();
    model.m[0] = NAN;
    n = mge_mesh_transform_fog(&mesh, &model, mge_vec3_make(0, 0, 0),
                               18.0f, 68.0f, 0, 0, 0, out, 64);
    assert(n == -1 && out[0].position.x == 12345.0f);
    /* Escala que estoura para inf no resultado. */
    model = mge_mat4_identity();
    model.m[0] = 3.0e38f;
    n = mge_mesh_transform_fog(&mesh, &model, mge_vec3_make(0, 0, 0),
                               18.0f, 68.0f, 0, 0, 0, out, 64);
    assert(n == -1 && out[0].position.x == 12345.0f);
    /* Camera/fog nao finitos e vertex_count corrompido. */
    model = mge_mat4_identity();
    n = mge_mesh_transform_fog(&mesh, &model,
                               mge_vec3_make(NAN, 0, 0),
                               18.0f, 68.0f, 0, 0, 0, out, 64);
    assert(n == -1);
    mesh.vertex_count = MGE_MESH_MAX_VERTICES + 1;
    n = mge_mesh_transform_fog(&mesh, &model, mge_vec3_make(0, 0, 0),
                               18.0f, 68.0f, 0, 0, 0, out, 64);
    assert(n == -1);
    /* Caminho valido continua igual. */
    assert(mge_mesh_make_box(&mesh, 2.0f, 2.0f, 2.0f, 255, 255, 255));
    model.m[12] = 10.0f;
    n = mge_mesh_transform_fog(&mesh, &model, mge_vec3_make(0, 0, 0),
                               18.0f, 68.0f, 0, 0, 0, out, 64);
    assert(n == 24 && out[0].position.x > 8.0f);
    printf("transform invalido sinaliza -1 sem tocar out ok\n");
}

/* Oraculo BFS independente para conferir o A*. */
static int bfs_distance(const mge_ai_grid *grid, mge_ai_cell start,
                        mge_ai_cell goal)
{
    static int dist[MGE_AI_GRID_MAX * MGE_AI_GRID_MAX];
    static int queue[MGE_AI_GRID_MAX * MGE_AI_GRID_MAX];
    static const int step_x[4] = {0, 1, 0, -1};
    static const int step_z[4] = {-1, 0, 1, 0};
    int head = 0, tail = 0, i, w = grid->width;
    for (i = 0; i < w * grid->height; i++) dist[i] = -1;
    if (mge_ai_grid_is_blocked(grid, start.x, start.z) ||
        mge_ai_grid_is_blocked(grid, goal.x, goal.z)) {
        return -1;
    }
    dist[start.z * w + start.x] = 0;
    queue[tail++] = start.z * w + start.x;
    while (head < tail) {
        int cur = queue[head++];
        int cx = cur % w, cz = cur / w, dir;
        if (cur == goal.z * w + goal.x) return dist[cur];
        for (dir = 0; dir < 4; dir++) {
            int nx = cx + step_x[dir], nz = cz + step_z[dir];
            if (mge_ai_grid_is_blocked(grid, nx, nz)) continue;
            if (dist[nz * w + nx] >= 0) continue;
            dist[nz * w + nx] = dist[cur] + 1;
            queue[tail++] = nz * w + nx;
        }
    }
    return -1;
}

static void check_path(const mge_ai_grid *grid, mge_ai_cell start,
                       mge_ai_cell goal)
{
    static mge_ai_cell path[MGE_AI_GRID_MAX * MGE_AI_GRID_MAX];
    int length = 0, expected = bfs_distance(grid, start, goal);
    int found = mge_ai_find_path(grid, start, goal, path,
                                 MGE_AI_GRID_MAX * MGE_AI_GRID_MAX,
                                 &length);
    int i;
    if (expected < 0) {
        assert(!found);
        return;
    }
    assert(found);
    assert(length == expected + 1); /* otimo, igual ao BFS */
    assert(path[0].x == start.x && path[0].z == start.z);
    assert(path[length - 1].x == goal.x && path[length - 1].z == goal.z);
    for (i = 0; i < length; i++) {
        assert(!mge_ai_grid_is_blocked(grid, path[i].x, path[i].z));
        if (i > 0) {
            int dx = path[i].x - path[i - 1].x;
            int dz = path[i].z - path[i - 1].z;
            if (dx < 0) dx = -dx;
            if (dz < 0) dz = -dz;
            assert(dx + dz == 1); /* adjacente, sem teleporte */
        }
    }
}

static void test_ai_heap_stress(void)
{
    static mge_ai_grid grid;
    mge_ai_cell start, goal;
    int seed, x, z, row, side;
    unsigned rng;

    /* Caso minimo com insercao duplicada no heap (mesma celula
     * relaxada 2x antes de fechar), achado por busca exaustiva 4x4. */
    mge_ai_grid_init(&grid, 4, 4, 1.0f, mge_vec3_make(0, 0, 0));
    mge_ai_grid_set_blocked(&grid, 1, 0, 1);
    mge_ai_grid_set_blocked(&grid, 0, 1, 1);
    start.x = 3; start.z = 2;
    goal.x = 0; goal.z = 0;
    check_path(&grid, start, goal);

    /* Grade aberta maxima, canto a canto e start == goal. */
    mge_ai_grid_init(&grid, 64, 64, 1.0f, mge_vec3_make(0, 0, 0));
    start.x = 0; start.z = 0;
    goal.x = 63; goal.z = 63;
    check_path(&grid, start, goal);
    check_path(&grid, start, start);

    /* Serpentina: paredes com fenda alternada, caminho longo. */
    mge_ai_grid_init(&grid, 64, 64, 1.0f, mge_vec3_make(0, 0, 0));
    side = 0;
    for (row = 2; row < 63; row += 2) {
        for (x = 0; x < 64; x++) {
            if (x != (side ? 63 : 0)) {
                mge_ai_grid_set_blocked(&grid, x, row, 1);
            }
        }
        side = !side;
    }
    check_path(&grid, start, goal);

    /* Objetivo cercado: sem caminho, sem estourar nada. */
    mge_ai_grid_init(&grid, 64, 64, 1.0f, mge_vec3_make(0, 0, 0));
    mge_ai_grid_set_blocked(&grid, 62, 63, 1);
    mge_ai_grid_set_blocked(&grid, 63, 62, 1);
    check_path(&grid, start, goal);

    /* Estresse: 300 grades 64x64 pseudoaleatorias deterministicas,
     * densidades variadas, conferidas contra o BFS. */
    for (seed = 0; seed < 300; seed++) {
        int density = 10 + (seed % 5) * 10; /* 10..50% */
        rng = 12345u + (unsigned)seed * 2654435761u;
        mge_ai_grid_init(&grid, 64, 64, 1.0f, mge_vec3_make(0, 0, 0));
        for (z = 0; z < 64; z++) {
            for (x = 0; x < 64; x++) {
                rng = rng * 1664525u + 1013904223u;
                if ((int)((rng >> 8) % 100u) < density) {
                    mge_ai_grid_set_blocked(&grid, x, z, 1);
                }
            }
        }
        mge_ai_grid_set_blocked(&grid, 0, 0, 0);
        mge_ai_grid_set_blocked(&grid, 63, 63, 0);
        check_path(&grid, start, goal);
        /* E no sentido contrario, com outro par de cantos. */
        mge_ai_grid_set_blocked(&grid, 63, 0, 0);
        mge_ai_grid_set_blocked(&grid, 0, 63, 0);
        {
            mge_ai_cell a, b;
            a.x = 63; a.z = 0;
            b.x = 0; b.z = 63;
            check_path(&grid, a, b);
        }
    }

    /* Dimensoes corrompidas na mao: rejeita, nao escreve fora. */
    mge_ai_grid_init(&grid, 64, 64, 1.0f, mge_vec3_make(0, 0, 0));
    grid.width = MGE_AI_GRID_MAX + 1;
    {
        static mge_ai_cell path[16];
        int length = 0;
        assert(!mge_ai_find_path(&grid, start, goal, path, 16, &length));
        grid.width = 0;
        assert(!mge_ai_find_path(&grid, start, goal, path, 16, &length));
    }
    printf("ai heap estresse 64x64 x300 vs BFS ok\n");
}

static void test_render_queue_full(void)
{
    static mge_render_queue q;
    unsigned rng = 999u;
    int i;
    mge_render_queue_init(&q);
    for (i = 0; i < MGE_RENDER_MAX; i++) {
        mge_draw_item it;
        memset(&it, 0, sizeof(it));
        rng = rng * 1664525u + 1013904223u;
        it.mesh_id = i;
        it.texture_id = (int)((rng >> 8) % 8u);
        it.material_id = (int)((rng >> 16) % 4u);
        it.depth = (float)((rng >> 4) % 14000u) / 100.0f;
        it.transparent = (i % 16 == 0);
        it.alpha = it.transparent ? 0x40 : 0x80;
        assert(mge_render_queue_push(&q, it));
    }
    mge_render_queue_sort(&q);
    assert(q.count == MGE_RENDER_MAX);
    for (i = 1; i < q.count; i++) {
        const mge_draw_item *prev = &q.items[i - 1];
        const mge_draw_item *cur = &q.items[i];
        assert(prev->transparent <= cur->transparent);
        if (!cur->transparent &&
            prev->material_id == cur->material_id &&
            prev->texture_id == cur->texture_id) {
            assert(cur->depth >= prev->depth);
        }
        if (cur->transparent && prev->transparent) {
            assert(cur->depth <= prev->depth);
        }
    }
    printf("render queue cheia ordenada ok\n");
}

int main(void)
{
    test_clip_inside_identical();
    test_clip_crossing_near();
    test_clip_crossing_far_and_both();
    test_clip_outside_and_behind();
    test_camera_perspective_invalid();
    test_camera_look_at_invalid();
    test_transform_fog_invalid();
    test_ai_heap_stress();
    test_render_queue_full();
    printf("MGEPS2 audit P1: todos os testes passaram\n");
    return 0;
}
