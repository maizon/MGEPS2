#include "mgeps2/chunk.h"

#include <math.h>

void mge_chunk_coords(const mge_world_grid *grid, float world_x, float world_z,
                     int *out_cx, int *out_cz)
{
    *out_cx = (int)floorf(world_x / grid->chunk_size);
    *out_cz = (int)floorf(world_z / grid->chunk_size);
}

mge_aabb mge_chunk_aabb(const mge_world_grid *grid, int cx, int cz, float height)
{
    mge_aabb box;
    box.min = mge_vec3_make(cx * grid->chunk_size, 0.0f, cz * grid->chunk_size);
    box.max = mge_vec3_make((cx + 1) * grid->chunk_size, height,
                           (cz + 1) * grid->chunk_size);
    return box;
}

static mge_vec3 chunk_center(const mge_world_grid *grid, int cx, int cz)
{
    return mge_vec3_make((cx + 0.5f) * grid->chunk_size, 0.0f,
                        (cz + 0.5f) * grid->chunk_size);
}

mge_lod mge_chunk_lod(const mge_world_grid *grid, int cx, int cz, mge_vec3 viewer)
{
    mge_vec3 center = chunk_center(grid, cx, cz);
    float dx = center.x - viewer.x;
    float dz = center.z - viewer.z;
    float dist_sq = dx * dx + dz * dz;

    if (dist_sq <= grid->detail_radius * grid->detail_radius) {
        return MGE_LOD_DETAIL;
    }
    if (dist_sq <= grid->simple_radius * grid->simple_radius) {
        return MGE_LOD_SIMPLE;
    }
    return MGE_LOD_HIDDEN;
}

float mge_chunk_priority(const mge_world_grid *grid, int cx, int cz,
                        mge_vec3 viewer, mge_vec3 velocity)
{
    mge_vec3 center = chunk_center(grid, cx, cz);
    mge_vec3 to_chunk = mge_vec3_sub(center, viewer);
    float dist = sqrtf(to_chunk.x * to_chunk.x + to_chunk.z * to_chunk.z);
    float speed = sqrtf(velocity.x * velocity.x + velocity.z * velocity.z);
    float ahead = 0.0f;

    if (dist > 0.001f && speed > 0.001f) {
        /* -1 atras, +1 a frente. */
        ahead = (to_chunk.x * velocity.x + to_chunk.z * velocity.z) / (dist * speed);
    }

    /* A frente vale ate 40% de desconto na urgencia; atras, penalidade. */
    return dist * (1.0f - 0.4f * ahead);
}
