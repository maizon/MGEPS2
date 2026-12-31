/*
 * Testes do Lighting Pipeline: equivalencia com o Gouraud atual,
 * timecycle, especular/emissivo, luz pontual, sombra/AO assados,
 * bake de malha, atlas e lightmap em textura.
 * Build manual:
 *   gcc -std=c99 -Wall -Wextra -Werror -O2 -Iinclude \
 *       tests/test_lighting.c src/lighting.c src/fx.c src/mesh.c \
 *       src/math3d.c src/camera.c -lm -o /tmp/test_lighting
 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/lighting.h"

static int near_f(float a, float b) { return fabsf(a - b) < 0.004f; }

/* Replica do shade_rgb atual (CPU/VU1) para provar que a fonte
 * nova nao muda a imagem ao ser ligada. */
static void shade_atual(float nx, float ny, float nz,
                        float *lr, float *lg, float *lb)
{
    float dot = nx * 0.65f + ny * 0.60f + nz * 0.47f;
    float wrap = (dot + 0.38f) * 0.7246f;
    float diff, fill, hemi;
    if (wrap < 0.0f) wrap = 0.0f;
    if (wrap > 1.0f) wrap = 1.0f;
    diff = wrap * wrap;
    fill = -(nx * 0.62f + nz * 0.52f) + ny * 0.30f;
    if (fill < 0.0f) fill = 0.0f;
    hemi = 0.5f + 0.42f * ny;
    *lr = 0.28f + 0.20f * hemi + 0.74f * diff;
    *lg = 0.31f + 0.20f * hemi + 0.58f * diff + 0.05f * fill;
    *lb = 0.34f + 0.22f * hemi + 0.44f * diff + 0.26f * fill;
    *lr *= 1.10f; *lb *= 0.92f;
    if (*lr > 1.22f * 1.10f) *lr = 1.22f * 1.10f;
    if (*lg > 1.15f) *lg = 1.15f;
    if (*lb > 1.12f * 0.92f) *lb = 1.12f * 0.92f;
}

static void test_golden_equivalente(void)
{
    static const float normals[][3] = {
        {0, 1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 0, 1},
        {0, 0, -1}, {0, -1, 0}, {0.6f, 0.8f, 0},
        {-0.5f, 0.7f, -0.5f}
    };
    mge_lighting_params p = mge_lighting_params_golden();
    size_t i;
    assert(mge_lighting_params_is_valid(&p));
    for (i = 0; i < sizeof(normals) / sizeof(normals[0]); i++) {
        float lr, lg, lb;
        mge_light_color got = mge_lighting_irradiance(
            &p, mge_vec3_make(normals[i][0], normals[i][1],
                              normals[i][2]),
            1.0f, 1.0f);
        shade_atual(normals[i][0], normals[i][1], normals[i][2],
                    &lr, &lg, &lb);
        assert(near_f(got.r, lr));
        assert(near_f(got.g, lg));
        assert(near_f(got.b, lb));
    }
    /* Topo mais claro que base; face do sol mais quente que a
     * oposta; sombra/AO escurecem sem zerar o ambiente. */
    {
        mge_light_color top = mge_lighting_irradiance(
            &p, mge_vec3_make(0, 1, 0), 1.0f, 1.0f);
        mge_light_color bottom = mge_lighting_irradiance(
            &p, mge_vec3_make(0, -1, 0), 1.0f, 1.0f);
        mge_light_color shadowed = mge_lighting_irradiance(
            &p, mge_vec3_make(0, 1, 0), 0.2f, 0.0f);
        assert(top.r > bottom.r && top.g > bottom.g);
        assert(shadowed.r < top.r && shadowed.r > 0.05f);
    }
    assert(near_f(mge_lighting_fog_factor(&p, 45.0f), 0.0f));
    assert(near_f(mge_lighting_fog_factor(&p, 120.0f), 1.0f));
    assert(mge_lighting_fog_factor(&p, 82.5f) > 0.49f);
    printf("golden equivalente ao Gouraud atual + fog ok\n");
}

static void test_daylight_coerente(void)
{
    mge_vec3 sun = mge_vec3_make(0.4f, 0.8f, 0.3f);
    mge_lighting_params noon =
        mge_lighting_params_from_daylight(13.0f, sun);
    mge_lighting_params night =
        mge_lighting_params_from_daylight(0.0f, sun);
    mge_light_color noon_top, night_top;
    assert(mge_lighting_params_is_valid(&noon));
    assert(mge_lighting_params_is_valid(&night));
    assert(noon.sun_color.r > night.sun_color.r);
    assert(noon.ambient_color.b > night.ambient_color.b);
    assert(noon.fog_color.b > night.fog_color.b);
    noon_top = mge_lighting_irradiance(
        &noon, mge_vec3_make(0, 1, 0), 1.0f, 1.0f);
    night_top = mge_lighting_irradiance(
        &night, mge_vec3_make(0, 1, 0), 1.0f, 1.0f);
    assert(noon_top.r > night_top.r * 2.0f);
    assert(night_top.b > 0.03f); /* noite legivel, nao preta */
    printf("timecycle coerente (ceu/fog/sol/ambiente) ok\n");
}

static void test_material_e_pontual(void)
{
    mge_lighting_scene scene;
    mge_material material;
    mge_point_light lamp;
    mge_light_color plain, shiny, unlit, lit;
    mge_lighting_scene_init(&scene, NULL);
    mge_material_default(&material);
    material.specular = 0.8f;
    material.shininess = 24.0f;
    material.emissive_r = 25;
    plain = mge_lighting_shade(
        &scene, mge_vec3_make(0, 0, 0), mge_vec3_make(0, 1, 0),
        mge_vec3_make(0, 0, 0),
        mge_light_color_make(0.5f, 0.5f, 0.5f), NULL, 1.0f, 1.0f);
    shiny = mge_lighting_shade(
        &scene, mge_vec3_make(0, 0, 0), mge_vec3_make(0, 1, 0),
        mge_vec3_normalize(scene.params.sun_direction),
        mge_light_color_make(0.5f, 0.5f, 0.5f), &material,
        1.0f, 1.0f);
    assert(shiny.r > plain.r + 0.05f);
    material.flags |= MGE_MATERIAL_UNLIT;
    unlit = mge_lighting_shade(
        &scene, mge_vec3_make(0, 0, 0), mge_vec3_make(0, -1, 0),
        mge_vec3_make(0, 1, 0),
        mge_light_color_make(0.5f, 0.5f, 0.5f), &material,
        0.0f, 0.0f);
    assert(near_f(unlit.r, 0.5f + 25.0f / 255.0f));
    assert(near_f(unlit.g, 0.5f));

    memset(&lamp, 0, sizeof(lamp));
    lamp.position = mge_vec3_make(0, 2, 0);
    lamp.color = mge_light_color_make(1.0f, 0.6f, 0.3f);
    lamp.radius = 6.0f;
    lamp.intensity = 0.8f;
    assert(mge_lighting_scene_add_point_light(&scene, &lamp) == 1);
    lit = mge_lighting_shade(
        &scene, mge_vec3_make(0, 0, 0), mge_vec3_make(0, 1, 0),
        mge_vec3_make(0, 0, 0),
        mge_light_color_make(0.5f, 0.5f, 0.5f), NULL, 1.0f, 1.0f);
    assert(lit.r > plain.r + 0.03f);
    /* Longe do raio, a lampada nao vaza luz. */
    lit = mge_lighting_shade(
        &scene, mge_vec3_make(50, 0, 0), mge_vec3_make(0, 1, 0),
        mge_vec3_make(0, 0, 0),
        mge_light_color_make(0.5f, 0.5f, 0.5f), NULL, 1.0f, 1.0f);
    assert(near_f(lit.r, plain.r));
    printf("especular/emissivo/unlit/luz pontual ok\n");
}

static void test_sombra_ao_assados(void)
{
    mge_lighting_params p = mge_lighting_params_golden();
    mge_light_occluder wall;
    float open_vis, blocked_vis, open_ao, corner_ao;
    memset(&wall, 0, sizeof(wall));
    /* Parede alta na direcao do sol a partir da origem. */
    wall.bounds.min = mge_vec3_make(2.0f, 0.0f, 1.0f);
    wall.bounds.max = mge_vec3_make(6.0f, 8.0f, 5.0f);
    wall.opacity = 1.0f;
    open_vis = mge_lighting_shadow_visibility(
        &p, mge_vec3_make(0, 0, 0), mge_vec3_make(0, 1, 0),
        NULL, 0, 160.0f);
    blocked_vis = mge_lighting_shadow_visibility(
        &p, mge_vec3_make(0, 0, 0), mge_vec3_make(0, 1, 0),
        &wall, 1, 160.0f);
    assert(open_vis == 1.0f);
    assert(blocked_vis == 0.0f);
    /* Do outro lado da parede o sol volta. */
    assert(mge_lighting_shadow_visibility(
               &p, mge_vec3_make(20, 0, 20),
               mge_vec3_make(0, 1, 0), &wall, 1, 160.0f) == 1.0f);
    /* Opacidade parcial = sombra de copa/grade. */
    wall.opacity = 0.5f;
    assert(near_f(mge_lighting_shadow_visibility(
                      &p, mge_vec3_make(0, 0, 0),
                      mge_vec3_make(0, 1, 0), &wall, 1, 160.0f),
                  0.5f));
    wall.opacity = 1.0f;
    open_ao = mge_lighting_ambient_occlusion(
        mge_vec3_make(30, 0, 30), mge_vec3_make(0, 1, 0),
        &wall, 1, 6.0f, 16);
    corner_ao = mge_lighting_ambient_occlusion(
        mge_vec3_make(1.2f, 0, 2.5f), mge_vec3_make(0, 1, 0),
        &wall, 1, 6.0f, 16);
    assert(open_ao > 0.98f);
    assert(corner_ao < open_ao - 0.05f);
    assert(corner_ao >= 0.0f);
    printf("sombra projetada + AO hemisferico assados ok\n");
}

static void test_bake_malha(void)
{
    static mge_mesh mesh;
    static mge_baked_light baked[MGE_MESH_MAX_VERTICES];
    mge_lighting_scene scene;
    int n, i, top = -1, bottom = -1;
    mge_lighting_scene_init(&scene, NULL);
    assert(mge_mesh_make_box(&mesh, 2.0f, 2.0f, 2.0f,
                             200, 200, 200) == 1);
    n = mge_lighting_bake_mesh(&mesh, &scene, NULL, 0, baked,
                               MGE_MESH_MAX_VERTICES);
    assert(n == mesh.vertex_count);
    for (i = 0; i < n; i++) {
        mge_vec3 normal = mge_mesh_vertex_normal(&mesh, i);
        if (normal.y > 0.9f) top = i;
        if (normal.y < -0.9f) bottom = i;
        assert(baked[i].ao == 255);
    }
    assert(top >= 0 && bottom >= 0);
    assert(baked[top].r > baked[bottom].r);
    /* Encode/decode: 128 = neutro, aplicar nao muda o albedo. */
    {
        mge_baked_light neutral = mge_lighting_bake_encode(
            mge_light_color_make(1.0f, 1.0f, 1.0f), 1.0f);
        mge_light_color albedo =
            mge_light_color_make(0.4f, 0.3f, 0.2f);
        mge_light_color got =
            mge_lighting_apply_baked(albedo, neutral);
        assert(neutral.r == MGE_LIGHTING_BAKED_NEUTRAL);
        assert(near_f(got.r, albedo.r));
    }
    /* Capacidade curta: -1 sem escrever. */
    baked[0].r = 77;
    assert(mge_lighting_bake_mesh(&mesh, &scene, NULL, 0, baked,
                                  2) == -1);
    assert(baked[0].r == 77);
    printf("bake de malha por vertice ok\n");
}

static void test_atlas_e_lightmap(void)
{
    mge_lightmap_atlas atlas;
    mge_lightmap_rect a, b, c;
    mge_light_uv uv;
    static mge_lightmap_texel pixels[64 * 64];
    static mge_lightmap_texel scratch[64 * 64];
    mge_lightmap_image image;
    mge_lightmap_triangle tri;
    mge_lighting_scene scene;
    mge_lightmap_texel empty;
    int written, filled;
    mge_light_color center;

    assert(mge_lightmap_atlas_init(&atlas, 128, 128, 2) == 1);
    assert(mge_lightmap_atlas_alloc(&atlas, 32, 32, &a) == 1);
    assert(mge_lightmap_atlas_alloc(&atlas, 32, 32, &b) == 1);
    assert(b.x >= a.x + a.width + 2);
    assert(mge_lightmap_atlas_alloc(&atlas, 200, 32, &c) == 0);
    assert(atlas.chart_count == 2);
    uv = mge_lightmap_atlas_uv(&atlas, &a,
                               (mge_light_uv){0.0f, 0.0f});
    assert(uv.u > 0.0f && uv.u < 0.05f);
    assert(mge_lightmap_resolution_for_area(100.0f, 2.0f,
                                            8, 128) == 32);
    assert(mge_lightmap_resolution_for_area(1.0f, 1.0f,
                                            8, 128) == 8);
    assert(mge_lightmap_vram_bytes(128, 128, 2, 0) == 32768u);
    assert(mge_lightmap_vram_bytes(128, 128, 2, 1) > 32768u);
    assert(mge_lightmap_vram_bytes(128, 128, 3, 0) == 0u);

    image.width = 64; image.height = 64; image.pixels = pixels;
    memset(&empty, 0, sizeof(empty));
    mge_lightmap_image_clear(&image, empty);
    memset(&tri, 0, sizeof(tri));
    tri.position[0] = mge_vec3_make(0, 0, 0);
    tri.position[1] = mge_vec3_make(4, 0, 0);
    tri.position[2] = mge_vec3_make(0, 0, 4);
    tri.normal[0] = tri.normal[1] = tri.normal[2] =
        mge_vec3_make(0, 1, 0);
    tri.uv2[0] = (mge_light_uv){0.0f, 0.0f};
    tri.uv2[1] = (mge_light_uv){1.0f, 0.0f};
    tri.uv2[2] = (mge_light_uv){0.0f, 1.0f};
    tri.ao[0] = tri.ao[1] = tri.ao[2] = 1.0f;
    mge_lighting_scene_init(&scene, NULL);
    {
        mge_lightmap_rect rect = {2, 2, 32, 32};
        written = mge_lightmap_bake_triangle(
            &image, &rect, &tri, &scene, NULL, 0);
        assert(written > 400 && written < 600);
        center = mge_lightmap_sample(
            &image, (2.0f + 8.0f) / 64.0f, (2.0f + 8.0f) / 64.0f);
        assert(center.r > 0.8f);
        filled = mge_lightmap_dilate(&image, scratch, 2);
        assert(filled > 0);
        /* Depois da dilatacao a costura nao amostra preto. */
        center = mge_lightmap_sample(
            &image, (2.0f + 20.0f) / 64.0f, (2.0f + 13.0f) / 64.0f);
        assert(center.r > 0.5f);
    }
    printf("atlas + lightmap textura + dilatacao ok\n");
}

static void test_grade_e_invalidos(void)
{
    mge_lighting_params p = mge_lighting_params_golden();
    mge_light_color color = mge_light_color_make(0.8f, 0.4f, 0.2f);
    mge_light_color graded;
    assert(near_f(mge_lighting_grade(&p, color).r, color.r));
    p.saturation = 0.0f;
    graded = mge_lighting_grade(&p, color);
    assert(near_f(graded.r, graded.g));
    assert(near_f(graded.g, graded.b));
    p = mge_lighting_params_golden();
    p.fog_end = p.fog_start;
    assert(mge_lighting_params_is_valid(&p) == 0);
    assert(mge_lighting_fog_factor(&p, 100.0f) == 0.0f);
    printf("color grading + invalidos ok\n");
}

int main(void)
{
    test_golden_equivalente();
    test_daylight_coerente();
    test_material_e_pontual();
    test_sombra_ao_assados();
    test_bake_malha();
    test_atlas_e_lightmap();
    test_grade_e_invalidos();
    printf("test_lighting: todos ok\n");
    return 0;
}
