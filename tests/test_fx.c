#include <assert.h>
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

int main(void)
{
    test_particles_emit_update();
    test_particles_gravity_fade();
    test_daylight();
    test_tex_cache_lru();
    test_tex_cache_pinned();
    printf("MGEPS2 fx: todos os testes passaram\n");
    return 0;
}
