/*
 * MGEPS2 - efeitos do renderer (particulas, dia/noite, cache de
 * textura). Logica original, sem alocacao dinamica.
 */

#include <math.h>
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

static float fx_clamp01(float v)
{
    if (!(v > 0.0f)) {
        return 0.0f;
    }
    return v > 1.0f ? 1.0f : v;
}

static float fx_smooth01(float v)
{
    v = fx_clamp01(v);
    return v * v * (3.0f - 2.0f * v);
}

mge_fx_shadow_projection mge_fx_shadow_project(float height,
                                                mge_vec3 sun_dir,
                                                float max_length)
{
    mge_fx_shadow_projection out;
    float sun_len_sq = mge_vec3_length_sq(sun_dir);
    float inv_sun_y;
    float scale;

    out.offset_x = 0.0f;
    out.offset_z = 0.0f;
    out.length = 0.0f;
    out.alpha_scale = 0.0f;
    out.radius_scale = 1.0f;
    if (!(height > 0.0f) || !(sun_len_sq > 0.000001f)) {
        return out;
    }
    sun_dir = mge_vec3_normalize(sun_dir);
    if (!(max_length > 0.0f)) {
        max_length = height * 2.5f;
    }

    /* Sol abaixo do horizonte nao projeta; perto dele a sombra
     * alonga, perde contraste e ganha penumbra em vez de virar
     * uma faixa preta infinita atravessando o mapa. */
    out.alpha_scale = fx_smooth01((sun_dir.y - 0.03f) / 0.32f);
    if (out.alpha_scale <= 0.0f) {
        return out;
    }
    inv_sun_y = 1.0f / (sun_dir.y > 0.18f ? sun_dir.y : 0.18f);
    out.offset_x = -height * sun_dir.x * inv_sun_y;
    out.offset_z = -height * sun_dir.z * inv_sun_y;
    out.length = sqrtf(out.offset_x * out.offset_x +
                       out.offset_z * out.offset_z);
    if (out.length > max_length && out.length > 0.0f) {
        scale = max_length / out.length;
        out.offset_x *= scale;
        out.offset_z *= scale;
        out.length = max_length;
    }
    out.radius_scale = 1.0f + out.length * 0.035f;
    if (out.radius_scale > 1.45f) {
        out.radius_scale = 1.45f;
    }
    return out;
}

float mge_fx_shadow_distance_fade(float dist_sq, float fade_start,
                                  float fade_end)
{
    float start_sq;
    float end_sq;
    float t;

    if (!(fade_end > fade_start) || !(fade_start >= 0.0f)) {
        return 1.0f;
    }
    if (!(dist_sq > 0.0f)) {
        return 1.0f;
    }
    start_sq = fade_start * fade_start;
    end_sq = fade_end * fade_end;
    if (dist_sq <= start_sq) {
        return 1.0f;
    }
    if (dist_sq >= end_sq) {
        return 0.0f;
    }
    t = (dist_sq - start_sq) / (end_sq - start_sq);
    return 1.0f - fx_smooth01(t);
}

uint8_t mge_fx_shadow_alpha(uint8_t base_alpha, float distance_fade,
                            float projection_alpha)
{
    float alpha = (float)base_alpha * fx_clamp01(distance_fade) *
                  fx_clamp01(projection_alpha);
    if (!(alpha > 0.0f)) {
        return 0u;
    }
    if (alpha > 96.0f) {
        alpha = 96.0f;
    }
    return (uint8_t)(alpha + 0.5f);
}

static float fx_xz_cross(mge_fx_xz o, mge_fx_xz a, mge_fx_xz b)
{
    return (a.x - o.x) * (b.z - o.z) -
           (a.z - o.z) * (b.x - o.x);
}

int mge_fx_shadow_aabb_polygon(float min_x, float min_z,
                               float max_x, float max_z,
                               float offset_x, float offset_z,
                               mge_fx_xz out[6], mge_fx_xz *centroid)
{
    mge_fx_xz pts[8];
    mge_fx_xz hull[16];
    int i;
    int j;
    int n = 0;
    int lower;

    if (out == NULL || !(max_x > min_x) || !(max_z > min_z)) {
        return 0;
    }
    pts[0].x = min_x;            pts[0].z = min_z;
    pts[1].x = max_x;            pts[1].z = min_z;
    pts[2].x = max_x;            pts[2].z = max_z;
    pts[3].x = min_x;            pts[3].z = max_z;
    for (i = 0; i < 4; i++) {
        pts[i + 4].x = pts[i].x + offset_x;
        pts[i + 4].z = pts[i].z + offset_z;
    }

    /* Monotonic chain com insertion sort: 8 pontos, sem qsort e
     * sem alocacao. Pontos colineares internos sao removidos,
     * deixando no maximo o hexagono da extrusao. */
    for (i = 1; i < 8; i++) {
        mge_fx_xz key = pts[i];
        j = i - 1;
        while (j >= 0 && (pts[j].x > key.x ||
               (pts[j].x == key.x && pts[j].z > key.z))) {
            pts[j + 1] = pts[j];
            j--;
        }
        pts[j + 1] = key;
    }
    for (i = 0; i < 8; i++) {
        if (i > 0 && pts[i].x == pts[i - 1].x &&
            pts[i].z == pts[i - 1].z) {
            continue;
        }
        while (n >= 2 &&
               fx_xz_cross(hull[n - 2], hull[n - 1], pts[i]) <= 0.0f) {
            n--;
        }
        hull[n++] = pts[i];
    }
    lower = n;
    for (i = 7; i >= 0; i--) {
        if (i < 7 && pts[i].x == pts[i + 1].x &&
            pts[i].z == pts[i + 1].z) {
            continue;
        }
        while (n > lower &&
               fx_xz_cross(hull[n - 2], hull[n - 1], pts[i]) <= 0.0f) {
            n--;
        }
        hull[n++] = pts[i];
    }
    if (n > 1) {
        n--; /* ultimo ponto repete o primeiro */
    }
    if (n < 3 || n > 6) {
        return 0;
    }
    if (centroid != NULL) {
        centroid->x = 0.0f;
        centroid->z = 0.0f;
    }
    for (i = 0; i < n; i++) {
        out[i] = hull[i];
        if (centroid != NULL) {
            centroid->x += hull[i].x;
            centroid->z += hull[i].z;
        }
    }
    if (centroid != NULL) {
        centroid->x /= (float)n;
        centroid->z /= (float)n;
    }
    return n;
}

/* atan aproximado (|erro| ~0,001 rad): reflexo roda por canto
 * de caixa/vertice de agua no EE, atan2f/asinf/powf de libm
 * custariam mais que o resto da conta junta. */
static float fx_fast_atan(float x)
{
    float x2 = x * x;
    return x * (0.999866f + x2 * (-0.330299f + x2 *
                (0.180141f + x2 * (-0.085133f + x2 * 0.020835f))));
}

static float fx_fast_atan2(float y, float x)
{
    float ax = fabsf(x);
    float ay = fabsf(y);
    float a;
    if (ax < 0.000001f && ay < 0.000001f) {
        return 0.0f;
    }
    if (ax >= ay) {
        a = fx_fast_atan(ay / ax);
    } else {
        a = 1.5707963f - fx_fast_atan(ax / ay);
    }
    if (x < 0.0f) {
        a = 3.1415927f - a;
    }
    return y < 0.0f ? -a : a;
}

static float fx_pow_int(float base, int exponent)
{
    float result = 1.0f;
    while (exponent > 0) {
        if (exponent & 1) {
            result *= base;
        }
        base *= base;
        exponent >>= 1;
    }
    return result;
}

mge_fx_reflection mge_fx_reflection_sample(mge_vec3 normal,
                                           mge_vec3 view_dir,
                                           mge_vec3 sun_dir,
                                           float roughness,
                                           float strength)
{
    mge_fx_reflection out;
    mge_vec3 half_dir;
    float ndv;
    float ndh;
    float grazing;
    float exponent;

    roughness = fx_clamp01(roughness);
    strength = fx_clamp01(strength);
    normal = mge_vec3_length_sq(normal) > 0.000001f ?
        mge_vec3_normalize(normal) : mge_vec3_make(0.0f, 1.0f, 0.0f);
    view_dir = mge_vec3_length_sq(view_dir) > 0.000001f ?
        mge_vec3_normalize(view_dir) : mge_vec3_make(0.0f, 0.0f, 1.0f);
    sun_dir = mge_vec3_length_sq(sun_dir) > 0.000001f ?
        mge_vec3_normalize(sun_dir) : mge_vec3_make(0.0f, 1.0f, 0.0f);

    ndv = mge_vec3_dot(normal, view_dir);
    out.reflected = mge_vec3_sub(
        mge_vec3_scale(normal, 2.0f * ndv), view_dir);
    out.reflected = mge_vec3_normalize(out.reflected);
    out.u = 0.5f + fx_fast_atan2(out.reflected.z,
                                 out.reflected.x) * 0.15915494f;
    out.u -= floorf(out.u);
    {
        float ry = out.reflected.y;
        float horiz = sqrtf(1.0f - ry * ry > 0.0f ?
                            1.0f - ry * ry : 0.0f);
        out.v = fx_clamp01(0.5f -
            fx_fast_atan2(ry, horiz) * 0.31830989f);
    }

    grazing = 1.0f - fx_clamp01(ndv);
    grazing = grazing * grazing;
    grazing = grazing * grazing * (1.0f - fx_clamp01(ndv));
    out.fresnel = 0.04f + 0.96f * grazing;

    half_dir = mge_vec3_add(view_dir, sun_dir);
    half_dir = mge_vec3_length_sq(half_dir) > 0.000001f ?
        mge_vec3_normalize(half_dir) : normal;
    ndh = fx_clamp01(mge_vec3_dot(normal, half_dir));
    exponent = 8.0f + 88.0f * (1.0f - roughness) *
               (1.0f - roughness);
    out.specular = fx_pow_int(ndh, (int)(exponent + 0.5f)) *
                   strength *
                   (1.0f - roughness * 0.65f);
    out.energy = fx_clamp01(strength *
        (0.30f + 0.70f * out.fresnel) + out.specular * 0.35f);
    return out;
}

mge_vec3 mge_fx_water_normal(float x, float z, float time_seconds,
                             float amplitude)
{
    float dx;
    float dz;

    amplitude = fx_clamp01(amplitude);
    if (amplitude <= 0.0f) {
        return mge_vec3_make(0.0f, 1.0f, 0.0f);
    }
    /* Derivadas de tres ondas senoidais; frequencias diferentes
     * evitam o padrao xadrez de uma grade unica. */
    dx = cosf(x * 1.35f + z * 0.42f + time_seconds * 1.9f) * 0.16f +
         cosf(x * -0.61f + z * 1.72f - time_seconds * 1.35f) * 0.10f +
         cosf(x * 2.65f - z * 1.18f + time_seconds * 2.7f) * 0.05f;
    dz = cosf(x * 0.38f + z * 1.48f - time_seconds * 1.65f) * 0.15f +
         cosf(x * 1.83f + z * -0.54f + time_seconds * 1.15f) * 0.09f +
         cosf(x * -1.22f + z * 2.91f - time_seconds * 2.35f) * 0.05f;
    return mge_vec3_normalize(mge_vec3_make(
        -dx * amplitude, 1.0f, -dz * amplitude));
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
