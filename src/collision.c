#include "mgeps2/collision.h"

#include <math.h>

int mge_aabb_overlap(const mge_aabb *a, const mge_aabb *b)
{
    return a->min.x <= b->max.x && a->max.x >= b->min.x &&
           a->min.y <= b->max.y && a->max.y >= b->min.y &&
           a->min.z <= b->max.z && a->max.z >= b->min.z;
}

int mge_sphere_aabb_overlap(mge_vec3 center, float radius, const mge_aabb *box)
{
    float dx = 0.0f, dy = 0.0f, dz = 0.0f;
    if (center.x < box->min.x) dx = box->min.x - center.x;
    else if (center.x > box->max.x) dx = center.x - box->max.x;
    if (center.y < box->min.y) dy = box->min.y - center.y;
    else if (center.y > box->max.y) dy = center.y - box->max.y;
    if (center.z < box->min.z) dz = box->min.z - center.z;
    else if (center.z > box->max.z) dz = center.z - box->max.z;
    return dx * dx + dy * dy + dz * dz <= radius * radius;
}

int mge_ray_aabb(mge_vec3 origin, mge_vec3 dir, const mge_aabb *box, float *out_t)
{
    float tmin = 0.0f;
    float tmax = 1e30f;
    float o[3], d[3], mn[3], mx[3];
    int i;
    o[0] = origin.x; o[1] = origin.y; o[2] = origin.z;
    d[0] = dir.x; d[1] = dir.y; d[2] = dir.z;
    mn[0] = box->min.x; mn[1] = box->min.y; mn[2] = box->min.z;
    mx[0] = box->max.x; mx[1] = box->max.y; mx[2] = box->max.z;
    for (i = 0; i < 3; i++) {
        if (d[i] > -0.000001f && d[i] < 0.000001f) {
            if (o[i] < mn[i] || o[i] > mx[i]) return 0;
        } else {
            float inv = 1.0f / d[i];
            float t0 = (mn[i] - o[i]) * inv;
            float t1 = (mx[i] - o[i]) * inv;
            if (t0 > t1) { float tmp = t0; t0 = t1; t1 = tmp; }
            if (t0 > tmin) tmin = t0;
            if (t1 < tmax) tmax = t1;
            if (tmin > tmax) return 0;
        }
    }
    *out_t = tmin;
    return 1;
}

mge_vec3 mge_aabb_resolve_xz(mge_aabb moving, const mge_aabb *solid, int *out_hit)
{
    mge_vec3 push = mge_vec3_make(0.0f, 0.0f, 0.0f);
    float pen_x, pen_z;
    *out_hit = 0;
    if (!mge_aabb_overlap(&moving, solid)) {
        return push;
    }
    pen_x = fminf(moving.max.x, solid->max.x) - fmaxf(moving.min.x, solid->min.x);
    pen_z = fminf(moving.max.z, solid->max.z) - fmaxf(moving.min.z, solid->min.z);
    *out_hit = 1;
    if (pen_x < pen_z) {
        float center_m = (moving.min.x + moving.max.x) * 0.5f;
        float center_s = (solid->min.x + solid->max.x) * 0.5f;
        push.x = center_m < center_s ? -pen_x : pen_x;
    } else {
        float center_m = (moving.min.z + moving.max.z) * 0.5f;
        float center_s = (solid->min.z + solid->max.z) * 0.5f;
        push.z = center_m < center_s ? -pen_z : pen_z;
    }
    return push;
}
