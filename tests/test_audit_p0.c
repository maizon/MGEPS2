/*
 * Regressao da auditoria P0 do nucleo: overflow e validacao em
 * arena, vram, animation e chunk_cache.
 *
 * Cada secao pode rodar sozinha: ./test_audit_p0 arena|vram|animation|chunk_cache
 * Sem argumento roda todas. Contra o codigo pre-correcao cada secao
 * falha (assert, segfault ou sanitizer); ver relatorio da auditoria.
 */
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/animation.h"
#include "mgeps2/arena.h"
#include "mgeps2/chunk_cache.h"
#include "mgeps2/vram.h"

/* --- 1. arena -------------------------------------------------------- */

static void test_arena_audit(void)
{
    static unsigned char memory[1024];
    mge_arena arena;
    void *p;
    size_t used_before;

    /* NULL em todas as entradas: nada pode dereferenciar. */
    mge_arena_init(NULL, memory, sizeof(memory));
    assert(mge_arena_alloc(NULL, 16, 16) == NULL);
    mge_arena_reset(NULL);
    assert(mge_arena_remaining(NULL) == 0);

    /* Memoria NULL com capacidade > 0 vira arena vazia, nao ponteiro
       nulo "alocavel". */
    mge_arena_init(&arena, NULL, 64);
    assert(mge_arena_alloc(&arena, 1, 1) == NULL);
    assert(mge_arena_remaining(&arena) == 0);

    /* Capacidade zero nao aloca. */
    mge_arena_init(&arena, memory, 0);
    assert(mge_arena_alloc(&arena, 1, 1) == NULL);

    mge_arena_init(&arena, memory, sizeof(memory));
    p = mge_arena_alloc(&arena, 16, 16);
    assert(p != NULL && ((uintptr_t)p % 16) == 0);
    used_before = arena.used;

    /* offset + size estourando size_t nao pode dar a volta e caber. */
    assert(mge_arena_alloc(&arena, (size_t)-1 - 8, 1) == NULL);
    assert(arena.used == used_before);

    /* Alinhamento gigante (potencia de dois) nao pode estourar o
       calculo do ponteiro alinhado nem alocar fora do bloco. */
    assert(mge_arena_alloc(&arena, 16, (size_t)-1 / 2 + 1) == NULL);
    assert(arena.used == used_before);

    /* Alinhamento que nao e potencia de dois e invalido (contrato
       do header), nao mascara silenciosamente errada. */
    assert(mge_arena_alloc(&arena, 16, 3) == NULL);
    assert(arena.used == used_before);

    /* used corrompido alem da capacidade: nao aloca e remaining
       nao vira um numero gigante por underflow. */
    arena.used = arena.capacity + 10;
    assert(mge_arena_alloc(&arena, 1, 1) == NULL);
    assert(mge_arena_remaining(&arena) == 0);

    /* Uso normal continua igual: alinhamento respeitado, reset limpa. */
    mge_arena_init(&arena, memory, sizeof(memory));
    p = mge_arena_alloc(&arena, 100, 16);
    assert(p != NULL && ((uintptr_t)p % 16) == 0);
    p = mge_arena_alloc(&arena, 200, 16);
    assert(p != NULL && ((uintptr_t)p % 16) == 0);
    assert(mge_arena_alloc(&arena, sizeof(memory), 8) == NULL);
    mge_arena_reset(&arena);
    assert(arena.used == 0);
    assert(mge_arena_remaining(&arena) == sizeof(memory));
    printf("audit arena ok\n");
}

/* --- 2. vram --------------------------------------------------------- */

static void test_vram_audit(void)
{
    static mge_vram vram;

    /* NULL em todas as entradas. */
    mge_vram_init(NULL);
    assert(mge_vram_allocate(NULL, 1, 8192) == -1);
    mge_vram_free(NULL, 1);
    assert(mge_vram_free_bytes(NULL) == 0);
    assert(mge_vram_largest_free_bytes(NULL) == 0);

    mge_vram_init(&vram);

    /* bytes perto de INT_MAX: (bytes + BLOCK - 1) estourava int
       (UB) antes da checagem. Tem que recusar sem tocar no estado.
       Com -fsanitize=undefined o codigo antigo acusa aqui. */
    assert(mge_vram_allocate(&vram, 1, INT_MAX) == -1);
    assert(mge_vram_allocate(&vram, 1, INT_MAX - 8191) == -1);
    assert(mge_vram_allocate(&vram, 1, MGE_VRAM_TOTAL_BYTES + 1) == -1);
    assert(mge_vram_allocate(&vram, 1, 0) == -1);
    assert(mge_vram_allocate(&vram, 1, -1) == -1);
    assert(mge_vram_allocate(&vram, 1, INT_MIN) == -1);
    assert(vram.used_blocks == 0);
    assert(mge_vram_free_bytes(&vram) == MGE_VRAM_TOTAL_BYTES);

    /* Uso normal: VRAM inteira cabe exata, 1 byte ocupa 1 bloco. */
    assert(mge_vram_allocate(&vram, 1, MGE_VRAM_TOTAL_BYTES) == 0);
    assert(mge_vram_allocate(&vram, 2, 1) == -1);
    mge_vram_free(&vram, 1);
    assert(mge_vram_allocate(&vram, 2, 1) == 0);
    assert(mge_vram_free_bytes(&vram) ==
           MGE_VRAM_TOTAL_BYTES - MGE_VRAM_BLOCK_BYTES);
    mge_vram_free(&vram, 2);

    /* Registro corrompido (start negativo): free nao escreve fora
       de blocks[] e ainda libera o bloco real. */
    assert(mge_vram_allocate(&vram, 7, MGE_VRAM_BLOCK_BYTES) == 0);
    vram.allocs[0].start_block = -2;
    vram.allocs[0].block_count = 3;
    mge_vram_free(&vram, 7);
    assert(vram.used_blocks == 0);
    assert(mge_vram_allocate(&vram, 8, MGE_VRAM_TOTAL_BYTES) == 0);
    mge_vram_free(&vram, 8);

    /* used_blocks corrompido nao vira free_bytes absurdo. */
    vram.used_blocks = -100;
    assert(mge_vram_free_bytes(&vram) == MGE_VRAM_TOTAL_BYTES);
    vram.used_blocks = 100000;
    assert(mge_vram_free_bytes(&vram) == 0);
    printf("audit vram ok\n");
}

/* --- 3. animation ---------------------------------------------------- */

static void test_animation_audit(void)
{
    static mge_skeleton skeleton;
    static mge_pose pose;
    static mge_pose pose_b;
    static mge_pose out_pose;
    static mge_mat4 world[MGE_MAX_BONES];
    static mge_mat4 skin[MGE_MAX_BONES];
    mge_mat4 identity = mge_mat4_identity();
    mge_skin_vertex vertex;
    mge_vec3 position;
    mge_vec3 normal;

    /* NULL em todas as entradas com ponteiro. */
    mge_skeleton_init(NULL);
    assert(mge_skeleton_add_bone(NULL, MGE_BONE_NO_PARENT) == -1);
    assert(mge_skeleton_set_inverse_bind(NULL, 0, &identity) == 0);
    mge_pose_init_identity(NULL, 2);
    assert(mge_pose_set_bone(NULL, 0, mge_vec3_make(0, 0, 0),
                             mge_quat_identity()) == 0);
    mge_skeleton_init(&skeleton);
    mge_pose_init_identity(&pose, 0);
    assert(mge_skeleton_set_inverse_bind(&skeleton, 0, NULL) == 0);
    assert(mge_pose_blend(NULL, &pose, 0.5f, &out_pose) == 0);
    assert(mge_pose_blend(&pose, NULL, 0.5f, &out_pose) == 0);
    assert(mge_pose_blend(&pose, &pose, 0.5f, NULL) == 0);
    assert(mge_pose_evaluate_world(NULL, &pose, world) == 0);
    assert(mge_pose_evaluate_world(&skeleton, NULL, world) == 0);
    assert(mge_pose_evaluate_world(&skeleton, &pose, NULL) == 0);
    assert(mge_pose_evaluate_skin(NULL, &pose, skin) == 0);
    assert(mge_pose_evaluate_skin(&skeleton, NULL, skin) == 0);
    assert(mge_pose_evaluate_skin(&skeleton, &pose, NULL) == 0);
    assert(mge_skin_normalize_weights(NULL) == 0.0f);
    assert(mge_skin_transform_vertex(NULL, skin, 1, &position,
                                     &normal) == 0);
    assert(mge_skin_transform_vertices(NULL, 1, skin, 1, &position,
                                       &normal) == 0);

    /* bone_count negativo: add_bone escrevia em parent[-1] e
       "retornava -1" por acidente, mudando o contador. */
    mge_skeleton_init(&skeleton);
    skeleton.bone_count = -1;
    assert(mge_skeleton_add_bone(&skeleton, MGE_BONE_NO_PARENT) == -1);
    assert(skeleton.bone_count == -1);

    /* bone_count acima de MGE_MAX_BONES (struct montada na mao ou
       corrompida): nenhuma funcao pode indexar alem dos arrays. */
    mge_skeleton_init(&skeleton);
    skeleton.bone_count = 100;
    mge_pose_init_identity(&pose, 2);
    pose.bone_count = 100;
    assert(mge_skeleton_set_inverse_bind(&skeleton, 50, &identity) == 0);
    assert(mge_pose_set_bone(&pose, 50, mge_vec3_make(0, 0, 0),
                             mge_quat_identity()) == 0);
    assert(mge_pose_evaluate_world(&skeleton, &pose, world) == 0);
    assert(mge_pose_evaluate_skin(&skeleton, &pose, skin) == 0);
    mge_pose_init_identity(&pose_b, 2);
    pose_b.bone_count = 100;
    assert(mge_pose_blend(&pose, &pose_b, 0.5f, &out_pose) == 0);

    /* Contagens negativas iguais nao sao sucesso vazio. */
    mge_skeleton_init(&skeleton);
    skeleton.bone_count = -1;
    mge_pose_init_identity(&pose, 0);
    pose.bone_count = -1;
    pose_b.bone_count = -1;
    assert(mge_pose_evaluate_world(&skeleton, &pose, world) == 0);
    assert(mge_pose_blend(&pose, &pose_b, 0.5f, &out_pose) == 0);

    /* Skinning sem matrizes: cai no fallback (copia a entrada),
       nao dereferencia NULL. */
    memset(&vertex, 0, sizeof(vertex));
    vertex.position = mge_vec3_make(1.0f, 2.0f, 3.0f);
    vertex.normal = mge_vec3_make(0.0f, 1.0f, 0.0f);
    vertex.bones[0] = 0;
    vertex.weights[0] = 1.0f;
    vertex.influence_count = 1;
    assert(mge_skin_transform_vertex(&vertex, NULL, 1, &position,
                                     &normal) == 0);
    assert(position.x == 1.0f && position.y == 2.0f &&
           position.z == 3.0f);
    assert(mge_skin_transform_vertex(&vertex, skin, -1, &position,
                                     NULL) == 0);
    assert(mge_skin_transform_vertex(&vertex, skin, 1, NULL,
                                     NULL) == 0);

    /* Uso normal continua igual. */
    mge_skeleton_init(&skeleton);
    assert(mge_skeleton_add_bone(&skeleton, MGE_BONE_NO_PARENT) == 0);
    assert(mge_skeleton_add_bone(&skeleton, 0) == 1);
    mge_pose_init_identity(&pose, skeleton.bone_count);
    assert(mge_pose_evaluate_world(&skeleton, &pose, world) == 1);
    assert(mge_pose_evaluate_skin(&skeleton, &pose, skin) == 1);
    printf("audit animation ok\n");
}

/* --- 4. chunk_cache pin ---------------------------------------------- */

static void test_chunk_cache_audit(void)
{
    static mge_chunk_cache cache;
    mge_chunk_cache_entry *entry;

    /* init NULL nao dereferencia (o resto do modulo ja checava). */
    mge_chunk_cache_init(NULL, 1024);

    mge_chunk_cache_init(&cache, 100);
    assert(mge_chunk_cache_insert(&cache, 0, 0, MGE_LOD_DETAIL, 100));
    entry = mge_chunk_cache_lookup(&cache, 0, 0, MGE_LOD_DETAIL);
    assert(entry != NULL);

    /* pin_count saturado: pin alem de INT_MAX nao pode estourar
       para negativo e deixar a entrada evictavel. */
    entry->pin_count = INT_MAX;
    assert(mge_chunk_cache_pin(&cache, 0, 0, MGE_LOD_DETAIL) == 1);
    assert(entry->pin_count == INT_MAX);
    assert(mge_chunk_cache_unpin(&cache, 0, 0, MGE_LOD_DETAIL) == 1);
    assert(entry->pin_count == INT_MAX - 1);
    /* Ainda fixado: apertar o orcamento nao expulsa. */
    assert(mge_chunk_cache_set_budget(&cache, 50) == 0);
    assert(mge_chunk_cache_contains(&cache, 0, 0, MGE_LOD_DETAIL) == 1);

    /* pin_count corrompido negativo volta ao invariante: pin fixa
       de verdade (1) e unpin nao deixa negativo. */
    entry->pin_count = -5;
    assert(mge_chunk_cache_pin(&cache, 0, 0, MGE_LOD_DETAIL) == 1);
    assert(entry->pin_count == 1);
    entry->pin_count = -3;
    assert(mge_chunk_cache_unpin(&cache, 0, 0, MGE_LOD_DETAIL) == 1);
    assert(entry->pin_count == 0);
    printf("audit chunk_cache ok\n");
}

int main(int argc, char **argv)
{
    const char *only = argc > 1 ? argv[1] : NULL;

    if (only == NULL || strcmp(only, "arena") == 0) {
        test_arena_audit();
    }
    if (only == NULL || strcmp(only, "vram") == 0) {
        test_vram_audit();
    }
    if (only == NULL || strcmp(only, "animation") == 0) {
        test_animation_audit();
    }
    if (only == NULL || strcmp(only, "chunk_cache") == 0) {
        test_chunk_cache_audit();
    }
    printf("test_audit_p0 ok\n");
    return 0;
}
