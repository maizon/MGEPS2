#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/audio.h"
#include "mgeps2/mesh.h"
#include "mgeps2/render_queue.h"

static mge_draw_item item(int mesh, int tex, int mat, float depth,
                          int transparent)
{
    mge_draw_item it;
    memset(&it, 0, sizeof(it));
    it.mesh_id = mesh;
    it.texture_id = tex;
    it.material_id = mat;
    it.depth = depth;
    it.transparent = transparent;
    it.alpha = transparent ? 0x40 : 0x80;
    return it;
}

static void test_batching(void)
{
    static mge_render_queue q;
    int i;
    mge_render_queue_init(&q);
    /* Misturado de proposito: 3 materiais x 2 texturas. */
    for (i = 0; i < 60; i++) {
        assert(mge_render_queue_push(
            &q, item(i, i % 2, i % 3, 10.0f + (float)(60 - i), 0)));
    }
    mge_render_queue_sort(&q);
    /* 6 grupos (material,textura) = 6 batches, nao 60 trocas. */
    assert(mge_render_queue_batches(&q) == 6);
    /* Dentro do grupo: perto -> longe. */
    for (i = 1; i < q.count; i++) {
        if (q.items[i].material_id == q.items[i - 1].material_id &&
            q.items[i].texture_id == q.items[i - 1].texture_id) {
            assert(q.items[i].depth >= q.items[i - 1].depth);
        }
    }
    printf("batching por material ok (60 itens, 6 batches)\n");
}

static void test_transparent_order(void)
{
    static mge_render_queue q;
    mge_render_queue_init(&q);
    assert(mge_render_queue_push(&q, item(1, 0, 0, 5.0f, 1)));
    assert(mge_render_queue_push(&q, item(2, 0, 0, 50.0f, 0)));
    assert(mge_render_queue_push(&q, item(3, 0, 0, 30.0f, 1)));
    assert(mge_render_queue_push(&q, item(4, 0, 0, 10.0f, 1)));
    mge_render_queue_sort(&q);
    assert(q.items[0].mesh_id == 2);          /* opaco primeiro */
    assert(q.items[1].mesh_id == 3);          /* transparente longe */
    assert(q.items[2].mesh_id == 4);
    assert(q.items[3].mesh_id == 1);          /* perto por ultimo */
    printf("transparentes longe->perto ok\n");
}

static void test_cull(void)
{
    static mge_render_queue q;
    mge_render_queue_init(&q);
    assert(mge_render_queue_push(&q, item(1, 0, 0, 0.05f, 0)));
    assert(mge_render_queue_push(&q, item(2, 0, 0, 40.0f, 0)));
    assert(mge_render_queue_push(&q, item(3, 0, 0, 500.0f, 0)));
    assert(mge_render_queue_cull(&q, 0.1f, 110.0f) == 2);
    assert(q.count == 1 && q.items[0].mesh_id == 2);
    assert(q.culled == 2);
    printf("cull por distancia ok\n");
}

static void test_mesh_generica(void)
{
    static mge_mesh mesh;
    mge_aabb box;
    assert(mge_mesh_make_box(&mesh, 2.0f, 4.0f, 6.0f, 200, 100, 50));
    assert(mesh.vertex_count == 24 && mesh.index_count == 36);
    box = mge_mesh_bounds(&mesh);
    assert(fabsf(box.max.x - 1.0f) < 0.001f);
    assert(fabsf(box.max.y - 2.0f) < 0.001f);
    assert(fabsf(box.max.z - 3.0f) < 0.001f);
    /* Topo (face 4) mais claro que a base (face 5). */
    assert(mesh.vertices[16].r > mesh.vertices[20].r);
    assert(!mge_mesh_make_box(&mesh, 0.0f, 1.0f, 1.0f, 0, 0, 0));

    assert(mge_mesh_make_cylinder(&mesh, 1.5f, 5.0f, 12, 180, 180, 200));
    assert(mesh.vertex_count == 2 * 13 + 2);
    assert(mesh.index_count == 12 * 12);
    box = mge_mesh_bounds(&mesh);
    assert(fabsf(box.max.y - 2.5f) < 0.001f);
    assert(box.max.x <= 1.5f + 0.001f);
    assert(!mge_mesh_make_cylinder(&mesh, 1.0f, 1.0f, 2, 0, 0, 0));
    printf("malha generica caixa/cilindro ok\n");
}

static void test_transform_fog(void)
{
    static mge_mesh mesh;
    static mge_world_vertex out[64];
    mge_mat4 model = mge_mat4_identity();
    int n, i, fogged = 0;
    assert(mge_mesh_make_box(&mesh, 2.0f, 2.0f, 2.0f, 255, 255, 255));
    model.m[12] = 100.0f; /* longe da camera na origem */
    n = mge_mesh_transform_fog(&mesh, &model, mge_vec3_make(0, 0, 0),
                               18.0f, 68.0f, 16, 24, 48, out, 64);
    assert(n == 24);
    for (i = 0; i < n; i++) {
        assert(out[i].position.x > 98.0f);
        if (out[i].fog > 0.99f && out[i].r == 16 && out[i].b == 48) {
            fogged++;
        }
    }
    assert(fogged == n); /* tudo virou cor do fog */
    /* Perto: sem fog. */
    model.m[12] = 0.0f;
    n = mge_mesh_transform_fog(&mesh, &model, mge_vec3_make(0, 0, 10),
                               18.0f, 68.0f, 16, 24, 48, out, 64);
    assert(n == 24 && out[0].fog == 0.0f);
    /* Capacidade insuficiente rejeita. */
    assert(mge_mesh_transform_fog(&mesh, &model, mge_vec3_make(0, 0, 0),
                                  18.0f, 68.0f, 0, 0, 0, out, 4) == -1);
    printf("transform + fog por vertice ok\n");
}

static void test_audio_prioridade(void)
{
    static int16_t tone[64];
    mge_audio_mixer mixer;
    int i, ch;
    for (i = 0; i < 64; i++) tone[i] = 1000;
    mge_audio_mixer_init(&mixer);
    for (i = 0; i < MGE_AUDIO_MAX_CHANNELS; i++) {
        assert(mge_audio_play_priority(&mixer, tone, 64, 0.5f, 0.0f, 1,
                                       10) == i);
    }
    /* Prioridade igual nao rouba. */
    assert(mge_audio_play_priority(&mixer, tone, 64, 0.5f, 0.0f, 1,
                                   10) == -1);
    /* Musica (prioridade alta) rouba o mais velho. */
    ch = mge_audio_play_priority(&mixer, tone, 64, 0.5f, 0.0f, 1, 100);
    assert(ch == 0 && mixer.stolen == 1);
    assert(mixer.channels[0].priority == 100);
    printf("audio roubo por prioridade ok\n");
}

static void test_audio_stream_pump(void)
{
    static int16_t tone[512];
    static mge_audio_ring ring;
    static int16_t out[512 * 2];
    mge_audio_mixer mixer;
    int i, produced, read;
    for (i = 0; i < 512; i++) tone[i] = 2000;
    mge_audio_mixer_init(&mixer);
    mge_audio_ring_init(&ring);
    assert(mge_audio_play(&mixer, tone, 512, 1.0f, 0.0f, 1) >= 0);
    produced = mge_audio_stream_pump(&mixer, &ring, 100000);
    assert(produced == MGE_AUDIO_RING_FRAMES); /* encheu o ring */
    assert(mge_audio_stream_pump(&mixer, &ring, 100) == 0);
    read = mge_audio_ring_pull(&ring, out, 512);
    assert(read == 512 && out[0] == 2000 && out[1] == 2000);
    assert(ring.underrun_events == 0);
    printf("audio stream pump ok\n");
}

int main(void)
{
    test_batching();
    test_transparent_order();
    test_cull();
    test_mesh_generica();
    test_transform_fog();
    test_audio_prioridade();
    test_audio_stream_pump();
    printf("MGEPS2 render: todos os testes passaram\n");
    return 0;
}
