#include "mgeps2/camera.h"

#include <math.h>
#include <string.h>

/* Entradas invalidas degradam para valores seguros documentados no
 * header: a matriz resultante nunca tem NaN/inf. */

static float sanitize_component(float v)
{
    return isfinite(v) ? v : 0.0f;
}

static mge_vec3 sanitize_vec(mge_vec3 v)
{
    return mge_vec3_make(sanitize_component(v.x), sanitize_component(v.y),
                         sanitize_component(v.z));
}

/* Normaliza escalando pelo maior componente antes, para nao estourar
 * o quadrado do comprimento com vetores grandes. Retorna 0 (sem
 * escrever um vetor util) se o vetor for ~zero ou nao finito. */
static int normalize_safe(mge_vec3 v, mge_vec3 *out)
{
    float m = fabsf(v.x);
    float len;
    if (fabsf(v.y) > m) m = fabsf(v.y);
    if (fabsf(v.z) > m) m = fabsf(v.z);
    if (!(m > 0.000001f) || !isfinite(m)) {
        return 0;
    }
    v = mge_vec3_scale(v, 1.0f / m);
    len = sqrtf(mge_vec3_length_sq(v));
    if (!(len > 0.000001f) || !isfinite(len)) {
        return 0;
    }
    *out = mge_vec3_scale(v, 1.0f / len);
    return 1;
}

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
    float f, ratio;

    /* Degradacao segura (ver header): fov fora de [1,179] e limitado
     * a faixa (nao finito vira 60); aspect invalido vira 1 e o resto
     * e limitado a [0.001,1000]; near invalido vira 0.1; far que nao
     * passa do near vira near*100. */
    if (!isfinite(fov_y_deg)) {
        fov_y_deg = 60.0f;
    } else if (fov_y_deg < 1.0f) {
        fov_y_deg = 1.0f;
    } else if (fov_y_deg > 179.0f) {
        fov_y_deg = 179.0f;
    }
    if (!isfinite(aspect) || aspect <= 0.0f) {
        aspect = 1.0f;
    } else if (aspect < 0.001f) {
        aspect = 0.001f;
    } else if (aspect > 1000.0f) {
        aspect = 1000.0f;
    }
    if (!isfinite(near_z) || near_z <= 0.0f) {
        near_z = 0.1f;
    } else if (near_z > 1.0e18f) {
        near_z = 1.0e18f;
    }
    if (!isfinite(far_z) || far_z <= near_z) {
        far_z = near_z * 100.0f;
    }

    f = 1.0f / tanf(fov_y_deg * 0.5f * 3.14159265f / 180.0f);
    /* Forma estavel das formulas classicas (far+near)/(near-far) e
     * 2*far*near/(near-far): nao estoura com far enorme. */
    ratio = near_z / far_z;
    memset(&r, 0, sizeof(r));
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = -(1.0f + ratio) / (1.0f - ratio);
    r.m[11] = -1.0f;
    r.m[14] = -2.0f * near_z / (1.0f - ratio);
    return r;
}

mge_mat4 mge_mat4_look_at(mge_vec3 eye, mge_vec3 target, mge_vec3 up)
{
    mge_vec3 fwd, right, true_up, up_unit;
    mge_mat4 r = mge_mat4_identity();

    eye = sanitize_vec(eye);
    target = sanitize_vec(target);
    up = sanitize_vec(up);

    /* eye == target (ou direcao degenerada): olha para -Z. */
    if (!normalize_safe(mge_vec3_sub(target, eye), &fwd)) {
        fwd = mge_vec3_make(0.0f, 0.0f, -1.0f);
    }
    /* up zero/paralelo a direcao: troca por um eixo nao paralelo. */
    if (!normalize_safe(up, &up_unit) ||
        !normalize_safe(mge_vec3_cross(fwd, up_unit), &right)) {
        up_unit = fabsf(fwd.y) < 0.9f ? mge_vec3_make(0.0f, 1.0f, 0.0f)
                                       : mge_vec3_make(1.0f, 0.0f, 0.0f);
        /* O eixo escolhido nunca e paralelo a fwd aqui. */
        normalize_safe(mge_vec3_cross(fwd, up_unit), &right);
    }
    true_up = mge_vec3_cross(right, fwd);
    r.m[0] = right.x;    r.m[4] = right.y;    r.m[8] = right.z;
    r.m[1] = true_up.x;  r.m[5] = true_up.y;  r.m[9] = true_up.z;
    r.m[2] = -fwd.x;     r.m[6] = -fwd.y;     r.m[10] = -fwd.z;
    r.m[12] = -mge_vec3_dot(right, eye);
    r.m[13] = -mge_vec3_dot(true_up, eye);
    r.m[14] = mge_vec3_dot(fwd, eye);
    /* eye finito mas enorme pode estourar a translacao: zera em vez
     * de entregar inf na matriz. */
    if (!isfinite(r.m[12])) r.m[12] = 0.0f;
    if (!isfinite(r.m[13])) r.m[13] = 0.0f;
    if (!isfinite(r.m[14])) r.m[14] = 0.0f;
    return r;
}

int mge_mat4_transform_point(const mge_mat4 *mat, mge_vec3 p, mge_vec3 *out)
{
    float x, y, z, w;
    if (!mat || !out) {
        return 0;
    }
    x = mat->m[0] * p.x + mat->m[4] * p.y + mat->m[8] * p.z + mat->m[12];
    y = mat->m[1] * p.x + mat->m[5] * p.y + mat->m[9] * p.z + mat->m[13];
    z = mat->m[2] * p.x + mat->m[6] * p.y + mat->m[10] * p.z + mat->m[14];
    w = mat->m[3] * p.x + mat->m[7] * p.y + mat->m[11] * p.z + mat->m[15];
    if (w > -0.000001f && w < 0.000001f) {
        return 0;
    }
    out->x = x / w;
    out->y = y / w;
    out->z = z / w;
    if (!isfinite(out->x) || !isfinite(out->y) || !isfinite(out->z)) {
        return 0;
    }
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
    mge_mat4 proj, view;
    if (!cam || !out_vp) {
        return;
    }
    proj = mge_mat4_perspective(cam->fov_y_deg, cam->aspect,
                                cam->near_z, cam->far_z);
    view = mge_mat4_look_at(cam->position, cam->target,
                            mge_vec3_make(0.0f, 1.0f, 0.0f));
    *out_vp = mge_mat4_multiply(&proj, &view);
}
