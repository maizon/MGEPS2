#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mgeps2/vu1_ref.h"

/* Equivalencia VU1 x CPU no host: modelo de referencia do VU1
 * contra mge_project_vertex + quantizacao GS do caminho CPU.
 * Nao prova nada no alvo (PCSX2/PS2 real continua pendente). */

static int checks = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            printf("FALHOU linha %d: %s\n", __LINE__, #cond);           \
            exit(1);                                                    \
        }                                                               \
    } while (0)

#define CHECK_CLOSE(a, b, tol) CHECK(fabsf((a) - (b)) <= (tol))

static mge_vertex vertex(float x, float y, float z, float u, float v,
                         unsigned char r, unsigned char g,
                         unsigned char b)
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

static mge_mat4 rot_y(float a)
{
    mge_mat4 m = mge_mat4_identity();
    m.m[0] = cosf(a);
    m.m[8] = sinf(a);
    m.m[2] = -sinf(a);
    m.m[10] = cosf(a);
    return m;
}

static mge_mat4 rot_x(float a)
{
    mge_mat4 m = mge_mat4_identity();
    m.m[5] = cosf(a);
    m.m[9] = -sinf(a);
    m.m[6] = sinf(a);
    m.m[10] = cosf(a);
    return m;
}

static mge_mat4 translate(float x, float y, float z)
{
    mge_mat4 m = mge_mat4_identity();
    m.m[12] = x;
    m.m[13] = y;
    m.m[14] = z;
    return m;
}

static mge_mat4 view_projection(float near_z)
{
    mge_camera cam;
    mge_mat4 vp;
    cam.position = mge_vec3_make(0.0f, 0.0f, 0.0f);
    cam.target = mge_vec3_make(0.0f, 0.0f, -1.0f);
    cam.fov_y_deg = 60.0f;
    cam.aspect = 640.0f / 512.0f;
    cam.near_z = near_z;
    cam.far_z = 100.0f;
    mge_camera_view_projection(&cam, &vp);
    return vp;
}

static float max_err_x = 0.0f, max_err_y = 0.0f;
static float max_err_u = 0.0f, max_err_v = 0.0f;
static int max_err_z = 0;
static long compared = 0;

static void track(const mge_vu1_compare *c)
{
    compared++;
    if (c->err_x_px > max_err_x) max_err_x = c->err_x_px;
    if (c->err_y_px > max_err_y) max_err_y = c->err_y_px;
    if (c->err_z_counts > max_err_z) max_err_z = c->err_z_counts;
    if (c->err_u > max_err_u) max_err_u = c->err_u;
    if (c->err_v > max_err_v) max_err_v = c->err_v;
}

/* Cubo girando: 36 vertices indexados por angulo, VU1 (local+MVP)
 * contra CPU (mundo+VP), tolerancia de 1 contagem 12.4 (1/16 px)
 * em x/y e 6 contagens em z. O z e sensivel: 1 ulp de float no
 * depth (~1.2e-7) vale ~2 contagens de 16777215, a formula CPU
 * (16777215) difere da do VU1 (2*8388608) por ate 1, e cada lado
 * trunca 1; 6 contagens = 3.6e-7 da faixa total de profundidade. */
static void test_cube_rotating(void)
{
    static mge_mesh cube;
    mge_mat4 vp = view_projection(0.5f);
    int step, i;
    CHECK(mge_mesh_make_cube(&cube, 2.0f));
    CHECK(cube.index_count == 36);
    for (step = 0; step < 144; step++) {
        float ay = (float)step * 0.0872665f; /* 5 graus */
        float dist = step < 72 ? -6.0f : -3.5f;
        mge_mat4 ry = rot_y(ay);
        mge_mat4 rx = rot_x(ay * 0.37f);
        mge_mat4 rot = mge_mat4_multiply(&ry, &rx);
        mge_mat4 tr = translate(0.0f, 0.0f, dist);
        mge_mat4 model = mge_mat4_multiply(&tr, &rot);
        mge_mat4 mvp = mge_mat4_multiply(&vp, &model);
        mge_vertex expanded[36];
        mge_vu1_vertex_out batch[36];
        for (i = 0; i < 36; i++) {
            mge_vertex local = cube.vertices[cube.indices[i]];
            mge_vec3 world;
            mge_vu1_compare c;
            expanded[i] = local;
            CHECK(mge_mat4_transform_point(&model, local.position,
                                           &world));
            CHECK(mge_vu1_ref_compare_cpu(&mvp, &vp, world, &local,
                                          NULL, 0.0625f, 6, &c));
            CHECK(c.vu_status == MGE_VU1_OK);
            CHECK(c.cpu_ok);
            if (!c.equivalent) {
                printf("divergencia step=%d i=%d err_x=%.6f "
                       "err_y=%.6f err_z=%d vu=(%u,%u,%u) "
                       "cpu=(%.3f,%.3f,%.6f)\n",
                       step, i, (double)c.err_x_px,
                       (double)c.err_y_px, c.err_z_counts,
                       c.vu.xyz2_x, c.vu.xyz2_y, c.vu.xyz2_z,
                       (double)c.cpu_x, (double)c.cpu_y,
                       (double)c.cpu_depth);
            }
            CHECK(c.equivalent);
            CHECK(!c.vu.clamped);
            track(&c);
        }
        CHECK(mge_vu1_ref_transform_batch(&mvp, NULL, expanded, 36,
                                          batch, 36) == MGE_VU1_OK);
    }
    printf("cubo girando ok (%ld vertices comparados)\n", compared);
}

static void test_center_and_packing(void)
{
    mge_mat4 vp = view_projection(0.5f);
    mge_mat4 identity = mge_mat4_identity();
    mge_vertex center = vertex(0.0f, 0.0f, -5.0f, 0.25f, 0.75f,
                               10, 20, 30);
    mge_vu1_compare c;
    mge_vu1_vertex_out out;
    mge_vertex origin = vertex(0.0f, 0.0f, 0.0f, 1.0f, 0.5f,
                               1, 2, 3);

    CHECK(mge_vu1_ref_compare_cpu(&vp, &vp, center.position, &center,
                                  NULL, 0.0625f, 2, &c));
    CHECK(c.equivalent);
    CHECK(c.vu.xyz2_x == 32768u); /* 2048 * 16 */
    CHECK(c.vu.xyz2_y == 32768u);
    CHECK_CLOSE(c.cpu_x, 320.0f, 0.001f);
    CHECK_CLOSE(c.cpu_y, 256.0f, 0.001f);
    track(&c);

    /* Identidade: ndc = posicao, w = 1. */
    CHECK(mge_vu1_ref_transform(&identity, NULL, &origin, &out) ==
          MGE_VU1_OK);
    CHECK(out.xyz2_x == 32768u && out.xyz2_y == 32768u);
    CHECK(out.xyz2_z == 8388608u);
    CHECK(out.xyz2 == (32768ull | (32768ull << 16) |
                       (8388608ull << 32)));
    CHECK(out.rgbaq_lo == 0x80030201u);
    CHECK(out.rgbaq_q == 1.0f);
    CHECK(out.s == 1.0f && out.t == 0.5f && out.q == 1.0f);
    CHECK(!out.clamped);

    /* STQ com w = 4: s = u/4, t = v/4, q = 1/4, s/q = u. */
    identity.m[15] = 4.0f;
    CHECK(mge_vu1_ref_transform(&identity, NULL, &origin, &out) ==
          MGE_VU1_OK);
    CHECK(out.clip_w == 4.0f);
    CHECK(out.s == 0.25f && out.t == 0.125f && out.q == 0.25f);
    CHECK(out.s / out.q == 1.0f && out.t / out.q == 0.5f);
    CHECK(out.rgbaq_q == 0.25f);
    CHECK((unsigned int)(out.rgbaq >> 32) == 0x3E800000u); /* 0.25f */

    CHECK(mge_vu1_ref_pack_rgbaq(1, 2, 3, 128, 0.5f) ==
          (0x80030201ull | (0x3F000000ull << 32)));
    printf("centro/empacotamento/STQ ok\n");
}

static void test_rejection_domains(void)
{
    mge_mat4 vp = view_projection(0.5f);
    mge_mat4 vp_near = view_projection(0.05f);
    mge_vu1_compare c;
    mge_vertex v;

    /* Atras da camera: os dois rejeitam. */
    v = vertex(0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_compare_cpu(&vp, &vp, v.position, &v, NULL,
                                  0.0625f, 2, &c));
    CHECK(c.vu_status == MGE_VU1_ERR_BEHIND);
    CHECK(!c.cpu_ok && !c.equivalent);

    /* w == 0.2 exato: guarda do EE rejeita (<=). */
    v = vertex(0.0f, 0.0f, -0.2f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_compare_cpu(&vp, &vp, v.position, &v, NULL,
                                  0.0625f, 2, &c));
    CHECK(c.vu_status == MGE_VU1_ERR_BEHIND);

    /* Dentro do near (w=0.3 > 0.2, ndc.z < -1): VU1 aceita e
     * satura z no maximo; CPU rejeita. Divergencia de dominio. */
    v = vertex(0.0f, 0.0f, -0.3f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_compare_cpu(&vp, &vp, v.position, &v, NULL,
                                  0.0625f, 2, &c));
    CHECK(c.vu_status == MGE_VU1_OK);
    CHECK(!c.cpu_ok && !c.equivalent);
    CHECK(c.vu.raw_z > (int)MGE_VU1_XYZ2_Z_MAX);
    CHECK(c.vu.xyz2_z == MGE_VU1_XYZ2_Z_MAX && c.vu.clamped);

    /* Alem do far: VU1 aceita com z saturado em 0; CPU rejeita. */
    v = vertex(0.0f, 0.0f, -200.0f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_compare_cpu(&vp, &vp, v.position, &v, NULL,
                                  0.0625f, 2, &c));
    CHECK(c.vu_status == MGE_VU1_OK);
    CHECK(!c.cpu_ok && !c.equivalent);
    CHECK(c.vu.raw_z < 0);
    CHECK(c.vu.xyz2_z == 0u && c.vu.clamped);

    /* Near curto (0.05) e w=0.1: CPU aceita, EE barra o VU1. */
    v = vertex(0.0f, 0.0f, -0.1f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_compare_cpu(&vp_near, &vp_near, v.position, &v,
                                  NULL, 0.0625f, 2, &c));
    CHECK(c.vu_status == MGE_VU1_ERR_BEHIND);
    CHECK(c.cpu_ok && !c.equivalent);
    printf("dominios de rejeicao ok\n");
}

static void test_near_far_exact(void)
{
    mge_mat4 identity = mge_mat4_identity();
    mge_mat4 vp = view_projection(0.5f);
    mge_vu1_vertex_out out;
    mge_vu1_compare c;
    mge_vertex v;

    /* Near exato (ndc.z = -1): cru = 16777216 nao cabe em 24 bits
     * (no GS giraria para 0); saturado = maximo, igual ao CPU. */
    v = vertex(0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_transform(&identity, NULL, &v, &out) ==
          MGE_VU1_OK);
    CHECK(out.raw_z == 16777216);
    CHECK(out.xyz2_z == MGE_VU1_XYZ2_Z_MAX && out.clamped);

    /* Far exato (ndc.z = 1): z = 0 nos dois. */
    v = vertex(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_transform(&identity, NULL, &v, &out) ==
          MGE_VU1_OK);
    CHECK(out.raw_z == 0 && out.xyz2_z == 0u && !out.clamped);

    /* Near/far reais pela camera: equivalentes dentro da tol. */
    v = vertex(0.0f, 0.0f, -0.5f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_compare_cpu(&vp, &vp, v.position, &v, NULL,
                                  0.0625f, 2, &c));
    CHECK(c.cpu_ok && c.equivalent);
    CHECK(c.vu.xyz2_z >= MGE_VU1_XYZ2_Z_MAX - 2u);
    track(&c);

    v = vertex(0.0f, 0.0f, -100.0f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_compare_cpu(&vp, &vp, v.position, &v, NULL,
                                  0.0625f, 2, &c));
    CHECK(c.cpu_ok && c.equivalent);
    CHECK(c.vu.xyz2_z <= 2u);
    track(&c);
    printf("near/far ok\n");
}

static void test_fog_ee_step(void)
{
    /* Fog e trabalho do EE antes de empacotar (igual nos dois
     * caminhos): o modelo so recebe a cor pronta no RGBAQ. */
    mge_mat4 identity = mge_mat4_identity();
    static const float dists[4] = { 18.0f, 43.0f, 68.0f, 200.0f };
    static const unsigned char want[4][3] = {
        { 200, 100, 50 },  /* fator 0 */
        { 108, 62, 49 },   /* fator 0.5 p/ fog (16,24,48) */
        { 16, 24, 48 },    /* fator 1 */
        { 16, 24, 48 }     /* alem do fim: saturado em 1 */
    };
    int i;
    for (i = 0; i < 4; i++) {
        unsigned char r = 200, g = 100, b = 50;
        float f = mge_fog_factor(dists[i], 18.0f, 68.0f);
        mge_vertex v;
        mge_vu1_vertex_out out;
        mge_fog_apply(&r, &g, &b, f, 16, 24, 48);
        CHECK(r == want[i][0] && g == want[i][1] && b == want[i][2]);
        v = vertex(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, r, g, b);
        CHECK(mge_vu1_ref_transform(&identity, NULL, &v, &out) ==
              MGE_VU1_OK);
        CHECK((out.rgbaq_lo & 0xFFu) == (unsigned int)r);
        CHECK(((out.rgbaq_lo >> 8) & 0xFFu) == (unsigned int)g);
        CHECK(((out.rgbaq_lo >> 16) & 0xFFu) == (unsigned int)b);
        CHECK(((out.rgbaq_lo >> 24) & 0xFFu) == MGE_VU1_ALPHA);
    }
    printf("fog (passo EE) ok\n");
}

static void test_extremes_and_ftoi(void)
{
    mge_mat4 identity = mge_mat4_identity();
    mge_vu1_vertex_out out;
    mge_vertex v;

    /* ftoi trunca em direcao a zero, nao para baixo. */
    CHECK(mge_vu1_ref_ftoi4(1.5f) == 24);
    CHECK(mge_vu1_ref_ftoi4(-1.03f) == -16);
    CHECK(mge_vu1_ref_ftoi4(0.999f) == 15);
    CHECK(mge_vu1_ref_ftoi0(-2.9f) == -2);
    CHECK(mge_vu1_ref_ftoi0(2.9f) == 2);
    /* Magnitude absurda satura, nunca UB. */
    CHECK(mge_vu1_ref_ftoi0(1.0e30f) == INT_MAX);
    CHECK(mge_vu1_ref_ftoi4(-1.0e30f) == INT_MIN);
    CHECK(mge_vu1_ref_ftoi0(NAN) == 0);
    CHECK(mge_vu1_ref_ftoi4(INFINITY) == 0);

    /* Fora da tela nos 4 lados: cru fora da faixa, saturado na
     * borda do registrador, flag ligada (VU1 cru giraria). */
    v = vertex(10.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_transform(&identity, NULL, &v, &out) ==
          MGE_VU1_OK);
    CHECK(out.raw_x16 == 83968); /* (2048 + 3200) * 16 */
    CHECK(out.xyz2_x == MGE_VU1_XYZ2_XY_MAX && out.clamped);

    v = vertex(-10.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_transform(&identity, NULL, &v, &out) ==
          MGE_VU1_OK);
    CHECK(out.raw_x16 == -18432); /* (2048 - 3200) * 16 */
    CHECK(out.xyz2_x == 0u && out.clamped);

    v = vertex(0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_transform(&identity, NULL, &v, &out) ==
          MGE_VU1_OK);
    CHECK(out.raw_y16 == -8192); /* (2048 - 2560) * 16 */
    CHECK(out.xyz2_y == 0u && out.clamped);

    v = vertex(0.0f, -10.0f, 0.0f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_transform(&identity, NULL, &v, &out) ==
          MGE_VU1_OK);
    CHECK(out.raw_y16 == 73728); /* (2048 + 2560) * 16 */
    CHECK(out.xyz2_y == MGE_VU1_XYZ2_XY_MAX && out.clamped);
    printf("extremos/clamp/ftoi ok\n");
}

static void test_params_and_invalid(void)
{
    mge_mat4 identity = mge_mat4_identity();
    mge_vu1_params p = mge_vu1_params_for_screen(512.0f, 448.0f);
    mge_vu1_vertex_out out;
    mge_vu1_compare c;
    mge_vertex v = vertex(1.0f, 1.0f, -1.0f, 0.0f, 0.0f, 0, 0, 0);
    mge_vertex bad;

    /* 512x448: escala (256, -224) — a do comentario antigo do .vsm. */
    CHECK(p.scale_x == 256.0f && p.scale_y == -224.0f);
    CHECK(mge_vu1_ref_transform(&identity, &p, &v, &out) ==
          MGE_VU1_OK);
    CHECK_CLOSE(out.gs_x, 2304.0f, 0.001f);
    CHECK_CLOSE(out.gs_y, 1824.0f, 0.001f);
    /* Padrao 640x512: (2368, 1792). */
    CHECK(mge_vu1_ref_transform(&identity, NULL, &v, &out) ==
          MGE_VU1_OK);
    CHECK_CLOSE(out.gs_x, 2368.0f, 0.001f);
    CHECK_CLOSE(out.gs_y, 1792.0f, 0.001f);
    /* Dimensao invalida degrada para o padrao. */
    p = mge_vu1_params_for_screen(-1.0f, NAN);
    CHECK(p.scale_x == 320.0f && p.scale_y == -256.0f);

    CHECK(mge_vu1_ref_transform(NULL, NULL, &v, &out) ==
          MGE_VU1_ERR_NULL);
    CHECK(mge_vu1_ref_transform(&identity, NULL, NULL, &out) ==
          MGE_VU1_ERR_NULL);
    CHECK(mge_vu1_ref_transform(&identity, NULL, &v, NULL) ==
          MGE_VU1_ERR_NULL);

    bad = vertex(NAN, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_transform(&identity, NULL, &bad, &out) ==
          MGE_VU1_ERR_NONFINITE);
    bad = vertex(0.0f, 0.0f, 0.0f, INFINITY, 0.0f, 0, 0, 0);
    CHECK(mge_vu1_ref_transform(&identity, NULL, &bad, &out) ==
          MGE_VU1_ERR_NONFINITE);

    p = mge_vu1_params_default();
    p.scale_x = 0.0f;
    CHECK(mge_vu1_ref_transform(&identity, &p, &v, &out) ==
          MGE_VU1_ERR_PARAMS);

    /* Lote: capacidade curta e um vertice atras rejeitam tudo. */
    {
        mge_vertex lote[2];
        mge_vu1_vertex_out saidas[2];
        lote[0] = vertex(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0, 0);
        lote[1] = lote[0];
        CHECK(mge_vu1_ref_transform_batch(&identity, NULL, lote, 2,
                                          saidas, 1) ==
              MGE_VU1_ERR_PARAMS);
        CHECK(mge_vu1_ref_transform_batch(&identity, NULL, lote, -1,
                                          saidas, 2) ==
              MGE_VU1_ERR_PARAMS);
        identity.m[15] = -1.0f; /* w negativo p/ todos */
        CHECK(mge_vu1_ref_transform_batch(&identity, NULL, lote, 2,
                                          saidas, 2) ==
              MGE_VU1_ERR_BEHIND);
        identity.m[15] = 1.0f;
    }

    CHECK(!mge_vu1_ref_compare_cpu(&identity, &identity, v.position,
                                   &v, NULL, -1.0f, 2, &c));
    CHECK(!mge_vu1_ref_compare_cpu(&identity, &identity, v.position,
                                   &v, NULL, 0.0625f, 2, NULL));
    printf("parametros/invalidos ok\n");
}

static void test_determinism(void)
{
    static mge_mesh cube;
    mge_mat4 vp = view_projection(0.5f);
    mge_mat4 ry = rot_y(0.7f);
    mge_mat4 rx = rot_x(0.31f);
    mge_mat4 rot = mge_mat4_multiply(&ry, &rx);
    mge_mat4 tr = translate(0.5f, -0.25f, -6.0f);
    mge_mat4 model = mge_mat4_multiply(&tr, &rot);
    mge_mat4 mvp = mge_mat4_multiply(&vp, &model);
    mge_vertex expanded[36];
    mge_vu1_vertex_out a[36], b[36];
    int i, rep;

    CHECK(mge_mesh_make_cube(&cube, 2.0f));
    for (i = 0; i < 36; i++) {
        expanded[i] = cube.vertices[cube.indices[i]];
    }
    CHECK(mge_vu1_ref_transform_batch(&mvp, NULL, expanded, 36, a,
                                      36) == MGE_VU1_OK);
    for (rep = 0; rep < 100; rep++) {
        CHECK(mge_vu1_ref_transform_batch(&mvp, NULL, expanded, 36,
                                          b, 36) == MGE_VU1_OK);
        CHECK(memcmp(a, b, sizeof(a)) == 0);
    }
    printf("determinismo ok (100 repeticoes bit a bit)\n");
}

int main(void)
{
    test_cube_rotating();
    test_center_and_packing();
    test_rejection_domains();
    test_near_far_exact();
    test_fog_ee_step();
    test_extremes_and_ftoi();
    test_params_and_invalid();
    test_determinism();
    printf("erro maximo VU1-ref x CPU: x=%.6f px y=%.6f px "
           "z=%d contagens u=%.3g v=%.3g (%ld vertices)\n",
           (double)max_err_x, (double)max_err_y, max_err_z,
           (double)max_err_u, (double)max_err_v, compared);
    printf("test_vu1_ref: %d checks ok\n", checks);
    return 0;
}
