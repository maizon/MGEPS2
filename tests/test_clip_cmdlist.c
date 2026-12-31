#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/clip.h"
#include "mgeps2/cmdlist.h"

static int checks;

#define CHECK(cond)                                                     \
    do {                                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            printf("FALHOU linha %d: %s\n", __LINE__, #cond);           \
            return 1;                                                   \
        }                                                               \
    } while (0)

static int near_f(float a, float b)
{
    return fabsf(a - b) < 1e-4f;
}

/* Atributos como funcao afim da posicao: no corte, o atributo
 * interpolado tem de continuar batendo com a posicao interpolada. */
static mge_gclip_vertex vtx(float x, float y, float z)
{
    mge_gclip_vertex v;
    v.position.x = x;
    v.position.y = y;
    v.position.z = z;
    v.normal.x = 0.1f + x * 0.2f;
    v.normal.y = 0.5f + y * 0.1f;
    v.normal.z = -0.2f + z * 0.05f;
    v.u = x * 0.25f + 0.5f;
    v.v = y * 0.25f + 0.5f;
    v.r = 100.0f + 40.0f * x;
    v.g = 100.0f + 40.0f * y;
    v.b = 100.0f - 20.0f * z;
    v.a = 200.0f;
    v.fog = -z * 0.1f;
    return v;
}

static float tri_area_3d(mge_gclip_vertex a, mge_gclip_vertex b,
                         mge_gclip_vertex c)
{
    float ux = b.position.x - a.position.x;
    float uy = b.position.y - a.position.y;
    float uz = b.position.z - a.position.z;
    float vx = c.position.x - a.position.x;
    float vy = c.position.y - a.position.y;
    float vz = c.position.z - a.position.z;
    float cx = uy * vz - uz * vy;
    float cy = uz * vx - ux * vz;
    float cz = ux * vy - uy * vx;
    return 0.5f * sqrtf(cx * cx + cy * cy + cz * cz);
}

static float poly_area_3d(const mge_gclip_vertex *p, int n)
{
    float area = 0.0f;
    int i;
    for (i = 1; i + 1 < n; i++) {
        area += tri_area_3d(p[0], p[i], p[i + 1]);
    }
    return area;
}

static float signed_area_xy(const mge_gclip_vertex *p, int n)
{
    float s = 0.0f;
    int i;
    for (i = 0; i < n; i++) {
        int j = (i + 1) % n;
        s += p[i].position.x * p[j].position.y -
             p[j].position.x * p[i].position.y;
    }
    return 0.5f * s;
}

/* Near em z = -1 (visivel: z <= -1), far em z = -10. */
static mge_plane near_plane(void)
{
    mge_plane p;
    p.normal.x = 0.0f; p.normal.y = 0.0f; p.normal.z = -1.0f;
    p.d = -1.0f;
    return p;
}

static mge_plane far_plane(void)
{
    mge_plane p;
    p.normal.x = 0.0f; p.normal.y = 0.0f; p.normal.z = 1.0f;
    p.d = 10.0f;
    return p;
}

static int test_clip_near_quad(void)
{
    mge_plane planes[2];
    mge_gclip_vertex tri[3];
    mge_gclip_vertex out[MGE_GCLIP_MAX_OUTPUT];
    mge_gclip_stats st;
    int n, i, cuts;
    float removed, kept, whole;

    planes[0] = near_plane();
    planes[1] = far_plane();
    tri[0] = vtx(-1.0f, -1.0f, -0.5f); /* atras do near */
    tri[1] = vtx(1.0f, -1.0f, -2.0f);
    tri[2] = vtx(0.0f, 1.0f, -2.0f);

    CHECK(mge_gclip_classify_triangle(planes, 2, tri) == 2);
    n = mge_gclip_triangle(planes, 2, tri, out, &st);
    CHECK(n == 4); /* triangulo cruzando near vira quad */
    CHECK(st.vertices_in == 3 && st.vertices_out == 4);
    CHECK(st.cut_vertices == 2 && st.planes_clipped == 1);
    CHECK(!st.fully_inside && !st.fully_outside);

    cuts = 0;
    for (i = 0; i < n; i++) {
        CHECK(out[i].position.z <= -1.0f + 1e-5f);
        CHECK(out[i].position.z >= -10.0f - 1e-5f);
        /* Interpolacao coerente em todo vertice de saida. */
        CHECK(near_f(out[i].normal.x,
                     0.1f + out[i].position.x * 0.2f));
        CHECK(near_f(out[i].normal.y,
                     0.5f + out[i].position.y * 0.1f));
        CHECK(near_f(out[i].normal.z,
                     -0.2f + out[i].position.z * 0.05f));
        CHECK(near_f(out[i].u, out[i].position.x * 0.25f + 0.5f));
        CHECK(near_f(out[i].v, out[i].position.y * 0.25f + 0.5f));
        CHECK(near_f(out[i].r, 100.0f + 40.0f * out[i].position.x));
        CHECK(near_f(out[i].g, 100.0f + 40.0f * out[i].position.y));
        CHECK(near_f(out[i].b, 100.0f - 20.0f * out[i].position.z));
        CHECK(near_f(out[i].fog, -out[i].position.z * 0.1f));
        if (near_f(out[i].position.z, -1.0f)) {
            cuts++;
        }
    }
    CHECK(cuts == 2);
    /* Winding preservado. */
    CHECK(signed_area_xy(tri, 3) * signed_area_xy(out, n) > 0.0f);

    /* Area: mantida + removida (triangulo do vertice cortado com os
     * dois pontos de corte) ~= area original. */
    whole = tri_area_3d(tri[0], tri[1], tri[2]);
    kept = poly_area_3d(out, n);
    {
        mge_gclip_vertex c[2];
        int k = 0;
        for (i = 0; i < n; i++) {
            if (near_f(out[i].position.z, -1.0f)) {
                c[k++] = out[i];
            }
        }
        removed = tri_area_3d(tri[0], c[0], c[1]);
    }
    CHECK(kept > 0.0f && kept < whole);
    CHECK(fabsf(kept + removed - whole) < 1e-3f);
    printf("clip near->quad ok (area %.4f de %.4f)\n", kept, whole);
    return 0;
}

static int test_clip_inside_outside(void)
{
    mge_plane planes[2];
    mge_gclip_vertex tri[3];
    mge_gclip_vertex out[MGE_GCLIP_MAX_OUTPUT];
    mge_gclip_stats st;
    int n, i;

    planes[0] = near_plane();
    planes[1] = far_plane();

    tri[0] = vtx(-1.0f, -1.0f, -2.0f);
    tri[1] = vtx(1.0f, -1.0f, -3.0f);
    tri[2] = vtx(0.0f, 1.0f, -2.0f);
    CHECK(mge_gclip_classify_triangle(planes, 2, tri) == 1);
    n = mge_gclip_triangle(planes, 2, tri, out, &st);
    CHECK(n == 3 && st.fully_inside && st.cut_vertices == 0);
    for (i = 0; i < 3; i++) {
        CHECK(memcmp(&out[i], &tri[i], sizeof(tri[i])) == 0);
    }

    /* Totalmente atras do near. */
    tri[0] = vtx(-1.0f, -1.0f, -0.5f);
    tri[1] = vtx(1.0f, -1.0f, -0.2f);
    tri[2] = vtx(0.0f, 1.0f, -0.9f);
    CHECK(mge_gclip_classify_triangle(planes, 2, tri) == 0);
    n = mge_gclip_triangle(planes, 2, tri, out, &st);
    CHECK(n == 0 && st.fully_outside && st.vertices_out == 0);

    /* Totalmente alem do far. */
    tri[0] = vtx(-1.0f, -1.0f, -20.0f);
    tri[1] = vtx(1.0f, -1.0f, -30.0f);
    tri[2] = vtx(0.0f, 1.0f, -20.0f);
    CHECK(mge_gclip_classify_triangle(planes, 2, tri) == 0);
    CHECK(mge_gclip_triangle(planes, 2, tri, out, NULL) == 0);

    /* Cruzando o far: tambem vira quad, preso em z >= -10. */
    tri[0] = vtx(0.0f, 1.0f, -20.0f);
    tri[1] = vtx(-1.0f, -1.0f, -2.0f);
    tri[2] = vtx(1.0f, -1.0f, -2.0f);
    n = mge_gclip_triangle(planes, 2, tri, out, NULL);
    CHECK(n == 4);
    for (i = 0; i < n; i++) {
        CHECK(out[i].position.z >= -10.0f - 1e-5f);
    }

    /* Sem planos: copia atraves. Vertice sobre o plano: dentro. */
    tri[0] = vtx(0.0f, 0.0f, -1.0f);
    tri[1] = vtx(1.0f, 0.0f, -2.0f);
    tri[2] = vtx(0.0f, 1.0f, -2.0f);
    CHECK(mge_gclip_triangle(NULL, 0, tri, out, NULL) == 3);
    CHECK(mge_gclip_classify_triangle(planes, 2, tri) == 1);
    CHECK(mge_gclip_triangle(planes, 2, tri, out, NULL) == 3);
    printf("clip dentro/fora/far ok\n");
    return 0;
}

static int test_clip_frustum_box(void)
{
    /* Caixa [-1,1]^3 como frustum de 6 planos; triangulo grande
     * cruzando varias faces: saida <= 9 e dentro de todos. */
    mge_plane planes[6];
    mge_gclip_vertex tri[3];
    mge_gclip_vertex out[MGE_GCLIP_MAX_OUTPUT];
    int n, i, p;
    const float nx[6] = {1, -1, 0, 0, 0, 0};
    const float ny[6] = {0, 0, 1, -1, 0, 0};
    const float nz[6] = {0, 0, 0, 0, 1, -1};

    for (i = 0; i < 6; i++) {
        planes[i].normal.x = nx[i];
        planes[i].normal.y = ny[i];
        planes[i].normal.z = nz[i];
        planes[i].d = 1.0f;
    }
    tri[0] = vtx(-3.0f, -3.0f, 0.0f);
    tri[1] = vtx(3.0f, -3.0f, 0.0f);
    tri[2] = vtx(0.0f, 3.0f, 0.0f);
    n = mge_gclip_triangle(planes, 6, tri, out, NULL);
    CHECK(n >= 3 && n <= 9);
    for (i = 0; i < n; i++) {
        for (p = 0; p < 6; p++) {
            float d = planes[p].normal.x * out[i].position.x +
                      planes[p].normal.y * out[i].position.y +
                      planes[p].normal.z * out[i].position.z + planes[p].d;
            CHECK(d >= -1e-5f);
        }
    }
    /* Poligono generico: quad cruzando o near. */
    {
        mge_plane np = near_plane();
        mge_gclip_vertex quad[4];
        quad[0] = vtx(-1.0f, -1.0f, -0.5f);
        quad[1] = vtx(1.0f, -1.0f, -0.5f);
        quad[2] = vtx(1.0f, 1.0f, -2.0f);
        quad[3] = vtx(-1.0f, 1.0f, -2.0f);
        n = mge_gclip_polygon(&np, 1, quad, 4, out, NULL);
        CHECK(n == 4);
        for (i = 0; i < n; i++) {
            CHECK(out[i].position.z <= -1.0f + 1e-5f);
        }
    }
    printf("clip frustum 6 planos + poligono ok (%d verts)\n", n);
    return 0;
}

static int test_clip_degenerate_nan(void)
{
    mge_plane planes[1];
    mge_gclip_vertex tri[3];
    mge_gclip_vertex out[MGE_GCLIP_MAX_OUTPUT];

    planes[0] = near_plane();

    /* Vertice repetido: degenera p/ menos de 3 distintos -> 0. */
    tri[0] = vtx(0.0f, 0.0f, -2.0f);
    tri[1] = vtx(0.0f, 0.0f, -2.0f);
    tri[2] = vtx(1.0f, 1.0f, -2.0f);
    CHECK(mge_gclip_triangle(planes, 1, tri, out, NULL) == 0);

    /* Colinear dentro: preservado, area zero (emissor descarta). */
    tri[0] = vtx(-1.0f, 0.0f, -2.0f);
    tri[1] = vtx(0.0f, 0.0f, -2.0f);
    tri[2] = vtx(1.0f, 0.0f, -2.0f);
    CHECK(mge_gclip_triangle(planes, 1, tri, out, NULL) == 3);
    CHECK(poly_area_3d(out, 3) < 1e-6f);

    /* NaN/inf em posicao, atributo e plano: rejeitado com -1. */
    tri[0] = vtx(0.0f, 0.0f, -2.0f);
    tri[1] = vtx(1.0f, 0.0f, -2.0f);
    tri[2] = vtx(0.0f, 1.0f, -2.0f);
    tri[1].position.x = NAN;
    CHECK(mge_gclip_triangle(planes, 1, tri, out, NULL) == -1);
    tri[1] = vtx(1.0f, 0.0f, -2.0f);
    tri[1].normal.y = NAN;
    CHECK(mge_gclip_triangle(planes, 1, tri, out, NULL) == -1);
    CHECK(mge_gclip_classify_triangle(planes, 1, tri) == -1);
    tri[1] = vtx(1.0f, 0.0f, -2.0f);
    tri[2].u = INFINITY;
    CHECK(mge_gclip_triangle(planes, 1, tri, out, NULL) == -1);
    tri[2] = vtx(0.0f, 1.0f, -2.0f);
    planes[0].d = NAN;
    CHECK(mge_gclip_triangle(planes, 1, tri, out, NULL) == -1);
    planes[0] = near_plane();
    planes[0].normal.z = 0.0f; /* normal zero */
    CHECK(mge_gclip_triangle(planes, 1, tri, out, NULL) == -1);
    CHECK(mge_gclip_classify_triangle(planes, 1, tri) == -1);

    planes[0] = near_plane();
    CHECK(mge_gclip_triangle(planes, 1, NULL, out, NULL) == -1);
    CHECK(mge_gclip_triangle(planes, 1, tri, NULL, NULL) == -1);
    CHECK(mge_gclip_triangle(NULL, 1, tri, out, NULL) == -1);
    CHECK(mge_gclip_triangle(planes, -1, tri, out, NULL) == -1);
    CHECK(mge_gclip_polygon(planes, 1, tri, 2, out, NULL) == -1);
    printf("clip degenerados/NaN ok\n");
    return 0;
}

/* Buffers alinhados a 16 sem C11: uniao com double. */
typedef union {
    unsigned char bytes[256];
    double align;
} aligned_buf;

static int test_cmdlist_alternation(void)
{
    static aligned_buf b0, b1;
    mge_cmdlist cl;
    unsigned int opcode;
    const unsigned char *payload;
    int len, i;
    unsigned char snap[8];

    CHECK(mge_cmdlist_init(&cl, b0.bytes, b1.bytes, 256) == 1);
    CHECK(cl.building == 0 && cl.drawing == -1);
    CHECK(mge_cmdlist_drawing_count(&cl) == -1); /* nada desenha ainda */

    /* Frame 1: 3 comandos FIFO. Sem vblank, drawing nao muda. */
    CHECK(mge_cmdlist_push(&cl, 10, "AAAA", 4) == 1);
    CHECK(mge_cmdlist_push(&cl, 11, "BBBBBBBB", 8) == 1);
    CHECK(mge_cmdlist_push(&cl, 12, NULL, 0) == 1);
    CHECK(mge_cmdlist_drawing_count(&cl) == -1);

    CHECK(mge_cmdlist_vblank(&cl) == 80); /* 32+32+16 */
    CHECK(cl.drawing == 0 && cl.building == 1);
    CHECK(mge_cmdlist_drawing_count(&cl) == 3);
    for (i = 0; i < 3; i++) {
        CHECK(mge_cmdlist_drawing_get(&cl, i, &opcode, &payload, &len) == 1);
        CHECK(opcode == (unsigned int)(10 + i));
    }
    CHECK(mge_cmdlist_drawing_get(&cl, 1, &opcode, &payload, &len) == 1);
    CHECK(len == 8 && memcmp(payload, "BBBBBBBB", 8) == 0);
    memcpy(snap, payload, 8);
    CHECK(mge_cmdlist_drawing_get(&cl, 3, &opcode, &payload, &len) == 0);
    CHECK(mge_cmdlist_drawing_get(&cl, -1, &opcode, &payload, &len) == 0);

    /* Frame 2 entra na outra lista sem tocar a que desenha. */
    CHECK(mge_cmdlist_push(&cl, 20, "CCCCCCCCCCCCCCCC", 16) == 1);
    CHECK(mge_cmdlist_push(&cl, 21, "DDDD", 4) == 1);
    CHECK(mge_cmdlist_drawing_count(&cl) == 3);
    CHECK(mge_cmdlist_drawing_get(&cl, 1, &opcode, &payload, &len) == 1);
    CHECK(opcode == 11 && memcmp(payload, snap, 8) == 0);

    CHECK(mge_cmdlist_vblank(&cl) == 32 + 32);
    CHECK(cl.drawing == 1 && cl.building == 0);
    CHECK(mge_cmdlist_drawing_count(&cl) == 2);
    CHECK(mge_cmdlist_drawing_get(&cl, 0, &opcode, &payload, &len) == 1);
    CHECK(opcode == 20 && len == 16);
    CHECK(mge_cmdlist_drawing_get(&cl, 1, &opcode, &payload, &len) == 1);
    CHECK(opcode == 21 && memcmp(payload, "DDDD", 4) == 0);

    /* Vblank sem push: frame vazio, alternancia continua. */
    CHECK(mge_cmdlist_vblank(&cl) == 0);
    CHECK(mge_cmdlist_drawing_count(&cl) == 0);
    CHECK(cl.building == 1 && cl.drawing == 0);
    printf("cmdlist alternancia/vblank/FIFO ok\n");
    return 0;
}

static int test_cmdlist_budget_overflow(void)
{
    static aligned_buf b0, b1;
    mge_cmdlist cl;
    mge_cmdlist_stats st;
    unsigned char big[80];
    unsigned int opcode;
    const unsigned char *payload;
    int len, i;

    CHECK(mge_cmdlist_command_bytes(0) == 16);
    CHECK(mge_cmdlist_command_bytes(1) == 32);
    CHECK(mge_cmdlist_command_bytes(16) == 32);
    CHECK(mge_cmdlist_command_bytes(17) == 48);
    CHECK(mge_cmdlist_command_bytes(-1) == -1);

    memset(big, 0x5A, sizeof(big));
    CHECK(mge_cmdlist_init(&cl, b0.bytes, b1.bytes, 128) == 1);

    /* 80 de payload = 96 bytes; sobram 32. */
    CHECK(mge_cmdlist_push(&cl, 1, big, 80) == 1);
    mge_cmdlist_get_stats(&cl, &st);
    CHECK(st.building_used_bytes == 96 && st.building_used_qwords == 6);
    CHECK(st.building_remaining_bytes == 32 && st.building_commands == 1);
    CHECK(st.drawing_used_bytes == -1 && st.drawing_commands == -1);

    /* 32 de payload pediria 48 > 32: descartado inteiro. */
    CHECK(mge_cmdlist_push(&cl, 2, big, 32) == 0);
    mge_cmdlist_get_stats(&cl, &st);
    CHECK(st.dropped == 1 && st.dropped_bytes == 48);
    CHECK(st.building_used_bytes == 96 && st.building_commands == 1);

    /* Comando menor depois do descarte ainda entra (2x16 = 128). */
    CHECK(mge_cmdlist_push(&cl, 3, NULL, 0) == 1);
    CHECK(mge_cmdlist_push(&cl, 4, NULL, 0) == 1);
    CHECK(mge_cmdlist_push(&cl, 5, NULL, 0) == 0); /* cheia */
    mge_cmdlist_get_stats(&cl, &st);
    CHECK(st.building_used_bytes == 128 && st.building_remaining_bytes == 0);
    CHECK(st.pushed == 3 && st.dropped == 2 && st.peak_used_bytes == 128);
    CHECK(st.peak_used_qwords == 8);

    /* Overflow nao corrompeu: desenho sai integro e em ordem. */
    CHECK(mge_cmdlist_vblank(&cl) == 128);
    CHECK(mge_cmdlist_drawing_count(&cl) == 3);
    CHECK(mge_cmdlist_drawing_get(&cl, 0, &opcode, &payload, &len) == 1);
    CHECK(opcode == 1 && len == 80);
    for (i = 0; i < 80; i++) {
        CHECK(payload[i] == 0x5A);
    }
    CHECK(mge_cmdlist_drawing_get(&cl, 1, &opcode, NULL, NULL) == 1);
    CHECK(opcode == 3);
    CHECK(mge_cmdlist_drawing_get(&cl, 2, &opcode, NULL, NULL) == 1);
    CHECK(opcode == 4);
    mge_cmdlist_get_stats(&cl, &st);
    CHECK(st.frames == 1 && st.last_frame_bytes == 128);
    CHECK(st.last_frame_qwords == 8 && st.last_frame_commands == 3);
    CHECK(st.drawing_used_bytes == 128 && st.drawing_commands == 3);
    CHECK(st.building_used_bytes == 0 && st.building_commands == 0);
    printf("cmdlist orcamento/overflow ok\n");
    return 0;
}

static int test_cmdlist_invalid_reset(void)
{
    static aligned_buf b0, b1;
    mge_cmdlist cl;
    mge_cmdlist_stats st;

    CHECK(mge_cmdlist_init(NULL, b0.bytes, b1.bytes, 256) == 0);
    CHECK(mge_cmdlist_init(&cl, NULL, b1.bytes, 256) == 0);
    CHECK(mge_cmdlist_init(&cl, b0.bytes, b0.bytes, 256) == 0);
    CHECK(mge_cmdlist_init(&cl, b0.bytes, b1.bytes, 100) == 0);
    CHECK(mge_cmdlist_init(&cl, b0.bytes, b1.bytes, 0) == 0);
    CHECK(mge_cmdlist_init(&cl, b0.bytes + 1, b1.bytes, 256) == 0);
    /* Nao inicializada: push/vblank rejeitados, sem crash. */
    CHECK(mge_cmdlist_push(&cl, 1, NULL, 0) == -1);
    CHECK(mge_cmdlist_vblank(&cl) == -1);
    CHECK(mge_cmdlist_drawing_count(&cl) == -1);

    CHECK(mge_cmdlist_init(&cl, b0.bytes, b1.bytes, 256) == 1);
    CHECK(mge_cmdlist_push(&cl, 1, NULL, 4) == -1);
    CHECK(mge_cmdlist_push(&cl, 1, "x", -1) == -1);
    CHECK(mge_cmdlist_push(NULL, 1, NULL, 0) == -1);
    mge_cmdlist_get_stats(&cl, &st);
    CHECK(st.invalid == 2 && st.pushed == 0 && st.dropped == 0);

    CHECK(mge_cmdlist_push(&cl, 7, "zz", 2) == 1);
    CHECK(mge_cmdlist_vblank(&cl) == 32);
    mge_cmdlist_reset(&cl);
    CHECK(cl.building == 0 && cl.drawing == -1);
    mge_cmdlist_get_stats(&cl, &st);
    CHECK(st.frames == 0 && st.pushed == 0 && st.peak_used_bytes == 0);
    CHECK(mge_cmdlist_push(&cl, 8, NULL, 0) == 1); /* reutilizavel */
    mge_cmdlist_reset(NULL);                       /* sem crash */
    mge_cmdlist_get_stats(NULL, &st);
    CHECK(st.drawing_commands == -1);
    printf("cmdlist invalidos/reset ok\n");
    return 0;
}

int main(void)
{
    if (test_clip_near_quad() != 0) return 1;
    if (test_clip_inside_outside() != 0) return 1;
    if (test_clip_frustum_box() != 0) return 1;
    if (test_clip_degenerate_nan() != 0) return 1;
    if (test_cmdlist_alternation() != 0) return 1;
    if (test_cmdlist_budget_overflow() != 0) return 1;
    if (test_cmdlist_invalid_reset() != 0) return 1;
    printf("test_clip_cmdlist: %d checks ok\n", checks);
    return 0;
}
