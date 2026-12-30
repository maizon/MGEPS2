#ifndef MGEPS2_MATH3D_H
#define MGEPS2_MATH3D_H

typedef struct {
    float x, y, z;
} mge_vec3;

typedef struct {
    mge_vec3 min;
    mge_vec3 max;
} mge_aabb;

/* Plano: dot(normal, p) + d >= 0 e o lado visivel. */
typedef struct {
    mge_vec3 normal;
    float d;
} mge_plane;

mge_vec3 mge_vec3_make(float x, float y, float z);
mge_vec3 mge_vec3_add(mge_vec3 a, mge_vec3 b);
mge_vec3 mge_vec3_sub(mge_vec3 a, mge_vec3 b);
mge_vec3 mge_vec3_scale(mge_vec3 a, float s);
float mge_vec3_dot(mge_vec3 a, mge_vec3 b);
mge_vec3 mge_vec3_cross(mge_vec3 a, mge_vec3 b);
float mge_vec3_length_sq(mge_vec3 a);
float mge_vec3_distance_sq(mge_vec3 a, mge_vec3 b);
mge_vec3 mge_vec3_normalize(mge_vec3 a);

/* 1 se a caixa pode estar visivel (teste conservador), 0 se esta fora. */
int mge_aabb_visible(const mge_aabb *box, const mge_plane *planes, int plane_count);

#endif
