#include "mgeps2/vu1_ref.h"

#include <limits.h>
#include <math.h>
#include <string.h>

/* Implementacao original do modelo: so a matematica do contrato
 * (MVP column-major, reciproco, escala/offset, ftoi, empacotamento
 * GS), escrita do zero para a engine. Nenhum asset, nenhum codigo
 * de terceiro. */

mge_vu1_params mge_vu1_params_default(void)
{
    return mge_vu1_params_for_screen((float)MGE_VU1_SCREEN_W,
                                     (float)MGE_VU1_SCREEN_H);
}

mge_vu1_params mge_vu1_params_for_screen(float screen_w, float screen_h)
{
    mge_vu1_params p;
    if (!isfinite(screen_w) || screen_w <= 0.0f) {
        screen_w = (float)MGE_VU1_SCREEN_W;
    }
    if (!isfinite(screen_h) || screen_h <= 0.0f) {
        screen_h = (float)MGE_VU1_SCREEN_H;
    }
    p.scale_x = screen_w * 0.5f;
    p.scale_y = -screen_h * 0.5f;
    p.scale_z = -MGE_VU1_Z_SCALE;
    p.offset_x = MGE_VU1_GS_ORIGIN;
    p.offset_y = MGE_VU1_GS_ORIGIN;
    p.offset_z = MGE_VU1_Z_SCALE;
    p.w_min = MGE_VU1_W_MIN;
    return p;
}

static int params_valid(const mge_vu1_params *p)
{
    return isfinite(p->scale_x) && isfinite(p->scale_y) &&
           isfinite(p->scale_z) && isfinite(p->offset_x) &&
           isfinite(p->offset_y) && isfinite(p->offset_z) &&
           isfinite(p->w_min) && p->scale_x != 0.0f &&
           p->scale_y != 0.0f && p->scale_z != 0.0f &&
           p->w_min >= 0.0f;
}

/* Conversao float->int com truncamento em direcao a zero e
 * saturacao fora da faixa: o cast cru de valor absurdo seria
 * comportamento indefinido em C, entao o modelo satura antes. */
static int trunc_to_int(float v)
{
    if (!isfinite(v)) {
        return 0;
    }
    if (v >= 2147483648.0f) {
        return INT_MAX;
    }
    if (v <= -2147483649.0f) {
        return INT_MIN;
    }
    return (int)v; /* cast trunca em direcao a zero, como ftoi */
}

int mge_vu1_ref_ftoi4(float v)
{
    return trunc_to_int(v * 16.0f);
}

int mge_vu1_ref_ftoi0(float v)
{
    return trunc_to_int(v);
}

static unsigned int clamp_count(int raw, unsigned int max, int *clamped)
{
    if (raw < 0) {
        *clamped = 1;
        return 0u;
    }
    if ((unsigned int)raw > max) {
        *clamped = 1;
        return max;
    }
    return (unsigned int)raw;
}

unsigned long long mge_vu1_ref_pack_rgbaq(unsigned char r,
                                          unsigned char g,
                                          unsigned char b,
                                          unsigned char a, float q)
{
    unsigned int lo = (unsigned int)r | ((unsigned int)g << 8) |
                      ((unsigned int)b << 16) |
                      ((unsigned int)a << 24);
    unsigned int q_bits;
    memcpy(&q_bits, &q, sizeof(q_bits));
    return (unsigned long long)lo |
           ((unsigned long long)q_bits << 32);
}

mge_vu1_status mge_vu1_ref_transform(const mge_mat4 *mvp,
                                     const mge_vu1_params *params,
                                     const mge_vertex *in,
                                     mge_vu1_vertex_out *out)
{
    mge_vu1_params p;
    float cx, cy, cz, cw, recip;
    int i;

    if (!mvp || !in || !out) {
        return MGE_VU1_ERR_NULL;
    }
    memset(out, 0, sizeof(*out));
    p = params ? *params : mge_vu1_params_default();
    if (!params_valid(&p)) {
        return MGE_VU1_ERR_PARAMS;
    }
    if (!isfinite(in->position.x) || !isfinite(in->position.y) ||
        !isfinite(in->position.z) || !isfinite(in->u) ||
        !isfinite(in->v)) {
        return MGE_VU1_ERR_NONFINITE;
    }
    for (i = 0; i < 16; i++) {
        if (!isfinite(mvp->m[i])) {
            return MGE_VU1_ERR_NONFINITE;
        }
    }

    /* clip = coluna0*x + coluna1*y + coluna2*z + coluna3*1, na
     * mesma ordem de acumulacao do microprograma (mulax/madday/
     * maddaz/maddw). */
    cx = mvp->m[0] * in->position.x;
    cy = mvp->m[1] * in->position.x;
    cz = mvp->m[2] * in->position.x;
    cw = mvp->m[3] * in->position.x;
    cx += mvp->m[4] * in->position.y;
    cy += mvp->m[5] * in->position.y;
    cz += mvp->m[6] * in->position.y;
    cw += mvp->m[7] * in->position.y;
    cx += mvp->m[8] * in->position.z;
    cy += mvp->m[9] * in->position.z;
    cz += mvp->m[10] * in->position.z;
    cw += mvp->m[11] * in->position.z;
    cx += mvp->m[12];
    cy += mvp->m[13];
    cz += mvp->m[14];
    cw += mvp->m[15];

    if (!isfinite(cx) || !isfinite(cy) || !isfinite(cz) ||
        !isfinite(cw)) {
        return MGE_VU1_ERR_NONFINITE;
    }
    out->clip_w = cw;
    /* Guarda do EE: o lote inteiro cai para o fallback CPU. */
    if (cw <= p.w_min) {
        return MGE_VU1_ERR_BEHIND;
    }

    /* div Q + mulq: multiplica pelo reciproco, nao divide. */
    recip = 1.0f / cw;
    out->ndc_x = cx * recip;
    out->ndc_y = cy * recip;
    out->ndc_z = cz * recip;
    if (!isfinite(out->ndc_x) || !isfinite(out->ndc_y) ||
        !isfinite(out->ndc_z)) {
        return MGE_VU1_ERR_NONFINITE;
    }

    /* mul.xyz pela escala + add.xyz do offset. */
    out->gs_x = out->ndc_x * p.scale_x + p.offset_x;
    out->gs_y = out->ndc_y * p.scale_y + p.offset_y;
    out->gs_z = out->ndc_z * p.scale_z + p.offset_z;
    if (!isfinite(out->gs_x) || !isfinite(out->gs_y) ||
        !isfinite(out->gs_z)) {
        return MGE_VU1_ERR_NONFINITE;
    }

    /* ftoi4.xy / ftoi0.z crus + saturacao do modelo. */
    out->raw_x16 = mge_vu1_ref_ftoi4(out->gs_x);
    out->raw_y16 = mge_vu1_ref_ftoi4(out->gs_y);
    out->raw_z = mge_vu1_ref_ftoi0(out->gs_z);
    out->clamped = 0;
    out->xyz2_x = clamp_count(out->raw_x16, MGE_VU1_XYZ2_XY_MAX,
                              &out->clamped);
    out->xyz2_y = clamp_count(out->raw_y16, MGE_VU1_XYZ2_XY_MAX,
                              &out->clamped);
    out->xyz2_z = clamp_count(out->raw_z, MGE_VU1_XYZ2_Z_MAX,
                              &out->clamped);
    out->xyz2 = (unsigned long long)out->xyz2_x |
                ((unsigned long long)out->xyz2_y << 16) |
                ((unsigned long long)out->xyz2_z << 32);

    /* STQ montado no EE por divisao (vu1_draw_cube), VU1 nao toca. */
    out->s = in->u / cw;
    out->t = in->v / cw;
    out->q = 1.0f / cw;
    out->rgbaq_lo = (unsigned int)in->r |
                    ((unsigned int)in->g << 8) |
                    ((unsigned int)in->b << 16) |
                    (MGE_VU1_ALPHA << 24);
    out->rgbaq_q = out->q;
    out->rgbaq = mge_vu1_ref_pack_rgbaq(in->r, in->g, in->b,
                                        (unsigned char)MGE_VU1_ALPHA,
                                        out->q);
    return MGE_VU1_OK;
}

mge_vu1_status mge_vu1_ref_transform_batch(const mge_mat4 *mvp,
                                           const mge_vu1_params *params,
                                           const mge_vertex *in,
                                           int count,
                                           mge_vu1_vertex_out *out,
                                           int capacity)
{
    int i;
    if (!mvp || !in || !out) {
        return MGE_VU1_ERR_NULL;
    }
    if (count < 0 || capacity < count) {
        return MGE_VU1_ERR_PARAMS;
    }
    for (i = 0; i < count; i++) {
        mge_vu1_status st =
            mge_vu1_ref_transform(mvp, params, &in[i], &out[i]);
        if (st != MGE_VU1_OK) {
            return st; /* lote rejeitado inteiro, como no EE */
        }
    }
    return MGE_VU1_OK;
}

int mge_vu1_ref_compare_cpu(const mge_mat4 *mvp, const mge_mat4 *vp,
                            mge_vec3 world, const mge_vertex *local_in,
                            const mge_vu1_params *params,
                            float tol_px, int tol_z_counts,
                            mge_vu1_compare *out)
{
    mge_vu1_params p;
    float screen_w, screen_h;
    int cpu_x16, cpu_y16, cpu_z;

    if (!mvp || !vp || !local_in || !out) {
        return 0;
    }
    if (!isfinite(tol_px) || tol_px < 0.0f || tol_z_counts < 0) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    p = params ? *params : mge_vu1_params_default();
    if (!params_valid(&p) || p.scale_x <= 0.0f || p.scale_y >= 0.0f) {
        return 0;
    }
    screen_w = p.scale_x * 2.0f;
    screen_h = -p.scale_y * 2.0f;

    out->vu_status = mge_vu1_ref_transform(mvp, &p, local_in, &out->vu);
    out->cpu_ok = mge_project_vertex(vp, world, screen_w, screen_h,
                                     &out->cpu_x, &out->cpu_y,
                                     &out->cpu_depth);
    if (out->vu_status != MGE_VU1_OK || !out->cpu_ok) {
        out->equivalent = 0;
        return 1;
    }

    /* Quantizacao CPU de batch_vertex: origem GS = offset - tela/2
     * em x e offset + scale_y em y (scale_y negativo), vezes 16
     * truncado; z = (1 - depth) * 16777215 truncado. */
    cpu_x16 = mge_vu1_ref_ftoi4(p.offset_x - p.scale_x + out->cpu_x);
    cpu_y16 = mge_vu1_ref_ftoi4(p.offset_y + p.scale_y + out->cpu_y);
    cpu_z = mge_vu1_ref_ftoi0((1.0f - out->cpu_depth) *
                              (float)MGE_VU1_XYZ2_Z_MAX);

    out->err_x_px =
        fabsf((float)out->vu.xyz2_x - (float)cpu_x16) / 16.0f;
    out->err_y_px =
        fabsf((float)out->vu.xyz2_y - (float)cpu_y16) / 16.0f;
    out->err_z_counts = (int)out->vu.xyz2_z - cpu_z;
    if (out->err_z_counts < 0) {
        out->err_z_counts = -out->err_z_counts;
    }
    /* CPU usa S=u, T=v, Q=1; VU1 usa s=u/w, q=1/w. Compara o uv
     * reconstruido s/q, t/q contra o uv cru. */
    out->err_u = fabsf(out->vu.s / out->vu.q - local_in->u);
    out->err_v = fabsf(out->vu.t / out->vu.q - local_in->v);

    out->equivalent = out->err_x_px <= tol_px &&
                      out->err_y_px <= tol_px &&
                      out->err_z_counts <= tol_z_counts;
    return 1;
}
