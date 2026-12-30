#include "mgeps2/animation.h"

#include <math.h>
#include <string.h>

static float clampf(float v, float lo, float hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

/* --- Quaternion ------------------------------------------------------- */

mge_quat mge_quat_identity(void)
{
    return mge_quat_make(0.0f, 0.0f, 0.0f, 1.0f);
}

mge_quat mge_quat_make(float x, float y, float z, float w)
{
    mge_quat q;
    q.x = x;
    q.y = y;
    q.z = z;
    q.w = w;
    return q;
}

mge_quat mge_quat_from_axis_angle(mge_vec3 axis, float angle_rad)
{
    float len = sqrtf(mge_vec3_length_sq(axis));
    float half, s;
    if (len <= 0.000001f) {
        return mge_quat_identity();
    }
    half = angle_rad * 0.5f;
    s = sinf(half) / len;
    return mge_quat_make(axis.x * s, axis.y * s, axis.z * s, cosf(half));
}

mge_quat mge_quat_multiply(mge_quat a, mge_quat b)
{
    mge_quat r;
    r.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
    r.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
    r.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
    r.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
    return r;
}

mge_quat mge_quat_normalize(mge_quat q)
{
    float len = sqrtf(mge_quat_dot(q, q));
    if (len <= 0.000001f) {
        return mge_quat_identity();
    }
    return mge_quat_make(q.x / len, q.y / len, q.z / len, q.w / len);
}

mge_quat mge_quat_conjugate(mge_quat q)
{
    return mge_quat_make(-q.x, -q.y, -q.z, q.w);
}

float mge_quat_dot(mge_quat a, mge_quat b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

mge_quat mge_quat_slerp(mge_quat a, mge_quat b, float t)
{
    float dot, theta, sin_theta, wa, wb;
    mge_quat r;

    t = clampf(t, 0.0f, 1.0f);
    a = mge_quat_normalize(a);
    b = mge_quat_normalize(b);
    dot = mge_quat_dot(a, b);
    if (dot < 0.0f) {
        /* q e -q sao a mesma rotacao: pega o caminho mais curto. */
        b = mge_quat_make(-b.x, -b.y, -b.z, -b.w);
        dot = -dot;
    }
    if (dot > 0.9995f) {
        /* Quase paralelos: interpolacao linear normalizada basta. */
        r = mge_quat_make(a.x + (b.x - a.x) * t,
                          a.y + (b.y - a.y) * t,
                          a.z + (b.z - a.z) * t,
                          a.w + (b.w - a.w) * t);
        return mge_quat_normalize(r);
    }
    theta = acosf(clampf(dot, -1.0f, 1.0f));
    sin_theta = sinf(theta);
    wa = sinf((1.0f - t) * theta) / sin_theta;
    wb = sinf(t * theta) / sin_theta;
    r = mge_quat_make(a.x * wa + b.x * wb,
                      a.y * wa + b.y * wb,
                      a.z * wa + b.z * wb,
                      a.w * wa + b.w * wb);
    return mge_quat_normalize(r);
}

mge_vec3 mge_quat_rotate_vec3(mge_quat q, mge_vec3 v)
{
    /* v' = v + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v) */
    mge_vec3 u = mge_vec3_make(q.x, q.y, q.z);
    mge_vec3 inner = mge_vec3_add(mge_vec3_cross(u, v),
                                  mge_vec3_scale(v, q.w));
    return mge_vec3_add(v, mge_vec3_scale(mge_vec3_cross(u, inner), 2.0f));
}

mge_mat4 mge_quat_to_mat4(mge_quat q, mge_vec3 translation)
{
    mge_mat4 r = mge_mat4_identity();
    float xx, yy, zz, xy, xz, yz, wx, wy, wz;

    q = mge_quat_normalize(q);
    xx = q.x * q.x; yy = q.y * q.y; zz = q.z * q.z;
    xy = q.x * q.y; xz = q.x * q.z; yz = q.y * q.z;
    wx = q.w * q.x; wy = q.w * q.y; wz = q.w * q.z;

    /* Column-major: m[coluna * 4 + linha]. */
    r.m[0] = 1.0f - 2.0f * (yy + zz);
    r.m[1] = 2.0f * (xy + wz);
    r.m[2] = 2.0f * (xz - wy);
    r.m[4] = 2.0f * (xy - wz);
    r.m[5] = 1.0f - 2.0f * (xx + zz);
    r.m[6] = 2.0f * (yz + wx);
    r.m[8] = 2.0f * (xz + wy);
    r.m[9] = 2.0f * (yz - wx);
    r.m[10] = 1.0f - 2.0f * (xx + yy);
    r.m[12] = translation.x;
    r.m[13] = translation.y;
    r.m[14] = translation.z;
    return r;
}

/* --- Esqueleto e pose ------------------------------------------------- */

void mge_skeleton_init(mge_skeleton *skeleton)
{
    int i;
    skeleton->bone_count = 0;
    for (i = 0; i < MGE_MAX_BONES; i++) {
        skeleton->parent[i] = MGE_BONE_NO_PARENT;
        skeleton->inverse_bind[i] = mge_mat4_identity();
    }
}

int mge_skeleton_add_bone(mge_skeleton *skeleton, int parent)
{
    int index;
    if (skeleton->bone_count >= MGE_MAX_BONES) {
        return -1;
    }
    if (parent != MGE_BONE_NO_PARENT &&
        (parent < 0 || parent >= skeleton->bone_count)) {
        /* Pai precisa ja existir: impede ciclos por construcao. */
        return -1;
    }
    index = skeleton->bone_count++;
    skeleton->parent[index] = parent;
    skeleton->inverse_bind[index] = mge_mat4_identity();
    return index;
}

int mge_skeleton_set_inverse_bind(mge_skeleton *skeleton, int bone,
                                  const mge_mat4 *inverse_bind)
{
    if (bone < 0 || bone >= skeleton->bone_count) {
        return 0;
    }
    skeleton->inverse_bind[bone] = *inverse_bind;
    return 1;
}

void mge_pose_init_identity(mge_pose *pose, int bone_count)
{
    int i;
    if (bone_count < 0) {
        bone_count = 0;
    }
    if (bone_count > MGE_MAX_BONES) {
        bone_count = MGE_MAX_BONES;
    }
    pose->bone_count = bone_count;
    for (i = 0; i < MGE_MAX_BONES; i++) {
        pose->translation[i] = mge_vec3_make(0.0f, 0.0f, 0.0f);
        pose->rotation[i] = mge_quat_identity();
    }
}

int mge_pose_set_bone(mge_pose *pose, int bone, mge_vec3 translation,
                      mge_quat rotation)
{
    if (bone < 0 || bone >= pose->bone_count) {
        return 0;
    }
    pose->translation[bone] = translation;
    pose->rotation[bone] = mge_quat_normalize(rotation);
    return 1;
}

int mge_pose_blend(const mge_pose *a, const mge_pose *b, float weight,
                   mge_pose *out)
{
    int i;
    if (a->bone_count != b->bone_count) {
        return 0;
    }
    weight = clampf(weight, 0.0f, 1.0f);
    out->bone_count = a->bone_count;
    for (i = 0; i < a->bone_count; i++) {
        mge_vec3 ta = a->translation[i];
        mge_vec3 tb = b->translation[i];
        mge_quat qa = a->rotation[i];
        mge_quat qb = b->rotation[i];
        out->translation[i] = mge_vec3_make(
            ta.x + (tb.x - ta.x) * weight,
            ta.y + (tb.y - ta.y) * weight,
            ta.z + (tb.z - ta.z) * weight);
        out->rotation[i] = mge_quat_slerp(qa, qb, weight);
    }
    return 1;
}

int mge_pose_evaluate_world(const mge_skeleton *skeleton,
                            const mge_pose *pose,
                            mge_mat4 out_world[MGE_MAX_BONES])
{
    int done[MGE_MAX_BONES];
    int remaining, i;

    if (pose->bone_count != skeleton->bone_count) {
        return 0;
    }
    for (i = 0; i < skeleton->bone_count; i++) {
        int parent = skeleton->parent[i];
        if (parent != MGE_BONE_NO_PARENT &&
            (parent < 0 || parent >= skeleton->bone_count || parent == i)) {
            return 0;
        }
        done[i] = 0;
    }
    /* Passadas ate resolver todos: funciona mesmo se o pai estiver
       depois do filho na lista; sem progresso numa passada = ciclo. */
    remaining = skeleton->bone_count;
    while (remaining > 0) {
        int progressed = 0;
        for (i = 0; i < skeleton->bone_count; i++) {
            int parent;
            mge_mat4 local;
            if (done[i]) {
                continue;
            }
            parent = skeleton->parent[i];
            if (parent != MGE_BONE_NO_PARENT && !done[parent]) {
                continue;
            }
            local = mge_quat_to_mat4(pose->rotation[i],
                                     pose->translation[i]);
            if (parent == MGE_BONE_NO_PARENT) {
                out_world[i] = local;
            } else {
                out_world[i] = mge_mat4_multiply(&out_world[parent], &local);
            }
            done[i] = 1;
            remaining--;
            progressed = 1;
        }
        if (!progressed) {
            return 0;
        }
    }
    return 1;
}

int mge_pose_evaluate_skin(const mge_skeleton *skeleton,
                           const mge_pose *pose,
                           mge_mat4 out_skin[MGE_MAX_BONES])
{
    mge_mat4 world[MGE_MAX_BONES];
    int i;
    if (!mge_pose_evaluate_world(skeleton, pose, world)) {
        return 0;
    }
    for (i = 0; i < skeleton->bone_count; i++) {
        out_skin[i] = mge_mat4_multiply(&world[i],
                                        &skeleton->inverse_bind[i]);
    }
    return 1;
}

/* --- Skinning CPU de referencia --------------------------------------- */

static int influence_count_clamped(const mge_skin_vertex *vertex)
{
    if (vertex->influence_count < 0) {
        return 0;
    }
    if (vertex->influence_count > MGE_MAX_INFLUENCES) {
        return MGE_MAX_INFLUENCES;
    }
    return vertex->influence_count;
}

float mge_skin_normalize_weights(mge_skin_vertex *vertex)
{
    int i, count = influence_count_clamped(vertex);
    float sum = 0.0f;
    for (i = 0; i < count; i++) {
        if (vertex->weights[i] > 0.0f) {
            sum += vertex->weights[i];
        }
    }
    if (sum <= 0.000001f) {
        return 0.0f;
    }
    for (i = 0; i < count; i++) {
        vertex->weights[i] = vertex->weights[i] > 0.0f
                                 ? vertex->weights[i] / sum
                                 : 0.0f;
    }
    return sum;
}

int mge_skin_transform_vertex(const mge_skin_vertex *vertex,
                              const mge_mat4 *skin_matrices,
                              int matrix_count,
                              mge_vec3 *out_position,
                              mge_vec3 *out_normal)
{
    int i, count = influence_count_clamped(vertex);
    float weight_sum = 0.0f;
    mge_vec3 pos = mge_vec3_make(0.0f, 0.0f, 0.0f);
    mge_vec3 normal = mge_vec3_make(0.0f, 0.0f, 0.0f);

    for (i = 0; i < count; i++) {
        int bone = vertex->bones[i];
        if (bone < 0 || bone >= matrix_count || vertex->weights[i] <= 0.0f) {
            continue;
        }
        weight_sum += vertex->weights[i];
    }
    if (weight_sum <= 0.000001f) {
        *out_position = vertex->position;
        if (out_normal != NULL) {
            *out_normal = vertex->normal;
        }
        return 0;
    }
    for (i = 0; i < count; i++) {
        int bone = vertex->bones[i];
        float w;
        const mge_mat4 *m;
        mge_vec3 p, n;
        if (bone < 0 || bone >= matrix_count || vertex->weights[i] <= 0.0f) {
            continue;
        }
        w = vertex->weights[i] / weight_sum; /* pesos normalizados */
        m = &skin_matrices[bone];
        if (!mge_mat4_transform_point(m, vertex->position, &p)) {
            p = vertex->position;
        }
        /* Normal usa so a parte de rotacao (colunas 0..2). */
        n.x = m->m[0] * vertex->normal.x + m->m[4] * vertex->normal.y +
              m->m[8] * vertex->normal.z;
        n.y = m->m[1] * vertex->normal.x + m->m[5] * vertex->normal.y +
              m->m[9] * vertex->normal.z;
        n.z = m->m[2] * vertex->normal.x + m->m[6] * vertex->normal.y +
              m->m[10] * vertex->normal.z;
        pos = mge_vec3_add(pos, mge_vec3_scale(p, w));
        normal = mge_vec3_add(normal, mge_vec3_scale(n, w));
    }
    *out_position = pos;
    if (out_normal != NULL) {
        mge_vec3 unit = mge_vec3_normalize(normal);
        *out_normal = mge_vec3_length_sq(unit) > 0.0f ? unit : normal;
    }
    return 1;
}

int mge_skin_transform_vertices(const mge_skin_vertex *vertices, int count,
                                const mge_mat4 *skin_matrices,
                                int matrix_count,
                                mge_vec3 *out_positions,
                                mge_vec3 *out_normals)
{
    int i, transformed = 0;
    for (i = 0; i < count; i++) {
        mge_vec3 *out_normal = out_normals != NULL ? &out_normals[i] : NULL;
        transformed += mge_skin_transform_vertex(
            &vertices[i], skin_matrices, matrix_count, &out_positions[i],
            out_normal);
    }
    return transformed;
}
