/* Testes do sistema de malhas/materiais (normais por vertice,
 * submeshes, material slots, bounds, layouts, validacao, cache).
 * Compilar manual (nao registrado no Makefile):
 *   gcc -std=c99 -Wall -Wextra -Werror -O2 -Iinclude \
 *       tests/test_mesh2.c src/mesh.c src/math3d.c src/camera.c \
 *       -lm -o /tmp/test_mesh2 && /tmp/test_mesh2 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/mesh.h"

static int closef(float a, float b, float tol)
{
    return fabsf(a - b) <= tol;
}

static mge_vertex vtx(float x, float y, float z)
{
    mge_vertex v;
    memset(&v, 0, sizeof(v));
    v.position = mge_vec3_make(x, y, z);
    v.r = v.g = v.b = 255;
    return v;
}

static void test_layout_e_quantizacao(void)
{
    mge_packed_normal packed;
    mge_vec3 n;
    /* Vertice antigo intacto (24B); normal e stream paralelo 4B. */
    assert(mge_vertex_stride() == 24);
    assert(mge_vertex_attribute_offset(MGE_ATTRIB_POSITION) == 0);
    assert(mge_vertex_attribute_offset(MGE_ATTRIB_UV) == 12);
    assert(mge_vertex_attribute_offset(MGE_ATTRIB_COLOR) == 20);
    assert(mge_vertex_attribute_offset(MGE_ATTRIB_NORMAL) == -1);
    assert(mge_normal_stride() == 4);
    assert(mge_normal_attribute_offset(MGE_ATTRIB_NORMAL) == 0);
    assert(mge_normal_attribute_offset(MGE_ATTRIB_ALPHA) == 3);
    assert(mge_normal_attribute_offset(99) == -1);

    /* Diagonal: quantiza e volta ~unitaria, erro < 0,01. */
    packed = mge_normal_pack(mge_vec3_make(1.0f, 1.0f, 1.0f), 0x80);
    assert(packed.a == 0x80);
    n = mge_normal_unpack(packed);
    assert(closef(sqrtf(mge_vec3_length_sq(n)), 1.0f, 0.01f));
    assert(closef(n.x, 0.57735f, 0.01f));
    /* Nao-unitaria de entrada e normalizada; zero vira indefinida. */
    packed = mge_normal_pack(mge_vec3_make(0.0f, -5.0f, 0.0f), 0x80);
    n = mge_normal_unpack(packed);
    assert(n.x == 0.0f && n.y == -1.0f && n.z == 0.0f);
    packed = mge_normal_pack(mge_vec3_make(0.0f, 0.0f, 0.0f), 0x80);
    assert(packed.nx == 0 && packed.ny == 0 && packed.nz == 0);
    printf("layout vertice 24B + normal int8 4B quantizada ok\n");
}

static void test_cubo_normais_bounds_submesh(void)
{
    static mge_mesh mesh;
    static const float face_normal[6][3] = {
        { 0, 0, 1 }, { 0, 0, -1 }, { 1, 0, 0 },
        { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }
    };
    int f, i;
    assert(mge_mesh_make_cube(&mesh, 2.0f));
    assert(mesh.vertex_count == 24 && mesh.index_count == 36);
    assert(mesh.submesh_count == 1 && mesh.material_count == 1);
    assert(mesh.submeshes[0].index_start == 0);
    assert(mesh.submeshes[0].index_count == 36);
    assert(mesh.submeshes[0].material_id == 0);
    assert(mesh.materials[0].texture_id == MGE_MATERIAL_NO_TEXTURE);
    assert(mesh.materials[0].flags & MGE_MATERIAL_FOG);
    for (f = 0; f < 6; f++) {
        for (i = 0; i < 4; i++) {
            mge_vec3 n = mge_mesh_vertex_normal(&mesh, f * 4 + i);
            assert(n.x == face_normal[f][0] &&
                   n.y == face_normal[f][1] &&
                   n.z == face_normal[f][2]);
            assert(mesh.normals[f * 4 + i].a == 0x80);
        }
    }
    assert(closef(mesh.bounds.aabb.min.x, -1.0f, 1e-6f));
    assert(closef(mesh.bounds.aabb.max.z, 1.0f, 1e-6f));
    assert(closef(mesh.bounds.sphere_radius, sqrtf(3.0f), 1e-5f));
    assert(closef(mesh.submeshes[0].bounds.sphere_radius,
                  sqrtf(3.0f), 1e-5f));
    assert(mge_mesh_validate(&mesh) == 0);

    /* Zera as normais e recomputa suaves: vertice duplicado por
     * face => normal suave == normal da face, 24/24 escritos. */
    for (i = 0; i < mesh.vertex_count; i++) {
        mesh.normals[i].nx = mesh.normals[i].ny =
            mesh.normals[i].nz = 0;
    }
    assert(mge_mesh_compute_smooth_normals(&mesh) == 24);
    for (f = 0; f < 6; f++) {
        mge_vec3 n = mge_mesh_vertex_normal(&mesh, f * 4);
        assert(closef(n.x, face_normal[f][0], 0.01f) &&
               closef(n.y, face_normal[f][1], 0.01f) &&
               closef(n.z, face_normal[f][2], 0.01f));
    }
    assert(mge_mesh_validate(&mesh) == 0);
    printf("cubo: normais de face, submesh/material, bounds "
           "(raio %.4f) ok\n", mesh.bounds.sphere_radius);
}

static void test_caixa_e_cilindro(void)
{
    static mge_mesh mesh;
    mge_vec3 n;
    int i, written;
    assert(mge_mesh_make_box(&mesh, 2.0f, 4.0f, 6.0f, 200, 100, 50));
    assert(closef(mesh.bounds.aabb.max.x, 1.0f, 1e-6f));
    assert(closef(mesh.bounds.aabb.max.y, 2.0f, 1e-6f));
    assert(closef(mesh.bounds.aabb.max.z, 3.0f, 1e-6f));
    assert(closef(mesh.bounds.sphere_radius, sqrtf(14.0f), 1e-5f));
    assert(mge_mesh_validate(&mesh) == 0);

    assert(mge_mesh_make_cylinder(&mesh, 1.5f, 5.0f, 12, 180, 180, 200));
    /* Vertice 0 da lateral: angulo 0 => normal radial +X. */
    n = mge_mesh_vertex_normal(&mesh, 0);
    assert(closef(n.x, 1.0f, 0.01f) && closef(n.y, 0.0f, 0.01f));
    /* Centro da tampa de cima: +Y exata. */
    n = mge_mesh_vertex_normal(&mesh, mesh.vertex_count - 2);
    assert(n.y == 1.0f);
    assert(mge_mesh_validate(&mesh) == 0);
    /* Suave no cilindro segue o winding, que no gerador atual e
     * para dentro (pre-existente, nao mexido aqui): a normal suave
     * sai ~anti-radial, ao contrario da normal radial que o
     * gerador escreve. Se um dia o winding for invertido, este
     * assert vira dot > 0,9. */
    for (i = 0; i < mesh.vertex_count; i++) {
        mesh.normals[i].nx = mesh.normals[i].ny =
            mesh.normals[i].nz = 0;
    }
    written = mge_mesh_compute_smooth_normals(&mesh);
    assert(written == mesh.vertex_count);
    n = mge_mesh_vertex_normal(&mesh, 2); /* angulo 30 graus */
    assert(n.x * 0.8660f + n.z * 0.5f < -0.9f);
    printf("caixa 2x4x6 + cilindro (normal radial/suave) ok\n");
}

static void test_submeshes_materiais(void)
{
    static mge_mesh mesh;
    mge_material mat;
    int slot_a, slot_b, sub;
    assert(mge_mesh_make_box(&mesh, 2.0f, 4.0f, 6.0f, 255, 255, 255));
    /* Refaz as submeshes na mao: face +Z com material texturizado
     * + envmap, resto com material emissivo. */
    mesh.submesh_count = 0;
    mesh.material_count = 0;
    mge_material_default(&mat);
    mat.texture_id = 7;
    mat.specular = 0.8f;
    mat.shininess = 32.0f;
    mat.flags |= MGE_MATERIAL_ENV_MAP;
    slot_a = mge_mesh_add_material(&mesh, &mat);
    assert(slot_a == 0);
    mge_material_default(&mat);
    mat.emissive_r = 255;
    mat.flags = MGE_MATERIAL_UNLIT; /* sem fog */
    slot_b = mge_mesh_add_material(&mesh, &mat);
    assert(slot_b == 1);

    sub = mge_mesh_add_submesh(&mesh, 0, 6, slot_a);
    assert(sub == 0);
    /* Face +Z da caixa 2x4x6: z=3 plano, x -1..1, y -2..2. */
    assert(closef(mesh.submeshes[0].bounds.aabb.min.z, 3.0f, 1e-6f));
    assert(closef(mesh.submeshes[0].bounds.aabb.max.z, 3.0f, 1e-6f));
    assert(closef(mesh.submeshes[0].bounds.sphere_center.z, 3.0f, 1e-6f));
    assert(closef(mesh.submeshes[0].bounds.sphere_radius,
                  sqrtf(5.0f), 1e-5f));
    assert(mge_mesh_add_submesh(&mesh, 6, 30, slot_b) == 1);
    assert(mge_mesh_validate(&mesh) == 0);
    assert(mge_mesh_compute_bounds(&mesh) == 1);

    /* Rejeicoes sem alterar a malha. */
    assert(mge_mesh_add_submesh(&mesh, 0, 6, 99) == -1);
    assert(mge_mesh_add_submesh(&mesh, 30, 12, slot_a) == -1);
    assert(mge_mesh_add_submesh(&mesh, 0, 4, slot_a) == -1); /* %3 */
    assert(mge_mesh_add_submesh(&mesh, -3, 6, slot_a) == -1);
    assert(mesh.submesh_count == 2);

    mge_material_default(&mat);
    mat.specular = 2.0f;
    assert(!mge_material_is_valid(&mat));
    assert(mge_mesh_add_material(&mesh, &mat) == -1);
    mge_material_default(&mat);
    mat.texture_id = -2;
    assert(mge_mesh_add_material(&mesh, &mat) == -1);
    mge_material_default(&mat);
    mat.flags = 0x80; /* bit desconhecido */
    assert(mge_mesh_add_material(&mesh, &mat) == -1);
    assert(mesh.material_count == 2);
    printf("submeshes com bounds proprios + material slots ok\n");
}

static void test_validacao_rejeita(void)
{
    static mge_mesh mesh;
    unsigned problems;
    assert(mge_mesh_validate(NULL) == MGE_MESH_ERR_NULL);

    assert(mge_mesh_make_cube(&mesh, 2.0f));
    mesh.indices[0] = 999; /* indice fora da malha */
    problems = mge_mesh_validate(&mesh);
    assert(problems & MGE_MESH_ERR_INDEX);
    assert(mge_mesh_compute_smooth_normals(&mesh) == -1);
    assert(mge_mesh_optimize_vertex_cache(&mesh, 16) < 0.0f);

    assert(mge_mesh_make_cube(&mesh, 2.0f));
    mesh.vertices[3].position.x = NAN;
    assert(mge_mesh_validate(&mesh) & MGE_MESH_ERR_NONFINITE);
    assert(mge_mesh_compute_bounds(&mesh) == 0);

    assert(mge_mesh_make_cube(&mesh, 2.0f));
    mesh.normals[0].nx = 127;
    mesh.normals[0].ny = 127;
    mesh.normals[0].nz = 127; /* comprimento sqrt(3) */
    assert(mge_mesh_validate(&mesh) & MGE_MESH_ERR_NORMAL);

    assert(mge_mesh_make_cube(&mesh, 2.0f));
    mesh.submeshes[0].material_id = 5; /* slot inexistente */
    assert(mge_mesh_validate(&mesh) & MGE_MESH_ERR_SUBMESH);

    assert(mge_mesh_make_cube(&mesh, 2.0f));
    mesh.vertex_count = MGE_MESH_MAX_VERTICES + 1;
    assert(mge_mesh_validate(&mesh) == MGE_MESH_ERR_COUNTS);

    /* Degenerado e aviso, nao erro estrutural. */
    mge_mesh_init(&mesh);
    assert(mge_mesh_add_vertex(&mesh, vtx(0, 0, 0)) == 0);
    assert(mge_mesh_add_vertex(&mesh, vtx(1, 0, 0)) == 1);
    assert(mge_mesh_add_vertex(&mesh, vtx(2, 0, 0)) == 2);
    assert(mge_mesh_add_triangle(&mesh, 0, 1, 2));
    problems = mge_mesh_validate(&mesh);
    assert(problems == MGE_MESH_WARN_DEGENERATE);
    assert((problems & MGE_MESH_ERROR_MASK) == 0);
    /* Normal indefinida (0,0,0) nao e erro: formato antigo. */
    printf("validacao rejeita indice/NaN/normal/submesh/contagem ok\n");
}

static void test_suave_compartilhado(void)
{
    /* Dois triangulos dobrados compartilhando a aresta B-C: a
     * normal suave de B mistura as duas faces. */
    static mge_mesh mesh;
    mge_vec3 n;
    mge_mesh_init(&mesh);
    mge_mesh_add_vertex(&mesh, vtx(-2, 0, 0)); /* A (face maior) */
    mge_mesh_add_vertex(&mesh, vtx(1, 0, 0)); /* B */
    mge_mesh_add_vertex(&mesh, vtx(1, 0, 1)); /* C */
    mge_mesh_add_vertex(&mesh, vtx(0, 1, 1)); /* D */
    /* Face ABC: normal -Y? cross(B-A,C-A)=(0,-1,0)... confere
     * pelo sinal no assert de mistura, nao pelo valor absoluto. */
    mge_mesh_add_triangle(&mesh, 0, 1, 2);
    mge_mesh_add_triangle(&mesh, 1, 3, 2);
    assert(mge_mesh_compute_smooth_normals(&mesh) == 4);
    n = mge_mesh_vertex_normal(&mesh, 1);
    assert(closef(sqrtf(mge_vec3_length_sq(n)), 1.0f, 0.01f));
    /* B participa das duas faces: normal nao e nenhuma das duas
     * puras (tem componente Y e componente fora do eixo Y). */
    assert(fabsf(n.y) > 0.1f && fabsf(n.y) < 0.99f);
    printf("normal suave em vertice compartilhado ok (n=%.2f,%.2f,%.2f)\n",
           n.x, n.y, n.z);
}

/* Checksum insensivel a ordem dos triangulos (multiset). */
static unsigned tri_checksum(const mge_mesh *mesh, int start, int count)
{
    unsigned sum = 0;
    int i;
    for (i = start; i < start + count; i += 3) {
        int a = mesh->indices[i], b = mesh->indices[i + 1];
        int c = mesh->indices[i + 2], t;
        if (a > b) { t = a; a = b; b = t; }
        if (b > c) { t = b; b = c; c = t; }
        if (a > b) { t = a; a = b; b = t; }
        sum += (unsigned)(a * 73856093) ^ (unsigned)(b * 19349663) ^
               (unsigned)(c * 83492791);
    }
    return sum;
}

static void test_cache(void)
{
    /* Grade 16x16 vertices (450 triangulos) com triangulos
     * embaralhados deterministicamente: ACMR ruim -> otimizado. */
    enum { N = 16, TRIS = (N - 1) * (N - 1) * 2 };
    static mge_mesh mesh;
    static unsigned short tris[TRIS][3];
    float before, after;
    unsigned sum_before;
    int x, y, t = 0, i;
    mge_mesh_init(&mesh);
    for (y = 0; y < N; y++) {
        for (x = 0; x < N; x++) {
            mge_mesh_add_vertex(&mesh, vtx((float)x, 0.0f, (float)y));
        }
    }
    for (y = 0; y < N - 1; y++) {
        for (x = 0; x < N - 1; x++) {
            int a = y * N + x, b = a + 1, c = a + N, d = c + 1;
            tris[t][0] = (unsigned short)a;
            tris[t][1] = (unsigned short)c;
            tris[t][2] = (unsigned short)b;
            t++;
            tris[t][0] = (unsigned short)b;
            tris[t][1] = (unsigned short)c;
            tris[t][2] = (unsigned short)d;
            t++;
        }
    }
    assert(t == TRIS);
    for (i = 0; i < TRIS; i++) {
        int src = (i * 197) % TRIS; /* permutacao (197 coprimo) */
        mge_mesh_add_triangle(&mesh, tris[src][0], tris[src][1],
                              tris[src][2]);
    }
    assert(mge_mesh_compute_smooth_normals(&mesh) == N * N);
    before = mge_mesh_vertex_cache_acmr(&mesh, 16);
    sum_before = tri_checksum(&mesh, 0, mesh.index_count);
    after = mge_mesh_optimize_vertex_cache(&mesh, 16);
    printf("cache FIFO16 grade %d tris: ACMR %.3f -> %.3f\n",
           TRIS, before, after);
    assert(before > 1.5f);
    assert(after > 0.0f && after < before && after < 1.2f);
    /* Mesma geometria, so permutada. */
    assert(tri_checksum(&mesh, 0, mesh.index_count) == sum_before);
    assert(mge_mesh_validate(&mesh) == 0);
    assert(mge_mesh_optimize_vertex_cache(&mesh, 3) < 0.0f);
    assert(mge_mesh_vertex_cache_acmr(&mesh, 65) < 0.0f);
}

int main(void)
{
    test_layout_e_quantizacao();
    test_cubo_normais_bounds_submesh();
    test_caixa_e_cilindro();
    test_submeshes_materiais();
    test_validacao_rejeita();
    test_suave_compartilhado();
    test_cache();
    printf("test_mesh2: TODOS OK\n");
    return 0;
}
