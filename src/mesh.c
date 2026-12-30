#include "mgeps2/mesh.h"

#include <string.h>

void mge_mesh_init(mge_mesh *mesh)
{
    mesh->vertex_count = 0;
    mesh->index_count = 0;
}

int mge_mesh_add_vertex(mge_mesh *mesh, mge_vertex vertex)
{
    if (mesh->vertex_count >= MGE_MESH_MAX_VERTICES) {
        return -1;
    }
    mesh->vertices[mesh->vertex_count] = vertex;
    return mesh->vertex_count++;
}

int mge_mesh_add_triangle(mge_mesh *mesh, int a, int b, int c)
{
    if (mesh->index_count + 3 > MGE_MESH_MAX_INDICES) {
        return 0;
    }
    if (a < 0 || b < 0 || c < 0 || a >= mesh->vertex_count ||
        b >= mesh->vertex_count || c >= mesh->vertex_count) {
        return 0;
    }
    mesh->indices[mesh->index_count++] = (unsigned short)a;
    mesh->indices[mesh->index_count++] = (unsigned short)b;
    mesh->indices[mesh->index_count++] = (unsigned short)c;
    return 1;
}

int mge_mesh_make_cube(mge_mesh *mesh, float size)
{
    static const float faces[6][4][3] = {
        { { -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 }, { -1, 1, 1 } },
        { { 1, -1, -1 }, { -1, -1, -1 }, { -1, 1, -1 }, { 1, 1, -1 } },
        { { 1, -1, 1 }, { 1, -1, -1 }, { 1, 1, -1 }, { 1, 1, 1 } },
        { { -1, -1, -1 }, { -1, -1, 1 }, { -1, 1, 1 }, { -1, 1, -1 } },
        { { -1, 1, 1 }, { 1, 1, 1 }, { 1, 1, -1 }, { -1, 1, -1 } },
        { { -1, -1, -1 }, { 1, -1, -1 }, { 1, -1, 1 }, { -1, -1, 1 } }
    };
    static const unsigned char tint[6][3] = {
        { 255, 90, 90 }, { 90, 255, 90 }, { 90, 90, 255 },
        { 255, 220, 90 }, { 90, 255, 255 }, { 255, 90, 255 }
    };
    float h = size * 0.5f;
    int f, i;

    mge_mesh_init(mesh);
    for (f = 0; f < 6; f++) {
        int base = mesh->vertex_count;
        for (i = 0; i < 4; i++) {
            mge_vertex v;
            v.position = mge_vec3_make(faces[f][i][0] * h, faces[f][i][1] * h,
                                       faces[f][i][2] * h);
            v.u = (i == 1 || i == 2) ? 1.0f : 0.0f;
            v.v = (i >= 2) ? 1.0f : 0.0f;
            v.r = tint[f][0];
            v.g = tint[f][1];
            v.b = tint[f][2];
            if (mge_mesh_add_vertex(mesh, v) < 0) {
                return 0;
            }
        }
        if (!mge_mesh_add_triangle(mesh, base, base + 1, base + 2) ||
            !mge_mesh_add_triangle(mesh, base, base + 2, base + 3)) {
            return 0;
        }
    }
    return 1;
}

mge_aabb mge_mesh_bounds(const mge_mesh *mesh)
{
    mge_aabb box;
    int i;
    box.min = mge_vec3_make(0.0f, 0.0f, 0.0f);
    box.max = box.min;
    if (mesh->vertex_count == 0) {
        return box;
    }
    box.min = mesh->vertices[0].position;
    box.max = box.min;
    for (i = 1; i < mesh->vertex_count; i++) {
        mge_vec3 p = mesh->vertices[i].position;
        if (p.x < box.min.x) box.min.x = p.x;
        if (p.y < box.min.y) box.min.y = p.y;
        if (p.z < box.min.z) box.min.z = p.z;
        if (p.x > box.max.x) box.max.x = p.x;
        if (p.y > box.max.y) box.max.y = p.y;
        if (p.z > box.max.z) box.max.z = p.z;
    }
    return box;
}

float mge_fog_factor(float distance, float fog_start, float fog_end)
{
    float f;
    if (fog_end <= fog_start) {
        return distance >= fog_end ? 1.0f : 0.0f;
    }
    f = (distance - fog_start) / (fog_end - fog_start);
    if (f < 0.0f) f = 0.0f;
    if (f > 1.0f) f = 1.0f;
    return f;
}

static unsigned char blend_channel(unsigned char c, unsigned char fog, float f)
{
    float v = (float)c + ((float)fog - (float)c) * f;
    if (v < 0.0f) v = 0.0f;
    if (v > 255.0f) v = 255.0f;
    return (unsigned char)(v + 0.5f);
}

void mge_fog_apply(unsigned char *r, unsigned char *g, unsigned char *b,
                   float factor, unsigned char fr, unsigned char fg,
                   unsigned char fb)
{
    *r = blend_channel(*r, fr, factor);
    *g = blend_channel(*g, fg, factor);
    *b = blend_channel(*b, fb, factor);
}

void mge_texture_checker(unsigned char *rgba, int width, int height,
                         int cell, unsigned char r1, unsigned char g1,
                         unsigned char b1, unsigned char r2,
                         unsigned char g2, unsigned char b2)
{
    int x, y;
    if (cell <= 0) {
        cell = 1;
    }
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            int first = ((x / cell) + (y / cell)) % 2 == 0;
            unsigned char *px = rgba + (y * width + x) * 4;
            px[0] = first ? r1 : r2;
            px[1] = first ? g1 : g2;
            px[2] = first ? b1 : b2;
            px[3] = 0x80;
        }
    }
}

int mge_project_vertex(const mge_mat4 *view_projection, mge_vec3 world,
                       float screen_w, float screen_h,
                       float *out_x, float *out_y, float *out_depth)
{
    mge_vec3 ndc;
    if (!mge_mat4_transform_point(view_projection, world, &ndc)) {
        return 0;
    }
    if (ndc.z < -1.0f || ndc.z > 1.0f) {
        return 0;
    }
    *out_x = (ndc.x * 0.5f + 0.5f) * screen_w;
    *out_y = (0.5f - ndc.y * 0.5f) * screen_h;
    *out_depth = ndc.z * 0.5f + 0.5f;
    return 1;
}
