#include "mgeps2/rebirth.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

/* Constantes da formula CPU de referencia (main.c shade_rgb). */
#define RB_SUN_X 0.65f
#define RB_SUN_Y 0.60f
#define RB_SUN_Z 0.47f
#define RB_FOG_R 192
#define RB_FOG_G 206
#define RB_FOG_B 218

static int rb_finite(float x)
{
    return x == x && x > -1.0e30f && x < 1.0e30f;
}

static int rb_vertex_valid(const rb_vertex *v)
{
    return rb_finite(v->pos.x) && rb_finite(v->pos.y) &&
           rb_finite(v->pos.z) && rb_finite(v->normal.x) &&
           rb_finite(v->normal.y) && rb_finite(v->normal.z) &&
           rb_finite(v->u) && rb_finite(v->v) && rb_finite(v->r) &&
           rb_finite(v->g) && rb_finite(v->b) && rb_finite(v->a) &&
           rb_finite(v->ao);
}

static int rb_planes_valid(const mge_plane *planes, int plane_count)
{
    int i;
    if (plane_count < 0 || plane_count > RB_MAX_PLANES)
        return 0;
    if (plane_count > 0 && planes == NULL)
        return 0;
    for (i = 0; i < plane_count; i++) {
        float n2 = planes[i].normal.x * planes[i].normal.x +
                   planes[i].normal.y * planes[i].normal.y +
                   planes[i].normal.z * planes[i].normal.z;
        if (!rb_finite(n2) || n2 <= 0.0f || !rb_finite(planes[i].d))
            return 0;
    }
    return 1;
}

static float rb_plane_dist(const mge_plane *plane, mge_vec3 p)
{
    return plane->normal.x * p.x + plane->normal.y * p.y +
           plane->normal.z * p.z + plane->d;
}

void rb_shade_rgb(float r, float g, float b,
                  float nx, float ny, float nz, float ao,
                  unsigned char *out_r, unsigned char *out_g,
                  unsigned char *out_b)
{
    float dot = nx * RB_SUN_X + ny * RB_SUN_Y + nz * RB_SUN_Z;
    float wrap = (dot + 0.38f) * 0.7246f;
    float diff, fill, hemi, lr, lg, lb, cr, cg, cb;
    if (wrap < 0.0f) wrap = 0.0f;
    if (wrap > 1.0f) wrap = 1.0f;
    diff = wrap * wrap;
    fill = -(nx * 0.62f + nz * 0.52f) + ny * 0.30f;
    if (fill < 0.0f) fill = 0.0f;
    hemi = 0.5f + 0.42f * ny;
    lr = 0.28f + 0.20f * hemi + 0.74f * diff;
    lg = 0.31f + 0.20f * hemi + 0.58f * diff + 0.05f * fill;
    lb = 0.34f + 0.22f * hemi + 0.44f * diff + 0.26f * fill;
    lr *= 1.10f;
    lb *= 0.92f;
    if (lr > 1.22f) lr = 1.22f;
    if (lg > 1.15f) lg = 1.15f;
    if (lb > 1.12f) lb = 1.12f;
    cr = r * lr * ao;
    cg = g * lg * ao;
    cb = b * lb * ao;
    *out_r = (unsigned char)(cr > 255.0f ? 255 : cr < 0.0f ? 0 : cr);
    *out_g = (unsigned char)(cg > 255.0f ? 255 : cg < 0.0f ? 0 : cg);
    *out_b = (unsigned char)(cb > 255.0f ? 255 : cb < 0.0f ? 0 : cb);
}

float rb_fog_factor(float dist_sq)
{
    float ft = (dist_sq - 225.0f) / 4675.0f; /* 15 m .. 70 m */
    if (ft <= 0.0f) return 0.0f;
    if (ft >= 1.0f) return 1.0f;
    return ft * ft * (3.0f - 2.0f * ft);
}

void rb_apply_fog(unsigned char *r, unsigned char *g, unsigned char *b,
                  float fog)
{
    if (fog <= 0.0f)
        return;
    if (fog > 1.0f)
        fog = 1.0f;
    *r = (unsigned char)(*r + (RB_FOG_R - *r) * fog);
    *g = (unsigned char)(*g + (RB_FOG_G - *g) * fog);
    *b = (unsigned char)(*b + (RB_FOG_B - *b) * fog);
}

int rb_classify_triangle(const mge_plane *planes, int plane_count,
                         const rb_vertex tri[3])
{
    int i, p, crosses = 0;
    if (tri == NULL || !rb_planes_valid(planes, plane_count))
        return -1;
    for (i = 0; i < 3; i++)
        if (!rb_vertex_valid(&tri[i]))
            return -1;
    for (p = 0; p < plane_count; p++) {
        int inside = 0;
        for (i = 0; i < 3; i++)
            if (rb_plane_dist(&planes[p], tri[i].pos) >= 0.0f)
                inside++;
        if (inside == 0)
            return 0;
        if (inside < 3)
            crosses = 1;
    }
    return crosses ? 2 : 1;
}

static rb_vertex rb_lerp_vertex(const rb_vertex *a, const rb_vertex *b,
                                float t)
{
    rb_vertex o;
    o.pos.x = a->pos.x + (b->pos.x - a->pos.x) * t;
    o.pos.y = a->pos.y + (b->pos.y - a->pos.y) * t;
    o.pos.z = a->pos.z + (b->pos.z - a->pos.z) * t;
    o.normal.x = a->normal.x + (b->normal.x - a->normal.x) * t;
    o.normal.y = a->normal.y + (b->normal.y - a->normal.y) * t;
    o.normal.z = a->normal.z + (b->normal.z - a->normal.z) * t;
    o.u = a->u + (b->u - a->u) * t;
    o.v = a->v + (b->v - a->v) * t;
    o.r = a->r + (b->r - a->r) * t;
    o.g = a->g + (b->g - a->g) * t;
    o.b = a->b + (b->b - a->b) * t;
    o.a = a->a + (b->a - a->a) * t;
    o.ao = a->ao + (b->ao - a->ao) * t;
    return o;
}

int rb_clip_triangle(const mge_plane *planes, int plane_count,
                     const rb_vertex tri[3],
                     rb_vertex out[RB_CLIP_MAX_OUT])
{
    rb_vertex cur[RB_CLIP_MAX_OUT], next[RB_CLIP_MAX_OUT];
    int cur_n = 3, p, i;
    if (tri == NULL || out == NULL ||
        !rb_planes_valid(planes, plane_count))
        return -1;
    for (i = 0; i < 3; i++) {
        if (!rb_vertex_valid(&tri[i]))
            return -1;
        cur[i] = tri[i];
    }
    for (p = 0; p < plane_count && cur_n > 0; p++) {
        int next_n = 0;
        for (i = 0; i < cur_n; i++) {
            const rb_vertex *a = &cur[i];
            const rb_vertex *b = &cur[(i + 1) % cur_n];
            float da = rb_plane_dist(&planes[p], a->pos);
            float db = rb_plane_dist(&planes[p], b->pos);
            int a_in = da >= 0.0f, b_in = db >= 0.0f;
            if (a_in) {
                if (next_n >= RB_CLIP_MAX_OUT)
                    return -1;
                next[next_n++] = *a;
            }
            if (a_in != b_in) {
                float t = da / (da - db);
                if (next_n >= RB_CLIP_MAX_OUT)
                    return -1;
                next[next_n++] = rb_lerp_vertex(a, b, t);
            }
        }
        cur_n = next_n;
        memcpy(cur, next, sizeof(rb_vertex) * (size_t)cur_n);
    }
    if (cur_n < 3)
        return 0;
    memcpy(out, cur, sizeof(rb_vertex) * (size_t)cur_n);
    return cur_n;
}

void rb_batch_init(rb_batch *batch, rb_vertex *storage, int capacity,
                   int material, int pass)
{
    if (batch == NULL)
        return;
    batch->verts = storage;
    batch->capacity = capacity > 0 ? capacity : 0;
    batch->count = 0;
    batch->material = material;
    batch->pass = pass;
    memset(&batch->stats, 0, sizeof(batch->stats));
}

void rb_batch_reset(rb_batch *batch)
{
    if (batch == NULL)
        return;
    batch->count = 0;
    memset(&batch->stats, 0, sizeof(batch->stats));
}

int rb_batch_triangle(rb_batch *batch, const mge_plane *planes,
                      int plane_count, const rb_vertex tri[3])
{
    rb_vertex poly[RB_CLIP_MAX_OUT];
    int cls, n, tris, i;
    if (batch == NULL || batch->verts == NULL || tri == NULL)
        return -1;
    cls = rb_classify_triangle(planes, plane_count, tri);
    if (cls < 0)
        return -1;
    batch->stats.triangles_in++;
    if (cls == 0) {
        batch->stats.triangles_discarded++;
        return 0;
    }
    if (cls == 1) {
        n = 3;
        poly[0] = tri[0];
        poly[1] = tri[1];
        poly[2] = tri[2];
    } else {
        n = rb_clip_triangle(planes, plane_count, tri, poly);
        if (n < 0)
            return -1;
        if (n == 0) {
            batch->stats.triangles_discarded++;
            return 0;
        }
        batch->stats.triangles_clipped++;
    }
    tris = n - 2;
    if (batch->count + tris * 3 > batch->capacity) {
        batch->stats.overflow_errors++;
        return -1; /* nada anexado: sem perda silenciosa parcial */
    }
    for (i = 1; i + 1 < n; i++) {
        batch->verts[batch->count++] = poly[0];
        batch->verts[batch->count++] = poly[i];
        batch->verts[batch->count++] = poly[i + 1];
    }
    batch->stats.triangles_out += tris;
    batch->stats.vertices_out += tris * 3;
    return tris;
}

static float rb_tri_dist_sq(const rb_vertex *tri, mge_vec3 cam)
{
    float cx = (tri[0].pos.x + tri[1].pos.x + tri[2].pos.x) / 3.0f;
    float cy = (tri[0].pos.y + tri[1].pos.y + tri[2].pos.y) / 3.0f;
    float cz = (tri[0].pos.z + tri[1].pos.z + tri[2].pos.z) / 3.0f;
    float dx = cx - cam.x, dy = cy - cam.y, dz = cz - cam.z;
    return dx * dx + dy * dy + dz * dz;
}

int rb_batch_sort_transparent(rb_batch *batch, mge_vec3 cam_pos)
{
    int tris, i, j;
    if (batch == NULL || batch->verts == NULL || batch->count % 3 != 0)
        return -1;
    tris = batch->count / 3;
    /* Insertion sort decrescente (longe -> perto): lotes alpha sao
     * pequenos e a ordem deterministica importa p/ regressao. */
    for (i = 1; i < tris; i++) {
        rb_vertex tmp[3];
        float d = rb_tri_dist_sq(&batch->verts[i * 3], cam_pos);
        memcpy(tmp, &batch->verts[i * 3], sizeof(tmp));
        j = i - 1;
        while (j >= 0 &&
               rb_tri_dist_sq(&batch->verts[j * 3], cam_pos) < d) {
            memcpy(&batch->verts[(j + 1) * 3], &batch->verts[j * 3],
                   sizeof(tmp));
            j--;
        }
        memcpy(&batch->verts[(j + 1) * 3], tmp, sizeof(tmp));
    }
    return 0;
}

float rb_frame_percentile(const float *samples_ms, int count,
                          float percentile)
{
    float sorted[1024];
    int i, j, idx;
    if (samples_ms == NULL || count <= 0 || count > 1024 ||
        percentile < 0.0f || percentile > 100.0f)
        return -1.0f;
    for (i = 0; i < count; i++) {
        if (!rb_finite(samples_ms[i]) || samples_ms[i] < 0.0f)
            return -1.0f;
        sorted[i] = samples_ms[i];
    }
    for (i = 1; i < count; i++) {
        float v = sorted[i];
        j = i - 1;
        while (j >= 0 && sorted[j] > v) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = v;
    }
    idx = (int)((percentile / 100.0f) * (float)(count - 1) + 0.5f);
    return sorted[idx];
}
