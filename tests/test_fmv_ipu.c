/*
 * Testes do modelo FMV/IPU (fmv_ipu.h): orcamento de bits no perfil
 * DISCO honesto, GOP modelado, conversao YUV->RGB565, maquina de
 * estados de decode por macroblocos com double buffer, drop/hold/
 * skip por sincronia A/V e degradacao honesta sob relogio de audio
 * com skew, decode lento e midia faminta.
 *
 * Isto nao prova decoder MPEG-2 nem IPU real: prova que o plano de
 * orcamento/estados fecha no host. Ver docs/FMV_CUTSCENES.md.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/fmv.h"
#include "mgeps2/fmv_ipu.h"

/* Perfil DISCO honesto: 2,75 MiB/s sustentados (chunk_io.h). */
#define DISCO_BYTES_PER_SECOND (11u * 1024u * 1024u / 4u)
#define FRAME_DT_US 33333u /* 30 fps */

static mge_ipu_pipeline pipe; /* grande: estatico, nao na pilha */

static mge_ipu_config base_config(void)
{
    mge_ipu_config config;

    memset(&config, 0, sizeof(config));
    /* Alvo do plano: video ~14 Mbps + audio ~0,2 Mbps (docs). */
    config.track.video_bps = 14000000u;
    config.track.audio_bps = 192000u;
    config.track.width = 720;
    config.track.height = 480;
    config.track.fps_x100 = 3000;
    config.budget_bytes_per_second = DISCO_BYTES_PER_SECOND;
    config.margin_permille = MGE_FMV_DEFAULT_MARGIN_PERMILLE; /* 20% */
    config.mb_capacity_per_second = 60000u; /* assumido, provar no alvo */
    config.input_capacity_bytes = 1024u * 1024u;
    config.prebuffer_ms = 250;
    config.sync_tolerance_us = MGE_IPU_DEFAULT_SYNC_TOLERANCE_US;
    config.audio_rate_permille = 1000;
    config.total_frames = 1800; /* 60 s a 30 fps */
    return config;
}

static void test_budget_math(void)
{
    mge_ipu_config config = base_config();
    const mge_fmv_track *track = &config.track;
    uint32_t usable = mge_ipu_usable_bits_per_frame(
        track, DISCO_BYTES_PER_SECOND, MGE_FMV_DEFAULT_MARGIN_PERMILLE);
    uint32_t avg = mge_ipu_avg_frame_bits(track);

    /* Geometria de macroblocos 16x16 em 720x480. */
    assert(mge_ipu_macroblocks_x(720) == 45);
    assert(mge_ipu_macroblocks_y(480) == 30);
    assert(mge_ipu_macroblocks_total(720, 480) == 1350);
    assert(mge_ipu_yuv420_bytes(720, 480) == 518400u);
    assert(mge_ipu_rgb565_bytes(720, 480) == 691200u);
    /* Double buffer cheio: 2,31 MiB de RAM so de frames. */
    assert(mge_ipu_double_buffer_bytes(720, 480) == 2419200u);
    assert(mge_ipu_frame_duration_us(track) == 33333u);

    /*
     * Orcamento: 2,75 MiB/s * 8 * 0,8 = 18.454.937 bps utilizaveis;
     * por quadro a 30 fps = 615.164 bits. A faixa pede
     * 14.192.000/30 = 473.066 bits medios: cabe com folga.
     */
    assert(mge_fmv_usable_bps(DISCO_BYTES_PER_SECOND,
                              MGE_FMV_DEFAULT_MARGIN_PERMILLE) ==
           18454937u);
    assert(usable == 18454937u * 100u / 3000u);
    assert(avg == 14192000u * 100u / 3000u);
    assert(avg < usable);
    assert(mge_fmv_track_fits(track, DISCO_BYTES_PER_SECOND,
                              MGE_FMV_DEFAULT_MARGIN_PERMILLE));

    /* Bits por macrobloco e taxa de macroblocos exigida. */
    assert(mge_ipu_bits_per_macroblock_x1000(track) ==
           (14000000u * 100u / 3000u) * 1000u / 1350u);
    assert(mge_ipu_mb_rate_needed(track) == 40500u);
    assert(mge_ipu_capacity_headroom_permille(&config) ==
           60000u * 1000u / 40500u); /* 1481: 48% de folga assumida */

    printf("orcamento: utilizavel=%u bits/quadro media=%u "
           "bits/MB=%.1f MB/s exigido=%u folga=%u/1000\n",
           usable, avg,
           (double)mge_ipu_bits_per_macroblock_x1000(track) / 1000.0,
           mge_ipu_mb_rate_needed(track),
           mge_ipu_capacity_headroom_permille(&config));
    printf("budget math ok\n");
}

static void test_validation(void)
{
    mge_ipu_config config = base_config();

    assert(mge_ipu_validate_config(&config) == MGE_IPU_OK);
    assert(mge_ipu_validate_config(NULL) == MGE_IPU_ERR_NULL);

    config.track.width = 700; /* nao multiplo de 16 */
    assert(mge_ipu_validate_config(&config) == MGE_IPU_ERR_DIMENSIONS);
    config = base_config();
    config.track.width = 736; /* multiplo de 16, acima do IPU */
    assert(mge_ipu_validate_config(&config) == MGE_IPU_ERR_DIMENSIONS);
    config = base_config();
    config.track.fps_x100 = 0;
    assert(mge_ipu_validate_config(&config) == MGE_IPU_ERR_FPS);
    config = base_config();
    config.track.video_bps = 20000000u; /* 20 Mbps nao cabe no DISCO */
    assert(mge_ipu_validate_config(&config) ==
           MGE_IPU_ERR_BITRATE_BUDGET);
    config = base_config();
    config.input_capacity_bytes = 64u * 1024u; /* menor que o pico I */
    assert(mge_ipu_validate_config(&config) == MGE_IPU_ERR_BUFFER);
    config = base_config();
    config.prebuffer_ms = 5000; /* pre-buffer maior que o buffer */
    assert(mge_ipu_validate_config(&config) == MGE_IPU_ERR_BUFFER);
    config = base_config();
    config.mb_capacity_per_second = 0;
    assert(mge_ipu_validate_config(&config) == MGE_IPU_ERR_CONFIG);

    /* Init invalido cai em ERROR com o motivo, sem tocar em nada. */
    config = base_config();
    config.track.height = 482;
    assert(mge_ipu_init(&pipe, &config) == MGE_IPU_ERR_DIMENSIONS);
    assert(pipe.state == MGE_IPU_ERROR);
    assert(mge_ipu_feed(&pipe, 1000) == 0);
    assert(mge_ipu_tick(&pipe, FRAME_DT_US, 1000) == MGE_IPU_ERROR);
    printf("validacao ok\n");
}

static void test_gop_model(void)
{
    mge_ipu_config config = base_config();
    const mge_fmv_track *track = &config.track;
    uint32_t i_frame = mge_ipu_modeled_frame_bytes(track, 0);
    uint32_t p_frame = mge_ipu_modeled_frame_bytes(track, 3);
    uint32_t b_frame = mge_ipu_modeled_frame_bytes(track, 1);
    uint64_t gop_bytes = 0;
    uint32_t i;

    /* I > P > B, e o pico I passa do orcamento de um quadro:
     * quem suaviza e o buffer de entrada, nao a midia no tick. */
    assert(i_frame > p_frame && p_frame > b_frame);
    assert(mge_ipu_peak_frame_bytes(track) == i_frame);
    assert(i_frame * 8u > mge_ipu_usable_bits_per_frame(
                              track, DISCO_BYTES_PER_SECOND,
                              MGE_FMV_DEFAULT_MARGIN_PERMILLE));
    assert(config.input_capacity_bytes >= i_frame);

    /* Media de 10 GOPs nao passa da media da faixa (+1 byte/quadro
     * de arredondamento): o modelo nao inventa banda. */
    for (i = 0; i < 120; i++) {
        gop_bytes += mge_ipu_modeled_frame_bytes(track, i);
    }
    assert(gop_bytes <= (uint64_t)mge_ipu_avg_frame_bits(track) / 8u *
                                120u +
                            120u);
    /* Deterministico: mesmo indice, mesmo tamanho. */
    assert(mge_ipu_modeled_frame_bytes(track, 37) ==
           mge_ipu_modeled_frame_bytes(track, 37));

    printf("gop: I=%u P=%u B=%u bytes, media 120 quadros=%.1f KiB/s\n",
           i_frame, p_frame, b_frame,
           (double)gop_bytes / 4.0 / 1024.0);
    printf("gop model ok\n");
}

static void test_yuv_conversion(void)
{
    uint16_t black = mge_ipu_yuv_to_rgb565(16, 128, 128);
    uint16_t white = mge_ipu_yuv_to_rgb565(235, 128, 128);
    uint16_t gray = mge_ipu_yuv_to_rgb565(128, 128, 128);
    uint16_t red = mge_ipu_yuv_to_rgb565(82, 90, 240);
    int r = (gray >> 11) & 31;
    int g = (gray >> 5) & 63;
    int b = gray & 31;

    assert(black == 0x0000);
    assert(white == 0xFFFF);
    /* Cinza neutro: canais iguais a menos da quantizacao 565. */
    assert(r * 2 >= g - 2 && r * 2 <= g + 2);
    assert(b * 2 >= g - 2 && b * 2 <= g + 2);
    /* Vermelho BT.601: R alto, G/B baixos. */
    assert(((red >> 11) & 31) > 24);
    assert(((red >> 5) & 63) < 16);
    assert((red & 31) < 8);
    printf("yuv->rgb565 ok\n");
}

/*
 * Roda o pipeline ate FINISHED (ou max_ticks) oferecendo
 * feed_per_tick bytes por tick. Retorna ticks gastos.
 */
static uint32_t run_until_finished(uint32_t feed_per_tick,
                                   uint32_t max_ticks)
{
    uint32_t ticks = 0;

    while (pipe.state != MGE_IPU_FINISHED && ticks < max_ticks) {
        mge_ipu_tick(&pipe, FRAME_DT_US, feed_per_tick);
        ticks++;
    }
    return ticks;
}

static void test_long_sync_exact(void)
{
    mge_ipu_config config = base_config();
    uint32_t feed_per_tick = DISCO_BYTES_PER_SECOND / 30u; /* 96.119 B */
    uint32_t ticks;

    assert(mge_ipu_init(&pipe, &config) == MGE_IPU_OK);
    assert(pipe.state == MGE_IPU_PRIMING);
    ticks = run_until_finished(feed_per_tick, 10000);

    /* 60 s de FMV: tudo apresentado, nada descartado, drift zero
     * (relogio exato e tick alinhado ao quadro). */
    assert(pipe.state == MGE_IPU_FINISHED);
    assert(pipe.stats.frames_presented == 1800);
    assert(pipe.stats.frames_dropped == 0);
    assert(pipe.stats.frames_skipped == 0);
    assert(pipe.stats.starved_ticks == 0);
    assert(pipe.stats.conversions == 1800);
    assert(pipe.stats.macroblocks_decoded == 1800ull * 1350ull);
    assert(pipe.stats.max_abs_drift_us <=
           MGE_IPU_DEFAULT_SYNC_TOLERANCE_US);
    assert(pipe.stats.bytes_consumed <= pipe.stats.bytes_fed);
    printf("sync exato 60s: ticks=%u apresentados=%u drops=%u skips=%u "
           "drift_max=%llu us consumidos=%.2f MiB\n",
           ticks, pipe.stats.frames_presented, pipe.stats.frames_dropped,
           pipe.stats.frames_skipped,
           (unsigned long long)pipe.stats.max_abs_drift_us,
           (double)pipe.stats.bytes_consumed / (1024.0 * 1024.0));
    printf("long sync ok\n");
}

static void test_audio_skew(void)
{
    mge_ipu_config config;
    uint32_t feed_per_tick = DISCO_BYTES_PER_SECOND / 30u;
    uint32_t ticks;

    /* Audio 0,5% rapido: drift acumula 300 ms em 60 s; o pipeline
     * descarta quadros para resincronizar em vez de atrasar sempre. */
    config = base_config();
    config.audio_rate_permille = 1005;
    assert(mge_ipu_init(&pipe, &config) == MGE_IPU_OK);
    ticks = run_until_finished(feed_per_tick, 10000);
    assert(pipe.state == MGE_IPU_FINISHED);
    assert(pipe.stats.frames_presented + pipe.stats.frames_dropped +
               pipe.stats.frames_skipped ==
           1800);
    assert(pipe.stats.frames_dropped + pipe.stats.frames_skipped >= 3);
    assert(pipe.stats.frames_dropped + pipe.stats.frames_skipped <= 30);
    assert(pipe.stats.max_abs_drift_us <=
           MGE_IPU_DEFAULT_SYNC_TOLERANCE_US);
    printf("audio +0,5%%: ticks=%u apresentados=%u drops=%u skips=%u "
           "drift_max=%llu us\n",
           ticks, pipe.stats.frames_presented, pipe.stats.frames_dropped,
           pipe.stats.frames_skipped,
           (unsigned long long)pipe.stats.max_abs_drift_us);

    /* Audio 0,5% lento: segura quadros (hold), nao descarta. */
    config = base_config();
    config.audio_rate_permille = 995;
    assert(mge_ipu_init(&pipe, &config) == MGE_IPU_OK);
    ticks = run_until_finished(feed_per_tick, 10000);
    assert(pipe.state == MGE_IPU_FINISHED);
    assert(pipe.stats.frames_presented == 1800);
    assert(pipe.stats.frames_dropped == 0);
    assert(pipe.stats.frames_skipped == 0);
    assert(pipe.stats.held_ticks > 0);
    printf("audio -0,5%%: ticks=%u apresentados=%u holds=%u "
           "drift_max=%llu us\n",
           ticks, pipe.stats.frames_presented, pipe.stats.held_ticks,
           (unsigned long long)pipe.stats.max_abs_drift_us);
    printf("audio skew ok\n");
}

static void test_slow_decode_and_starvation(void)
{
    mge_ipu_config config;
    uint32_t ticks;

    /* Decode a metade da taxa exigida: degrada com drops/skips
     * contados e termina, nao trava nem inventa quadro. */
    config = base_config();
    config.mb_capacity_per_second = 20250u; /* metade de 40.500 */
    assert(mge_ipu_capacity_headroom_permille(&config) == 500);
    assert(mge_ipu_init(&pipe, &config) == MGE_IPU_OK);
    ticks = run_until_finished(DISCO_BYTES_PER_SECOND / 30u, 20000);
    printf("decode metade: ticks=%u apresentados=%u drops=%u skips=%u\n",
           ticks, pipe.stats.frames_presented, pipe.stats.frames_dropped,
           pipe.stats.frames_skipped);
    assert(pipe.state == MGE_IPU_FINISHED);
    /* Metade da taxa de decode apresenta cerca de metade dos
     * quadros (skip mira o live-edge com lead de decode). */
    assert(pipe.stats.frames_presented > 600);
    assert(pipe.stats.frames_presented < 1200);
    assert(pipe.stats.frames_dropped + pipe.stats.frames_skipped > 100);
    assert(pipe.stats.frames_presented + pipe.stats.frames_dropped +
               pipe.stats.frames_skipped ==
           1800);

    /* Midia faminta: 30 KiB/tick contra ~59 KiB/quadro medios.
     * STARVED (rebuffer) congela o relogio de audio: apresenta tudo,
     * sem drops, mas o fim chega bem depois dos 60 s nominais. */
    config = base_config();
    assert(mge_ipu_init(&pipe, &config) == MGE_IPU_OK);
    ticks = run_until_finished(30u * 1024u, 20000);
    printf("midia faminta: ticks=%u starved=%u apresentados=%u "
           "drops=%u skips=%u\n",
           ticks, pipe.stats.starved_ticks, pipe.stats.frames_presented,
           pipe.stats.frames_dropped, pipe.stats.frames_skipped);
    assert(pipe.state == MGE_IPU_FINISHED);
    assert(pipe.stats.starved_ticks > 100);
    /* ~2x os 1800 ticks nominais, mas sem perder quadro: rebuffer
     * congela o relogio em vez de pular o stream. */
    assert(ticks > 3000);
    assert(pipe.stats.frames_presented == 1800);
    assert(pipe.stats.frames_dropped == 0);
    assert(pipe.stats.frames_skipped == 0);
    printf("degradacao honesta ok\n");
}

static void test_decode_state_machine(void)
{
    mge_ipu_config config;
    int saw_partial = 0;
    int saw_both_busy = 0;
    uint32_t ticks = 0;

    /*
     * 320x240 = 300 macroblocos a 30 fps exige 9000 macroblocos/s.
     * Com tick de 60 Hz (16666 us) e capacidade exatamente de
     * 9000/s, cada tick decodifica 150 macroblocos: o quadro leva
     * 2 ticks decodificando (parcial observavel) e os dois slots do
     * double buffer ficam ocupados ao mesmo tempo, sem atrasar.
     */
    config = base_config();
    config.track.width = 320;
    config.track.height = 240;
    config.track.video_bps = 4000000u;
    config.mb_capacity_per_second = 9000u;
    config.total_frames = 90;
    assert(mge_ipu_init(&pipe, &config) == MGE_IPU_OK);

    while (pipe.state != MGE_IPU_FINISHED && ticks < 1000) {
        int s;

        mge_ipu_tick(&pipe, 16666u, DISCO_BYTES_PER_SECOND / 60u);
        ticks++;
        if (mge_ipu_slot_state_at(&pipe, 0) != MGE_IPU_SLOT_EMPTY &&
            mge_ipu_slot_state_at(&pipe, 1) != MGE_IPU_SLOT_EMPTY) {
            saw_both_busy = 1;
        }
        for (s = 0; s < 2; s++) {
            if (mge_ipu_slot_state_at(&pipe, s) == MGE_IPU_SLOT_DECODING &&
                mge_ipu_slot_mb_done(&pipe, s) > 0 &&
                mge_ipu_slot_mb_done(&pipe, s) < 300u) {
                saw_partial = 1;
            }
        }
    }
    assert(pipe.state == MGE_IPU_FINISHED);
    assert(saw_partial);   /* decode parcial observavel por macrobloco */
    assert(saw_both_busy); /* double buffer realmente alterna */
    assert(pipe.stats.frames_presented + pipe.stats.frames_dropped +
               pipe.stats.frames_skipped ==
           90);
    printf("maquina de estados: ticks=%u apresentados=%u drops=%u "
           "skips=%u\n",
           ticks, pipe.stats.frames_presented, pipe.stats.frames_dropped,
           pipe.stats.frames_skipped);

    /* Pause congela relogio e apresentacao; feed continua entrando. */
    config = base_config();
    assert(mge_ipu_init(&pipe, &config) == MGE_IPU_OK);
    run_until_finished(DISCO_BYTES_PER_SECOND / 30u, 30);
    assert(mge_ipu_pause(&pipe) == 1);
    {
        uint32_t presented = pipe.stats.frames_presented;
        uint64_t audio = pipe.audio_clock_us;

        mge_ipu_tick(&pipe, FRAME_DT_US, 4096);
        assert(pipe.state == MGE_IPU_PAUSED);
        assert(pipe.stats.frames_presented == presented);
        assert(pipe.audio_clock_us == audio);
    }
    assert(mge_ipu_resume(&pipe) == 1);
    mge_ipu_stop(&pipe);
    assert(pipe.state == MGE_IPU_IDLE);
    assert(pipe.stats.frames_presented == 0);
    printf("decode state machine ok\n");
}

int main(void)
{
    test_budget_math();
    test_validation();
    test_gop_model();
    test_yuv_conversion();
    test_long_sync_exact();
    test_audio_skew();
    test_slow_decode_and_starvation();
    test_decode_state_machine();
    printf("test_fmv_ipu: todos ok\n");
    return 0;
}
