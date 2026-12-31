#include "mgeps2/mesh.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

/* Layout prometido no header: se mudar, o empacotamento p/ VU1 e
 * os testes de layout precisam mudar junto. */
typedef char mge_vertex_size_check[(sizeof(mge_vertex) == 24) ? 1 : -1];

void mge_mesh_init(mge_mesh *mesh)
{
    mesh->vertex_count = 0;
    mesh->index_count = 0;
    memset(mesh->normals, 0, sizeof(mesh->normals));
    mesh->submesh_count = 0;
    mesh->material_count = 0;
    memset(&mesh->bounds, 0, sizeof(mesh->bounds));
}

int mge_mesh_add_vertex(mge_mesh *mesh, mge_vertex vertex)
{
    if (mesh->vertex_count >= MGE_MESH_MAX_VERTICES) {
        return -1;
    }
    mesh->vertices[mesh->vertex_count] = vertex;
    /* Normal nasce indefinida com alfa opaco: malha montada na
     * mao pelo caminho antigo valida limpa, sem lixo de reuso. */
    mesh->normals[mesh->vertex_count] =
        mge_normal_pack(mge_vec3_make(0.0f, 0.0f, 0.0f), 0x80);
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

/* --- Normais, materiais, submeshes, bounds, validacao --------------- */

static int mesh_counts_sane(const mge_mesh *mesh)
{
    return mesh != NULL &&
           mesh->vertex_count >= 0 &&
           mesh->vertex_count <= MGE_MESH_MAX_VERTICES &&
           mesh->index_count >= 0 &&
           mesh->index_count <= MGE_MESH_MAX_INDICES &&
           mesh->index_count % 3 == 0 &&
           mesh->submesh_count >= 0 &&
           mesh->submesh_count <= MGE_MESH_MAX_SUBMESHES &&
           mesh->material_count >= 0 &&
           mesh->material_count <= MGE_MESH_MAX_MATERIALS;
}

static signed char quantize_normal(float v)
{
    float q = v * 127.0f;
    if (q > 127.0f) q = 127.0f;
    if (q < -127.0f) q = -127.0f;
    return (signed char)(q >= 0.0f ? q + 0.5f : q - 0.5f);
}

mge_packed_normal mge_normal_pack(mge_vec3 normal, unsigned char alpha)
{
    mge_packed_normal packed;
    float len_sq = mge_vec3_length_sq(normal);
    packed.a = alpha;
    if (!isfinite(len_sq) || len_sq <= 0.0f) {
        packed.nx = 0;
        packed.ny = 0;
        packed.nz = 0;
        return packed;
    }
    normal = mge_vec3_scale(normal, 1.0f / sqrtf(len_sq));
    packed.nx = quantize_normal(normal.x);
    packed.ny = quantize_normal(normal.y);
    packed.nz = quantize_normal(normal.z);
    return packed;
}

mge_vec3 mge_normal_unpack(mge_packed_normal packed)
{
    return mge_vec3_make(packed.nx / 127.0f, packed.ny / 127.0f,
                         packed.nz / 127.0f);
}

int mge_mesh_set_vertex_normal(mge_mesh *mesh, int vertex_index,
                               mge_vec3 normal)
{
    if (!mesh || vertex_index < 0 ||
        vertex_index >= mesh->vertex_count ||
        vertex_index >= MGE_MESH_MAX_VERTICES) {
        return 0;
    }
    mesh->normals[vertex_index] =
        mge_normal_pack(normal, mesh->normals[vertex_index].a);
    return 1;
}

mge_vec3 mge_mesh_vertex_normal(const mge_mesh *mesh, int vertex_index)
{
    if (!mesh || vertex_index < 0 ||
        vertex_index >= mesh->vertex_count ||
        vertex_index >= MGE_MESH_MAX_VERTICES) {
        return mge_vec3_make(0.0f, 0.0f, 0.0f);
    }
    return mge_normal_unpack(mesh->normals[vertex_index]);
}

int mge_vertex_stride(void)
{
    return (int)sizeof(mge_vertex);
}

int mge_vertex_attribute_offset(int attribute)
{
    switch (attribute) {
    case MGE_ATTRIB_POSITION: return (int)offsetof(mge_vertex, position);
    case MGE_ATTRIB_UV: return (int)offsetof(mge_vertex, u);
    case MGE_ATTRIB_COLOR: return (int)offsetof(mge_vertex, r);
    default: return -1; /* NORMAL/ALPHA: stream de normais */
    }
}

int mge_normal_stride(void)
{
    return (int)sizeof(mge_packed_normal);
}

int mge_normal_attribute_offset(int attribute)
{
    switch (attribute) {
    case MGE_ATTRIB_NORMAL: return (int)offsetof(mge_packed_normal, nx);
    case MGE_ATTRIB_ALPHA: return (int)offsetof(mge_packed_normal, a);
    default: return -1;
    }
}

void mge_material_default(mge_material *material)
{
    if (!material) {
        return;
    }
    memset(material, 0, sizeof(*material));
    material->albedo_r = 255;
    material->albedo_g = 255;
    material->albedo_b = 255;
    material->alpha = 0x80;
    material->texture_id = MGE_MATERIAL_NO_TEXTURE;
    material->specular = 0.0f;
    material->shininess = 16.0f;
    material->flags = MGE_MATERIAL_FOG;
}

int mge_material_is_valid(const mge_material *material)
{
    const unsigned known = MGE_MATERIAL_ENV_MAP | MGE_MATERIAL_FOG |
                           MGE_MATERIAL_TRANSPARENT |
                           MGE_MATERIAL_DOUBLE_SIDED | MGE_MATERIAL_UNLIT;
    if (!material) {
        return 0;
    }
    return material->texture_id >= MGE_MATERIAL_NO_TEXTURE &&
           isfinite(material->specular) &&
           material->specular >= 0.0f && material->specular <= 1.0f &&
           isfinite(material->shininess) && material->shininess > 0.0f &&
           (material->flags & ~known) == 0;
}

int mge_mesh_add_material(mge_mesh *mesh, const mge_material *material)
{
    if (!mesh_counts_sane(mesh) || !mge_material_is_valid(material) ||
        mesh->material_count >= MGE_MESH_MAX_MATERIALS) {
        return -1;
    }
    mesh->materials[mesh->material_count] = *material;
    return mesh->material_count++;
}

int mge_mesh_bounds_range(const mge_mesh *mesh, int index_start,
                          int index_count, mge_bounds *out)
{
    mge_bounds result;
    int i, first = 1;
    if (!mesh_counts_sane(mesh) || !out || index_start < 0 ||
        index_count < 0 || index_count % 3 != 0 ||
        index_start > mesh->index_count ||
        index_count > mesh->index_count - index_start) {
        return 0;
    }
    memset(&result, 0, sizeof(result));
    for (i = 0; i < index_count; i++) {
        int vi = mesh->indices[index_start + i];
        mge_vec3 p;
        if (vi >= mesh->vertex_count) {
            return 0;
        }
        p = mesh->vertices[vi].position;
        if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z)) {
            return 0;
        }
        if (first) {
            result.aabb.min = p;
            result.aabb.max = p;
            first = 0;
        } else {
            if (p.x < result.aabb.min.x) result.aabb.min.x = p.x;
            if (p.y < result.aabb.min.y) result.aabb.min.y = p.y;
            if (p.z < result.aabb.min.z) result.aabb.min.z = p.z;
            if (p.x > result.aabb.max.x) result.aabb.max.x = p.x;
            if (p.y > result.aabb.max.y) result.aabb.max.y = p.y;
            if (p.z > result.aabb.max.z) result.aabb.max.z = p.z;
        }
    }
    if (!first) {
        float radius_sq = 0.0f;
        result.sphere_center = mge_vec3_scale(
            mge_vec3_add(result.aabb.min, result.aabb.max), 0.5f);
        for (i = 0; i < index_count; i++) {
            float d = mge_vec3_distance_sq(
                mesh->vertices[mesh->indices[index_start + i]].position,
                result.sphere_center);
            if (d > radius_sq) radius_sq = d;
        }
        result.sphere_radius = sqrtf(radius_sq);
    }
    *out = result;
    return 1;
}

int mge_mesh_add_submesh(mge_mesh *mesh, int index_start,
                         int index_count, int material_id)
{
    mge_submesh sub;
    if (!mesh_counts_sane(mesh) ||
        mesh->submesh_count >= MGE_MESH_MAX_SUBMESHES ||
        material_id < -1 || material_id >= mesh->material_count) {
        return -1;
    }
    if (!mge_mesh_bounds_range(mesh, index_start, index_count,
                               &sub.bounds)) {
        return -1;
    }
    sub.index_start = index_start;
    sub.index_count = index_count;
    sub.material_id = material_id;
    mesh->submeshes[mesh->submesh_count] = sub;
    return mesh->submesh_count++;
}

int mge_mesh_compute_bounds(mge_mesh *mesh)
{
    /* Calcula tudo em temporarios primeiro: se algo estiver
     * invalido, os bounds antigos nao sao tocados. */
    mge_bounds all;
    mge_bounds subs[MGE_MESH_MAX_SUBMESHES];
    int i;
    if (!mesh_counts_sane(mesh)) {
        return 0;
    }
    if (mesh->vertex_count == 0) {
        memset(&all, 0, sizeof(all));
    } else {
        /* Bounds da malha = todos os vertices, referenciados ou
         * nao (mesma semantica de mge_mesh_bounds). */
        mge_aabb box = mge_mesh_bounds(mesh);
        float radius_sq = 0.0f;
        for (i = 0; i < mesh->vertex_count; i++) {
            mge_vec3 p = mesh->vertices[i].position;
            if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z)) {
                return 0;
            }
        }
        all.aabb = box;
        all.sphere_center =
            mge_vec3_scale(mge_vec3_add(box.min, box.max), 0.5f);
        for (i = 0; i < mesh->vertex_count; i++) {
            float d = mge_vec3_distance_sq(mesh->vertices[i].position,
                                           all.sphere_center);
            if (d > radius_sq) radius_sq = d;
        }
        all.sphere_radius = sqrtf(radius_sq);
    }
    for (i = 0; i < mesh->submesh_count; i++) {
        if (!mge_mesh_bounds_range(mesh, mesh->submeshes[i].index_start,
                                   mesh->submeshes[i].index_count,
                                   &subs[i])) {
            return 0;
        }
    }
    mesh->bounds = all;
    for (i = 0; i < mesh->submesh_count; i++) {
        mesh->submeshes[i].bounds = subs[i];
    }
    return 1;
}

int mge_mesh_compute_smooth_normals(mge_mesh *mesh)
{
    /* Bloco de vertices por vez: scratch pequeno na pilha (sem
     * alocacao, sem 48 KiB de BSS), varrendo todos os triangulos
     * por bloco. Teto: 32 blocos x 4096 triangulos = 131k crosses,
     * custo de carga. */
    enum { BLOCK = 128 };
    int written = 0;
    int base, i;
    if (!mesh_counts_sane(mesh)) {
        return -1;
    }
    /* Valida tudo antes de escrever qualquer normal. */
    for (i = 0; i < mesh->vertex_count; i++) {
        mge_vec3 p = mesh->vertices[i].position;
        if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z)) {
            return -1;
        }
    }
    for (i = 0; i < mesh->index_count; i++) {
        if (mesh->indices[i] >= mesh->vertex_count) {
            return -1;
        }
    }
    for (base = 0; base < mesh->vertex_count; base += BLOCK) {
        float acc[BLOCK][3];
        int block_end = base + BLOCK;
        if (block_end > mesh->vertex_count) {
            block_end = mesh->vertex_count;
        }
        memset(acc, 0, sizeof(acc));
        for (i = 0; i < mesh->index_count; i += 3) {
            int idx[3];
            mge_vec3 a, b, c, n;
            int k;
            idx[0] = mesh->indices[i];
            idx[1] = mesh->indices[i + 1];
            idx[2] = mesh->indices[i + 2];
            if ((idx[0] < base || idx[0] >= block_end) &&
                (idx[1] < base || idx[1] >= block_end) &&
                (idx[2] < base || idx[2] >= block_end)) {
                continue;
            }
            a = mesh->vertices[idx[0]].position;
            b = mesh->vertices[idx[1]].position;
            c = mesh->vertices[idx[2]].position;
            /* Sem normalizar: magnitude = 2*area, pondera sozinho. */
            n = mge_vec3_cross(mge_vec3_sub(b, a), mge_vec3_sub(c, a));
            for (k = 0; k < 3; k++) {
                if (idx[k] >= base && idx[k] < block_end) {
                    acc[idx[k] - base][0] += n.x;
                    acc[idx[k] - base][1] += n.y;
                    acc[idx[k] - base][2] += n.z;
                }
            }
        }
        for (i = base; i < block_end; i++) {
            mge_vec3 n = mge_vec3_make(acc[i - base][0], acc[i - base][1],
                                       acc[i - base][2]);
            mge_mesh_set_vertex_normal(mesh, i, n);
            if (mesh->normals[i].nx != 0 || mesh->normals[i].ny != 0 ||
                mesh->normals[i].nz != 0) {
                written++;
            }
        }
    }
    return written;
}

unsigned mge_mesh_validate(const mge_mesh *mesh)
{
    unsigned problems = 0;
    int i;
    if (!mesh) {
        return MGE_MESH_ERR_NULL;
    }
    if (!mesh_counts_sane(mesh)) {
        /* Contagem absurda: nao da para varrer os arrays com
         * seguranca, reporta so isso. */
        return MGE_MESH_ERR_COUNTS;
    }
    for (i = 0; i < mesh->vertex_count; i++) {
        const mge_vertex *v = &mesh->vertices[i];
        float len_sq;
        if (!isfinite(v->position.x) || !isfinite(v->position.y) ||
            !isfinite(v->position.z) || !isfinite(v->u) ||
            !isfinite(v->v)) {
            problems |= MGE_MESH_ERR_NONFINITE;
        }
        len_sq = mge_vec3_length_sq(
            mge_normal_unpack(mesh->normals[i]));
        if (len_sq > 0.0f && (len_sq < 0.72f || len_sq > 1.32f)) {
            problems |= MGE_MESH_ERR_NORMAL;
        }
    }
    for (i = 0; i < mesh->index_count; i++) {
        if (mesh->indices[i] >= mesh->vertex_count) {
            problems |= MGE_MESH_ERR_INDEX;
            break;
        }
    }
    if (!(problems & MGE_MESH_ERR_INDEX)) {
        for (i = 0; i < mesh->index_count; i += 3) {
            mge_vec3 a = mesh->vertices[mesh->indices[i]].position;
            mge_vec3 b = mesh->vertices[mesh->indices[i + 1]].position;
            mge_vec3 c = mesh->vertices[mesh->indices[i + 2]].position;
            mge_vec3 n = mge_vec3_cross(mge_vec3_sub(b, a),
                                        mge_vec3_sub(c, a));
            if (mge_vec3_length_sq(n) == 0.0f) {
                problems |= MGE_MESH_WARN_DEGENERATE;
                break;
            }
        }
    }
    for (i = 0; i < mesh->material_count; i++) {
        if (!mge_material_is_valid(&mesh->materials[i])) {
            problems |= MGE_MESH_ERR_MATERIAL;
            break;
        }
    }
    for (i = 0; i < mesh->submesh_count; i++) {
        const mge_submesh *s = &mesh->submeshes[i];
        if (s->index_start < 0 || s->index_count < 0 ||
            s->index_count % 3 != 0 ||
            s->index_start > mesh->index_count ||
            s->index_count > mesh->index_count - s->index_start ||
            s->material_id < -1 ||
            s->material_id >= mesh->material_count) {
            problems |= MGE_MESH_ERR_SUBMESH;
            break;
        }
    }
    return problems;
}

/* --- Cache de vertices (FIFO) ---------------------------------------- */

#define MGE_CACHE_MAX 64

static int cache_contains(const unsigned short *cache, int count, int v)
{
    int i;
    for (i = 0; i < count; i++) {
        if (cache[i] == (unsigned short)v) {
            return 1;
        }
    }
    return 0;
}

/* Insere no FIFO circular; retorna 1 se foi miss. */
static int cache_touch(unsigned short *cache, int *count, int *next,
                       int cache_size, int v)
{
    if (cache_contains(cache, *count, v)) {
        return 0;
    }
    if (*count < cache_size) {
        cache[(*count)++] = (unsigned short)v;
    } else {
        cache[*next] = (unsigned short)v;
        *next = (*next + 1) % cache_size;
    }
    return 1;
}

static int cache_size_sane(int cache_size)
{
    return cache_size >= 4 && cache_size <= MGE_CACHE_MAX;
}

float mge_mesh_vertex_cache_acmr(const mge_mesh *mesh, int cache_size)
{
    unsigned short cache[MGE_CACHE_MAX];
    int count = 0, next = 0, misses = 0, i;
    if (!mesh_counts_sane(mesh) || !cache_size_sane(cache_size) ||
        mesh->index_count == 0) {
        return -1.0f;
    }
    for (i = 0; i < mesh->index_count; i++) {
        if (mesh->indices[i] >= mesh->vertex_count) {
            return -1.0f;
        }
        misses += cache_touch(cache, &count, &next, cache_size,
                              mesh->indices[i]);
    }
    return (float)misses / (float)(mesh->index_count / 3);
}

/* Reordena [start, start+count) in-place por selecao gulosa: a
 * cada posicao, traz para ela o triangulo restante com mais
 * vertices no cache (empate: o primeiro). */
static void optimize_range(mge_mesh *mesh, int start, int count,
                           int cache_size)
{
    unsigned short cache[MGE_CACHE_MAX];
    int cached = 0, next = 0, pos, i, k;
    for (pos = start; pos < start + count; pos += 3) {
        int best = pos, best_score = -1;
        for (i = pos; i < start + count; i += 3) {
            int score = 0;
            for (k = 0; k < 3; k++) {
                if (cache_contains(cache, cached, mesh->indices[i + k])) {
                    score++;
                }
            }
            if (score > best_score) {
                best_score = score;
                best = i;
                if (score == 3) {
                    break; /* nao da para melhorar */
                }
            }
        }
        if (best != pos) {
            for (k = 0; k < 3; k++) {
                unsigned short tmp = mesh->indices[pos + k];
                mesh->indices[pos + k] = mesh->indices[best + k];
                mesh->indices[best + k] = tmp;
            }
        }
        for (k = 0; k < 3; k++) {
            cache_touch(cache, &cached, &next, cache_size,
                        mesh->indices[pos + k]);
        }
    }
}

float mge_mesh_optimize_vertex_cache(mge_mesh *mesh, int cache_size)
{
    int i;
    if (!mesh_counts_sane(mesh) || !cache_size_sane(cache_size) ||
        mesh->index_count == 0 ||
        (mge_mesh_validate(mesh) & MGE_MESH_ERROR_MASK) != 0) {
        return -1.0f;
    }
    if (mesh->submesh_count == 0) {
        optimize_range(mesh, 0, mesh->index_count, cache_size);
    } else {
        for (i = 0; i < mesh->submesh_count; i++) {
            optimize_range(mesh, mesh->submeshes[i].index_start,
                           mesh->submeshes[i].index_count, cache_size);
        }
    }
    return mge_mesh_vertex_cache_acmr(mesh, cache_size);
}

/* Fecha uma malha gerada por codigo: 1 material padrao + 1 submesh
 * cobrindo tudo + bounds. Se algo falhar (nao deve: malha recem
 * criada e valida), a geometria continua utilizavel do jeito
 * antigo, sem submesh. */
static void finish_generated(mge_mesh *mesh)
{
    mge_material material;
    int slot;
    mge_material_default(&material);
    slot = mge_mesh_add_material(mesh, &material);
    if (slot >= 0) {
        mge_mesh_add_submesh(mesh, 0, mesh->index_count, slot);
    }
    mge_mesh_compute_bounds(mesh);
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
    /* Normal de cada face, na ordem de `faces`: +Z -Z +X -X +Y -Y. */
    static const float face_normal[6][3] = {
        { 0, 0, 1 }, { 0, 0, -1 }, { 1, 0, 0 },
        { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }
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
            {
                int vi = mge_mesh_add_vertex(mesh, v);
                if (vi < 0) {
                    return 0;
                }
                mge_mesh_set_vertex_normal(
                    mesh, vi,
                    mge_vec3_make(face_normal[f][0], face_normal[f][1],
                                  face_normal[f][2]));
            }
        }
        if (!mge_mesh_add_triangle(mesh, base, base + 1, base + 2) ||
            !mge_mesh_add_triangle(mesh, base, base + 2, base + 3)) {
            return 0;
        }
    }
    finish_generated(mesh);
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
    float x, y, depth;
    if (!view_projection || !out_x || !out_y || !out_depth ||
        !isfinite(screen_w) || !isfinite(screen_h) ||
        screen_w <= 0.0f || screen_h <= 0.0f) {
        return 0;
    }
    if (!mge_mat4_transform_point(view_projection, world, &ndc)) {
        return 0;
    }
    if (ndc.z < -1.0f || ndc.z > 1.0f) {
        return 0;
    }
    x = (ndc.x * 0.5f + 0.5f) * screen_w;
    y = (0.5f - ndc.y * 0.5f) * screen_h;
    depth = ndc.z * 0.5f + 0.5f;
    if (!isfinite(x) || !isfinite(y) || !isfinite(depth)) {
        return 0;
    }
    *out_x = x;
    *out_y = y;
    *out_depth = depth;
    return 1;
}

/* Vertice no espaco homogeneo (antes da divisao por w) com os
 * atributos que o clipping interpola linearmente ao longo da aresta:
 * como a transformacao de mundo para clip e afim, interpolar pelo
 * mesmo t do corte e exato sobre a aresta original. */
typedef struct {
    float cx, cy, cz, cw;
    mge_vec3 world;
    float u, v;
    float r, g, b;
} clip_vertex;

static clip_vertex clip_lerp(const clip_vertex *a, const clip_vertex *b,
                             float t)
{
    clip_vertex out;
    out.cx = a->cx + (b->cx - a->cx) * t;
    out.cy = a->cy + (b->cy - a->cy) * t;
    out.cz = a->cz + (b->cz - a->cz) * t;
    out.cw = a->cw + (b->cw - a->cw) * t;
    out.world = mge_vec3_make(
        a->world.x + (b->world.x - a->world.x) * t,
        a->world.y + (b->world.y - a->world.y) * t,
        a->world.z + (b->world.z - a->world.z) * t);
    out.u = a->u + (b->u - a->u) * t;
    out.v = a->v + (b->v - a->v) * t;
    out.r = a->r + (b->r - a->r) * t;
    out.g = a->g + (b->g - a->g) * t;
    out.b = a->b + (b->b - a->b) * t;
    return out;
}

/* Distancia com sinal ao plano: >= 0 e o lado visivel.
 * Plano 0 (near): cz >= -cw. Plano 1 (far): cz <= cw. Vale tambem
 * atras da camera (cw < 0), onde os dois planos excluem o ponto. */
static float clip_plane_distance(const clip_vertex *v, int plane)
{
    return plane == 0 ? v->cz + v->cw : v->cw - v->cz;
}

static unsigned char clip_channel(float v)
{
    if (!(v > 0.0f)) return 0;
    if (v >= 255.0f) return 255;
    return (unsigned char)(v + 0.5f);
}

int mge_clip_project_triangle(const mge_mat4 *view_projection,
                              const mge_vertex tri[3],
                              float screen_w, float screen_h,
                              mge_clipped_vertex out[MGE_CLIP_MAX_VERTICES])
{
    /* Folga de 1 no buffer interno: cada plano soma no maximo 1
     * vertice ao poligono (3 -> 4 -> 5). */
    clip_vertex poly[MGE_CLIP_MAX_VERTICES + 1];
    clip_vertex next[MGE_CLIP_MAX_VERTICES + 1];
    int count = 3;
    int i, plane;

    if (!view_projection || !tri || !out ||
        !isfinite(screen_w) || !isfinite(screen_h) ||
        screen_w <= 0.0f || screen_h <= 0.0f) {
        return 0;
    }
    for (i = 0; i < 3; i++) {
        const mge_vertex *v = &tri[i];
        const float *m = view_projection->m;
        poly[i].cx = m[0] * v->position.x + m[4] * v->position.y +
                     m[8] * v->position.z + m[12];
        poly[i].cy = m[1] * v->position.x + m[5] * v->position.y +
                     m[9] * v->position.z + m[13];
        poly[i].cz = m[2] * v->position.x + m[6] * v->position.y +
                     m[10] * v->position.z + m[14];
        poly[i].cw = m[3] * v->position.x + m[7] * v->position.y +
                     m[11] * v->position.z + m[15];
        poly[i].world = v->position;
        poly[i].u = v->u;
        poly[i].v = v->v;
        poly[i].r = (float)v->r;
        poly[i].g = (float)v->g;
        poly[i].b = (float)v->b;
        if (!isfinite(poly[i].cx) || !isfinite(poly[i].cy) ||
            !isfinite(poly[i].cz) || !isfinite(poly[i].cw) ||
            !isfinite(poly[i].u) || !isfinite(poly[i].v)) {
            return 0;
        }
    }

    /* Sutherland-Hodgman contra near e depois far. */
    for (plane = 0; plane < 2 && count > 0; plane++) {
        int next_count = 0;
        for (i = 0; i < count; i++) {
            const clip_vertex *cur = &poly[i];
            const clip_vertex *prev = &poly[(i + count - 1) % count];
            float d_cur = clip_plane_distance(cur, plane);
            float d_prev = clip_plane_distance(prev, plane);
            int cur_in = d_cur >= 0.0f;
            int prev_in = d_prev >= 0.0f;
            if (cur_in != prev_in) {
                /* Cruzamento: t onde a distancia zera ao longo da
                 * aresta prev -> cur (denominador != 0 aqui). */
                float t = d_prev / (d_prev - d_cur);
                next[next_count++] = clip_lerp(prev, cur, t);
            }
            if (cur_in) {
                next[next_count++] = *cur;
            }
        }
        count = next_count;
        for (i = 0; i < count; i++) {
            poly[i] = next[i];
        }
    }
    if (count < 3 || count > MGE_CLIP_MAX_VERTICES) {
        return 0;
    }

    for (i = 0; i < count; i++) {
        float depth;
        if (!(poly[i].cw > 0.0f)) {
            return 0; /* degenerado: sobre o olho, sem projecao */
        }
        /* Mesma conta de mge_project_vertex (divisao, nao 1/w):
         * triangulo totalmente dentro sai identico ao caminho antigo. */
        out[i].x = (poly[i].cx / poly[i].cw * 0.5f + 0.5f) * screen_w;
        out[i].y = (0.5f - poly[i].cy / poly[i].cw * 0.5f) * screen_h;
        depth = poly[i].cz / poly[i].cw * 0.5f + 0.5f;
        if (!isfinite(out[i].x) || !isfinite(out[i].y) ||
            !isfinite(depth)) {
            return 0;
        }
        if (depth < 0.0f) depth = 0.0f;
        if (depth > 1.0f) depth = 1.0f;
        out[i].depth = depth;
        out[i].world = poly[i].world;
        out[i].u = poly[i].u;
        out[i].v = poly[i].v;
        out[i].r = clip_channel(poly[i].r);
        out[i].g = clip_channel(poly[i].g);
        out[i].b = clip_channel(poly[i].b);
    }
    return count;
}

int mge_mesh_make_box(mge_mesh *mesh, float sx, float sy, float sz,
                      unsigned char r, unsigned char g, unsigned char b)
{
    /* Mesma topologia do cubo, escala por eixo e luz por face. */
    static const float faces[6][4][3] = {
        { { -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 }, { -1, 1, 1 } },
        { { 1, -1, -1 }, { -1, -1, -1 }, { -1, 1, -1 }, { 1, 1, -1 } },
        { { 1, -1, 1 }, { 1, -1, -1 }, { 1, 1, -1 }, { 1, 1, 1 } },
        { { -1, -1, -1 }, { -1, -1, 1 }, { -1, 1, 1 }, { -1, 1, -1 } },
        { { -1, 1, 1 }, { 1, 1, 1 }, { 1, 1, -1 }, { -1, 1, -1 } },
        { { -1, -1, -1 }, { 1, -1, -1 }, { 1, -1, 1 }, { -1, -1, 1 } }
    };
    static const float light[6] = { 0.85f, 0.65f, 0.75f, 0.55f, 1.0f, 0.4f };
    /* Normal de cada face, na ordem de `faces`: +Z -Z +X -X +Y -Y. */
    static const float face_normal[6][3] = {
        { 0, 0, 1 }, { 0, 0, -1 }, { 1, 0, 0 },
        { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }
    };
    int f, i;
    if (sx <= 0.0f || sy <= 0.0f || sz <= 0.0f) {
        return 0;
    }
    mge_mesh_init(mesh);
    for (f = 0; f < 6; f++) {
        int base = mesh->vertex_count;
        for (i = 0; i < 4; i++) {
            mge_vertex v;
            v.position = mge_vec3_make(faces[f][i][0] * sx * 0.5f,
                                       faces[f][i][1] * sy * 0.5f,
                                       faces[f][i][2] * sz * 0.5f);
            v.u = (i == 1 || i == 2) ? 1.0f : 0.0f;
            v.v = (i >= 2) ? 1.0f : 0.0f;
            v.r = (unsigned char)(r * light[f]);
            v.g = (unsigned char)(g * light[f]);
            v.b = (unsigned char)(b * light[f]);
            {
                int vi = mge_mesh_add_vertex(mesh, v);
                if (vi < 0) {
                    return 0;
                }
                mge_mesh_set_vertex_normal(
                    mesh, vi,
                    mge_vec3_make(face_normal[f][0], face_normal[f][1],
                                  face_normal[f][2]));
            }
        }
        if (!mge_mesh_add_triangle(mesh, base, base + 1, base + 2) ||
            !mge_mesh_add_triangle(mesh, base, base + 2, base + 3)) {
            return 0;
        }
    }
    finish_generated(mesh);
    return 1;
}

int mge_mesh_make_cylinder(mge_mesh *mesh, float radius, float height,
                           int sides,
                           unsigned char r, unsigned char g,
                           unsigned char b)
{
    int i, top_center, bottom_center;
    if (radius <= 0.0f || height <= 0.0f || sides < 3 || sides > 32) {
        return 0;
    }
    mge_mesh_init(mesh);
    /* Lateral: 2 vertices por lado (baixo/cima), UV enrolando. */
    for (i = 0; i <= sides; i++) {
        float a = 6.2831853f * (float)i / (float)sides;
        float x = cosf(a) * radius, z = sinf(a) * radius;
        float shade = 0.65f + 0.35f * cosf(a);
        mge_vertex v;
        v.u = (float)i / (float)sides;
        v.r = (unsigned char)(r * shade);
        v.g = (unsigned char)(g * shade);
        v.b = (unsigned char)(b * shade);
        v.position = mge_vec3_make(x, -height * 0.5f, z);
        v.v = 0.0f;
        if (mge_mesh_add_vertex(mesh, v) < 0) return 0;
        v.position = mge_vec3_make(x, height * 0.5f, z);
        v.v = 1.0f;
        if (mge_mesh_add_vertex(mesh, v) < 0) return 0;
        /* Normal radial da lateral nos dois vertices do anel. O
         * anel e compartilhado com as tampas, entao a borda da
         * tampa herda a normal radial (compromisso da topologia
         * atual, sem duplicar vertice); so os centros das tampas
         * tem normal +-Y exata. */
        mge_mesh_set_vertex_normal(mesh, mesh->vertex_count - 2,
                                   mge_vec3_make(cosf(a), 0.0f, sinf(a)));
        mge_mesh_set_vertex_normal(mesh, mesh->vertex_count - 1,
                                   mge_vec3_make(cosf(a), 0.0f, sinf(a)));
    }
    for (i = 0; i < sides; i++) {
        int b0 = i * 2, t0 = i * 2 + 1, b1 = i * 2 + 2, t1 = i * 2 + 3;
        if (!mge_mesh_add_triangle(mesh, b0, b1, t1) ||
            !mge_mesh_add_triangle(mesh, b0, t1, t0)) {
            return 0;
        }
    }
    /* Tampas em leque a partir do centro. */
    {
        mge_vertex v;
        v.u = 0.5f; v.v = 0.5f;
        v.r = r; v.g = g; v.b = b;
        v.position = mge_vec3_make(0.0f, height * 0.5f, 0.0f);
        top_center = mge_mesh_add_vertex(mesh, v);
        v.position = mge_vec3_make(0.0f, -height * 0.5f, 0.0f);
        v.r = (unsigned char)(r * 0.4f);
        v.g = (unsigned char)(g * 0.4f);
        v.b = (unsigned char)(b * 0.4f);
        bottom_center = mge_mesh_add_vertex(mesh, v);
        if (top_center < 0 || bottom_center < 0) return 0;
        mge_mesh_set_vertex_normal(mesh, top_center,
                                   mge_vec3_make(0.0f, 1.0f, 0.0f));
        mge_mesh_set_vertex_normal(mesh, bottom_center,
                                   mge_vec3_make(0.0f, -1.0f, 0.0f));
    }
    for (i = 0; i < sides; i++) {
        int b0 = i * 2, t0 = i * 2 + 1, b1 = i * 2 + 2, t1 = i * 2 + 3;
        if (!mge_mesh_add_triangle(mesh, top_center, t0, t1) ||
            !mge_mesh_add_triangle(mesh, bottom_center, b1, b0)) {
            return 0;
        }
    }
    finish_generated(mesh);
    return 1;
}

int mge_mesh_transform_fog(const mge_mesh *mesh, const mge_mat4 *model,
                           mge_vec3 camera_pos,
                           float fog_start, float fog_end,
                           unsigned char fr, unsigned char fg,
                           unsigned char fb,
                           mge_world_vertex *out, int capacity)
{
    int i;
    if (!mesh || !model || !out || mesh->vertex_count < 0 ||
        mesh->vertex_count > MGE_MESH_MAX_VERTICES ||
        capacity < mesh->vertex_count ||
        !isfinite(camera_pos.x) || !isfinite(camera_pos.y) ||
        !isfinite(camera_pos.z) || !isfinite(fog_start) ||
        !isfinite(fog_end)) {
        return -1;
    }
    for (i = 0; i < 16; i++) {
        if (!isfinite(model->m[i])) {
            return -1;
        }
    }
    /* Primeira passada so valida: transformacao invalida (w ~ 0,
     * posicao/uv nao finitos) retorna -1 sem escrever nada em `out`,
     * em vez de devolver a coordenada local como se fosse a de
     * mundo silenciosamente. */
    for (i = 0; i < mesh->vertex_count; i++) {
        const mge_vertex *v = &mesh->vertices[i];
        mge_vec3 scratch;
        if (!isfinite(v->u) || !isfinite(v->v) ||
            !mge_mat4_transform_point(model, v->position, &scratch)) {
            return -1;
        }
    }
    for (i = 0; i < mesh->vertex_count; i++) {
        const mge_vertex *v = &mesh->vertices[i];
        mge_world_vertex *w = &out[i];
        float dist;
        /* Ja validado acima: nao pode falhar nesta passada. */
        mge_mat4_transform_point(model, v->position, &w->position);
        w->u = v->u;
        w->v = v->v;
        w->r = v->r;
        w->g = v->g;
        w->b = v->b;
        dist = sqrtf(mge_vec3_distance_sq(w->position, camera_pos));
        w->fog = mge_fog_factor(dist, fog_start, fog_end);
        mge_fog_apply(&w->r, &w->g, &w->b, w->fog, fr, fg, fb);
    }
    return mesh->vertex_count;
}
