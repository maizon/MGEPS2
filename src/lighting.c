/*
 * MGEPS2 - Lighting Pipeline (sol/hemisferio/fill, luzes
 * pontuais, sombra/AO assados, lightmap por vertice e por
 * textura). Logica original, sem alocacao dinamica.
 */

#include <math.h>
#include <string.h>

#include "mgeps2/lighting.h"

static float clampf(float v, float lo, float hi)
{
    if (!(v >= lo)) return lo; /* tambem captura NaN */
    if (v > hi) return hi;
    return v;
}

static int finite3(mge_vec3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static int finite_color(mge_light_color c)
{
    return isfinite(c.r) && isfinite(c.g) && isfinite(c.b) &&
           c.r >= 0.0f && c.g >= 0.0f && c.b >= 0.0f &&
           c.r <= 8.0f && c.g <= 8.0f && c.b <= 8.0f;
}

static int finite_signed_color(mge_light_color c)
{
    return isfinite(c.r) && isfinite(c.g) && isfinite(c.b) &&
           c.r >= -2.0f && c.g >= -2.0f && c.b >= -2.0f &&
           c.r <= 8.0f && c.g <= 8.0f && c.b <= 8.0f;
}

static mge_light_color color_scale(mge_light_color c, float s)
{
    return mge_light_color_make(c.r * s, c.g * s, c.b * s);
}

static mge_light_color color_add(mge_light_color a, mge_light_color b)
{
    return mge_light_color_make(a.r + b.r, a.g + b.g, a.b + b.b);
}

static mge_light_color color_mul(mge_light_color a, mge_light_color b)
{
    return mge_light_color_make(a.r * b.r, a.g * b.g, a.b * b.b);
}

static mge_light_color color_clamp_max(mge_light_color c,
                                       mge_light_color max_color)
{
    return mge_light_color_make(clampf(c.r, 0.0f, max_color.r),
                                clampf(c.g, 0.0f, max_color.g),
                                clampf(c.b, 0.0f, max_color.b));
}

mge_light_color mge_light_color_make(float r, float g, float b)
{
    mge_light_color c;
    c.r = r; c.g = g; c.b = b;
    return c;
}

mge_light_color mge_light_color_from_u8(uint8_t r, uint8_t g, uint8_t b)
{
    return mge_light_color_make(r / 255.0f, g / 255.0f, b / 255.0f);
}

mge_lighting_params mge_lighting_params_golden(void)
{
    mge_lighting_params p;
    memset(&p, 0, sizeof(p));
    /* Mesmos coeficientes do shade_rgb/VU1 atuais, reorganizados:
     * hemi = 0.5 + 0.42*ny entra no ambiente/hemisferio; o tint
     * final (1.10, 1.0, 0.92) ja esta dobrado nas cores/tetos. */
    p.sun_direction = mge_vec3_make(0.65f, 0.60f, 0.47f);
    p.sun_color = mge_light_color_make(0.814f, 0.58f, 0.4048f);
    p.sky_color = mge_light_color_from_u8(120, 180, 235);
    p.ground_color = mge_light_color_make(0.36f, 0.32f, 0.26f);
    p.fog_color = mge_light_color_from_u8(188, 206, 222);
    p.ambient_color = mge_light_color_make(0.418f, 0.41f, 0.414f);
    p.hemisphere_color = mge_light_color_make(0.0924f, 0.084f, 0.085f);
    p.fill_direction = mge_vec3_make(-0.62f, 0.30f, -0.52f);
    p.fill_color = mge_light_color_make(0.0f, 0.05f, 0.2392f);
    p.max_color = mge_light_color_make(1.342f, 1.15f, 1.0304f);
    p.wrap = 0.38f;
    p.fog_start = 45.0f;
    p.fog_end = 120.0f;
    p.exposure = 1.0f;
    p.saturation = 1.0f;
    p.contrast = 1.0f;
    return p;
}

mge_lighting_params mge_lighting_params_from_daylight(
    float hour, mge_vec3 sun_direction)
{
    mge_lighting_params p = mge_lighting_params_golden();
    mge_fx_daylight dl;
    float warm;
    if (!isfinite(hour)) hour = 16.0f;
    dl = mge_fx_daylight_at(hour);
    if (finite3(sun_direction) &&
        mge_vec3_length_sq(sun_direction) > 1e-8f) {
        p.sun_direction = mge_vec3_normalize(sun_direction);
    }
    p.sky_color = mge_light_color_from_u8(dl.sky_r, dl.sky_g, dl.sky_b);
    p.fog_color = p.sky_color;
    p.ground_color = color_scale(p.sky_color, 0.45f);
    p.ground_color.r += 0.05f;
    p.ground_color.g += 0.035f;
    /* Sol laranja no horizonte, branco quente ao meio-dia. */
    warm = clampf(dl.sun_intensity, 0.0f, 1.0f);
    p.sun_color = mge_light_color_make(
        1.0f, 0.52f + 0.40f * warm, 0.26f + 0.52f * warm);
    p.sun_color = color_scale(p.sun_color, 0.15f + 0.85f * warm);
    /* Ambiente nunca zera: noite legivel sem virar dia. */
    p.ambient_color = color_scale(p.sky_color,
                                  0.10f + 0.48f * dl.ambient);
    p.ambient_color.r += 0.035f;
    p.ambient_color.g += 0.040f;
    p.ambient_color.b += 0.060f;
    p.hemisphere_color = mge_light_color_make(
        (p.sky_color.r - p.ground_color.r) * 0.20f,
        (p.sky_color.g - p.ground_color.g) * 0.20f,
        (p.sky_color.b - p.ground_color.b) * 0.20f);
    p.fill_color = color_scale(p.sky_color, 0.16f + 0.10f * warm);
    p.fill_direction = mge_vec3_make(-p.sun_direction.x, 0.30f,
                                     -p.sun_direction.z);
    p.max_color = mge_light_color_make(1.35f, 1.30f, 1.25f);
    return p;
}

int mge_lighting_params_is_valid(const mge_lighting_params *p)
{
    if (p == NULL) return 0;
    return finite3(p->sun_direction) &&
           mge_vec3_length_sq(p->sun_direction) > 1e-8f &&
           finite3(p->fill_direction) &&
           finite_color(p->sun_color) && finite_color(p->sky_color) &&
           finite_color(p->ground_color) &&
           finite_color(p->fog_color) &&
           finite_color(p->ambient_color) &&
           finite_signed_color(p->hemisphere_color) &&
           finite_color(p->fill_color) &&
           finite_color(p->max_color) &&
           p->max_color.r > 0.0f && p->max_color.g > 0.0f &&
           p->max_color.b > 0.0f &&
           isfinite(p->wrap) && p->wrap >= 0.0f && p->wrap <= 1.0f &&
           isfinite(p->fog_start) && isfinite(p->fog_end) &&
           p->fog_start >= 0.0f && p->fog_end > p->fog_start &&
           isfinite(p->exposure) && p->exposure > 0.0f &&
           isfinite(p->saturation) && p->saturation >= 0.0f &&
           isfinite(p->contrast) && p->contrast >= 0.0f;
}

void mge_lighting_scene_init(mge_lighting_scene *scene,
                             const mge_lighting_params *params)
{
    if (scene == NULL) return;
    memset(scene, 0, sizeof(*scene));
    scene->params = params != NULL ? *params
                                   : mge_lighting_params_golden();
}

static int point_light_is_valid(const mge_point_light *light)
{
    return light != NULL && finite3(light->position) &&
           finite_color(light->color) &&
           isfinite(light->radius) && light->radius > 0.0f &&
           isfinite(light->intensity) && light->intensity >= 0.0f;
}

int mge_lighting_scene_add_point_light(mge_lighting_scene *scene,
                                       const mge_point_light *light)
{
    if (scene == NULL || !point_light_is_valid(light) ||
        scene->point_light_count < 0 ||
        scene->point_light_count >= MGE_LIGHTING_MAX_POINT_LIGHTS) {
        return 0;
    }
    scene->point_lights[scene->point_light_count++] = *light;
    return 1;
}

float mge_lighting_fog_factor(const mge_lighting_params *params,
                              float distance)
{
    float t;
    if (!mge_lighting_params_is_valid(params) ||
        !isfinite(distance)) {
        return 0.0f;
    }
    t = (distance - params->fog_start) /
        (params->fog_end - params->fog_start);
    t = clampf(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

mge_light_color mge_lighting_irradiance(
    const mge_lighting_params *params, mge_vec3 normal,
    float ao, float shadow_visibility)
{
    mge_light_color out;
    mge_vec3 n, sun;
    float dot, wrap, diff, fill;
    if (!mge_lighting_params_is_valid(params)) {
        return mge_light_color_make(1.0f, 1.0f, 1.0f);
    }
    ao = clampf(ao, 0.0f, 1.0f);
    shadow_visibility = clampf(shadow_visibility, 0.0f, 1.0f);
    out = color_scale(params->ambient_color, 0.25f + 0.75f * ao);
    if (!finite3(normal) || mge_vec3_length_sq(normal) <= 1e-10f) {
        return color_clamp_max(out, params->max_color);
    }
    n = normal; /* comprimento 1..1.25 e absorvido, como no VU1 */
    sun = params->sun_direction;
    out = color_add(out, color_scale(params->hemisphere_color,
                                     n.y * (0.35f + 0.65f * ao)));
    dot = mge_vec3_dot(n, sun);
    wrap = clampf((dot + params->wrap) / (1.0f + params->wrap),
                  0.0f, 1.0f);
    diff = wrap * wrap;
    out = color_add(out, color_scale(params->sun_color,
                                     diff * ao * shadow_visibility));
    fill = mge_vec3_dot(n, params->fill_direction);
    if (fill > 0.0f) {
        out = color_add(out, color_scale(params->fill_color,
                                         fill * ao));
    }
    return color_clamp_max(out, params->max_color);
}

static mge_light_color point_light_irradiance(
    const mge_lighting_scene *scene, mge_vec3 position,
    mge_vec3 normal, float ao)
{
    mge_light_color out = mge_light_color_make(0.0f, 0.0f, 0.0f);
    int i;
    if (scene == NULL || !finite3(position) || !finite3(normal)) {
        return out;
    }
    ao = clampf(ao, 0.0f, 1.0f);
    for (i = 0; i < scene->point_light_count &&
                i < MGE_LIGHTING_MAX_POINT_LIGHTS; i++) {
        const mge_point_light *light = &scene->point_lights[i];
        mge_vec3 to_light;
        float dist_sq, dist, atten, ndotl;
        if (!point_light_is_valid(light)) continue;
        to_light = mge_vec3_sub(light->position, position);
        dist_sq = mge_vec3_length_sq(to_light);
        if (dist_sq >= light->radius * light->radius) continue;
        dist = sqrtf(dist_sq);
        atten = 1.0f - dist / light->radius;
        atten *= atten;
        ndotl = dist > 1e-6f
                    ? mge_vec3_dot(normal, to_light) / dist
                    : 1.0f;
        if (ndotl <= 0.0f) continue;
        out = color_add(out, color_scale(
            light->color,
            light->intensity * atten * ndotl * ao));
    }
    return out;
}

mge_light_color mge_lighting_shade(
    const mge_lighting_scene *scene, mge_vec3 position,
    mge_vec3 normal, mge_vec3 view_direction,
    mge_light_color albedo, const mge_material *material,
    float ao, float shadow_visibility)
{
    mge_light_color irradiance, out, emissive;
    if (scene == NULL ||
        !mge_lighting_params_is_valid(&scene->params) ||
        !finite_color(albedo)) {
        return albedo;
    }
    emissive = mge_light_color_make(0.0f, 0.0f, 0.0f);
    if (material != NULL && mge_material_is_valid(material)) {
        emissive = mge_light_color_from_u8(material->emissive_r,
                                           material->emissive_g,
                                           material->emissive_b);
        if (material->flags & MGE_MATERIAL_UNLIT) {
            return color_add(albedo, emissive);
        }
    }
    irradiance = mge_lighting_irradiance(&scene->params, normal, ao,
                                         shadow_visibility);
    irradiance = color_add(
        irradiance,
        point_light_irradiance(scene, position, normal, ao));
    out = color_mul(albedo, irradiance);

    if (material != NULL && mge_material_is_valid(material) &&
        material->specular > 0.0f && finite3(normal) &&
        finite3(view_direction) &&
        mge_vec3_length_sq(normal) > 1e-10f &&
        mge_vec3_length_sq(view_direction) > 1e-10f) {
        mge_vec3 n = mge_vec3_normalize(normal);
        mge_vec3 v = mge_vec3_normalize(view_direction);
        mge_vec3 sun = mge_vec3_normalize(scene->params.sun_direction);
        mge_vec3 half = mge_vec3_normalize(mge_vec3_add(sun, v));
        float ndoth = clampf(mge_vec3_dot(n, half), 0.0f, 1.0f);
        float spec = powf(ndoth, material->shininess) *
                     material->specular *
                     clampf(shadow_visibility, 0.0f, 1.0f);
        out = color_add(out, color_scale(scene->params.sun_color,
                                         spec));
        if (material->flags & MGE_MATERIAL_ENV_MAP) {
            /* Envmap esferico aproximado: ceu no grazing angle.
             * A textura env existente continua sendo o detalhe;
             * isto e o termo de energia que faltava ao material. */
            float ndotv = clampf(mge_vec3_dot(n, v), 0.0f, 1.0f);
            float fresnel = 1.0f - ndotv;
            fresnel *= fresnel;
            out = color_add(out, color_scale(
                scene->params.sky_color,
                material->specular * (0.08f + 0.35f * fresnel)));
        }
    }
    return color_add(out, emissive);
}

void mge_lighting_to_u8(mge_light_color color,
                        uint8_t *r, uint8_t *g, uint8_t *b)
{
    if (r != NULL) *r = (uint8_t)(clampf(color.r, 0.0f, 1.0f) * 255.0f + 0.5f);
    if (g != NULL) *g = (uint8_t)(clampf(color.g, 0.0f, 1.0f) * 255.0f + 0.5f);
    if (b != NULL) *b = (uint8_t)(clampf(color.b, 0.0f, 1.0f) * 255.0f + 0.5f);
}

mge_light_color mge_lighting_grade(const mge_lighting_params *params,
                                   mge_light_color color)
{
    float luma;
    if (!mge_lighting_params_is_valid(params) ||
        !finite_color(color)) {
        return color;
    }
    color = color_scale(color, params->exposure);
    color.r = (color.r - 0.5f) * params->contrast + 0.5f;
    color.g = (color.g - 0.5f) * params->contrast + 0.5f;
    color.b = (color.b - 0.5f) * params->contrast + 0.5f;
    luma = color.r * 0.299f + color.g * 0.587f + color.b * 0.114f;
    color.r = luma + (color.r - luma) * params->saturation;
    color.g = luma + (color.g - luma) * params->saturation;
    color.b = luma + (color.b - luma) * params->saturation;
    color.r = clampf(color.r, 0.0f, 4.0f);
    color.g = clampf(color.g, 0.0f, 4.0f);
    color.b = clampf(color.b, 0.0f, 4.0f);
    return color;
}

static int occluder_is_valid(const mge_light_occluder *occluder)
{
    return occluder != NULL && finite3(occluder->bounds.min) &&
           finite3(occluder->bounds.max) &&
           occluder->bounds.min.x <= occluder->bounds.max.x &&
           occluder->bounds.min.y <= occluder->bounds.max.y &&
           occluder->bounds.min.z <= occluder->bounds.max.z &&
           isfinite(occluder->opacity) &&
           occluder->opacity >= 0.0f && occluder->opacity <= 1.0f;
}

/* Intersecao raio x AABB (slab). Retorna t de entrada ou -1.
 * Origem dentro da caixa retorna -1 de proposito: a propria
 * geometria nao pode sombrear a si mesma neste bake. */
static float ray_aabb(mge_vec3 origin, mge_vec3 direction,
                      const mge_aabb *bounds, float max_distance)
{
    float tmin = 0.0f, tmax = max_distance;
    float o[3], d[3], lo[3], hi[3];
    int axis;
    o[0] = origin.x; o[1] = origin.y; o[2] = origin.z;
    d[0] = direction.x; d[1] = direction.y; d[2] = direction.z;
    lo[0] = bounds->min.x; lo[1] = bounds->min.y; lo[2] = bounds->min.z;
    hi[0] = bounds->max.x; hi[1] = bounds->max.y; hi[2] = bounds->max.z;
    if (origin.x > lo[0] && origin.x < hi[0] &&
        origin.y > lo[1] && origin.y < hi[1] &&
        origin.z > lo[2] && origin.z < hi[2]) {
        return -1.0f;
    }
    for (axis = 0; axis < 3; axis++) {
        float inv, t0, t1, tmp;
        if (fabsf(d[axis]) < 1e-8f) {
            if (o[axis] < lo[axis] || o[axis] > hi[axis]) return -1.0f;
            continue;
        }
        inv = 1.0f / d[axis];
        t0 = (lo[axis] - o[axis]) * inv;
        t1 = (hi[axis] - o[axis]) * inv;
        if (t0 > t1) { tmp = t0; t0 = t1; t1 = tmp; }
        if (t0 > tmin) tmin = t0;
        if (t1 < tmax) tmax = t1;
        if (tmin > tmax) return -1.0f;
    }
    return tmin > 0.02f ? tmin : -1.0f;
}

float mge_lighting_shadow_visibility(
    const mge_lighting_params *params, mge_vec3 position,
    mge_vec3 normal, const mge_light_occluder *occluders,
    int occluder_count, float max_distance)
{
    mge_vec3 origin, direction;
    float visibility = 1.0f;
    int i;
    if (!mge_lighting_params_is_valid(params) ||
        !finite3(position) || occluders == NULL ||
        occluder_count <= 0) {
        return 1.0f;
    }
    if (!isfinite(max_distance) || max_distance <= 0.0f) {
        max_distance = 160.0f;
    }
    direction = mge_vec3_normalize(params->sun_direction);
    origin = position;
    if (finite3(normal) && mge_vec3_length_sq(normal) > 1e-10f) {
        origin = mge_vec3_add(origin, mge_vec3_scale(
            mge_vec3_normalize(normal), 0.035f));
    }
    origin = mge_vec3_add(origin, mge_vec3_scale(direction, 0.02f));
    for (i = 0; i < occluder_count; i++) {
        if (!occluder_is_valid(&occluders[i]) ||
            occluders[i].opacity <= 0.0f) {
            continue;
        }
        if (ray_aabb(origin, direction, &occluders[i].bounds,
                     max_distance) > 0.0f) {
            visibility *= 1.0f - occluders[i].opacity;
            if (visibility <= 0.001f) return 0.0f;
        }
    }
    return clampf(visibility, 0.0f, 1.0f);
}

float mge_lighting_ambient_occlusion(
    mge_vec3 position, mge_vec3 normal,
    const mge_light_occluder *occluders, int occluder_count,
    float radius, int samples)
{
    mge_vec3 n, tangent, bitangent, origin;
    float weighted = 0.0f, weight_sum = 0.0f;
    int i, j;
    if (!finite3(position) || occluders == NULL ||
        occluder_count <= 0 || !isfinite(radius) || radius <= 0.0f) {
        return 1.0f;
    }
    if (samples < 1) samples = 1;
    if (samples > 32) samples = 32;
    n = finite3(normal) && mge_vec3_length_sq(normal) > 1e-10f
            ? mge_vec3_normalize(normal)
            : mge_vec3_make(0.0f, 1.0f, 0.0f);
    tangent = fabsf(n.y) < 0.9f
                  ? mge_vec3_normalize(mge_vec3_cross(
                        mge_vec3_make(0.0f, 1.0f, 0.0f), n))
                  : mge_vec3_normalize(mge_vec3_cross(
                        mge_vec3_make(1.0f, 0.0f, 0.0f), n));
    bitangent = mge_vec3_cross(n, tangent);
    origin = mge_vec3_add(position, mge_vec3_scale(n, 0.035f));
    for (i = 0; i < samples; i++) {
        /* Hemisterio de Fibonacci: deterministico, sem RNG e sem
         * agrupar amostras no polo. */
        float z = ((float)i + 0.5f) / (float)samples;
        float ring = sqrtf(clampf(1.0f - z * z, 0.0f, 1.0f));
        float phi = (float)i * 2.39996323f;
        mge_vec3 direction = mge_vec3_add(
            mge_vec3_add(mge_vec3_scale(tangent, cosf(phi) * ring),
                         mge_vec3_scale(bitangent, sinf(phi) * ring)),
            mge_vec3_scale(n, z));
        float occlusion = 0.0f;
        for (j = 0; j < occluder_count; j++) {
            float t;
            if (!occluder_is_valid(&occluders[j]) ||
                occluders[j].opacity <= 0.0f) {
                continue;
            }
            t = ray_aabb(origin, direction, &occluders[j].bounds,
                         radius);
            if (t > 0.0f) {
                float hit = occluders[j].opacity *
                            (1.0f - t / radius);
                if (hit > occlusion) occlusion = hit;
            }
        }
        weighted += occlusion * z;
        weight_sum += z;
    }
    if (weight_sum <= 0.0f) return 1.0f;
    return clampf(1.0f - (weighted / weight_sum) * 1.15f,
                  0.0f, 1.0f);
}

static uint8_t encode_channel(float v)
{
    return (uint8_t)(clampf(v, 0.0f, 255.0f / 128.0f) * 128.0f + 0.5f);
}

mge_baked_light mge_lighting_bake_encode(mge_light_color irradiance,
                                         float ao)
{
    mge_baked_light out;
    out.r = encode_channel(irradiance.r);
    out.g = encode_channel(irradiance.g);
    out.b = encode_channel(irradiance.b);
    out.ao = (uint8_t)(clampf(ao, 0.0f, 1.0f) * 255.0f + 0.5f);
    return out;
}

mge_light_color mge_lighting_bake_decode(mge_baked_light baked)
{
    return mge_light_color_make(baked.r / 128.0f, baked.g / 128.0f,
                                baked.b / 128.0f);
}

mge_light_color mge_lighting_apply_baked(mge_light_color albedo,
                                         mge_baked_light baked)
{
    return color_mul(albedo, mge_lighting_bake_decode(baked));
}

mge_baked_light mge_lighting_bake_vertex(
    const mge_lighting_scene *scene, mge_vec3 position,
    mge_vec3 normal, float authored_ao,
    const mge_light_occluder *occluders, int occluder_count)
{
    mge_light_color irradiance;
    float ao = clampf(authored_ao, 0.0f, 1.0f);
    float shadow = 1.0f;
    if (scene == NULL ||
        !mge_lighting_params_is_valid(&scene->params)) {
        return mge_lighting_bake_encode(
            mge_light_color_make(1.0f, 1.0f, 1.0f), ao);
    }
    if (occluders != NULL && occluder_count > 0) {
        shadow = mge_lighting_shadow_visibility(
            &scene->params, position, normal, occluders,
            occluder_count, 160.0f);
        ao *= mge_lighting_ambient_occlusion(
            position, normal, occluders, occluder_count, 6.0f, 16);
    }
    irradiance = mge_lighting_irradiance(&scene->params, normal, ao,
                                         shadow);
    irradiance = color_add(
        irradiance,
        point_light_irradiance(scene, position, normal, ao));
    irradiance = color_clamp_max(irradiance,
                                 scene->params.max_color);
    return mge_lighting_bake_encode(irradiance, ao);
}

int mge_lighting_bake_mesh(const mge_mesh *mesh,
                           const mge_lighting_scene *scene,
                           const mge_light_occluder *occluders,
                           int occluder_count,
                           mge_baked_light *out, int out_capacity)
{
    int i, s;
    if (mesh == NULL || scene == NULL || out == NULL ||
        !mge_lighting_params_is_valid(&scene->params) ||
        mesh->vertex_count < 0 ||
        mesh->vertex_count > MGE_MESH_MAX_VERTICES ||
        mesh->index_count < 0 ||
        mesh->index_count > MGE_MESH_MAX_INDICES ||
        mesh->submesh_count < 0 ||
        mesh->submesh_count > MGE_MESH_MAX_SUBMESHES ||
        mesh->material_count < 0 ||
        mesh->material_count > MGE_MESH_MAX_MATERIALS ||
        out_capacity < mesh->vertex_count ||
        (occluder_count > 0 && occluders == NULL) ||
        occluder_count < 0) {
        return -1;
    }
    for (i = 0; i < mesh->vertex_count; i++) {
        if (!finite3(mesh->vertices[i].position)) return -1;
    }
    for (i = 0; i < mesh->index_count; i++) {
        if (mesh->indices[i] >= mesh->vertex_count) return -1;
    }
    for (s = 0; s < mesh->submesh_count; s++) {
        const mge_submesh *sub = &mesh->submeshes[s];
        if (sub->index_start < 0 || sub->index_count < 0 ||
            sub->index_start + sub->index_count > mesh->index_count ||
            sub->material_id < -1 ||
            sub->material_id >= mesh->material_count ||
            (sub->material_id >= 0 &&
             !mge_material_is_valid(
                 &mesh->materials[sub->material_id]))) {
            return -1;
        }
    }
    for (i = 0; i < occluder_count; i++) {
        if (!occluder_is_valid(&occluders[i])) return -1;
    }

    /* out.r vira flag temporaria de UNLIT; cada vertice le a flag
     * antes de ser sobrescrito pelo bake. Sem scratch extra. */
    for (i = 0; i < mesh->vertex_count; i++) {
        out[i].r = 0; out[i].g = 0; out[i].b = 0; out[i].ao = 255;
    }
    for (s = 0; s < mesh->submesh_count; s++) {
        const mge_submesh *sub = &mesh->submeshes[s];
        int k;
        if (sub->material_id < 0 ||
            !(mesh->materials[sub->material_id].flags &
              MGE_MATERIAL_UNLIT)) {
            continue;
        }
        for (k = 0; k < sub->index_count; k++) {
            out[mesh->indices[sub->index_start + k]].r = 1;
        }
    }
    for (i = 0; i < mesh->vertex_count; i++) {
        int unlit = out[i].r != 0;
        if (unlit) {
            out[i] = mge_lighting_bake_encode(
                mge_light_color_make(1.0f, 1.0f, 1.0f), 1.0f);
        } else {
            out[i] = mge_lighting_bake_vertex(
                scene, mesh->vertices[i].position,
                mge_mesh_vertex_normal(mesh, i), 1.0f,
                occluders, occluder_count);
        }
    }
    return mesh->vertex_count;
}

int mge_lightmap_atlas_init(mge_lightmap_atlas *atlas,
                            int width, int height, int padding)
{
    if (atlas == NULL || width <= 0 || height <= 0 ||
        width > 4096 || height > 4096 || padding < 0 ||
        padding > 64) {
        return 0;
    }
    memset(atlas, 0, sizeof(*atlas));
    atlas->width = width;
    atlas->height = height;
    atlas->padding = padding;
    atlas->cursor_x = padding;
    atlas->cursor_y = padding;
    return 1;
}

int mge_lightmap_atlas_alloc(mge_lightmap_atlas *atlas,
                             int width, int height,
                             mge_lightmap_rect *out)
{
    int x, y, shelf;
    if (atlas == NULL || out == NULL || width <= 0 || height <= 0 ||
        atlas->width <= 0 || atlas->height <= 0) {
        return 0;
    }
    x = atlas->cursor_x;
    y = atlas->cursor_y;
    shelf = atlas->shelf_height;
    if (x + width + atlas->padding > atlas->width) {
        x = atlas->padding;
        y += shelf + atlas->padding;
        shelf = 0;
    }
    if (x + width + atlas->padding > atlas->width ||
        y + height + atlas->padding > atlas->height) {
        return 0;
    }
    out->x = x; out->y = y; out->width = width; out->height = height;
    atlas->cursor_x = x + width + atlas->padding;
    atlas->cursor_y = y;
    atlas->shelf_height = shelf > height ? shelf : height;
    atlas->chart_count++;
    atlas->used_texels += (uint32_t)width * (uint32_t)height;
    return 1;
}

int mge_lightmap_resolution_for_area(float area_m2,
                                     float texels_per_meter,
                                     int min_size, int max_size)
{
    float side;
    int size = 1;
    if (!isfinite(area_m2) || area_m2 <= 0.0f ||
        !isfinite(texels_per_meter) || texels_per_meter <= 0.0f ||
        min_size <= 0 || max_size < min_size) {
        return 0;
    }
    side = sqrtf(area_m2) * texels_per_meter;
    while (size < side && size < max_size) size <<= 1;
    if (size < min_size) {
        size = 1;
        while (size < min_size) size <<= 1;
    }
    if (size > max_size) {
        size = 1;
        while (size * 2 <= max_size) size <<= 1;
    }
    return size;
}

mge_light_uv mge_lightmap_atlas_uv(const mge_lightmap_atlas *atlas,
                                   const mge_lightmap_rect *rect,
                                   mge_light_uv local_uv)
{
    mge_light_uv out;
    out.u = 0.0f; out.v = 0.0f;
    if (atlas == NULL || rect == NULL || atlas->width <= 0 ||
        atlas->height <= 0 || rect->width <= 0 || rect->height <= 0) {
        return out;
    }
    local_uv.u = clampf(local_uv.u, 0.0f, 1.0f);
    local_uv.v = clampf(local_uv.v, 0.0f, 1.0f);
    out.u = (rect->x + 0.5f + local_uv.u * (rect->width - 1)) /
            (float)atlas->width;
    out.v = (rect->y + 0.5f + local_uv.v * (rect->height - 1)) /
            (float)atlas->height;
    return out;
}

uint32_t mge_lightmap_vram_bytes(int width, int height,
                                 int bytes_per_texel, int with_mips)
{
    uint32_t total = 0;
    if (width <= 0 || height <= 0 ||
        (bytes_per_texel != 2 && bytes_per_texel != 4)) {
        return 0;
    }
    for (;;) {
        total += (uint32_t)width * (uint32_t)height *
                 (uint32_t)bytes_per_texel;
        if (!with_mips || (width == 1 && height == 1)) break;
        width = width > 1 ? width / 2 : 1;
        height = height > 1 ? height / 2 : 1;
    }
    return total;
}

int mge_lightmap_image_is_valid(const mge_lightmap_image *image)
{
    return image != NULL && image->pixels != NULL &&
           image->width > 0 && image->height > 0 &&
           image->width <= 4096 && image->height <= 4096;
}

void mge_lightmap_image_clear(mge_lightmap_image *image,
                              mge_lightmap_texel value)
{
    int i, count;
    if (!mge_lightmap_image_is_valid(image)) return;
    count = image->width * image->height;
    for (i = 0; i < count; i++) image->pixels[i] = value;
}

static int triangle_is_valid(const mge_lightmap_triangle *tri)
{
    int i;
    if (tri == NULL) return 0;
    for (i = 0; i < 3; i++) {
        if (!finite3(tri->position[i]) ||
            !finite3(tri->normal[i]) ||
            !isfinite(tri->uv2[i].u) || !isfinite(tri->uv2[i].v) ||
            tri->uv2[i].u < 0.0f || tri->uv2[i].u > 1.0f ||
            tri->uv2[i].v < 0.0f || tri->uv2[i].v > 1.0f ||
            !isfinite(tri->ao[i])) {
            return 0;
        }
    }
    return 1;
}

int mge_lightmap_bake_triangle(
    mge_lightmap_image *image, const mge_lightmap_rect *rect,
    const mge_lightmap_triangle *triangle,
    const mge_lighting_scene *scene,
    const mge_light_occluder *occluders, int occluder_count)
{
    float denom;
    int x, y, written = 0, i;
    if (!mge_lightmap_image_is_valid(image) || rect == NULL ||
        !triangle_is_valid(triangle) || scene == NULL ||
        !mge_lighting_params_is_valid(&scene->params) ||
        rect->x < 0 || rect->y < 0 || rect->width <= 0 ||
        rect->height <= 0 ||
        rect->x + rect->width > image->width ||
        rect->y + rect->height > image->height ||
        occluder_count < 0 ||
        (occluder_count > 0 && occluders == NULL)) {
        return -1;
    }
    for (i = 0; i < occluder_count; i++) {
        if (!occluder_is_valid(&occluders[i])) return -1;
    }
    denom = (triangle->uv2[1].v - triangle->uv2[2].v) *
                (triangle->uv2[0].u - triangle->uv2[2].u) +
            (triangle->uv2[2].u - triangle->uv2[1].u) *
                (triangle->uv2[0].v - triangle->uv2[2].v);
    if (fabsf(denom) < 1e-10f) return -1;

    for (y = 0; y < rect->height; y++) {
        for (x = 0; x < rect->width; x++) {
            float u = (x + 0.5f) / (float)rect->width;
            float v = (y + 0.5f) / (float)rect->height;
            float w0 = ((triangle->uv2[1].v - triangle->uv2[2].v) *
                            (u - triangle->uv2[2].u) +
                        (triangle->uv2[2].u - triangle->uv2[1].u) *
                            (v - triangle->uv2[2].v)) / denom;
            float w1 = ((triangle->uv2[2].v - triangle->uv2[0].v) *
                            (u - triangle->uv2[2].u) +
                        (triangle->uv2[0].u - triangle->uv2[2].u) *
                            (v - triangle->uv2[2].v)) / denom;
            float w2 = 1.0f - w0 - w1;
            mge_vec3 position, normal;
            float ao;
            mge_baked_light baked;
            mge_lightmap_texel *texel;
            if (w0 < -1e-6f || w1 < -1e-6f || w2 < -1e-6f) {
                continue;
            }
            position = mge_vec3_make(
                triangle->position[0].x * w0 +
                    triangle->position[1].x * w1 +
                    triangle->position[2].x * w2,
                triangle->position[0].y * w0 +
                    triangle->position[1].y * w1 +
                    triangle->position[2].y * w2,
                triangle->position[0].z * w0 +
                    triangle->position[1].z * w1 +
                    triangle->position[2].z * w2);
            normal = mge_vec3_make(
                triangle->normal[0].x * w0 +
                    triangle->normal[1].x * w1 +
                    triangle->normal[2].x * w2,
                triangle->normal[0].y * w0 +
                    triangle->normal[1].y * w1 +
                    triangle->normal[2].y * w2,
                triangle->normal[0].z * w0 +
                    triangle->normal[1].z * w1 +
                    triangle->normal[2].z * w2);
            ao = triangle->ao[0] * w0 + triangle->ao[1] * w1 +
                 triangle->ao[2] * w2;
            baked = mge_lighting_bake_vertex(
                scene, position, normal, ao, occluders,
                occluder_count);
            texel = &image->pixels[(rect->y + y) * image->width +
                                   rect->x + x];
            texel->r = baked.r;
            texel->g = baked.g;
            texel->b = baked.b;
            texel->coverage = 255;
            written++;
        }
    }
    return written;
}

int mge_lightmap_dilate(mge_lightmap_image *image,
                        mge_lightmap_texel *scratch, int iterations)
{
    int iter, x, y, filled = 0;
    if (!mge_lightmap_image_is_valid(image) || scratch == NULL ||
        iterations < 1 || iterations > 16) {
        return -1;
    }
    for (iter = 0; iter < iterations; iter++) {
        memcpy(scratch, image->pixels,
               (size_t)image->width * (size_t)image->height *
                   sizeof(*scratch));
        for (y = 0; y < image->height; y++) {
            for (x = 0; x < image->width; x++) {
                static const int dx[4] = {1, -1, 0, 0};
                static const int dy[4] = {0, 0, 1, -1};
                int sum_r = 0, sum_g = 0, sum_b = 0, count = 0, k;
                mge_lightmap_texel *dst;
                if (scratch[y * image->width + x].coverage != 0) {
                    continue;
                }
                for (k = 0; k < 4; k++) {
                    int nx = x + dx[k], ny = y + dy[k];
                    const mge_lightmap_texel *src;
                    if (nx < 0 || ny < 0 || nx >= image->width ||
                        ny >= image->height) {
                        continue;
                    }
                    src = &scratch[ny * image->width + nx];
                    if (src->coverage == 0) continue;
                    sum_r += src->r; sum_g += src->g; sum_b += src->b;
                    count++;
                }
                if (count == 0) continue;
                dst = &image->pixels[y * image->width + x];
                dst->r = (uint8_t)(sum_r / count);
                dst->g = (uint8_t)(sum_g / count);
                dst->b = (uint8_t)(sum_b / count);
                dst->coverage = 255;
                filled++;
            }
        }
    }
    return filled;
}

mge_light_color mge_lightmap_sample(const mge_lightmap_image *image,
                                    float u, float v)
{
    float x, y, fx, fy;
    int x0, y0, x1, y1;
    mge_light_color c00, c10, c01, c11, top, bottom;
    if (!mge_lightmap_image_is_valid(image) ||
        !isfinite(u) || !isfinite(v)) {
        return mge_light_color_make(1.0f, 1.0f, 1.0f);
    }
    x = clampf(u, 0.0f, 1.0f) * (image->width - 1);
    y = clampf(v, 0.0f, 1.0f) * (image->height - 1);
    x0 = (int)x; y0 = (int)y;
    x1 = x0 + 1 < image->width ? x0 + 1 : x0;
    y1 = y0 + 1 < image->height ? y0 + 1 : y0;
    fx = x - x0; fy = y - y0;
#define MGE_LM_TEXEL(px, py)                                     \
    mge_light_color_make(                                        \
        image->pixels[(py) * image->width + (px)].r / 128.0f,   \
        image->pixels[(py) * image->width + (px)].g / 128.0f,   \
        image->pixels[(py) * image->width + (px)].b / 128.0f)
    c00 = MGE_LM_TEXEL(x0, y0);
    c10 = MGE_LM_TEXEL(x1, y0);
    c01 = MGE_LM_TEXEL(x0, y1);
    c11 = MGE_LM_TEXEL(x1, y1);
#undef MGE_LM_TEXEL
    top = mge_light_color_make(
        c00.r + (c10.r - c00.r) * fx,
        c00.g + (c10.g - c00.g) * fx,
        c00.b + (c10.b - c00.b) * fx);
    bottom = mge_light_color_make(
        c01.r + (c11.r - c01.r) * fx,
        c01.g + (c11.g - c01.g) * fx,
        c01.b + (c11.b - c01.b) * fx);
    return mge_light_color_make(
        top.r + (bottom.r - top.r) * fy,
        top.g + (bottom.g - top.g) * fy,
        top.b + (bottom.b - top.b) * fy);
}
