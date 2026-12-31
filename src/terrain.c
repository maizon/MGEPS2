/* MGEPS2 - Terrain Renderer reutilizavel. Ver terrain.h. */
#include "mgeps2/terrain.h"

#include <math.h>

static float clampf_(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

float mge_terrain_height(const mge_terrain *t, float x, float z)
{
    float fx, fz, tx, tz, a, b, c, d;
    int ix, iz;
    if (!t || !t->height || t->n < 2 || t->size <= 0.0f)
        return 0.0f;
    fx = (x - t->origin_x) / t->size * (float)(t->n - 1);
    fz = (z - t->origin_z) / t->size * (float)(t->n - 1);
    fx = clampf_(fx, 0.0f, (float)(t->n - 1));
    fz = clampf_(fz, 0.0f, (float)(t->n - 1));
    ix = (int)fx; iz = (int)fz;
    if (ix > t->n - 2) ix = t->n - 2;
    if (iz > t->n - 2) iz = t->n - 2;
    tx = fx - (float)ix; tz = fz - (float)iz;
    a = t->height[iz * t->n + ix];
    b = t->height[iz * t->n + ix + 1];
    c = t->height[(iz + 1) * t->n + ix];
    d = t->height[(iz + 1) * t->n + ix + 1];
    return (a * (1.0f - tx) + b * tx) * (1.0f - tz) +
           (c * (1.0f - tx) + d * tx) * tz;
}

mge_vec3 mge_terrain_normal(const mge_terrain *t, float x, float z)
{
    float step, hx, hz, len;
    if (!t || t->n < 2 || t->size <= 0.0f)
        return mge_vec3_make(0.0f, 1.0f, 0.0f);
    step = t->size / (float)(t->n - 1);
    hx = mge_terrain_height(t, x + step, z) -
         mge_terrain_height(t, x - step, z);
    hz = mge_terrain_height(t, x, z + step) -
         mge_terrain_height(t, x, z - step);
    len = sqrtf(hx * hx + 4.0f * step * step + hz * hz);
    if (len <= 0.000001f)
        return mge_vec3_make(0.0f, 1.0f, 0.0f);
    return mge_vec3_make(-hx / len, 2.0f * step / len, -hz / len);
}

float mge_terrain_slope(const mge_terrain *t, float x, float z)
{
    mge_vec3 n = mge_terrain_normal(t, x, z);
    return clampf_(1.0f - n.y, 0.0f, 1.0f);
}

mge_terrain_material mge_terrain_material_at(const mge_terrain *t,
                                             float x, float z,
                                             float moisture)
{
    float h = mge_terrain_height(t, x, z);
    float s = mge_terrain_slope(t, x, z);
    if (s > 0.42f) return MGE_TERRAIN_ROCK;
    if (s > 0.26f) return MGE_TERRAIN_GRAVEL;
    if (moisture > 0.72f && s < 0.10f) return MGE_TERRAIN_WET;
    if (h < 0.6f && moisture < 0.35f) return MGE_TERRAIN_SAND;
    if (moisture < 0.28f && s > 0.12f) return MGE_TERRAIN_DIRT;
    return MGE_TERRAIN_GRASS;
}

void mge_terrain_material_color(mge_terrain_material m,
                                unsigned char *r, unsigned char *g,
                                unsigned char *b)
{
    static const unsigned char colors[6][3] = {
        {96, 138, 66},   /* grass */
        {138, 104, 72},  /* dirt */
        {148, 142, 134}, /* rock */
        {214, 192, 146}, /* sand */
        {158, 150, 138}, /* gravel */
        {92, 84, 62}     /* wet */
    };
    int i = (int)m;
    if (i < 0 || i > 5) i = 0;
    *r = colors[i][0]; *g = colors[i][1]; *b = colors[i][2];
}

int mge_terrain_lod_step(float dist)
{
    if (dist < 48.0f) return 1;
    if (dist < 96.0f) return 2;
    if (dist < 160.0f) return 4;
    return 8;
}

/* Value noise deterministico: hash inteiro da celula, suave. */
static float hash01_(int x, int z, unsigned int seed)
{
    unsigned int h = seed + (unsigned int)x * 374761393u +
                     (unsigned int)z * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}

static float noise2_(float x, float z, unsigned int seed)
{
    int ix = (int)floorf(x), iz = (int)floorf(z);
    float tx = x - (float)ix, tz = z - (float)iz;
    float sx = tx * tx * (3.0f - 2.0f * tx);
    float sz = tz * tz * (3.0f - 2.0f * tz);
    float a = hash01_(ix, iz, seed), b = hash01_(ix + 1, iz, seed);
    float c = hash01_(ix, iz + 1, seed), d = hash01_(ix + 1, iz + 1, seed);
    return (a * (1.0f - sx) + b * sx) * (1.0f - sz) +
           (c * (1.0f - sx) + d * sx) * sz;
}

void mge_terrain_generate_world(float *height, int n, float size,
                                float origin_x, float origin_z,
                                unsigned int seed, float amplitude,
                                float base, float flat_mask,
                                float feature_scale)
{
    int ix, iz;
    float cell;
    if (!height || n < 2 || size <= 0.0f) return;
    if (feature_scale <= 0.0f) feature_scale = size;
    flat_mask = clampf_(flat_mask, 0.0f, 1.0f);
    cell = size / (float)(n - 1);
    for (iz = 0; iz < n; iz++) {
        for (ix = 0; ix < n; ix++) {
            /* coordenadas de mundo: borda compartilhada entre
             * chunks vizinhos tem o mesmo (u,v) = mesma altura */
            float u = (origin_x + (float)ix * cell) / feature_scale;
            float v = (origin_z + (float)iz * cell) / feature_scale;
            float f = 0.0f, amp = 0.55f, freq = 2.0f;
            float ridge, h;
            int oct;
            for (oct = 0; oct < 4; oct++) {
                f += amp * noise2_(u * freq, v * freq,
                                   seed + (unsigned int)oct * 101u);
                amp *= 0.5f;
                freq *= 2.1f;
            }
            ridge = 1.0f - fabsf(noise2_(u * 3.0f, v * 3.0f,
                                         seed + 777u) * 2.0f - 1.0f);
            h = base + amplitude * (f * 0.78f + ridge * ridge * 0.34f -
                                    0.42f);
            height[iz * n + ix] =
                h * (1.0f - flat_mask) + base * flat_mask;
        }
    }
}

void mge_terrain_generate(float *height, int n, float size,
                          unsigned int seed, float amplitude,
                          float base, float flat_mask)
{
    mge_terrain_generate_world(height, n, size, 0.0f, 0.0f, seed,
                               amplitude, base, flat_mask, size);
}

static float smooth01_(float a, float b, float v)
{
    float t;
    if (b <= a) return v >= b ? 1.0f : 0.0f;
    t = clampf_((v - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

void mge_terrain_erode_thermal(float *height, float *scratch, int n,
                               float talus, int iterations)
{
    int it, ix, iz, i;
    if (!height || !scratch || n < 3 || talus < 0.0f) return;
    for (it = 0; it < iterations; it++) {
        for (i = 0; i < n * n; i++) scratch[i] = height[i];
        for (iz = 0; iz < n; iz++) {
            for (ix = 0; ix < n; ix++) {
                static const int dx[4] = {1, -1, 0, 0};
                static const int dz[4] = {0, 0, 1, -1};
                int k;
                float h = scratch[iz * n + ix];
                for (k = 0; k < 4; k++) {
                    int jx = ix + dx[k], jz = iz + dz[k];
                    float diff, move;
                    if (jx < 0 || jz < 0 || jx >= n || jz >= n)
                        continue;
                    diff = h - scratch[jz * n + jx];
                    if (diff <= talus) continue;
                    move = (diff - talus) * 0.25f;
                    height[iz * n + ix] -= move;
                    height[jz * n + jx] += move;
                }
            }
        }
    }
}

void mge_terrain_material_blend(const mge_terrain *t, float x, float z,
                                float moisture, float weights[6])
{
    float h, s, rock, gravel, wet, sand, dirt, grass, sum;
    int i;
    for (i = 0; i < 6; i++) weights[i] = 0.0f;
    if (!t) { weights[MGE_TERRAIN_GRASS] = 1.0f; return; }
    h = mge_terrain_height(t, x, z);
    s = mge_terrain_slope(t, x, z);
    moisture = clampf_(moisture, 0.0f, 1.0f);
    rock = smooth01_(0.17f, 0.38f, s);
    gravel = smooth01_(0.06f, 0.17f, s) * (1.0f - rock);
    wet = smooth01_(0.62f, 0.82f, moisture) *
          (1.0f - smooth01_(0.015f, 0.05f, s));
    sand = (1.0f - smooth01_(0.2f, 1.2f, h)) *
           (1.0f - smooth01_(0.25f, 0.45f, moisture));
    dirt = (1.0f - smooth01_(0.20f, 0.40f, moisture)) *
           smooth01_(0.015f, 0.06f, s);
    grass = 1.0f;
    weights[MGE_TERRAIN_GRASS] = grass;
    weights[MGE_TERRAIN_DIRT] = dirt * 0.9f;
    weights[MGE_TERRAIN_ROCK] = rock * 1.7f;
    weights[MGE_TERRAIN_SAND] = sand * 1.4f;
    weights[MGE_TERRAIN_GRAVEL] = gravel * 0.85f;
    weights[MGE_TERRAIN_WET] = wet * 1.4f;
    sum = 0.0f;
    for (i = 0; i < 6; i++) sum += weights[i];
    if (sum <= 0.0f) { weights[MGE_TERRAIN_GRASS] = 1.0f; return; }
    for (i = 0; i < 6; i++) weights[i] /= sum;
}

void mge_terrain_blended_color(const mge_terrain *t, float x, float z,
                               float moisture, unsigned char *r,
                               unsigned char *g, unsigned char *b)
{
    float w[6], cr = 0.0f, cg = 0.0f, cb = 0.0f;
    int i;
    mge_terrain_material_blend(t, x, z, moisture, w);
    for (i = 0; i < 6; i++) {
        unsigned char mr, mg, mb;
        mge_terrain_material_color((mge_terrain_material)i, &mr, &mg, &mb);
        cr += w[i] * (float)mr;
        cg += w[i] * (float)mg;
        cb += w[i] * (float)mb;
    }
    *r = (unsigned char)clampf_(cr + 0.5f, 0.0f, 255.0f);
    *g = (unsigned char)clampf_(cg + 0.5f, 0.0f, 255.0f);
    *b = (unsigned char)clampf_(cb + 0.5f, 0.0f, 255.0f);
}

void mge_terrain_bounds(const mge_terrain *t, float x0, float z0,
                        float x1, float z1, float *out_min,
                        float *out_max)
{
    float cell, mn = 1e30f, mx = -1e30f, x, z;
    if (!t || !out_min || !out_max) return;
    if (x1 < x0) { float tmp = x0; x0 = x1; x1 = tmp; }
    if (z1 < z0) { float tmp = z0; z0 = z1; z1 = tmp; }
    cell = (t->n > 1 && t->size > 0.0f) ?
           t->size / (float)(t->n - 1) : 1.0f;
    for (z = z0; z <= z1 + cell * 0.5f; z += cell) {
        for (x = x0; x <= x1 + cell * 0.5f; x += cell) {
            float h = mge_terrain_height(t, x, z);
            if (h < mn) mn = h;
            if (h > mx) mx = h;
        }
    }
    *out_min = mn;
    *out_max = mx;
}

void mge_terrain_flatten_road(float *height, float *scratch, int n,
                              float size, float origin_x, float origin_z,
                              float ax, float az, float bx, float bz,
                              float half_width, float feather,
                              float max_grade)
{
    enum { PROFILE_MAX = 256 };
    float profile[PROFILE_MAX];
    float dx, dz, len2, len, cell;
    int i, ix, iz, samples;
    mge_terrain src;
    if (!height || !scratch || n < 2 || size <= 0.0f) return;
    dx = bx - ax; dz = bz - az;
    len2 = dx * dx + dz * dz;
    if (len2 <= 0.0001f) return;
    len = sqrtf(len2);
    cell = size / (float)(n - 1);
    for (i = 0; i < n * n; i++) scratch[i] = height[i];
    src.height = scratch; src.n = n; src.size = size;
    src.origin_x = origin_x; src.origin_z = origin_z;
    samples = (int)(len / cell) + 1;
    if (samples < 2) samples = 2;
    if (samples > PROFILE_MAX) samples = PROFILE_MAX;
    for (i = 0; i < samples; i++) {
        float tt = (float)i / (float)(samples - 1);
        profile[i] = mge_terrain_height(&src, ax + dx * tt,
                                        az + dz * tt);
    }
    /* limita inclinacao longitudinal nos dois sentidos */
    if (max_grade > 0.0f) {
        float step_len = len / (float)(samples - 1);
        float max_step = max_grade * step_len;
        for (i = 1; i < samples; i++)
            profile[i] = clampf_(profile[i], profile[i - 1] - max_step,
                                 profile[i - 1] + max_step);
        for (i = samples - 2; i >= 0; i--)
            profile[i] = clampf_(profile[i], profile[i + 1] - max_step,
                                 profile[i + 1] + max_step);
    }
    if (feather < 0.01f) feather = 0.01f;
    for (iz = 0; iz < n; iz++) {
        for (ix = 0; ix < n; ix++) {
            float wx = origin_x + (float)ix * cell;
            float wz = origin_z + (float)iz * cell;
            float tt = ((wx - ax) * dx + (wz - az) * dz) / len2;
            float px, pz, dist, w, target, pos;
            int pi;
            tt = clampf_(tt, 0.0f, 1.0f);
            px = ax + dx * tt; pz = az + dz * tt;
            dist = sqrtf((wx - px) * (wx - px) +
                         (wz - pz) * (wz - pz));
            if (dist > half_width + feather) continue;
            w = 1.0f - smooth01_(half_width, half_width + feather,
                                 dist);
            pos = tt * (float)(samples - 1);
            pi = (int)pos;
            if (pi > samples - 2) pi = samples - 2;
            target = profile[pi] * (1.0f - (pos - (float)pi)) +
                     profile[pi + 1] * (pos - (float)pi);
            height[iz * n + ix] =
                scratch[iz * n + ix] * (1.0f - w) + target * w;
        }
    }
}

int mge_terrain_lod_indices(int n, int step, unsigned short *out,
                            int cap)
{
    int rows, cols, count, r, c, k = 0;
    if (n < 2 || step < 1 || (n - 1) % step != 0) return 0;
    if (n * n > 0xFFFE) return 0;
    rows = (n - 1) / step;
    cols = (n - 1) / step + 1;
    count = rows * (cols * 2) + (rows - 1);
    if (!out || cap < count) return count;
    for (r = 0; r < rows; r++) {
        if (r > 0) out[k++] = 0xFFFFu;
        for (c = 0; c < cols; c++) {
            out[k++] = (unsigned short)((r * step) * n + c * step);
            out[k++] = (unsigned short)(((r + 1) * step) * n +
                                        c * step);
        }
    }
    return count;
}

float mge_terrain_geomorph(float dist, float lod_dist)
{
    if (lod_dist <= 0.0f) return 1.0f;
    return smooth01_(lod_dist * 0.75f, lod_dist, dist);
}
