#include "mgeps2/clip.h"

#include <math.h>
#include <string.h>

/* Sutherland-Hodgman: para cada plano, percorre as arestas do
 * poligono corrente e emite, em ordem, vertices dentro e pontos de
 * corte interpolados. Dois buffers internos alternam (ping-pong). */

static int finite_vertex(const mge_gclip_vertex *v)
{
    return isfinite(v->position.x) && isfinite(v->position.y) &&
           isfinite(v->position.z) && isfinite(v->normal.x) &&
           isfinite(v->normal.y) && isfinite(v->normal.z) &&
           isfinite(v->u) && isfinite(v->v) &&
           isfinite(v->r) && isfinite(v->g) && isfinite(v->b) &&
           isfinite(v->a) && isfinite(v->fog);
}

static int valid_planes(const mge_plane *planes, int plane_count)
{
    int i;
    if (plane_count < 0) {
        return 0;
    }
    if (plane_count > 0 && planes == NULL) {
        return 0;
    }
    for (i = 0; i < plane_count; i++) {
        const mge_plane *p = &planes[i];
        float len_sq;
        if (!isfinite(p->normal.x) || !isfinite(p->normal.y) ||
            !isfinite(p->normal.z) || !isfinite(p->d)) {
            return 0;
        }
        len_sq = p->normal.x * p->normal.x + p->normal.y * p->normal.y +
                 p->normal.z * p->normal.z;
        if (!(len_sq > 0.0f) || !isfinite(len_sq)) {
            return 0; /* normal zero: plano sem lado definido */
        }
    }
    return 1;
}

static float plane_distance(const mge_plane *p, mge_vec3 v)
{
    return p->normal.x * v.x + p->normal.y * v.y + p->normal.z * v.z + p->d;
}

static float lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

/* Ponto onde a aresta a->b cruza o plano, com todos os atributos
 * interpolados pelo mesmo t (posicao/UV/cor/fog andam juntos). */
static mge_gclip_vertex cut_vertex(const mge_gclip_vertex *a,
                                   const mge_gclip_vertex *b,
                                   float dist_a, float dist_b)
{
    mge_gclip_vertex out;
    float denom = dist_a - dist_b;
    float t = (denom != 0.0f) ? dist_a / denom : 0.0f;
    if (t < 0.0f) {
        t = 0.0f;
    } else if (t > 1.0f) {
        t = 1.0f;
    }
    out.position.x = lerp(a->position.x, b->position.x, t);
    out.position.y = lerp(a->position.y, b->position.y, t);
    out.position.z = lerp(a->position.z, b->position.z, t);
    out.normal.x = lerp(a->normal.x, b->normal.x, t);
    out.normal.y = lerp(a->normal.y, b->normal.y, t);
    out.normal.z = lerp(a->normal.z, b->normal.z, t);
    out.u = lerp(a->u, b->u, t);
    out.v = lerp(a->v, b->v, t);
    out.r = lerp(a->r, b->r, t);
    out.g = lerp(a->g, b->g, t);
    out.b = lerp(a->b, b->b, t);
    out.a = lerp(a->a, b->a, t);
    out.fog = lerp(a->fog, b->fog, t);
    return out;
}

static int same_position(const mge_gclip_vertex *a, const mge_gclip_vertex *b)
{
    return a->position.x == b->position.x &&
           a->position.y == b->position.y &&
           a->position.z == b->position.z;
}

int mge_gclip_polygon(const mge_plane *planes, int plane_count,
                      const mge_gclip_vertex *in, int count,
                      mge_gclip_vertex out[MGE_GCLIP_MAX_OUTPUT],
                      mge_gclip_stats *stats)
{
    mge_gclip_vertex buf[2][MGE_GCLIP_MAX_OUTPUT];
    mge_gclip_stats st;
    int cur = 0;
    int n = count;
    int i, p;

    memset(&st, 0, sizeof(st));
    if (in == NULL || out == NULL || count < 3 ||
        count > MGE_GCLIP_MAX_INPUT || !valid_planes(planes, plane_count)) {
        if (stats != NULL) {
            *stats = st;
        }
        return -1;
    }
    for (i = 0; i < count; i++) {
        if (!finite_vertex(&in[i])) {
            if (stats != NULL) {
                *stats = st;
            }
            return -1; /* NaN/inf rejeitado, nunca propagado */
        }
    }
    st.vertices_in = count;
    memcpy(buf[0], in, sizeof(mge_gclip_vertex) * (size_t)count);

    for (p = 0; p < plane_count && n > 0; p++) {
        int next = cur ^ 1;
        int m = 0;
        int clipped = 0;
        for (i = 0; i < n; i++) {
            const mge_gclip_vertex *a = &buf[cur][i];
            const mge_gclip_vertex *b = &buf[cur][(i + 1) % n];
            float da = plane_distance(&planes[p], a->position);
            float db = plane_distance(&planes[p], b->position);
            int a_in = da >= 0.0f;
            int b_in = db >= 0.0f;
            if (a_in) {
                if (m >= MGE_GCLIP_MAX_OUTPUT) {
                    if (stats != NULL) {
                        *stats = st;
                    }
                    return -1;
                }
                buf[next][m++] = *a;
            } else {
                clipped = 1;
            }
            if (a_in != b_in) {
                if (m >= MGE_GCLIP_MAX_OUTPUT) {
                    if (stats != NULL) {
                        *stats = st;
                    }
                    return -1;
                }
                buf[next][m++] = cut_vertex(a, b, da, db);
                st.cut_vertices++;
                clipped = 1;
            }
        }
        if (clipped) {
            st.planes_clipped++;
        }
        cur = next;
        n = m;
    }

    /* Remove duplicados consecutivos (corte exatamente sobre um
     * vertice, entrada com vertice repetido) e o fechamento. */
    {
        int m = 0;
        for (i = 0; i < n; i++) {
            if (m == 0 || !same_position(&buf[cur][i], &out[m - 1])) {
                out[m++] = buf[cur][i];
            }
        }
        while (m > 1 && same_position(&out[m - 1], &out[0])) {
            m--;
        }
        n = m;
    }

    st.fully_inside = st.planes_clipped == 0;
    if (n < 3) {
        st.fully_outside = st.planes_clipped > 0;
        st.vertices_out = 0;
        if (stats != NULL) {
            *stats = st;
        }
        return 0;
    }
    st.vertices_out = n;
    if (stats != NULL) {
        *stats = st;
    }
    return n;
}

int mge_gclip_triangle(const mge_plane *planes, int plane_count,
                       const mge_gclip_vertex tri[3],
                       mge_gclip_vertex out[MGE_GCLIP_MAX_OUTPUT],
                       mge_gclip_stats *stats)
{
    return mge_gclip_polygon(planes, plane_count, tri, 3, out, stats);
}

int mge_gclip_classify_triangle(const mge_plane *planes, int plane_count,
                                const mge_gclip_vertex tri[3])
{
    int p, i;
    int crosses = 0;
    if (tri == NULL || !valid_planes(planes, plane_count)) {
        return -1;
    }
    for (i = 0; i < 3; i++) {
        if (!finite_vertex(&tri[i])) {
            return -1;
        }
    }
    for (p = 0; p < plane_count; p++) {
        int inside = 0;
        for (i = 0; i < 3; i++) {
            if (plane_distance(&planes[p], tri[i].position) >= 0.0f) {
                inside++;
            }
        }
        if (inside == 0) {
            return 0;
        }
        if (inside < 3) {
            crosses = 1;
        }
    }
    return crosses ? 2 : 1;
}
