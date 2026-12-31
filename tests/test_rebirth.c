#include "mgeps2/rebirth.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;
#define CHECK(cond) do { \
    if (!(cond)) { \
        printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

static rb_vertex vtx(float x, float y, float z)
{
    rb_vertex v;
    memset(&v, 0, sizeof(v));
    v.pos = mge_vec3_make(x, y, z);
    v.normal = mge_vec3_make(0.0f, 1.0f, 0.0f);
    v.u = x * 0.1f;
    v.v = z * 0.1f;
    v.r = 100.0f + 40.0f * x; /* atributo afim da posicao */
    v.g = 80.0f + 30.0f * z;
    v.b = 60.0f;
    v.a = 128.0f;
    v.ao = 1.0f;
    return v;
}

int main(void)
{
    /* Iluminacao: normal p/ cima tem difuso cheio (regressao do
     * bug broadcast: nx=0 nao pode zerar o difuso). */
    {
        unsigned char r, g, b, r2, g2, b2;
        rb_shade_rgb(100, 150, 80, 0.0f, 1.0f, 0.0f, 1.0f, &r, &g, &b);
        CHECK(r > 80 && g > 110); /* claro, nao escuro */
        rb_shade_rgb(100, 150, 80, 0.0f, -1.0f, 0.0f, 1.0f, &r2, &g2, &b2);
        CHECK(r2 < r && g2 < g); /* face p/ baixo mais escura */
        rb_shade_rgb(255, 255, 255, 0.65f, 0.60f, 0.47f, 1.0f, &r, &g, &b);
        CHECK(r == 255); /* caps/clamp */
    }
    /* Fog: fronteiras 15/70 m e smoothstep. */
    CHECK(rb_fog_factor(225.0f) == 0.0f);
    CHECK(rb_fog_factor(4900.0f) == 1.0f);
    CHECK(rb_fog_factor(10000.0f) == 1.0f);
    {
        float mid = rb_fog_factor(2562.5f);
        CHECK(mid > 0.49f && mid < 0.51f);
        unsigned char r = 0, g = 0, b = 0;
        rb_apply_fog(&r, &g, &b, 1.0f);
        CHECK(r == 192 && g == 206 && b == 218);
    }
    /* Clipping: plano z >= -5 (near), triangulo cruzando. */
    {
        mge_plane near_plane = { { 0.0f, 0.0f, 1.0f }, 5.0f };
        rb_vertex tri[3] = { vtx(-1, 0, -10), vtx(1, 0, 0), vtx(0, 1, 0) };
        rb_vertex out[RB_CLIP_MAX_OUT];
        int n, i;
        CHECK(rb_classify_triangle(&near_plane, 1, tri) == 2);
        n = rb_clip_triangle(&near_plane, 1, tri, out);
        CHECK(n == 4);
        for (i = 0; i < n; i++) {
            CHECK(out[i].pos.z >= -5.001f);
            /* atributo afim preservado no corte */
            CHECK(fabsf(out[i].r - (100.0f + 40.0f * out[i].pos.x)) < 0.01f);
            CHECK(fabsf(out[i].g - (80.0f + 30.0f * out[i].pos.z)) < 0.01f);
            CHECK(fabsf(out[i].u - out[i].pos.x * 0.1f) < 0.001f);
        }
        /* totalmente fora / dentro / invalido */
        {
            rb_vertex fora[3] = { vtx(0,0,-10), vtx(1,0,-10), vtx(0,1,-10) };
            rb_vertex dentro[3] = { vtx(0,0,0), vtx(1,0,0), vtx(0,1,0) };
            rb_vertex nan_tri[3] = { vtx(0,0,0), vtx(1,0,0), vtx(0,1,0) };
            nan_tri[0].pos.x = NAN;
            CHECK(rb_classify_triangle(&near_plane, 1, fora) == 0);
            CHECK(rb_clip_triangle(&near_plane, 1, fora, out) == 0);
            CHECK(rb_classify_triangle(&near_plane, 1, dentro) == 1);
            CHECK(rb_clip_triangle(&near_plane, 1, dentro, out) == 3);
            CHECK(rb_classify_triangle(&near_plane, 1, nan_tri) == -1);
            CHECK(rb_clip_triangle(&near_plane, 1, nan_tri, out) == -1);
        }
    }
    /* Coletor: leque, stats e estouro explicito sem anexar parcial. */
    {
        rb_vertex storage[12];
        rb_batch batch;
        mge_plane near_plane = { { 0.0f, 0.0f, 1.0f }, 5.0f };
        rb_vertex cruza[3] = { vtx(-1,0,-10), vtx(1,0,0), vtx(0,1,0) };
        rb_vertex dentro[3] = { vtx(0,0,0), vtx(1,0,0), vtx(0,1,0) };
        rb_batch_init(&batch, storage, 12, 7, 0);
        CHECK(rb_batch_triangle(&batch, &near_plane, 1, cruza) == 2);
        CHECK(batch.count == 6);
        CHECK(batch.stats.triangles_clipped == 1);
        CHECK(rb_batch_triangle(&batch, &near_plane, 1, dentro) == 1);
        CHECK(batch.count == 9);
        CHECK(rb_batch_triangle(&batch, &near_plane, 1, cruza) == -1);
        CHECK(batch.count == 9); /* nada parcial anexado */
        CHECK(batch.stats.overflow_errors == 1);
    }
    /* Ordenacao transparente: longe primeiro. */
    {
        rb_vertex storage[6];
        rb_batch batch;
        rb_vertex perto[3] = { vtx(0,0,1), vtx(1,0,1), vtx(0,1,1) };
        rb_vertex longe[3] = { vtx(0,0,50), vtx(1,0,50), vtx(0,1,50) };
        rb_batch_init(&batch, storage, 6, 0, 1);
        CHECK(rb_batch_triangle(&batch, NULL, 0, perto) == 1);
        CHECK(rb_batch_triangle(&batch, NULL, 0, longe) == 1);
        CHECK(rb_batch_sort_transparent(&batch,
              mge_vec3_make(0, 0, 0)) == 0);
        CHECK(batch.verts[0].pos.z == 50.0f);
        CHECK(batch.verts[3].pos.z == 1.0f);
    }
    /* Percentil de frame time. */
    {
        float samples[5] = { 10.0f, 20.0f, 30.0f, 40.0f, 100.0f };
        CHECK(rb_frame_percentile(samples, 5, 50.0f) == 30.0f);
        CHECK(rb_frame_percentile(samples, 5, 100.0f) == 100.0f);
        CHECK(rb_frame_percentile(samples, 0, 95.0f) == -1.0f);
    }
    if (failures) {
        printf("test_rebirth: %d falhas\n", failures);
        return 1;
    }
    printf("test_rebirth: OK\n");
    return 0;
}
