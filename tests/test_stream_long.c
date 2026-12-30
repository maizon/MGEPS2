/*
 * Simulacao longa deterministica de streaming no perfil DISCO honesto.
 *
 * Perfil (chunk_io.h): vazao sustentada de 2,75 MiB/s, raio de
 * detalhe de 110 m, orcamento de leitura de 32 KiB por frame a
 * 60 Hz. O scheduler de credito (chunk_cache.h) recebe exatamente
 * esses 32 KiB/frame, ou seja, o teto efetivo de streaming e
 * 32 KiB * 60 = 1,875 MiB/s; o resto da vazao fica para audio/FMV
 * e variacao da rede. Chunk de detalhe de 128 KiB, simples de
 * 32 KiB, cache de 8 MiB (capacidade de 64 entradas), grade de
 * chunks de 32 m, horizonte de prefetch de 3 s.
 *
 * Tres cenarios:
 *   1. Trajeto base longo: 9 trechos de 60 s com curvas de 45 graus
 *      e velocidades de 12 a 24 m/s (43 a 86 km/h), virada limitada
 *      a 0,35 rad/s e aceleracao a 6 m/s2. Prova: zero miss e zero
 *      stall depois do warmup de 15 s.
 *   2. Varredura de velocidade em reta: acha o ponto de quebra.
 *      A teoria diz onde: demanda de detalhe = largura do disco
 *      (2 * 110 m) * velocidade / area do chunk * bytes do chunk;
 *      igualando a 1,875 MiB/s, v_max ~= 69,8 m/s. A simulacao
 *      confirma o penhasco entre 68 (ok) e 72 m/s (quebra total).
 *   3. Teleporte de 2,5 km no meio do trajeto: o prefetch nao tem
 *      como prever; mede misses, stalls e tempo de recuperacao.
 *
 * Definicoes: miss = chunk que entra no raio de detalhe sem estar
 * residente (pop-in); stall = frame com algum chunk de detalhe do
 * disco visivel faltando. Padrao de uso que a simulacao segue (e
 * que importa): a cada frame, tocar o conjunto desejado da capsula
 * em ordem crescente de urgencia e o disco visivel POR ULTIMO, para
 * o LRU expulsar o que ficou para tras, nunca o que esta na tela.
 * Tocar em ordem arbitraria (ex.: ordem dos slots) faz o cache
 * expulsar chunk visivel e o streaming entra em thrash saturando
 * a banda: foi medido nesta frente antes de corrigir a ordem.
 */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/chunk_cache.h"
#include "mgeps2/chunk_io.h"
#include "mgeps2/math3d.h"

#define DISCO_BYTES_PER_SECOND (11u * 1024u * 1024u / 4u) /* 2,75 MiB/s */
#define FRAME_BUDGET_BYTES (32u * 1024u)                /* perfil DISCO */
#define DETAIL_BYTES (128u * 1024u)
#define SIMPLE_BYTES (32u * 1024u)
#define CACHE_BUDGET_BYTES (8u * 1024u * 1024u)
#define HORIZON_SECONDS 3.0f
#define WARMUP_FRAMES (15 * 60)
#define FPS 60
#define PI 3.141592653589793

typedef struct {
    double duration_s;
    double target_speed;   /* m/s */
    double target_heading; /* graus, 0 = leste, 90 = norte */
} segment;

typedef struct {
    long frames;
    long needed_detail;
    long misses_detail;
    long misses_after_warmup;
    long stall_frames;
    long stall_after_warmup;
    long needed_simple;
    long misses_simple;
    long max_missing_detail;
    long misses_after_event;
    long stall_after_event;
    long recovery_frames; /* -1 se nao houve evento/recuperacao */
    uint64_t loaded_bytes;
    uint32_t evictions;
    uint32_t peak_cache_bytes;
    double distance_m;
} sim_result;

/* Visto pela primeira vez, por coordenada (cx,cz em [-800,800]). */
static unsigned char seen_detail[1601][1601];
static unsigned char seen_simple[1601][1601];

static int seen_mark(unsigned char seen[1601][1601], int cx, int cz)
{
    int x = cx + 800;
    int z = cz + 800;

    if (x < 0 || x >= 1601 || z < 0 || z >= 1601) {
        return 1; /* fora do mapa do teste: nao conta */
    }
    if (seen[x][z]) {
        return 1;
    }
    seen[x][z] = 1;
    return 0;
}

static double clamp_step(double delta, double max_step)
{
    if (delta > max_step) {
        return max_step;
    }
    if (delta < -max_step) {
        return -max_step;
    }
    return delta;
}

/*
 * Toca os residentes da capsula do horizonte, do menos urgente
 * para o mais urgente (prioridade maior primeiro; simples antes
 * de detalhe na mesma coordenada), para o LRU expulsar nessa
 * ordem. O disco visivel e tocado depois, por ultimo.
 */
static void touch_capsule(mge_chunk_cache *cache, const mge_world_grid *grid,
                          mge_vec3 viewer, mge_vec3 velocity)
{
    int index[MGE_CHUNK_CACHE_MAX];
    float priority[MGE_CHUNK_CACHE_MAX];
    int count = 0;
    int i;
    double end_x = viewer.x + velocity.x * HORIZON_SECONDS;
    double end_z = viewer.z + velocity.z * HORIZON_SECONDS;
    double seg_x = end_x - viewer.x;
    double seg_z = end_z - viewer.z;
    double seg_len_sq = seg_x * seg_x + seg_z * seg_z;

    for (i = 0; i < MGE_CHUNK_CACHE_MAX; i++) {
        double center_x;
        double center_z;
        double t;
        double dx;
        double dz;

        if (!cache->entries[i].used) {
            continue;
        }
        center_x = (cache->entries[i].cx + 0.5) * grid->chunk_size;
        center_z = (cache->entries[i].cz + 0.5) * grid->chunk_size;
        t = seg_len_sq > 0.0
                ? ((center_x - viewer.x) * seg_x +
                   (center_z - viewer.z) * seg_z) /
                      seg_len_sq
                : 0.0;
        if (t < 0.0) {
            t = 0.0;
        }
        if (t > 1.0) {
            t = 1.0;
        }
        dx = center_x - (viewer.x + seg_x * t);
        dz = center_z - (viewer.z + seg_z * t);
        if (dx * dx + dz * dz >
            (double)grid->simple_radius * grid->simple_radius) {
            continue;
        }
        index[count] = i;
        priority[count] = mge_chunk_priority(grid, cache->entries[i].cx,
                                             cache->entries[i].cz, viewer,
                                             velocity);
        count++;
    }
    for (i = 1; i < count; i++) {
        int item = index[i];
        float item_priority = priority[i];
        int pos = i - 1;

        while (pos >= 0 &&
               (priority[pos] < item_priority ||
                (priority[pos] == item_priority &&
                 cache->entries[index[pos]].lod <
                     cache->entries[item].lod))) {
            index[pos + 1] = index[pos];
            priority[pos + 1] = priority[pos];
            pos--;
        }
        index[pos + 1] = item;
        priority[pos + 1] = item_priority;
    }
    for (i = 0; i < count; i++) {
        mge_chunk_cache_touch(cache, cache->entries[index[i]].cx,
                              cache->entries[index[i]].cz,
                              cache->entries[index[i]].lod);
    }
}

static sim_result simulate(const segment *segments, int segment_count,
                           long teleport_frame, double teleport_dx,
                           double teleport_dz)
{
    mge_world_grid grid;
    mge_chunk_cache cache;
    mge_prefetch_scheduler scheduler;
    sim_result result;
    double x = 16.0;
    double z = 16.0;
    double heading = 0.0;
    double speed = segments[0].target_speed;
    double segment_time = 0.0;
    const double dt = 1.0 / FPS;
    int segment_index = 0;
    int pinned_cx = 100000;
    int pinned_cz = 100000;
    long frame = 0;

    grid.chunk_size = 32.0f;
    grid.detail_radius = 110.0f; /* raio DISCO */
    grid.simple_radius = 220.0f;
    mge_chunk_cache_init(&cache, CACHE_BUDGET_BYTES);
    mge_prefetch_scheduler_init(&scheduler, FRAME_BUDGET_BYTES);
    memset(seen_detail, 0, sizeof(seen_detail));
    memset(seen_simple, 0, sizeof(seen_simple));
    memset(&result, 0, sizeof(result));
    result.recovery_frames = -1;

    while (segment_index < segment_count) {
        mge_vec3 viewer;
        mge_vec3 velocity;
        mge_prefetch_request requests[MGE_PREFETCH_MAX];
        int request_count;
        int released;
        int cur_cx;
        int cur_cz;
        int cx;
        int cz;
        int i;
        long missing_detail = 0;
        double target_heading;
        double heading_delta;

        if (frame == teleport_frame) {
            x += teleport_dx;
            z += teleport_dz;
        }

        /* Curva e aceleracao limitadas, como um veiculo de verdade. */
        target_heading =
            segments[segment_index].target_heading * PI / 180.0;
        heading_delta = target_heading - heading;
        while (heading_delta > PI) {
            heading_delta -= 2.0 * PI;
        }
        while (heading_delta < -PI) {
            heading_delta += 2.0 * PI;
        }
        heading += clamp_step(heading_delta, 0.35 * dt);
        speed += clamp_step(segments[segment_index].target_speed - speed,
                            6.0 * dt);
        viewer = mge_vec3_make((float)x, 0.0f, (float)z);
        velocity = mge_vec3_make((float)(cos(heading) * speed), 0.0f,
                                 (float)(sin(heading) * speed));
        mge_chunk_coords(&grid, (float)x, (float)z, &cur_cx, &cur_cz);

        /* Necessarios agora: disco de detalhe e anel simples. */
        for (cz = cur_cz - 7; cz <= cur_cz + 7; cz++) {
            for (cx = cur_cx - 7; cx <= cur_cx + 7; cx++) {
                mge_lod lod = mge_chunk_lod(&grid, cx, cz, viewer);

                if (lod == MGE_LOD_DETAIL) {
                    if (!seen_mark(seen_detail, cx, cz)) {
                        result.needed_detail++;
                        if (!mge_chunk_cache_contains(&cache, cx, cz,
                                                      MGE_LOD_DETAIL)) {
                            result.misses_detail++;
                            if (frame >= WARMUP_FRAMES) {
                                result.misses_after_warmup++;
                            }
                            if (teleport_frame >= 0 &&
                                frame >= teleport_frame) {
                                result.misses_after_event++;
                            }
                        }
                    }
                    if (!mge_chunk_cache_contains(&cache, cx, cz,
                                                  MGE_LOD_DETAIL)) {
                        missing_detail++;
                    }
                } else if (lod == MGE_LOD_SIMPLE) {
                    if (!seen_mark(seen_simple, cx, cz)) {
                        result.needed_simple++;
                        if (!mge_chunk_cache_contains(&cache, cx, cz,
                                                      MGE_LOD_SIMPLE) &&
                            !mge_chunk_cache_contains(&cache, cx, cz,
                                                      MGE_LOD_DETAIL)) {
                            result.misses_simple++;
                        }
                    }
                }
            }
        }
        if (missing_detail > 0) {
            result.stall_frames++;
            if (frame >= WARMUP_FRAMES) {
                result.stall_after_warmup++;
            }
            if (teleport_frame >= 0 && frame >= teleport_frame) {
                result.stall_after_event++;
            }
            if (missing_detail > result.max_missing_detail) {
                result.max_missing_detail = missing_detail;
            }
        } else if (teleport_frame >= 0 && frame > teleport_frame &&
                   result.recovery_frames < 0) {
            result.recovery_frames = frame - teleport_frame;
        }

        /* Conjunto desejado no LRU; disco visivel por ultimo. */
        touch_capsule(&cache, &grid, viewer, velocity);
        for (cz = cur_cz - 4; cz <= cur_cz + 4; cz++) {
            for (cx = cur_cx - 4; cx <= cur_cx + 4; cx++) {
                if (mge_chunk_lod(&grid, cx, cz, viewer) ==
                    MGE_LOD_DETAIL) {
                    mge_chunk_cache_touch(&cache, cx, cz, MGE_LOD_DETAIL);
                }
            }
        }

        /* Chunk do jogador fixado enquanto ele esta dentro. */
        if (pinned_cx != cur_cx || pinned_cz != cur_cz) {
            if (pinned_cx != 100000) {
                mge_chunk_cache_unpin(&cache, pinned_cx, pinned_cz,
                                      MGE_LOD_DETAIL);
            }
            pinned_cx = cur_cx;
            pinned_cz = cur_cz;
            mge_chunk_cache_pin(&cache, pinned_cx, pinned_cz,
                                MGE_LOD_DETAIL);
        }

        request_count = mge_chunk_prefetch_plan(
            &cache, &grid, viewer, velocity, HORIZON_SECONDS,
            DISCO_BYTES_PER_SECOND, DETAIL_BYTES, SIMPLE_BYTES, requests,
            MGE_PREFETCH_MAX);
        released = mge_prefetch_scheduler_release(&scheduler, requests,
                                                  request_count, NULL);
        for (i = 0; i < released; i++) {
            assert(mge_chunk_cache_insert(&cache, requests[i].cx,
                                          requests[i].cz, requests[i].lod,
                                          requests[i].estimated_bytes));
            if (requests[i].cx == pinned_cx &&
                requests[i].cz == pinned_cz &&
                requests[i].lod == MGE_LOD_DETAIL) {
                mge_chunk_cache_pin(&cache, pinned_cx, pinned_cz,
                                    MGE_LOD_DETAIL);
            }
        }

        /* Invariantes em todo frame, nao so no fim. */
        assert(scheduler.released_bytes <=
               (uint64_t)scheduler.frames * FRAME_BUDGET_BYTES);
        assert(cache.bytes_used <= CACHE_BUDGET_BYTES);
        assert(cache.count <= MGE_CHUNK_CACHE_MAX);

        x += cos(heading) * speed * dt;
        z += sin(heading) * speed * dt;
        result.distance_m += speed * dt;
        frame++;
        segment_time += dt;
        if (segment_time >= segments[segment_index].duration_s) {
            segment_time = 0.0;
            segment_index++;
        }
    }

    result.frames = frame;
    result.loaded_bytes = scheduler.released_bytes;
    result.evictions = cache.evictions;
    result.peak_cache_bytes = cache.peak_bytes;
    return result;
}

static void print_result(const char *label, const sim_result *result)
{
    double seconds = (double)result->frames / FPS;

    printf("%s: frames=%ld dist=%.0f m needed=%ld misses=%ld "
           "(warmup+ %ld) stall=%ld (warmup+ %ld) simples=%ld/%ld "
           "loaded=%.1f MiB (%.2f MiB/s) evict=%u pico_cache=%.2f MiB\n",
           label, result->frames, result->distance_m,
           result->needed_detail, result->misses_detail,
           result->misses_after_warmup, result->stall_frames,
           result->stall_after_warmup, result->misses_simple,
           result->needed_simple,
           (double)result->loaded_bytes / (1024.0 * 1024.0),
           (double)result->loaded_bytes / (1024.0 * 1024.0) / seconds,
           result->evictions,
           (double)result->peak_cache_bytes / (1024.0 * 1024.0));
}

static void test_base_route(void)
{
    /* 9 trechos de 60 s: curvas de 45 graus, 12 a 24 m/s. */
    static const segment route[] = {
        {60.0, 12.0, 0.0},   {60.0, 16.0, 45.0},  {60.0, 20.0, 90.0},
        {60.0, 14.0, 135.0}, {60.0, 24.0, 180.0}, {60.0, 16.0, 225.0},
        {60.0, 20.0, 270.0}, {60.0, 12.0, 315.0}, {60.0, 18.0, 0.0}
    };
    sim_result result = simulate(route, 9, -1, 0.0, 0.0);
    double avg_mib_s = (double)result.loaded_bytes / (1024.0 * 1024.0) /
                       ((double)result.frames / FPS);

    print_result("trajeto base 540 s, curvas, 12-24 m/s", &result);
    assert(result.frames > 32000);
    assert(result.distance_m > 9000.0);
    assert(result.needed_detail > 1500);
    /* O limite provado: depois do warmup, nenhum pop-in nem stall. */
    assert(result.misses_after_warmup == 0);
    assert(result.stall_after_warmup == 0);
    /* E com folga de banda: menos de 1/3 do teto de 1,875 MiB/s. */
    assert(avg_mib_s < 0.60);
    /*
     * Limitacao honesta medida: o anel simples (110-220 m) quase
     * nunca esta residente quando o chunk entra nele. A admissao
     * anti-thrash do plano reserva a capacidade do cache (64
     * entradas) para o detalhe e a capsula a frente; o simples so
     * usa sobra, e sobra quase nao existe. Detalhe protegido,
     * fundo distante com pop-in: e o preco atual do desenho.
     */
    assert(result.misses_simple > result.needed_simple / 2);
    assert(result.peak_cache_bytes <= CACHE_BUDGET_BYTES);
    printf("trajeto base ok (warmup custou %ld frames de stall)\n",
           result.stall_frames);
}

static void test_speed_sweep(void)
{
    static const double speeds[] = {12.0, 20.0, 24.0, 32.0, 48.0,
                                    64.0, 68.0, 72.0, 80.0};
    /* v_max teorico: demanda de detalhe = teto de streaming. */
    double v_max = (double)FRAME_BUDGET_BYTES * FPS * 32.0 * 32.0 /
                   (2.0 * 110.0 * DETAIL_BYTES);
    int i;

    printf("v_max teorico (detalhe) = %.1f m/s (%.0f km/h)\n", v_max,
           v_max * 3.6);
    assert(v_max > 68.0 && v_max < 72.0);

    for (i = 0; i < 9; i++) {
        segment straight = {60.0, speeds[i], 0.0};
        sim_result result = simulate(&straight, 1, -1, 0.0, 0.0);
        char label[64];

        snprintf(label, sizeof(label), "reta 60 s a %.0f m/s",
                 speeds[i]);
        print_result(label, &result);
        if (speeds[i] <= 68.0) {
            assert(result.misses_after_warmup == 0);
            assert(result.stall_after_warmup == 0);
        } else {
            /* Acima do teto, quebra total e honesta: stall em
             * praticamente todo frame depois do warmup. */
            assert(result.misses_after_warmup > 100);
            assert(result.stall_after_warmup > 2000);
        }
    }
    printf("varredura de velocidade ok (penhasco entre 68 e 72 m/s)\n");
}

static void test_teleport(void)
{
    static const segment route[] = {{60.0, 16.0, 0.0}};
    sim_result first = simulate(route, 1, 30 * FPS, 2000.0, 1500.0);
    sim_result second = simulate(route, 1, 30 * FPS, 2000.0, 1500.0);

    print_result("teleporte 2,5 km aos 30 s", &first);
    printf("teleporte: misses apos=%ld stall apos=%ld recuperacao=%ld "
           "frames (%.1f s) max_faltando=%ld\n",
           first.misses_after_event, first.stall_after_event,
           first.recovery_frames,
           (double)first.recovery_frames / FPS,
           first.max_missing_detail);

    /* Teleporte nao tem prefetch que salve: quebra, mas recupera
     * em segundos, nao em minutos. */
    assert(first.misses_after_event >= 40);
    assert(first.stall_after_event > 100);
    assert(first.stall_after_event < 900);
    assert(first.recovery_frames > 100);
    assert(first.recovery_frames < 900);

    /* Determinismo: mesma entrada, mesmos numeros, bit a bit. */
    assert(first.frames == second.frames);
    assert(first.needed_detail == second.needed_detail);
    assert(first.misses_detail == second.misses_detail);
    assert(first.stall_frames == second.stall_frames);
    assert(first.loaded_bytes == second.loaded_bytes);
    assert(first.evictions == second.evictions);
    printf("teleporte + determinismo ok\n");
}

int main(void)
{
    test_base_route();
    test_speed_sweep();
    test_teleport();
    printf("test_stream_long: todos ok\n");
    return 0;
}
