#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/chunk.h"
#include "mgeps2/chunk_cache.h"
#include "mgeps2/math3d.h"

/* Perfil DISCO honesto (ver chunk_io.h): 2,75 MiB/s, detalhe 110 m. */
#define DISCO_BYTES_PER_SECOND (11u * 1024u * 1024u / 4u)
#define DETAIL_BYTES (128u * 1024u)
#define SIMPLE_BYTES (32u * 1024u)

static void test_lru_and_stats(void)
{
    mge_chunk_cache cache;

    mge_chunk_cache_init(&cache, 300);
    assert(mge_chunk_cache_insert(&cache, 0, 0, MGE_LOD_DETAIL, 100));
    assert(mge_chunk_cache_insert(&cache, 1, 0, MGE_LOD_DETAIL, 100));
    assert(mge_chunk_cache_insert(&cache, 2, 0, MGE_LOD_DETAIL, 100));
    assert(cache.count == 3 && cache.bytes_used == 300);

    /* Lookup conta hit e renova o LRU do chunk 0. */
    assert(mge_chunk_cache_lookup(&cache, 0, 0, MGE_LOD_DETAIL) != NULL);
    assert(mge_chunk_cache_lookup(&cache, 9, 9, MGE_LOD_DETAIL) == NULL);
    assert(cache.hits == 1 && cache.misses == 1);

    /* Orcamento cheio: entra o 3, sai o menos recente (chunk 1). */
    assert(mge_chunk_cache_insert(&cache, 3, 0, MGE_LOD_DETAIL, 100));
    assert(mge_chunk_cache_contains(&cache, 0, 0, MGE_LOD_DETAIL));
    assert(!mge_chunk_cache_contains(&cache, 1, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_contains(&cache, 2, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_contains(&cache, 3, 0, MGE_LOD_DETAIL));
    assert(cache.evictions == 1 && cache.bytes_used == 300);
    assert(cache.peak_bytes == 300);

    /* Touch tambem renova; touch de ausente falha sem contar miss. */
    assert(mge_chunk_cache_touch(&cache, 2, 0, MGE_LOD_DETAIL));
    assert(!mge_chunk_cache_touch(&cache, 1, 0, MGE_LOD_DETAIL));
    assert(cache.misses == 1);
    assert(mge_chunk_cache_insert(&cache, 4, 0, MGE_LOD_DETAIL, 100));
    assert(!mge_chunk_cache_contains(&cache, 0, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_contains(&cache, 2, 0, MGE_LOD_DETAIL));

    /* Mesma coordenada em outro LOD e outra entrada. */
    assert(mge_chunk_cache_insert(&cache, 2, 0, MGE_LOD_SIMPLE, 50));
    assert(mge_chunk_cache_contains(&cache, 2, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_contains(&cache, 2, 0, MGE_LOD_SIMPLE));

    /* Atualizar tamanho nao duplica e ajusta os bytes. */
    assert(mge_chunk_cache_insert(&cache, 2, 0, MGE_LOD_SIMPLE, 80));
    assert(cache.bytes_used <= 300);
    printf("chunk cache lru/stats ok\n");
}

static void test_pinned_and_budget(void)
{
    mge_chunk_cache cache;
    uint32_t evictions_before;

    mge_chunk_cache_init(&cache, 300);
    assert(mge_chunk_cache_insert(&cache, 0, 0, MGE_LOD_DETAIL, 100));
    assert(mge_chunk_cache_insert(&cache, 1, 0, MGE_LOD_DETAIL, 100));
    assert(mge_chunk_cache_insert(&cache, 2, 0, MGE_LOD_DETAIL, 100));

    /* Chunk do jogador fixado: mesmo sendo o LRU, nao evicta. */
    assert(mge_chunk_cache_pin(&cache, 0, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_pin(&cache, 0, 0, MGE_LOD_DETAIL));
    assert(!mge_chunk_cache_pin(&cache, 9, 9, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_insert(&cache, 3, 0, MGE_LOD_DETAIL, 100));
    assert(mge_chunk_cache_contains(&cache, 0, 0, MGE_LOD_DETAIL));
    assert(!mge_chunk_cache_contains(&cache, 1, 0, MGE_LOD_DETAIL));

    /* Um unpin nao basta (foram dois pins); dois liberam. */
    assert(mge_chunk_cache_unpin(&cache, 0, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_insert(&cache, 4, 0, MGE_LOD_DETAIL, 100));
    assert(mge_chunk_cache_contains(&cache, 0, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_unpin(&cache, 0, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_insert(&cache, 5, 0, MGE_LOD_DETAIL, 100));
    assert(!mge_chunk_cache_contains(&cache, 0, 0, MGE_LOD_DETAIL));

    /* Maior que o orcamento inteiro, ou zero: nao entra. */
    assert(!mge_chunk_cache_insert(&cache, 6, 0, MGE_LOD_DETAIL, 301));
    assert(!mge_chunk_cache_insert(&cache, 6, 0, MGE_LOD_DETAIL, 0));

    /* Tudo fixado: insert falha sem expulsar ninguem. */
    assert(mge_chunk_cache_pin(&cache, 3, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_pin(&cache, 4, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_pin(&cache, 5, 0, MGE_LOD_DETAIL));
    evictions_before = cache.evictions;
    assert(!mge_chunk_cache_insert(&cache, 6, 0, MGE_LOD_DETAIL, 100));
    assert(cache.evictions == evictions_before);
    assert(cache.count == 3 && cache.bytes_used == 300);

    /* Baixar o orcamento com tudo fixado: pin vence, nada sai. */
    assert(mge_chunk_cache_set_budget(&cache, 100) == 0);
    assert(cache.bytes_used == 300);
    assert(mge_chunk_cache_evict_to_budget(&cache) == 0);

    /* Desfixando, evict_to_budget volta a valer ate caber. */
    assert(mge_chunk_cache_unpin(&cache, 3, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_unpin(&cache, 4, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_unpin(&cache, 5, 0, MGE_LOD_DETAIL));
    assert(mge_chunk_cache_evict_to_budget(&cache) == 2);
    assert(cache.count == 1 && cache.bytes_used == 100);
    printf("chunk cache pinned/orcamento ok\n");
}

static void test_capacity(void)
{
    mge_chunk_cache cache;
    int i;

    mge_chunk_cache_init(&cache, 1024u * 1024u);
    for (i = 0; i < MGE_CHUNK_CACHE_MAX; i++) {
        assert(mge_chunk_cache_insert(&cache, i, 0, MGE_LOD_SIMPLE, 10));
    }
    assert(cache.count == MGE_CHUNK_CACHE_MAX);

    /* O 65o expulsa o LRU (chunk 0) mesmo sobrando orcamento. */
    assert(mge_chunk_cache_insert(&cache, 1000, 0, MGE_LOD_SIMPLE, 10));
    assert(cache.count == MGE_CHUNK_CACHE_MAX);
    assert(!mge_chunk_cache_contains(&cache, 0, 0, MGE_LOD_SIMPLE));
    assert(mge_chunk_cache_contains(&cache, 1000, 0, MGE_LOD_SIMPLE));
    printf("chunk cache capacidade ok\n");
}

static int plan_has(const mge_prefetch_request *plan, int count,
                    int cx, int cz, int lod)
{
    int i;
    for (i = 0; i < count; i++) {
        if (plan[i].cx == cx && plan[i].cz == cz && plan[i].lod == lod) {
            return 1;
        }
    }
    return 0;
}

static void test_prefetch_plan(void)
{
    mge_world_grid grid;
    mge_chunk_cache cache;
    mge_prefetch_request plan[MGE_PREFETCH_MAX];
    mge_vec3 viewer = mge_vec3_make(16.0f, 0.0f, 16.0f);
    mge_vec3 east = mge_vec3_make(16.0f, 0.0f, 0.0f);
    int count;
    int i;
    uint64_t total = 0;

    grid.chunk_size = 32.0f;
    grid.detail_radius = 110.0f; /* raio DISCO */
    grid.simple_radius = 220.0f;
    mge_chunk_cache_init(&cache, 8u * 1024u * 1024u);

    count = mge_chunk_prefetch_plan(&cache, &grid, viewer, east, 4.0f,
                                    DISCO_BYTES_PER_SECOND,
                                    DETAIL_BYTES, SIMPLE_BYTES,
                                    plan, MGE_PREFETCH_MAX);
    assert(count > 10);

    /* A frente entra (detalhe perto do trajeto, simples no anel). */
    assert(plan_has(plan, count, 4, 0, MGE_LOD_DETAIL));
    {
        int has_simple = 0;
        for (i = 0; i < count; i++) {
            if (plan[i].lod == MGE_LOD_SIMPLE) {
                has_simple = 1;
            }
        }
        assert(has_simple);
    }
    /* Atras nao entra, nem detalhe nem simples. */
    assert(!plan_has(plan, count, -4, 0, MGE_LOD_DETAIL));
    assert(!plan_has(plan, count, -4, 0, MGE_LOD_SIMPLE));
    assert(!plan_has(plan, count, -2, 0, MGE_LOD_SIMPLE));

    /* Ordenado por urgencia e dentro do que a midia entrega em 4 s. */
    for (i = 0; i < count; i++) {
        if (i > 0) {
            assert(plan[i - 1].priority <= plan[i].priority);
        }
        total += plan[i].estimated_bytes;
    }
    assert(total <= (uint64_t)DISCO_BYTES_PER_SECOND * 4u);

    /* Residente nao duplica; detalhe residente cobre pedido simples. */
    {
        int simple_cx = 0;
        int simple_cz = 0;
        for (i = 0; i < count; i++) {
            if (plan[i].lod == MGE_LOD_SIMPLE) {
                simple_cx = plan[i].cx;
                simple_cz = plan[i].cz;
                break;
            }
        }
        assert(mge_chunk_cache_insert(&cache, 4, 0, MGE_LOD_DETAIL,
                                      DETAIL_BYTES));
        assert(mge_chunk_cache_insert(&cache, simple_cx, simple_cz,
                                      MGE_LOD_DETAIL, DETAIL_BYTES));
        count = mge_chunk_prefetch_plan(&cache, &grid, viewer, east, 4.0f,
                                        DISCO_BYTES_PER_SECOND,
                                        DETAIL_BYTES, SIMPLE_BYTES,
                                        plan, MGE_PREFETCH_MAX);
        assert(!plan_has(plan, count, 4, 0, MGE_LOD_DETAIL));
        assert(!plan_has(plan, count, simple_cx, simple_cz,
                         MGE_LOD_SIMPLE));
    }

    /* Banda curta no horizonte corta a lista (mas mantem o urgente). */
    count = mge_chunk_prefetch_plan(NULL, &grid, viewer, east, 0.1f,
                                    DISCO_BYTES_PER_SECOND,
                                    DETAIL_BYTES, SIMPLE_BYTES,
                                    plan, MGE_PREFETCH_MAX);
    assert(count >= 1);
    total = 0;
    for (i = 0; i < count; i++) {
        total += plan[i].estimated_bytes;
    }
    assert(count == 1 || total <= DISCO_BYTES_PER_SECOND / 10u);

    /* Parado: prefetch vira a vizinhanca radial, sem lado proibido. */
    count = mge_chunk_prefetch_plan(NULL, &grid, viewer,
                                    mge_vec3_make(0.0f, 0.0f, 0.0f), 2.0f,
                                    DISCO_BYTES_PER_SECOND,
                                    DETAIL_BYTES, SIMPLE_BYTES,
                                    plan, MGE_PREFETCH_MAX);
    assert(plan_has(plan, count, -2, 0, MGE_LOD_DETAIL));
    assert(plan_has(plan, count, 2, 0, MGE_LOD_DETAIL));
    printf("prefetch plano ok\n");
}

static void test_scheduler(void)
{
    mge_prefetch_request requests[4];
    mge_prefetch_scheduler scheduler;
    uint32_t frame_budget;
    uint32_t released_bytes;
    int i;
    int released_total = 0;

    for (i = 0; i < 4; i++) {
        requests[i].cx = i;
        requests[i].cz = 0;
        requests[i].lod = MGE_LOD_DETAIL;
        requests[i].priority = (float)i;
        requests[i].estimated_bytes = DETAIL_BYTES;
    }

    /* Orcamento por frame derivado da vazao DISCO a 60 fps. */
    frame_budget = mge_chunk_prefetch_frame_budget(DISCO_BYTES_PER_SECOND, 60);
    assert(frame_budget == DISCO_BYTES_PER_SECOND / 60u);
    assert(mge_chunk_prefetch_frame_budget(DISCO_BYTES_PER_SECOND, 0) == 0);

    /* Fit estatico nunca estoura o orcamento dado. */
    assert(mge_chunk_prefetch_fit_count(requests, 4, DETAIL_BYTES * 2u,
                                        &released_bytes) == 2);
    assert(released_bytes == DETAIL_BYTES * 2u);
    assert(mge_chunk_prefetch_fit_count(requests, 4, frame_budget,
                                        &released_bytes) == 0);
    assert(released_bytes == 0);

    /*
     * Chunk maior que o frame nao trava: o credito acumula e libera
     * quando cobre, sem a soma liberada passar de frames * orcamento.
     */
    mge_prefetch_scheduler_init(&scheduler, frame_budget);
    for (i = 0; i < 60 && released_total < 4; i++) {
        int released = mge_prefetch_scheduler_release(
            &scheduler, requests + released_total, 4 - released_total,
            &released_bytes);
        released_total += released;
        assert(scheduler.released_bytes <=
               (uint64_t)scheduler.frames * frame_budget);
    }
    assert(released_total == 4);
    assert(scheduler.released_bytes == 4u * DETAIL_BYTES);

    /* Sem pedido pendente o credito nao acumula (sem rajada depois). */
    mge_prefetch_scheduler_init(&scheduler, frame_budget);
    for (i = 0; i < 100; i++) {
        assert(mge_prefetch_scheduler_release(&scheduler, requests, 0,
                                              NULL) == 0);
    }
    assert(scheduler.credit_bytes == 0 && scheduler.frames == 0);
    printf("prefetch scheduler ok\n");
}

/*
 * Simulacao longa: observador a 16 m/s (57,6 km/h) atravessando 200
 * chunks de 32 m, grade DISCO (detalhe 110 m), chunk detalhe de 128 KiB
 * e simples de 32 KiB, cache de 8 MiB, banda DISCO com scheduler por
 * frame. Miss = chunk que entra no raio de detalhe sem estar
 * residente (pop-in). Com prefetch o plano olha 5 s a frente; sem
 * prefetch so pede o que ja entrou no raio (demanda reativa). A banda
 * e o cache sao os mesmos nos dois casos; pedido liberado pelo
 * scheduler entra no cache (credito = bytes ja transferidos).
 */
typedef struct {
    int needed;
    int misses;
    int misses_after_warmup;
    int stall_frames;
    int frames;
    uint32_t evictions;
    uint64_t loaded_bytes;
} sim_result;

static sim_result simulate(int use_prefetch)
{
    mge_world_grid grid;
    mge_chunk_cache cache;
    mge_prefetch_scheduler scheduler;
    static unsigned char seen[256][16]; /* cx 0..255, cz -8..7 */
    sim_result result;
    float x = 16.0f;
    const float z = 16.0f;
    const float speed = 16.0f;
    const float dt = 1.0f / 60.0f;
    int pinned_cx = -1;

    grid.chunk_size = 32.0f;
    grid.detail_radius = 110.0f;
    grid.simple_radius = 220.0f;
    mge_chunk_cache_init(&cache, 8u * 1024u * 1024u);
    mge_prefetch_scheduler_init(
        &scheduler,
        mge_chunk_prefetch_frame_budget(DISCO_BYTES_PER_SECOND, 60));
    memset(seen, 0, sizeof(seen));
    memset(&result, 0, sizeof(result));

    while (x < 200.0f * grid.chunk_size) {
        mge_vec3 viewer = mge_vec3_make(x, 0.0f, z);
        mge_vec3 velocity = mge_vec3_make(speed, 0.0f, 0.0f);
        mge_prefetch_request requests[MGE_PREFETCH_MAX];
        int request_count = 0;
        int released;
        int i;
        int cx;
        int cz;
        int cur_cx;
        int cur_cz;
        int any_missing = 0;

        mge_chunk_coords(&grid, x, z, &cur_cx, &cur_cz);

        /* Necessarios agora: detalhe dentro do raio. */
        for (cz = cur_cz - 4; cz <= cur_cz + 4; cz++) {
            for (cx = cur_cx - 4; cx <= cur_cx + 4; cx++) {
                if (cx < 0 || cx >= 256 || cz < -8 || cz > 7) {
                    continue;
                }
                if (mge_chunk_lod(&grid, cx, cz, viewer) != MGE_LOD_DETAIL) {
                    continue;
                }
                if (!seen[cx][cz + 8]) {
                    seen[cx][cz + 8] = 1;
                    result.needed++;
                    if (!mge_chunk_cache_contains(&cache, cx, cz,
                                                  MGE_LOD_DETAIL)) {
                        result.misses++;
                        if (cur_cx >= 10) {
                            result.misses_after_warmup++;
                        }
                    }
                }
                if (mge_chunk_cache_contains(&cache, cx, cz,
                                             MGE_LOD_DETAIL)) {
                    /* Desenhado neste frame: renova o LRU. */
                    mge_chunk_cache_touch(&cache, cx, cz, MGE_LOD_DETAIL);
                } else {
                    any_missing = 1;
                }
            }
        }
        if (any_missing) {
            result.stall_frames++;
        }

        /*
         * Conjunto desejado residente (capsula do horizonte, igual a
         * do plano) tocado todo frame: o LRU expulsa o que ficou para
         * tras, nao o chunk pre-carregado esperando a vez. Simples so
         * e tocado se nao ha detalhe residente do mesmo chunk.
         */
        for (cz = cur_cz - 7; cz <= cur_cz + 7; cz++) {
            for (cx = cur_cx - 1; cx <= cur_cx + 9; cx++) {
                float center_x = (cx + 0.5f) * grid.chunk_size;
                float center_z = (cz + 0.5f) * grid.chunk_size;
                float rel_x = center_x - x;
                float t = rel_x / (speed * 5.0f);
                float closest_x;
                float dist_sq;

                if (t < 0.0f) {
                    t = 0.0f;
                }
                if (t > 1.0f) {
                    t = 1.0f;
                }
                closest_x = x + speed * 5.0f * t;
                dist_sq = (center_x - closest_x) * (center_x - closest_x) +
                          (center_z - z) * (center_z - z);
                if (dist_sq > grid.simple_radius * grid.simple_radius) {
                    continue;
                }
                if (!mge_chunk_cache_touch(&cache, cx, cz,
                                           MGE_LOD_DETAIL)) {
                    mge_chunk_cache_touch(&cache, cx, cz, MGE_LOD_SIMPLE);
                }
            }
        }

        /* Chunk do jogador fixado enquanto ele esta dentro. */
        if (pinned_cx != cur_cx) {
            if (pinned_cx >= 0) {
                mge_chunk_cache_unpin(&cache, pinned_cx, cur_cz,
                                      MGE_LOD_DETAIL);
            }
            pinned_cx = cur_cx;
            mge_chunk_cache_pin(&cache, pinned_cx, cur_cz, MGE_LOD_DETAIL);
        }

        if (use_prefetch) {
            request_count = mge_chunk_prefetch_plan(
                &cache, &grid, viewer, velocity, 5.0f,
                DISCO_BYTES_PER_SECOND, DETAIL_BYTES, SIMPLE_BYTES,
                requests, MGE_PREFETCH_MAX);
        } else {
            /* Demanda reativa: so o que ja entrou no raio e falta. */
            for (cz = cur_cz - 4; cz <= cur_cz + 4; cz++) {
                for (cx = cur_cx - 4; cx <= cur_cx + 4; cx++) {
                    mge_prefetch_request request;
                    int pos;
                    if (mge_chunk_lod(&grid, cx, cz, viewer) !=
                        MGE_LOD_DETAIL) {
                        continue;
                    }
                    if (mge_chunk_cache_contains(&cache, cx, cz,
                                                 MGE_LOD_DETAIL)) {
                        continue;
                    }
                    request.cx = cx;
                    request.cz = cz;
                    request.lod = MGE_LOD_DETAIL;
                    request.priority =
                        mge_chunk_priority(&grid, cx, cz, viewer, velocity);
                    request.estimated_bytes = DETAIL_BYTES;
                    pos = request_count;
                    while (pos > 0 &&
                           requests[pos - 1].priority > request.priority) {
                        requests[pos] = requests[pos - 1];
                        pos--;
                    }
                    requests[pos] = request;
                    request_count++;
                }
            }
        }

        released = mge_prefetch_scheduler_release(&scheduler, requests,
                                                  request_count, NULL);
        for (i = 0; i < released; i++) {
            assert(mge_chunk_cache_insert(&cache, requests[i].cx,
                                          requests[i].cz, requests[i].lod,
                                          requests[i].estimated_bytes));
            if (requests[i].cx == pinned_cx && requests[i].cz == cur_cz &&
                requests[i].lod == MGE_LOD_DETAIL) {
                mge_chunk_cache_pin(&cache, pinned_cx, cur_cz,
                                    MGE_LOD_DETAIL);
            }
        }

        x += speed * dt;
        result.frames++;
    }

    result.evictions = cache.evictions;
    result.loaded_bytes = scheduler.released_bytes;
    return result;
}

static void test_simulation(void)
{
    sim_result demand = simulate(0);
    sim_result prefetch = simulate(1);

    printf("simulacao 200 chunks a 16 m/s, DISCO 2,75 MiB/s, cache 8 MiB:\n");
    printf("  sem prefetch: needed=%d misses=%d (apos warmup=%d) "
           "stall_frames=%d/%d evictions=%u loaded=%.2f MiB\n",
           demand.needed, demand.misses, demand.misses_after_warmup,
           demand.stall_frames, demand.frames, demand.evictions,
           (double)demand.loaded_bytes / (1024.0 * 1024.0));
    printf("  com prefetch: needed=%d misses=%d (apos warmup=%d) "
           "stall_frames=%d/%d evictions=%u loaded=%.2f MiB\n",
           prefetch.needed, prefetch.misses, prefetch.misses_after_warmup,
           prefetch.stall_frames, prefetch.frames, prefetch.evictions,
           (double)prefetch.loaded_bytes / (1024.0 * 1024.0));

    assert(demand.needed == prefetch.needed);
    assert(demand.needed > 1000);
    /* Bem menor: menos de 1/4 dos misses, e quase zero apos o warmup. */
    assert(prefetch.misses * 4 < demand.misses);
    assert(prefetch.misses_after_warmup * 20 < demand.misses_after_warmup);
    assert(prefetch.stall_frames * 4 < demand.stall_frames);
    /* Anti-thrash: prefetch le antes, nao le muito mais no total. */
    assert(prefetch.loaded_bytes < demand.loaded_bytes * 3u / 2u);
    printf("simulacao prefetch ok\n");
}

int main(void)
{
    test_lru_and_stats();
    test_pinned_and_budget();
    test_capacity();
    test_prefetch_plan();
    test_scheduler();
    test_simulation();
    printf("test_chunk_cache: todos ok\n");
    return 0;
}
