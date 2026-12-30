#ifndef MGEPS2_CAMERA_H
#define MGEPS2_CAMERA_H

#include "mgeps2/math3d.h"

/* Matriz 4x4 column-major: m[coluna * 4 + linha]. */
typedef struct { float m[16]; } mge_mat4;

typedef struct {
    mge_vec3 position;
    mge_vec3 target;
    float fov_y_deg;
    float aspect;
    float near_z;
    float far_z;
} mge_camera;

mge_mat4 mge_mat4_identity(void);
mge_mat4 mge_mat4_multiply(const mge_mat4 *a, const mge_mat4 *b);
mge_mat4 mge_mat4_perspective(float fov_y_deg, float aspect, float near_z, float far_z);
mge_mat4 mge_mat4_look_at(mge_vec3 eye, mge_vec3 target, mge_vec3 up);
/* Transforma ponto e divide por w. Retorna 0 se w ~ 0. */
int mge_mat4_transform_point(const mge_mat4 *mat, mge_vec3 p, mge_vec3 *out);
/* Extrai os 6 planos do frustum de view-projection (convencao dot(n,p)+d>=0). */
void mge_frustum_from_view_projection(const mge_mat4 *vp, mge_plane planes[6]);
void mge_camera_view_projection(const mge_camera *cam, mge_mat4 *out_vp);

#endif
