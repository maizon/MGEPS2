#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "mgeps2/fx.h"

/* Testes de efeitos: particulas, dia/noite e cache de textura LRU. */

static void test_particles_emit_update(void)
{
    static mge_fx_particles fx;
    int born;

    mge_fx_particles_init(&fx, 42u);
    born = mge_fx_emit(&fx, mge_vec3_make(0, 1, 0), mge_vec3_make(0, 1, 0),
                       3.0f, 0.2f, 1.0f, 0.1f, 255, 128, 0, 1, 100);
    assert(born == 100);
    assert(mge_fx_alive_count(&fx) == 100);

    mge_fx_update(&fx, 0.5f);
    assert(mge_fx_alive_count(&fx) == 100);
    mge_fx_update(&fx, 1.0f);
    assert(mge_fx_alive_count(&fx) == 0);

    /* Pool cheio limita a emissao. */
    born = mge_fx_emit(&fx, mge_vec3_make(0, 0, 0), mge_vec3_make(1, 0, 0),
                       1.0f, 0.0f, 10.0f, 0.1f, 0, 0, 0, 0, 9999);
    assert(born == MGE_FX_MAX_PARTICLES);
    assert(mge_fx_emit(&fx, mge_vec3_make(0, 0, 0), mge_vec3_make(1, 0, 0),
                       1.0f, 0.0f, 10.0f, 0.1f, 0, 0, 0, 0, 10) == 0);
    printf("particulas emitir/atualizar ok\n");
}

static void test_particles_gravity_fade(void)
{
    static mge_fx_particles fx;
    const mge_fx_particle *p = NULL;
    int i;

    mge_fx_particles_init(&fx, 7u);
    mge_fx_emit(&fx, mge_vec3_make(0, 10, 0), mge_vec3_make(0, 0, 0),
                0.0f, 0.0f, 2.0f, 0.1f, 255, 255, 255, 1, 1);
    for (i = 0; i < MGE_FX_MAX_PARTICLES; i++) {
        if (fx.particles[i].life > 0.0f) {
            p = &fx.particles[i];
            break;
        }
    }
    assert(p != NULL);
    assert(mge_fx_particle_alpha(p) > 200);
    mge_fx_update(&fx, 0.5f);
    assert(p->position.y < 10.0f); /* gravidade puxou */
    assert(p->velocity.y < 0.0f);
    assert(mge_fx_particle_alpha(p) < 255);
    assert(mge_fx_particle_alpha(NULL) == 0);
    printf("particulas gravidade/fade ok\n");
}

static void test_daylight(void)
{
    mge_fx_daylight noon = mge_fx_daylight_at(13.0f);
    mge_fx_daylight night = mge_fx_daylight_at(0.0f);
    mge_fx_daylight dawn = mge_fx_daylight_at(7.0f);
    mge_fx_daylight wrap = mge_fx_daylight_at(25.0f);

    assert(noon.sun_intensity > 0.95f);
    assert(night.sun_intensity == 0.0f);
    assert(noon.sky_b > night.sky_b);
    assert(dawn.sky_r > dawn.sky_b); /* amanhecer avermelhado */
    assert(wrap.sun_intensity == mge_fx_daylight_at(1.0f).sun_intensity);
    assert(noon.ambient > night.ambient);
    printf("dia/noite ok\n");
}

static void test_tex_cache_lru(void)
{
    mge_fx_tex_cache cache;

    mge_fx_tex_cache_init(&cache, 1000u);
    assert(mge_fx_tex_cache_insert(&cache, 1u, 400u, 0) == 1);
    assert(mge_fx_tex_cache_insert(&cache, 2u, 400u, 0) == 1);
    assert(mge_fx_tex_cache_touch(&cache, 1u) == 1); /* 1 vira recente */
    assert(mge_fx_tex_cache_touch(&cache, 99u) == 0);
    /* Inserir 3 despeja o LRU (2), nao o 1. */
    assert(mge_fx_tex_cache_insert(&cache, 3u, 400u, 0) == 1);
    assert(cache.evictions == 1u);
    assert(mge_fx_tex_cache_touch(&cache, 2u) == 0);
    assert(mge_fx_tex_cache_touch(&cache, 1u) == 1);
    assert(mge_fx_tex_cache_used(&cache) == 800u);
    printf("cache textura LRU ok\n");
}

static void test_tex_cache_pinned(void)
{
    mge_fx_tex_cache cache;

    mge_fx_tex_cache_init(&cache, 1000u);
    assert(mge_fx_tex_cache_insert(&cache, 1u, 900u, 1) == 1);
    /* Nao cabe sem despejar a fixada: recusa. */
    assert(mge_fx_tex_cache_insert(&cache, 2u, 200u, 0) == 0);
    /* Maior que o orcamento inteiro: recusa. */
    assert(mge_fx_tex_cache_insert(&cache, 3u, 2000u, 0) == 0);
    assert(mge_fx_tex_cache_insert(&cache, 0u, 10u, 0) == 0);
    mge_fx_tex_cache_remove(&cache, 1u);
    assert(mge_fx_tex_cache_used(&cache) == 0u);
    assert(mge_fx_tex_cache_insert(&cache, 2u, 200u, 0) == 1);
    printf("cache textura fixada ok\n");
}

static int closef(float a, float b)
{
    return fabsf(a - b) < 0.001f;
}

static void test_shadow_projection(void)
{
    mge_fx_shadow_projection noon = mge_fx_shadow_project(
        10.0f, mge_vec3_make(0.0f, 1.0f, 0.0f), 30.0f);
    mge_fx_shadow_projection golden = mge_fx_shadow_project(
        10.0f, mge_vec3_make(0.65f, 0.60f, 0.47f), 30.0f);
    mge_fx_shadow_projection low = mge_fx_shadow_project(
        10.0f, mge_vec3_make(0.95f, 0.08f, 0.0f), 18.0f);
    mge_fx_shadow_projection night = mge_fx_shadow_project(
        10.0f, mge_vec3_make(0.0f, -1.0f, 0.0f), 30.0f);

    assert(closef(noon.length, 0.0f));
    assert(noon.alpha_scale > 0.99f);
    assert(golden.offset_x < 0.0f && golden.offset_z < 0.0f);
    assert(golden.length > 13.0f && golden.length < 14.0f);
    assert(golden.radius_scale > 1.4f);
    assert(closef(low.length, 18.0f)); /* teto, nao infinito */
    assert(low.alpha_scale > 0.0f && low.alpha_scale < 0.2f);
    assert(night.alpha_scale == 0.0f && night.length == 0.0f);
    assert(mge_fx_shadow_project(0.0f,
        mge_vec3_make(0, 1, 0), 10.0f).alpha_scale == 0.0f);
    printf("sombra projecao ok\n");
}

static void test_shadow_fade_alpha(void)
{
    assert(mge_fx_shadow_distance_fade(30.0f * 30.0f,
                                       34.0f, 46.0f) == 1.0f);
    assert(mge_fx_shadow_distance_fade(46.0f * 46.0f,
                                       34.0f, 46.0f) == 0.0f);
    {
        float mid = mge_fx_shadow_distance_fade(40.0f * 40.0f,
                                                34.0f, 46.0f);
        assert(mid > 0.2f && mid < 0.8f);
    }
    assert(mge_fx_shadow_alpha(40u, 1.0f, 1.0f) == 40u);
    assert(mge_fx_shadow_alpha(40u, 0.5f, 1.0f) == 20u);
    assert(mge_fx_shadow_alpha(255u, 1.0f, 1.0f) == 96u);
    assert(mge_fx_shadow_alpha(40u, 0.0f, 1.0f) == 0u);
    printf("sombra fade/alpha ok\n");
}

static float polygon_area(const mge_fx_xz *pts, int n)
{
    float area = 0.0f;
    int i;
    for (i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area += pts[i].x * pts[j].z - pts[j].x * pts[i].z;
    }
    return fabsf(area) * 0.5f;
}

static void test_shadow_aabb_polygon(void)
{
    static const float offsets[4][2] = {
        {-4, -3}, {4, -3}, {4, 3}, {-4, 3}
    };
    int q;
    for (q = 0; q < 4; q++) {
        mge_fx_xz poly[6];
        mge_fx_xz centroid;
        int n = mge_fx_shadow_aabb_polygon(
            -2, -1, 2, 1, offsets[q][0], offsets[q][1],
            poly, &centroid);
        assert(n == 6);
        /* Retangulo 4x2 extrudado: area = 8 + |ox|*2 + |oz|*4. */
        assert(closef(polygon_area(poly, n), 28.0f));
        assert(closef(centroid.x, offsets[q][0] * 0.5f));
        assert(closef(centroid.z, offsets[q][1] * 0.5f));
    }
    {
        mge_fx_xz poly[6];
        assert(mge_fx_shadow_aabb_polygon(
            -2, -1, 2, 1, 0, 0, poly, NULL) == 4);
        assert(mge_fx_shadow_aabb_polygon(
            2, -1, -2, 1, 1, 1, poly, NULL) == 0);
    }
    printf("sombra poligono AABB ok\n");
}

static void test_reflection_sample(void)
{
    mge_vec3 sun = mge_vec3_make(0.65f, 0.60f, 0.47f);
    mge_fx_reflection face = mge_fx_reflection_sample(
        mge_vec3_make(0, 1, 0), mge_vec3_make(0, 1, 0),
        sun, 0.1f, 0.8f);
    mge_fx_reflection grazing = mge_fx_reflection_sample(
        mge_vec3_make(0, 1, 0), mge_vec3_make(1, 0.05f, 0),
        sun, 0.1f, 0.8f);
    mge_fx_reflection aligned = mge_fx_reflection_sample(
        mge_vec3_make(0, 1, 0),
        mge_vec3_make(-0.65f, 0.60f, -0.47f),
        sun, 0.1f, 0.8f);
    mge_fx_reflection rough = mge_fx_reflection_sample(
        mge_vec3_make(0, 1, 0),
        mge_vec3_make(-0.65f, 0.60f, -0.47f),
        sun, 1.0f, 0.8f);

    assert(closef(mge_vec3_length_sq(face.reflected), 1.0f));
    assert(face.reflected.y > 0.99f);
    assert(face.u >= 0.0f && face.u < 1.0f);
    assert(face.v >= 0.0f && face.v <= 1.0f);
    assert(grazing.fresnel > face.fresnel + 0.5f);
    assert(grazing.energy > face.energy);
    assert(aligned.specular > rough.specular);
    assert(aligned.reflected.x > 0.6f &&
           aligned.reflected.z > 0.4f);
    assert(mge_fx_reflection_sample(
        mge_vec3_make(0, 0, 0), mge_vec3_make(0, 0, 0),
        mge_vec3_make(0, 0, 0), 0.0f, 1.0f).energy > 0.0f);
    printf("reflexo envmap/fresnel ok\n");
}

static void test_water_normal(void)
{
    mge_vec3 flat = mge_fx_water_normal(3, 4, 1.0f, 0.0f);
    mge_vec3 a = mge_fx_water_normal(3, 4, 1.0f, 1.0f);
    mge_vec3 b = mge_fx_water_normal(3, 4, 1.4f, 1.0f);
    assert(flat.x == 0.0f && flat.y == 1.0f && flat.z == 0.0f);
    assert(closef(mge_vec3_length_sq(a), 1.0f));
    assert(a.y > 0.9f && a.y < 1.0f);
    assert(fabsf(a.x - b.x) + fabsf(a.z - b.z) > 0.001f);
    printf("reflexo normal agua ok\n");
}

int main(void)
{
    test_particles_emit_update();
    test_particles_gravity_fade();
    test_daylight();
    test_tex_cache_lru();
    test_tex_cache_pinned();
    test_shadow_projection();
    test_shadow_fade_alpha();
    test_shadow_aabb_polygon();
    test_reflection_sample();
    test_water_normal();
    printf("MGEPS2 fx: todos os testes passaram\n");
    return 0;
}
