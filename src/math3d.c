#include "mgeps2/math3d.h"

#include <math.h>

mge_vec3 mge_vec3_make(float x, float y, float z)
{
    mge_vec3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

mge_vec3 mge_vec3_add(mge_vec3 a, mge_vec3 b)
{
    return mge_vec3_make(a.x + b.x, a.y + b.y, a.z + b.z);
}

mge_vec3 mge_vec3_sub(mge_vec3 a, mge_vec3 b)
{
    return mge_vec3_make(a.x - b.x, a.y - b.y, a.z - b.z);
}

mge_vec3 mge_vec3_scale(mge_vec3 a, float s)
{
    return mge_vec3_make(a.x * s, a.y * s, a.z * s);
}

float mge_vec3_dot(mge_vec3 a, mge_vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

mge_vec3 mge_vec3_cross(mge_vec3 a, mge_vec3 b)
{
    return mge_vec3_make(a.y * b.z - a.z * b.y,
                        a.z * b.x - a.x * b.z,
                        a.x * b.y - a.y * b.x);
}

float mge_vec3_length_sq(mge_vec3 a)
{
    return mge_vec3_dot(a, a);
}

float mge_vec3_distance_sq(mge_vec3 a, mge_vec3 b)
{
    return mge_vec3_length_sq(mge_vec3_sub(a, b));
}

mge_vec3 mge_vec3_normalize(mge_vec3 a)
{
    float len = sqrtf(mge_vec3_length_sq(a));
    if (len <= 0.000001f) {
        return mge_vec3_make(0.0f, 0.0f, 0.0f);
    }
    return mge_vec3_scale(a, 1.0f / len);
}

int mge_aabb_visible(const mge_aabb *box, const mge_plane *planes, int plane_count)
{
    int i;
    for (i = 0; i < plane_count; i++) {
        mge_vec3 p;
        /* Canto da caixa mais favoravel ao plano. */
        p.x = planes[i].normal.x >= 0.0f ? box->max.x : box->min.x;
        p.y = planes[i].normal.y >= 0.0f ? box->max.y : box->min.y;
        p.z = planes[i].normal.z >= 0.0f ? box->max.z : box->min.z;
        if (mge_vec3_dot(planes[i].normal, p) + planes[i].d < 0.0f) {
            return 0;
        }
    }
    return 1;
}
