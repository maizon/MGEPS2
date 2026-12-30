#include "mgeps2/visgrid.h"

#include <math.h>
#include <string.h>

/* Margens numericas: sempre a favor de "visivel". */
#define VIS_EPS 0.00001f
#define VIS_HEIGHT_MARGIN 0.001f

static int grid_valid(const mge_visgrid *grid)
{
    return grid != NULL && grid->cell_size > 0.0f &&
           grid->width >= 1 && grid->width <= MGE_VISGRID_MAX_WIDTH &&
           grid->depth >= 1 && grid->depth <= MGE_VISGRID_MAX_DEPTH;
}

static int cell_index(const mge_visgrid *grid, int ix, int iz)
{
    return iz * grid->width + ix;
}

int mge_visgrid_init(mge_visgrid *grid, float origin_x, float origin_z,
                     float cell_size, int width, int depth, float ground_y)
{
    if (grid == NULL) {
        return 0;
    }
    memset(grid, 0, sizeof(*grid));
    if (cell_size <= 0.0f || width < 1 || width > MGE_VISGRID_MAX_WIDTH ||
        depth < 1 || depth > MGE_VISGRID_MAX_DEPTH) {
        return 0;
    }
    grid->origin_x = origin_x;
    grid->origin_z = origin_z;
    grid->cell_size = cell_size;
    grid->ground_y = ground_y;
    grid->width = width;
    grid->depth = depth;
    mge_visgrid_clear(grid);
    return 1;
}

void mge_visgrid_clear(mge_visgrid *grid)
{
    int i;
    if (grid == NULL) {
        return;
    }
    for (i = 0; i < MGE_VISGRID_MAX_CELLS; i++) {
        grid->top[i] = grid->ground_y;
        grid->opaque[i] = 0;
    }
}

int mge_visgrid_mark_aabb(mge_visgrid *grid, const mge_aabb *box)
{
    int ix, iz, marked;
    if (!grid_valid(grid) || box == NULL) {
        return 0;
    }
    /* Flutuante (pilotis, ponte): nao prova bloqueio ate o chao. */
    if (box->min.y > grid->ground_y + VIS_EPS ||
        box->max.y <= grid->ground_y + VIS_EPS ||
        box->max.x <= box->min.x || box->max.z <= box->min.z) {
        return 0;
    }
    marked = 0;
    for (iz = 0; iz < grid->depth; iz++) {
        float z0 = grid->origin_z + (float)iz * grid->cell_size;
        float z1 = z0 + grid->cell_size;
        if (z0 < box->min.z - VIS_EPS || z1 > box->max.z + VIS_EPS) {
            continue; /* celula nao esta 100% coberta em Z */
        }
        for (ix = 0; ix < grid->width; ix++) {
            float x0 = grid->origin_x + (float)ix * grid->cell_size;
            float x1 = x0 + grid->cell_size;
            int idx;
            if (x0 < box->min.x - VIS_EPS || x1 > box->max.x + VIS_EPS) {
                continue; /* celula nao esta 100% coberta em X */
            }
            idx = cell_index(grid, ix, iz);
            if (box->max.y > grid->top[idx]) {
                grid->top[idx] = box->max.y;
            }
            grid->opaque[idx] = 1;
            marked++;
        }
    }
    return marked;
}

float mge_visgrid_cell_top(const mge_visgrid *grid, int ix, int iz)
{
    if (!grid_valid(grid) || ix < 0 || ix >= grid->width ||
        iz < 0 || iz >= grid->depth) {
        return grid != NULL ? grid->ground_y : 0.0f;
    }
    return grid->top[cell_index(grid, ix, iz)];
}

int mge_visgrid_cell_opaque(const mge_visgrid *grid, int ix, int iz)
{
    if (!grid_valid(grid) || ix < 0 || ix >= grid->width ||
        iz < 0 || iz >= grid->depth) {
        return 0;
    }
    return grid->opaque[cell_index(grid, ix, iz)] ? 1 : 0;
}

void mge_visgrid_stats_reset(mge_visgrid_stats *stats)
{
    if (stats != NULL) {
        memset(stats, 0, sizeof(*stats));
    }
}

/* ---- geometria 2D no plano XZ (tratado como plano (x, z)) ---- */

static float cross2(float ax, float az, float bx, float bz)
{
    return ax * bz - az * bx;
}

static float dist2d(float ax, float az, float bx, float bz)
{
    float dx = bx - ax;
    float dz = bz - az;
    return sqrtf(dx * dx + dz * dz);
}

/* Distancia da camera ao ponto mais proximo do retangulo. */
static float rect_min_dist(float px, float pz,
                           float x0, float z0, float x1, float z1)
{
    float cx = px < x0 ? x0 : (px > x1 ? x1 : px);
    float cz = pz < z0 ? z0 : (pz > z1 ? z1 : pz);
    return dist2d(px, pz, cx, cz);
}

/* Distancia da camera ao canto mais longe do retangulo. */
static float rect_max_dist(float px, float pz,
                           float x0, float z0, float x1, float z1)
{
    float d, best;
    best = dist2d(px, pz, x0, z0);
    d = dist2d(px, pz, x1, z0);
    if (d > best) best = d;
    d = dist2d(px, pz, x0, z1);
    if (d > best) best = d;
    d = dist2d(px, pz, x1, z1);
    if (d > best) best = d;
    return best;
}

/*
 * A celula oclusora (sx0..sz1, topo stop) prova bloquear o
 * sub-retangulo (rx0..rz1) da face superior do alvo (altura target_top)?
 * Ver a prova no cabecalho de visgrid.h.
 */
static int cell_blocks_rect(mge_vec3 cam, float target_top,
                            float sx0, float sz0, float sx1, float sz1,
                            float stop,
                            float rx0, float rz0, float rx1, float rz1)
{
    float s_max = rect_max_dist(cam.x, cam.z, sx0, sz0, sx1, sz1);
    float r_min = rect_min_dist(cam.x, cam.z, rx0, rz0, rx1, rz1);
    float bound;
    float ux, uz;
    float left_x, left_z, right_x, right_z;
    float left_sin, right_sin;
    float corner_x[4], corner_z[4];
    int i;

    /* Oclusor inteiramente mais perto que o sub-retangulo. */
    if (r_min <= VIS_EPS || s_max >= r_min - VIS_EPS) {
        return 0;
    }

    /*
     * Limite superior da altura da linha de visao dentro da celula,
     * sobre todos os raios camera -> sub-retangulo. Subindo para o topo
     * do alvo, o pior caso e o maior t possivel (s_max / r_min);
     * descendo, o menor t (s_min / r_max).
     */
    if (target_top >= cam.y) {
        bound = cam.y + (target_top - cam.y) * (s_max / r_min);
    } else {
        float s_min = rect_min_dist(cam.x, cam.z, sx0, sz0, sx1, sz1);
        float r_max = rect_max_dist(cam.x, cam.z, rx0, rz0, rx1, rz1);
        if (r_max <= VIS_EPS) {
            return 0;
        }
        bound = cam.y + (target_top - cam.y) * (s_min / r_max);
    }
    if (bound >= stop - VIS_HEIGHT_MARGIN) {
        return 0;
    }

    /*
     * Cone da celula: direcoes extremas para os cantos, em relacao a
     * direcao do centro (todo canto desvia menos de 90 graus dela, pois
     * a camera esta fora da celula e o centro esta dentro dela).
     */
    ux = (sx0 + sx1) * 0.5f - cam.x;
    uz = (sz0 + sz1) * 0.5f - cam.z;
    corner_x[0] = sx0; corner_z[0] = sz0;
    corner_x[1] = sx1; corner_z[1] = sz0;
    corner_x[2] = sx0; corner_z[2] = sz1;
    corner_x[3] = sx1; corner_z[3] = sz1;
    left_x = right_x = corner_x[0] - cam.x;
    left_z = right_z = corner_z[0] - cam.z;
    left_sin = right_sin = cross2(ux, uz, left_x, left_z) /
                           (dist2d(0.0f, 0.0f, left_x, left_z) + VIS_EPS);
    for (i = 1; i < 4; i++) {
        float vx = corner_x[i] - cam.x;
        float vz = corner_z[i] - cam.z;
        float s = cross2(ux, uz, vx, vz) /
                  (dist2d(0.0f, 0.0f, vx, vz) + VIS_EPS);
        if (s > left_sin) {
            left_sin = s;
            left_x = vx;
            left_z = vz;
        }
        if (s < right_sin) {
            right_sin = s;
            right_x = vx;
            right_z = vz;
        }
    }

    /* Todo canto do sub-retangulo dentro do cone (retangulo convexo,
     * cone convexo: basta checar os cantos). Comparacao estrita: na
     * fronteira numerica, nao prova e o alvo desenha. */
    corner_x[0] = rx0; corner_z[0] = rz0;
    corner_x[1] = rx1; corner_z[1] = rz0;
    corner_x[2] = rx0; corner_z[2] = rz1;
    corner_x[3] = rx1; corner_z[3] = rz1;
    for (i = 0; i < 4; i++) {
        float wx = corner_x[i] - cam.x;
        float wz = corner_z[i] - cam.z;
        if (ux * wx + uz * wz <= 0.0f) {
            return 0;
        }
        if (cross2(right_x, right_z, wx, wz) < 0.0f ||
            cross2(wx, wz, left_x, left_z) < 0.0f) {
            return 0;
        }
    }
    return 1;
}

/*
 * Marcha DDA (Amanatides & Woo) da camera ate o centro do
 * sub-retangulo, testando cada celula oclusora visitada como possivel
 * barreira. Celulas que intersectam o sub-retangulo (ex.: o proprio
 * predio alvo) e a celula da camera nunca sao barreira.
 */
static int subrect_blocked(const mge_visgrid *grid, mge_vec3 cam,
                           float target_top,
                           float rx0, float rz0, float rx1, float rz1)
{
    float cx = (rx0 + rx1) * 0.5f;
    float cz = (rz0 + rz1) * 0.5f;
    float dx = cx - cam.x;
    float dz = cz - cam.z;
    int ix = (int)floorf((cam.x - grid->origin_x) / grid->cell_size);
    int iz = (int)floorf((cam.z - grid->origin_z) / grid->cell_size);
    int end_ix = (int)floorf((cx - grid->origin_x) / grid->cell_size);
    int end_iz = (int)floorf((cz - grid->origin_z) / grid->cell_size);
    int step_x = dx > 0.0f ? 1 : -1;
    int step_z = dz > 0.0f ? 1 : -1;
    float t_delta_x = dx != 0.0f ? grid->cell_size / fabsf(dx) : 1.0e30f;
    float t_delta_z = dz != 0.0f ? grid->cell_size / fabsf(dz) : 1.0e30f;
    float bound_x = grid->origin_x +
        (float)(dx > 0.0f ? ix + 1 : ix) * grid->cell_size;
    float bound_z = grid->origin_z +
        (float)(dz > 0.0f ? iz + 1 : iz) * grid->cell_size;
    float t_max_x = dx != 0.0f ? fabsf(bound_x - cam.x) / fabsf(dx) : 1.0e30f;
    float t_max_z = dz != 0.0f ? fabsf(bound_z - cam.z) / fabsf(dz) : 1.0e30f;
    int cam_ix = ix;
    int cam_iz = iz;
    int guard;

    for (guard = 0; guard < grid->width + grid->depth + 2; guard++) {
        if (ix >= 0 && ix < grid->width && iz >= 0 && iz < grid->depth &&
            !(ix == cam_ix && iz == cam_iz)) {
            int idx = cell_index(grid, ix, iz);
            if (grid->opaque[idx]) {
                float sx0 = grid->origin_x + (float)ix * grid->cell_size;
                float sz0 = grid->origin_z + (float)iz * grid->cell_size;
                float sx1 = sx0 + grid->cell_size;
                float sz1 = sz0 + grid->cell_size;
                int intersects = sx0 < rx1 - VIS_EPS && sx1 > rx0 + VIS_EPS &&
                                 sz0 < rz1 - VIS_EPS && sz1 > rz0 + VIS_EPS;
                if (!intersects &&
                    cell_blocks_rect(cam, target_top, sx0, sz0, sx1, sz1,
                                     grid->top[idx], rx0, rz0, rx1, rz1)) {
                    return 1;
                }
            }
        }
        if (ix == end_ix && iz == end_iz) {
            break;
        }
        if (t_max_x < t_max_z) {
            if (t_max_x > 1.0f) break;
            ix += step_x;
            t_max_x += t_delta_x;
        } else if (t_max_z < t_max_x) {
            if (t_max_z > 1.0f) break;
            iz += step_z;
            t_max_z += t_delta_z;
        } else {
            /* Canto exato da grade: avanca na diagonal. As celulas
             * laterais nao sao visitadas -- so perde culling. */
            if (t_max_x > 1.0f) break;
            ix += step_x;
            iz += step_z;
            t_max_x += t_delta_x;
            t_max_z += t_delta_z;
        }
    }
    return 0;
}

int mge_visgrid_visible(const mge_visgrid *grid, mge_vec3 camera_pos,
                        const mge_aabb *target)
{
    float grid_x1, grid_z1;
    int cam_ix, cam_iz, nx, nz, ix, iz;

    if (!grid_valid(grid) || target == NULL) {
        return 1;
    }
    if (target->max.x < target->min.x || target->max.y < target->min.y ||
        target->max.z < target->min.z) {
        return 1;
    }
    /* Abaixo do chao a prova (solido desde o chao) nao vale. */
    if (camera_pos.y < grid->ground_y - VIS_EPS ||
        target->min.y < grid->ground_y - VIS_EPS) {
        return 1;
    }
    grid_x1 = grid->origin_x + (float)grid->width * grid->cell_size;
    grid_z1 = grid->origin_z + (float)grid->depth * grid->cell_size;
    /* Camera ou alvo (mesmo em parte) fora da grade: visivel. */
    if (camera_pos.x < grid->origin_x || camera_pos.x >= grid_x1 ||
        camera_pos.z < grid->origin_z || camera_pos.z >= grid_z1 ||
        target->min.x < grid->origin_x || target->max.x > grid_x1 ||
        target->min.z < grid->origin_z || target->max.z > grid_z1) {
        return 1;
    }
    /* Camera dentro de celula oclusora: conservador, tudo visivel. */
    cam_ix = (int)floorf((camera_pos.x - grid->origin_x) / grid->cell_size);
    cam_iz = (int)floorf((camera_pos.z - grid->origin_z) / grid->cell_size);
    if (grid->opaque[cell_index(grid, cam_ix, cam_iz)]) {
        return 1;
    }

    /* Subdivisao da face superior: ~1 sub-retangulo por celula, teto 8x8. */
    nx = (int)ceilf((target->max.x - target->min.x) / grid->cell_size);
    nz = (int)ceilf((target->max.z - target->min.z) / grid->cell_size);
    if (nx < 1) nx = 1;
    if (nx > MGE_VISGRID_MAX_SUBDIV) nx = MGE_VISGRID_MAX_SUBDIV;
    if (nz < 1) nz = 1;
    if (nz > MGE_VISGRID_MAX_SUBDIV) nz = MGE_VISGRID_MAX_SUBDIV;

    /*
     * Cantos primeiro: sao os sub-retangulos mais dificeis de bloquear,
     * entao alvo visivel falha rapido (1 marcha DDA no caso comum).
     * Ordem: anel externo -> interno via distancia de Chebyshev ao centro.
     */
    {
        int ring, max_ring = nx > nz ? nx : nz;
        for (ring = max_ring; ring >= 0; ring--) {
            for (iz = 0; iz < nz; iz++) {
                for (ix = 0; ix < nx; ix++) {
                    int dcx = 2 * ix - (nx - 1);
                    int dcz = 2 * iz - (nz - 1);
                    int cheb = (dcx < 0 ? -dcx : dcx) > (dcz < 0 ? -dcz : dcz)
                                   ? (dcx < 0 ? -dcx : dcx)
                                   : (dcz < 0 ? -dcz : dcz);
                    float rx0, rz0, rx1, rz1;
                    if (cheb != ring) {
                        continue;
                    }
                    rx0 = target->min.x + (target->max.x - target->min.x) *
                                              (float)ix / (float)nx;
                    rx1 = target->min.x + (target->max.x - target->min.x) *
                                              (float)(ix + 1) / (float)nx;
                    rz0 = target->min.z + (target->max.z - target->min.z) *
                                              (float)iz / (float)nz;
                    rz1 = target->min.z + (target->max.z - target->min.z) *
                                              (float)(iz + 1) / (float)nz;
                    if (!subrect_blocked(grid, camera_pos, target->max.y,
                                         rx0, rz0, rx1, rz1)) {
                        return 1; /* um pedaco nao provado: desenha */
                    }
                }
            }
        }
    }
    return 0; /* todos os sub-retangulos provados bloqueados */
}

int mge_visgrid_should_draw(const mge_visgrid *grid, mge_vec3 camera_pos,
                            const mge_aabb *target,
                            const mge_plane planes[6],
                            mge_visgrid_stats *stats)
{
    if (target == NULL) {
        return 0;
    }
    if (stats != NULL) {
        stats->tested++;
    }
    /* Frustum primeiro: barato e corta a maioria fora da tela. */
    if (planes != NULL && !mge_aabb_visible(target, planes, 6)) {
        if (stats != NULL) {
            stats->frustum_culled++;
        }
        return 0;
    }
    if (grid != NULL && !mge_visgrid_visible(grid, camera_pos, target)) {
        if (stats != NULL) {
            stats->occlusion_culled++;
        }
        return 0;
    }
    if (stats != NULL) {
        stats->drawn++;
    }
    return 1;
}
