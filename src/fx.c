/*
 * MGEPS2 - efeitos do renderer (particulas, dia/noite, cache de
 * textura). Logica original, sem alocacao dinamica.
 */

#include <string.h>

#include "mgeps2/fx.h"

#define MGE_FX_GRAVITY 9.8f

static uint32_t fx_rng_next(mge_fx_particles *fx)
{
    uint32_t x = fx->rng;
    if (x == 0u) {
        x = 0x9e3779b9u;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    fx->rng = x;
    return x;
}

/* Float em -1..1 a partir do rng. */
static float fx_rng_signed(mge_fx_particles *fx)
{
    return (float)(fx_rng_next(fx) >> 8) / 8388608.0f - 1.0f;
}

void mge_fx_particles_init(mge_fx_particles *fx, uint32_t seed)
{
    if (fx == NULL) {
        return;
    }
    memset(fx, 0, sizeof(*fx));
    fx->rng = seed != 0u ? seed : 0x1234567u;
}

int mge_fx_emit(mge_fx_particles *fx, mge_vec3 origin, mge_vec3 direction,
                float speed, float spread, float life, float size,
                uint8_t r, uint8_t g, uint8_t b, int gravity, int count)
{
    int born = 0;
    int i;

    if (fx == NULL || count <= 0 || life <= 0.0f) {
        return 0;
    }
    if (spread < 0.0f) {
        spread = 0.0f;
    }
    if (spread > 1.0f) {
        spread = 1.0f;
    }
    direction = mge_vec3_normalize(direction);

    for (i = 0; i < MGE_FX_MAX_PARTICLES && born < count; i++) {
        mge_fx_particle *p = &fx->particles[i];
        mge_vec3 jitter;
        float jitter_speed;

        if (p->life > 0.0f) {
            continue;
        }
        jitter = mge_vec3_make(fx_rng_signed(fx), fx_rng_signed(fx),
                               fx_rng_signed(fx));
        jitter_speed = speed * spread;
        p->position = origin;
        p->velocity = mge_vec3_make(
            direction.x * speed + jitter.x * jitter_speed,
            direction.y * speed + jitter.y * jitter_speed,
            direction.z * speed + jitter.z * jitter_speed);
        p->life = life * (0.75f + 0.25f * (fx_rng_signed(fx) * 0.5f + 0.5f));
        p->life_max = p->life;
        p->size = size;
        p->r = r;
        p->g = g;
        p->b = b;
        p->gravity = gravity ? 1u : 0u;
        born++;
    }
    fx->alive += born;
    return born;
}

void mge_fx_update(mge_fx_particles *fx, float dt_seconds)
{
    int i;

    if (fx == NULL || dt_seconds <= 0.0f) {
        return;
    }
    for (i = 0; i < MGE_FX_MAX_PARTICLES; i++) {
        mge_fx_particle *p = &fx->particles[i];
        if (p->life <= 0.0f) {
            continue;
        }
        p->life -= dt_seconds;
        if (p->life <= 0.0f) {
            p->life = 0.0f;
            if (fx->alive > 0) {
                fx->alive--;
            }
            continue;
        }
        if (p->gravity) {
            p->velocity.y -= MGE_FX_GRAVITY * dt_seconds;
        }
        p->position.x += p->velocity.x * dt_seconds;
        p->position.y += p->velocity.y * dt_seconds;
        p->position.z += p->velocity.z * dt_seconds;
    }
}

int mge_fx_alive_count(const mge_fx_particles *fx)
{
    return fx == NULL ? 0 : fx->alive;
}

uint8_t mge_fx_particle_alpha(const mge_fx_particle *particle)
{
    float t;
    if (particle == NULL || particle->life <= 0.0f ||
        particle->life_max <= 0.0f) {
        return 0;
    }
    t = particle->life / particle->life_max;
    if (t > 1.0f) {
        t = 1.0f;
    }
    return (uint8_t)(t * 255.0f);
}

/* Marcos do dia: hora, ceu RGB, sol, ambiente. */
typedef struct {
    float hour;
    uint8_t r, g, b;
    float sun;
    float ambient;
} fx_day_key;

static const fx_day_key fx_day_keys[] = {
    { 0.0f,  8,  10, 26,  0.00f, 0.18f },
    { 5.5f,  24, 28, 52,  0.02f, 0.22f },
    { 7.0f,  232, 150, 96, 0.45f, 0.45f },
    { 9.0f,  120, 180, 235, 0.90f, 0.75f },
    { 13.0f, 135, 200, 245, 1.00f, 0.85f },
    { 17.5f, 240, 160, 90,  0.55f, 0.55f },
    { 19.0f, 70, 60, 110,  0.08f, 0.30f },
    { 20.5f, 12, 14, 34,   0.00f, 0.20f },
    { 24.0f, 8,  10, 26,   0.00f, 0.18f }
};

static uint8_t fx_lerp_u8(uint8_t a, uint8_t b, float t)
{
    float v = (float)a + ((float)b - (float)a) * t;
    if (v < 0.0f) {
        v = 0.0f;
    }
    if (v > 255.0f) {
        v = 255.0f;
    }
    return (uint8_t)(v + 0.5f);
}

mge_fx_daylight mge_fx_daylight_at(float hour)
{
    mge_fx_daylight out;
    int i;
    int count = (int)(sizeof(fx_day_keys) / sizeof(fx_day_keys[0]));

    while (hour < 0.0f) {
        hour += 24.0f;
    }
    while (hour >= 24.0f) {
        hour -= 24.0f;
    }
    for (i = 0; i + 1 < count; i++) {
        const fx_day_key *a = &fx_day_keys[i];
        const fx_day_key *b = &fx_day_keys[i + 1];
        if (hour >= a->hour && hour <= b->hour) {
            float span = b->hour - a->hour;
            float t = span > 0.0f ? (hour - a->hour) / span : 0.0f;
            out.sky_r = fx_lerp_u8(a->r, b->r, t);
            out.sky_g = fx_lerp_u8(a->g, b->g, t);
            out.sky_b = fx_lerp_u8(a->b, b->b, t);
            out.sun_intensity = a->sun + (b->sun - a->sun) * t;
            out.ambient = a->ambient + (b->ambient - a->ambient) * t;
            return out;
        }
    }
    out.sky_r = fx_day_keys[0].r;
    out.sky_g = fx_day_keys[0].g;
    out.sky_b = fx_day_keys[0].b;
    out.sun_intensity = fx_day_keys[0].sun;
    out.ambient = fx_day_keys[0].ambient;
    return out;
}

void mge_fx_tex_cache_init(mge_fx_tex_cache *cache, uint32_t budget_bytes)
{
    if (cache == NULL) {
        return;
    }
    memset(cache, 0, sizeof(*cache));
    cache->budget_bytes = budget_bytes;
}

static mge_fx_tex_entry *fx_tex_find(mge_fx_tex_cache *cache, uint32_t id)
{
    int i;
    for (i = 0; i < MGE_FX_TEX_CACHE_SLOTS; i++) {
        if (cache->entries[i].id == id && id != 0u) {
            return &cache->entries[i];
        }
    }
    return NULL;
}

int mge_fx_tex_cache_touch(mge_fx_tex_cache *cache, uint32_t id)
{
    mge_fx_tex_entry *entry;

    if (cache == NULL || id == 0u) {
        return 0;
    }
    entry = fx_tex_find(cache, id);
    if (entry == NULL) {
        cache->misses++;
        return 0;
    }
    entry->last_used = ++cache->clock;
    cache->hits++;
    return 1;
}

int mge_fx_tex_cache_insert(mge_fx_tex_cache *cache, uint32_t id,
                            uint32_t bytes, int pinned)
{
    mge_fx_tex_entry *entry;
    int i;

    if (cache == NULL || id == 0u || bytes == 0u ||
        bytes > cache->budget_bytes) {
        return 0;
    }
    entry = fx_tex_find(cache, id);
    if (entry != NULL) {
        entry->last_used = ++cache->clock;
        entry->pinned = pinned ? 1 : entry->pinned;
        return 1;
    }
    /* Despeja LRU nao fixadas ate caber. */
    while (cache->used_bytes + bytes > cache->budget_bytes) {
        mge_fx_tex_entry *victim = NULL;
        for (i = 0; i < MGE_FX_TEX_CACHE_SLOTS; i++) {
            mge_fx_tex_entry *e = &cache->entries[i];
            if (e->id == 0u || e->pinned) {
                continue;
            }
            if (victim == NULL || e->last_used < victim->last_used) {
                victim = e;
            }
        }
        if (victim == NULL) {
            return 0;
        }
        cache->used_bytes -= victim->bytes;
        victim->id = 0u;
        victim->bytes = 0u;
        cache->evictions++;
    }
    for (i = 0; i < MGE_FX_TEX_CACHE_SLOTS; i++) {
        if (cache->entries[i].id == 0u) {
            cache->entries[i].id = id;
            cache->entries[i].bytes = bytes;
            cache->entries[i].last_used = ++cache->clock;
            cache->entries[i].pinned = pinned ? 1 : 0;
            cache->used_bytes += bytes;
            return 1;
        }
    }
    return 0;
}

void mge_fx_tex_cache_remove(mge_fx_tex_cache *cache, uint32_t id)
{
    mge_fx_tex_entry *entry;

    if (cache == NULL) {
        return;
    }
    entry = fx_tex_find(cache, id);
    if (entry == NULL) {
        return;
    }
    cache->used_bytes -= entry->bytes;
    entry->id = 0u;
    entry->bytes = 0u;
    entry->pinned = 0;
}

uint32_t mge_fx_tex_cache_used(const mge_fx_tex_cache *cache)
{
    return cache == NULL ? 0u : cache->used_bytes;
}
