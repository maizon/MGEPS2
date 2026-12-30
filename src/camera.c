#include "mgeps2/camera.h"

#include <math.h>
#include <string.h>

mge_mat4 mge_mat4_identity(void)
{
    mge_mat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

mge_mat4 mge_mat4_multiply(const mge_mat4 *a, const mge_mat4 *b)
{
    mge_mat4 r;
    int col, row, k;
    for (col = 0; col < 4; col++) {
        for (row = 0; row < 4; row++) {
            float sum = 0.0f;
            for (k = 0; k < 4; k++) {
                sum += a->m[k * 4 + row] * b->m[col * 4 + k];
            }
            r.m[col * 4 + row] = sum;
        }
    }
    return r;
}

mge_mat4 mge_mat4_perspective(float fov_y_deg, float aspect, float near_z, float far_z)
{
    mge_mat4 r;
    float f = 1.0f / tanf(fov_y_deg * 0.5f * 3.14159265f / 180.0f);
    memset(&r, 0, sizeof(r));
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = (far_z + near_z) / (near_z - far_z);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * far_z * near_z) / (near_z - far_z);
    return r;
}

mge_mat4 mge_mat4_look_at(mge_vec3 eye, mge_vec3 target, mge_vec3 up)
{
    mge_vec3 fwd = mge_vec3_normalize(mge_vec3_sub(target, eye));
    mge_vec3 right = mge_vec3_normalize(mge_vec3_cross(fwd, up));
    mge_vec3 true_up = mge_vec3_cross(right, fwd);
    mge_mat4 r = mge_mat4_identity();
    r.m[0] = right.x;    r.m[4] = right.y;    r.m[8] = right.z;
    r.m[1] = true_up.x;  r.m[5] = true_up.y;  r.m[9] = true_up.z;
    r.m[2] = -fwd.x;     r.m[6] = -fwd.y;     r.m[10] = -fwd.z;
    r.m[12] = -mge_vec3_dot(right, eye);
    r.m[13] = -mge_vec3_dot(true_up, eye);
    r.m[14] = mge_vec3_dot(fwd, eye);
    return r;
}

int mge_mat4_transform_point(const mge_mat4 *mat, mge_vec3 p, mge_vec3 *out)
{
    float x = mat->m[0] * p.x + mat->m[4] * p.y + mat->m[8] * p.z + mat->m[12];
    float y = mat->m[1] * p.x + mat->m[5] * p.y + mat->m[9] * p.z + mat->m[13];
    float z = mat->m[2] * p.x + mat->m[6] * p.y + mat->m[10] * p.z + mat->m[14];
    float w = mat->m[3] * p.x + mat->m[7] * p.y + mat->m[11] * p.z + mat->m[15];
    if (w > -0.000001f && w < 0.000001f) {
        return 0;
    }
    out->x = x / w;
    out->y = y / w;
    out->z = z / w;
    return 1;
}

static mge_plane plane_from_row(const mge_mat4 *vp, int row, float sign)
{
    mge_plane p;
    float len;
    /* linha 3 +/- linha "row" da matriz */
    p.normal.x = vp->m[0 * 4 + 3] + sign * vp->m[0 * 4 + row];
    p.normal.y = vp->m[1 * 4 + 3] + sign * vp->m[1 * 4 + row];
    p.normal.z = vp->m[2 * 4 + 3] + sign * vp->m[2 * 4 + row];
    p.d = vp->m[3 * 4 + 3] + sign * vp->m[3 * 4 + row];
    len = sqrtf(mge_vec3_length_sq(p.normal));
    if (len > 0.000001f) {
        p.normal = mge_vec3_scale(p.normal, 1.0f / len);
        p.d /= len;
    }
    return p;
}

void mge_frustum_from_view_projection(const mge_mat4 *vp, mge_plane planes[6])
{
    planes[0] = plane_from_row(vp, 0, 1.0f);   /* esquerda */
    planes[1] = plane_from_row(vp, 0, -1.0f);  /* direita */
    planes[2] = plane_from_row(vp, 1, 1.0f);   /* baixo */
    planes[3] = plane_from_row(vp, 1, -1.0f);  /* topo */
    planes[4] = plane_from_row(vp, 2, 1.0f);   /* perto */
    planes[5] = plane_from_row(vp, 2, -1.0f);  /* longe */
}

void mge_camera_view_projection(const mge_camera *cam, mge_mat4 *out_vp)
{
    mge_mat4 proj = mge_mat4_perspective(cam->fov_y_deg, cam->aspect,
                                         cam->near_z, cam->far_z);
    mge_mat4 view = mge_mat4_look_at(cam->position, cam->target,
                                     mge_vec3_make(0.0f, 1.0f, 0.0f));
    *out_vp = mge_mat4_multiply(&proj, &view);
}
