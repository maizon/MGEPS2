#include "mgeps2/chunk_cache.h"

#include <limits.h>
#include <math.h>
#include <stddef.h>

/*
 * Limites defensivos do prefetch: raio ou trajeto absurdos nao podem
 * virar um laco gigante num frame. Os valores reais sao muito menores
 * (DISCO: detalhe 110 m; horizonte de poucos segundos a velocidade de
 * veiculo anda centenas de metros).
 */
#define MGE_PREFETCH_MAX_RADIUS_M 8192.0f
#define MGE_PREFETCH_MAX_TRAVEL_M 8192.0f

static int find_entry(const mge_chunk_cache *cache, int cx, int cz, int lod)
{
    int i;
    for (i = 0; i < MGE_CHUNK_CACHE_MAX; i++) {
        const mge_chunk_cache_entry *entry = &cache->entries[i];
        if (entry->used && entry->cx == cx && entry->cz == cz &&
            entry->lod == lod) {
            return i;
        }
    }
    return -1;
}

/*
 * O relogio LRU e u32: antes de estourar, rebaixa last_used para a
 * ordem de uso (1 = mais antigo). Acontece uma vez a cada ~4 bilhoes
 * de usos, com no maximo 64 entradas para ordenar.
 */
static void renormalize_clock(mge_chunk_cache *cache)
{
    int order[MGE_CHUNK_CACHE_MAX];
    int n = 0;
    int i;
    int j;

    for (i = 0; i < MGE_CHUNK_CACHE_MAX; i++) {
        if (cache->entries[i].used) {
            order[n++] = i;
        }
    }
    for (i = 1; i < n; i++) {
        int idx = order[i];
        j = i - 1;
        while (j >= 0 &&
               cache->entries[order[j]].last_used >
                   cache->entries[idx].last_used) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = idx;
    }
    for (i = 0; i < n; i++) {
        cache->entries[order[i]].last_used = (uint32_t)(i + 1);
    }
    cache->clock = (uint32_t)n;
}

static void mark_used(mge_chunk_cache *cache, int index)
{
    if (cache->clock == 0xFFFFFFFFu) {
        renormalize_clock(cache);
    }
    cache->clock++;
    cache->entries[index].last_used = cache->clock;
}

/* Expulsa a entrada nao fixada menos recente (fora exclude). 1 se saiu. */
static int evict_lru(mge_chunk_cache *cache, int exclude)
{
    int i;
    int victim = -1;

    for (i = 0; i < MGE_CHUNK_CACHE_MAX; i++) {
        const mge_chunk_cache_entry *entry = &cache->entries[i];
        if (!entry->used || entry->pin_count > 0 || i == exclude) {
            continue;
        }
        if (victim < 0 ||
            entry->last_used < cache->entries[victim].last_used) {
            victim = i;
        }
    }
    if (victim < 0) {
        return 0;
    }
    cache->bytes_used -= cache->entries[victim].bytes;
    cache->entries[victim].used = 0;
    cache->entries[victim].bytes = 0;
    cache->entries[victim].pin_count = 0;
    cache->count--;
    cache->evictions++;
    return 1;
}

void mge_chunk_cache_init(mge_chunk_cache *cache, uint32_t budget_bytes)
{
    int i;
    if (cache == NULL) {
        return;
    }
    for (i = 0; i < MGE_CHUNK_CACHE_MAX; i++) {
        cache->entries[i].used = 0;
        cache->entries[i].bytes = 0;
        cache->entries[i].pin_count = 0;
        cache->entries[i].last_used = 0;
    }
    cache->count = 0;
    cache->budget_bytes = budget_bytes;
    cache->bytes_used = 0;
    cache->peak_bytes = 0;
    cache->clock = 0;
    cache->hits = 0;
    cache->misses = 0;
    cache->evictions = 0;
    cache->inserts = 0;
}

int mge_chunk_cache_insert(mge_chunk_cache *cache, int cx, int cz, int lod,
                           uint32_t bytes)
{
    int index;
    int i;
    uint32_t evictable_bytes = 0;
    int evictable_count = 0;
    uint64_t total_after;

    if (cache == NULL || bytes == 0 || bytes > cache->budget_bytes) {
        return 0;
    }

    index = find_entry(cache, cx, cz, lod);

    /*
     * Viabilidade antes de expulsar qualquer um: se os fixados nao
     * deixam espaco, o insert falha com o cache intacto.
     */
    for (i = 0; i < MGE_CHUNK_CACHE_MAX; i++) {
        const mge_chunk_cache_entry *entry = &cache->entries[i];
        if (entry->used && entry->pin_count == 0 && i != index) {
            evictable_bytes += entry->bytes;
            evictable_count++;
        }
    }
    total_after = (uint64_t)cache->bytes_used + bytes;
    if (index >= 0) {
        total_after -= cache->entries[index].bytes;
    }
    if (total_after - evictable_bytes > cache->budget_bytes) {
        return 0;
    }
    if (index < 0 && cache->count >= MGE_CHUNK_CACHE_MAX &&
        evictable_count == 0) {
        return 0;
    }

    /* Expulsa LRU ate caber em bytes e, se for entrada nova, em slot. */
    while (total_after > cache->budget_bytes ||
           (index < 0 && cache->count >= MGE_CHUNK_CACHE_MAX)) {
        uint32_t before = cache->bytes_used;
        if (!evict_lru(cache, index)) {
            return 0; /* nao deveria acontecer: viabilidade checada */
        }
        total_after -= before - cache->bytes_used;
    }

    if (index < 0) {
        for (i = 0; i < MGE_CHUNK_CACHE_MAX; i++) {
            if (!cache->entries[i].used) {
                index = i;
                break;
            }
        }
        cache->entries[index].cx = cx;
        cache->entries[index].cz = cz;
        cache->entries[index].lod = lod;
        cache->entries[index].pin_count = 0;
        cache->entries[index].used = 1;
        cache->entries[index].bytes = 0;
        cache->count++;
    }

    cache->bytes_used = cache->bytes_used - cache->entries[index].bytes + bytes;
    cache->entries[index].bytes = bytes;
    if (cache->bytes_used > cache->peak_bytes) {
        cache->peak_bytes = cache->bytes_used;
    }
    cache->inserts++;
    mark_used(cache, index);
    return 1;
}

mge_chunk_cache_entry *mge_chunk_cache_lookup(mge_chunk_cache *cache,
                                              int cx, int cz, int lod)
{
    int index;

    if (cache == NULL) {
        return NULL;
    }
    index = find_entry(cache, cx, cz, lod);
    if (index < 0) {
        cache->misses++;
        return NULL;
    }
    cache->hits++;
    mark_used(cache, index);
    return &cache->entries[index];
}

int mge_chunk_cache_contains(const mge_chunk_cache *cache, int cx, int cz,
                             int lod)
{
    if (cache == NULL) {
        return 0;
    }
    return find_entry(cache, cx, cz, lod) >= 0;
}

int mge_chunk_cache_touch(mge_chunk_cache *cache, int cx, int cz, int lod)
{
    int index;

    if (cache == NULL) {
        return 0;
    }
    index = find_entry(cache, cx, cz, lod);
    if (index < 0) {
        return 0;
    }
    mark_used(cache, index);
    return 1;
}

int mge_chunk_cache_pin(mge_chunk_cache *cache, int cx, int cz, int lod)
{
    int index;

    if (cache == NULL) {
        return 0;
    }
    index = find_entry(cache, cx, cz, lod);
    if (index < 0) {
        return 0;
    }
    /*
     * Satura em INT_MAX: pin sem unpin pareado (ex.: uma vez por
     * frame) estouraria int, viraria negativo e a entrada fixada
     * passaria a ser evictavel. Negativo corrompido volta ao
     * invariante antes de contar: pin sempre fixa de verdade.
     */
    if (cache->entries[index].pin_count < 0) {
        cache->entries[index].pin_count = 0;
    }
    if (cache->entries[index].pin_count < INT_MAX) {
        cache->entries[index].pin_count++;
    }
    return 1;
}

int mge_chunk_cache_unpin(mge_chunk_cache *cache, int cx, int cz, int lod)
{
    int index;

    if (cache == NULL) {
        return 0;
    }
    index = find_entry(cache, cx, cz, lod);
    if (index < 0) {
        return 0;
    }
    if (cache->entries[index].pin_count > 0) {
        cache->entries[index].pin_count--;
    } else {
        /* Nunca negativo, nem se o contador veio corrompido. */
        cache->entries[index].pin_count = 0;
    }
    return 1;
}

int mge_chunk_cache_evict_to_budget(mge_chunk_cache *cache)
{
    int evicted = 0;

    if (cache == NULL) {
        return 0;
    }
    while (cache->bytes_used > cache->budget_bytes) {
        if (!evict_lru(cache, -1)) {
            break; /* so sobrou fixado: pin vence orcamento */
        }
        evicted++;
    }
    return evicted;
}

int mge_chunk_cache_set_budget(mge_chunk_cache *cache, uint32_t budget_bytes)
{
    if (cache == NULL) {
        return 0;
    }
    cache->budget_bytes = budget_bytes;
    return mge_chunk_cache_evict_to_budget(cache);
}

/* Ordenacao do plano: urgencia, depois chave, para ser determinista. */
static int request_before(const mge_prefetch_request *a,
                          const mge_prefetch_request *b)
{
    if (a->priority != b->priority) {
        return a->priority < b->priority;
    }
    if (a->cx != b->cx) {
        return a->cx < b->cx;
    }
    if (a->cz != b->cz) {
        return a->cz < b->cz;
    }
    return a->lod < b->lod;
}

int mge_chunk_prefetch_plan(const mge_chunk_cache *cache,
                            const mge_world_grid *grid,
                            mge_vec3 viewer, mge_vec3 velocity,
                            float horizon_seconds,
                            uint32_t bytes_per_second,
                            uint32_t detail_bytes, uint32_t simple_bytes,
                            mge_prefetch_request *out, int out_capacity)
{
    mge_prefetch_request best[MGE_PREFETCH_MAX];
    int capacity;
    int count = 0;
    float detail_radius;
    float simple_radius;
    float travel_x;
    float travel_z;
    float travel_len;
    float end_x;
    float end_z;
    float speed;
    int min_cx;
    int min_cz;
    int max_cx;
    int max_cz;
    int cx;
    int cz;
    int i;
    uint64_t byte_cap;
    uint64_t cumulative = 0;
    int kept = 0;

    if (grid == NULL || out == NULL || out_capacity <= 0 ||
        grid->chunk_size <= 0.0f || grid->detail_radius < 0.0f ||
        grid->simple_radius < grid->detail_radius) {
        return 0;
    }

    capacity = out_capacity < MGE_PREFETCH_MAX ? out_capacity
                                               : MGE_PREFETCH_MAX;
    if (horizon_seconds < 0.0f) {
        horizon_seconds = 0.0f;
    }
    if (horizon_seconds > MGE_PREFETCH_MAX_HORIZON_SECONDS) {
        horizon_seconds = MGE_PREFETCH_MAX_HORIZON_SECONDS;
    }

    detail_radius = grid->detail_radius;
    simple_radius = grid->simple_radius;
    if (detail_radius > MGE_PREFETCH_MAX_RADIUS_M) {
        detail_radius = MGE_PREFETCH_MAX_RADIUS_M;
    }
    if (simple_radius > MGE_PREFETCH_MAX_RADIUS_M) {
        simple_radius = MGE_PREFETCH_MAX_RADIUS_M;
    }

    travel_x = velocity.x * horizon_seconds;
    travel_z = velocity.z * horizon_seconds;
    travel_len = sqrtf(travel_x * travel_x + travel_z * travel_z);
    if (travel_len > MGE_PREFETCH_MAX_TRAVEL_M) {
        float scale = MGE_PREFETCH_MAX_TRAVEL_M / travel_len;
        travel_x *= scale;
        travel_z *= scale;
        travel_len = MGE_PREFETCH_MAX_TRAVEL_M;
    }
    end_x = viewer.x + travel_x;
    end_z = viewer.z + travel_z;
    speed = sqrtf(velocity.x * velocity.x + velocity.z * velocity.z);

    /* Caixa de chunks que a capsula do trajeto pode alcancar. */
    mge_chunk_coords(grid,
                     (viewer.x < end_x ? viewer.x : end_x) - simple_radius,
                     (viewer.z < end_z ? viewer.z : end_z) - simple_radius,
                     &min_cx, &min_cz);
    mge_chunk_coords(grid,
                     (viewer.x > end_x ? viewer.x : end_x) + simple_radius,
                     (viewer.z > end_z ? viewer.z : end_z) + simple_radius,
                     &max_cx, &max_cz);

    for (cz = min_cz; cz <= max_cz; cz++) {
        for (cx = min_cx; cx <= max_cx; cx++) {
            float center_x = (cx + 0.5f) * grid->chunk_size;
            float center_z = (cz + 0.5f) * grid->chunk_size;
            float rel_x = center_x - viewer.x;
            float rel_z = center_z - viewer.z;
            float t = 0.0f;
            float closest_x;
            float closest_z;
            float dist_sq;
            int lod;
            mge_prefetch_request request;
            int pos;

            /* So a frente: atras, no maximo um chunk de margem. */
            if (speed > 0.01f) {
                float ahead = (rel_x * velocity.x + rel_z * velocity.z) / speed;
                if (ahead < -grid->chunk_size) {
                    continue;
                }
            }

            /* Distancia do centro ao segmento viewer -> fim do horizonte. */
            if (travel_len > 0.001f) {
                t = (rel_x * travel_x + rel_z * travel_z) /
                    (travel_len * travel_len);
                if (t < 0.0f) {
                    t = 0.0f;
                }
                if (t > 1.0f) {
                    t = 1.0f;
                }
            }
            closest_x = viewer.x + travel_x * t;
            closest_z = viewer.z + travel_z * t;
            dist_sq = (center_x - closest_x) * (center_x - closest_x) +
                      (center_z - closest_z) * (center_z - closest_z);

            if (dist_sq <= detail_radius * detail_radius) {
                lod = MGE_LOD_DETAIL;
            } else if (dist_sq <= simple_radius * simple_radius) {
                lod = MGE_LOD_SIMPLE;
            } else {
                continue;
            }

            /* Ja residente no LOD pedido (ou melhor) nao entra de novo. */
            if (mge_chunk_cache_contains(cache, cx, cz, lod)) {
                continue;
            }
            if (lod == MGE_LOD_SIMPLE &&
                mge_chunk_cache_contains(cache, cx, cz, MGE_LOD_DETAIL)) {
                continue;
            }

            request.cx = cx;
            request.cz = cz;
            request.lod = lod;
            request.priority =
                mge_chunk_priority(grid, cx, cz, viewer, velocity);
            if (lod == MGE_LOD_SIMPLE) {
                /* Detalhe sempre passa na frente do anel simples. */
                request.priority += simple_radius;
            }
            request.estimated_bytes =
                lod == MGE_LOD_DETAIL ? detail_bytes : simple_bytes;

            /* Insere ordenado mantendo so os `capacity` mais urgentes. */
            if (count >= capacity &&
                !request_before(&request, &best[count - 1])) {
                continue;
            }
            pos = count < capacity ? count : capacity - 1;
            while (pos > 0 && request_before(&request, &best[pos - 1])) {
                best[pos] = best[pos - 1];
                pos--;
            }
            best[pos] = request;
            if (count < capacity) {
                count++;
            }
        }
    }

    /*
     * Admission anti-thrash + teto de banda, na ordem de urgencia
     * (detalhe antes do simples): nao planeja mais do que o cache
     * comporta (contando todos os residentes; descontar obsoleto
     * cria espaco fantasma e gira o conjunto desejado em loop de
     * recarga) nem mais do que a midia entrega no horizonte.
     */
    byte_cap = horizon_seconds > 0.0f
                   ? (uint64_t)((double)bytes_per_second * horizon_seconds)
                   : 0xFFFFFFFFFFFFFFFFull;
    {
        uint64_t occupied_bytes = 0;
        uint64_t occupied_simple_bytes = 0;
        uint64_t planned_detail_bytes = 0;
        int occupied_count = 0;
        int occupied_simple_count = 0;
        int planned_detail_count = 0;

        if (cache != NULL) {
            for (i = 0; i < MGE_CHUNK_CACHE_MAX; i++) {
                const mge_chunk_cache_entry *entry = &cache->entries[i];

                if (!entry->used) {
                    continue;
                }
                occupied_bytes += entry->bytes;
                occupied_count++;
                if (entry->lod == MGE_LOD_SIMPLE && entry->pin_count == 0) {
                    occupied_simple_bytes += entry->bytes;
                    occupied_simple_count++;
                }
            }
        }

        for (i = 0; i < count; i++) {
            /*
             * So o primeiro detalhe fura os tetos (necessidade real).
             * Simples forcado todo frame expulsaria outro simples e
             * recarregaria em loop saturando a banda.
             */
            int urgent_detail = best[i].lod == MGE_LOD_DETAIL &&
                                planned_detail_count == 0;
            if (!urgent_detail) {
                uint64_t occupied;
                int occupied_n;
                uint64_t planned;
                int planned_n;

                if (cumulative + best[i].estimated_bytes > byte_cap) {
                    break;
                }
                /*
                 * Detalhe pode deslocar simples residente na conta
                 * (o LRU expulsa o simples); simples so usa a sobra.
                 */
                if (best[i].lod == MGE_LOD_DETAIL) {
                    occupied = occupied_bytes - occupied_simple_bytes;
                    occupied_n = occupied_count - occupied_simple_count;
                    planned = planned_detail_bytes;
                    planned_n = planned_detail_count;
                } else {
                    occupied = occupied_bytes;
                    occupied_n = occupied_count;
                    planned = cumulative;
                    planned_n = kept;
                }
                if (cache != NULL &&
                    (occupied + planned + best[i].estimated_bytes >
                         cache->budget_bytes ||
                     occupied_n + planned_n >= MGE_CHUNK_CACHE_MAX)) {
                    continue; /* sem espaco neste frame; tenta o proximo */
                }
            }
            cumulative += best[i].estimated_bytes;
            if (best[i].lod == MGE_LOD_DETAIL) {
                planned_detail_bytes += best[i].estimated_bytes;
                planned_detail_count++;
            }
            out[kept++] = best[i];
        }
    }
    return kept;
}

uint32_t mge_chunk_prefetch_frame_budget(uint32_t bytes_per_second, int fps)
{
    if (fps <= 0) {
        return 0;
    }
    return bytes_per_second / (uint32_t)fps;
}

int mge_chunk_prefetch_fit_count(const mge_prefetch_request *requests,
                                 int count, uint32_t budget_bytes,
                                 uint32_t *out_bytes)
{
    uint64_t total = 0;
    int i;

    if (out_bytes != NULL) {
        *out_bytes = 0;
    }
    if (requests == NULL || count <= 0) {
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (total + requests[i].estimated_bytes > budget_bytes) {
            break;
        }
        total += requests[i].estimated_bytes;
    }
    if (out_bytes != NULL) {
        *out_bytes = (uint32_t)total;
    }
    return i;
}

void mge_prefetch_scheduler_init(mge_prefetch_scheduler *scheduler,
                                 uint32_t frame_budget_bytes)
{
    if (scheduler == NULL) {
        return;
    }
    scheduler->frame_budget_bytes = frame_budget_bytes;
    scheduler->credit_bytes = 0;
    scheduler->frames = 0;
    scheduler->released_count = 0;
    scheduler->released_bytes = 0;
}

int mge_prefetch_scheduler_release(mge_prefetch_scheduler *scheduler,
                                   const mge_prefetch_request *requests,
                                   int count, uint32_t *out_bytes)
{
    uint32_t released_bytes = 0;
    int released;

    if (out_bytes != NULL) {
        *out_bytes = 0;
    }
    if (scheduler == NULL || requests == NULL || count <= 0) {
        return 0; /* sem pedido pendente, credito nao acumula */
    }

    scheduler->frames++;
    if (scheduler->credit_bytes >
        0xFFFFFFFFu - scheduler->frame_budget_bytes) {
        scheduler->credit_bytes = 0xFFFFFFFFu;
    } else {
        scheduler->credit_bytes += scheduler->frame_budget_bytes;
    }

    released = mge_chunk_prefetch_fit_count(requests, count,
                                            scheduler->credit_bytes,
                                            &released_bytes);
    scheduler->credit_bytes -= released_bytes;
    scheduler->released_count += (uint32_t)released;
    scheduler->released_bytes += released_bytes;
    if (out_bytes != NULL) {
        *out_bytes = released_bytes;
    }
    return released;
}
