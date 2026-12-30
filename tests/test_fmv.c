#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/chunk_io.h"
#include "mgeps2/fmv.h"

/*
 * Testes do player de FMV: estados, relogio, selecao de faixa dentro
 * do orcamento DISCO, buffer de streaming, skip e sincronia A/V.
 * Nada aqui decodifica video: e so a logica (o IPU faz o resto no PS2).
 */

/* Faixa de referencia: 6 Mb/s de video + 192 kb/s de audio. */
static const mge_fmv_track track_hd = { 6000000u, 192000u, 640u, 448u, 3000u };
/* total 6.192.000 bps = 774.000 bytes/s */

static void test_track_validation(void)
{
    mge_fmv_track bad = track_hd;

    assert(mge_fmv_track_is_valid(&track_hd) == 1);
    assert(mge_fmv_track_is_valid(NULL) == 0);
    assert(mge_fmv_track_total_bps(&track_hd) == 6192000u);
    assert(mge_fmv_track_total_bps(NULL) == 0u);
    assert(mge_fmv_track_bytes_per_second(&track_hd) == 774000u);

    bad = track_hd; bad.video_bps = 0u;
    assert(mge_fmv_track_is_valid(&bad) == 0);
    bad = track_hd; bad.fps_x100 = 0u;
    assert(mge_fmv_track_is_valid(&bad) == 0);
    bad = track_hd; bad.width = 100u; /* nao e multiplo de 16 */
    assert(mge_fmv_track_is_valid(&bad) == 0);
    bad = track_hd; bad.height = 0u;
    assert(mge_fmv_track_is_valid(&bad) == 0);
    bad = track_hd; bad.video_bps = MGE_FMV_MAX_TOTAL_BPS;
    assert(mge_fmv_track_is_valid(&bad) == 0); /* total passa do teto */

    /* Cutscene muda (audio 0) e valida. */
    bad = track_hd; bad.audio_bps = 0u;
    assert(mge_fmv_track_is_valid(&bad) == 1);
    printf("validacao de faixa ok\n");
}

static void test_default_tracks_and_selection(void)
{
    const mge_media_profile *disc = mge_media_profile_get(MGE_MEDIA_DISC);
    const mge_media_profile *usb = mge_media_profile_get(MGE_MEDIA_USB);
    int count = mge_fmv_default_track_count();
    int i;

    assert(disc != NULL && usb != NULL);
    assert(count == 5);
    assert(mge_fmv_default_track(-1) == NULL);
    assert(mge_fmv_default_track(count) == NULL);
    for (i = 0; i < count; i++) {
        const mge_fmv_track *track = mge_fmv_default_track(i);
        assert(track != NULL && mge_fmv_track_is_valid(track));
        if (i > 0) {
            /* Escada descendente: cada faixa e mais leve que a anterior. */
            assert(mge_fmv_track_total_bps(track) <
                   mge_fmv_track_total_bps(mge_fmv_default_track(i - 1)));
        }
    }

    /*
     * DISCO honesto: 2,75 MiB/s com margem de 20% deixa ~18,45 Mb/s
     * utilizaveis, entao a melhor faixa (6,192 Mb/s) cabe com folga
     * para a rede variar e para audio/FMV nao brigarem com chunk.
     */
    assert(mge_fmv_usable_bps(disc->bytes_per_second,
                              MGE_FMV_DEFAULT_MARGIN_PERMILLE) ==
           18454937u);
    assert(mge_fmv_track_fits(mge_fmv_default_track(0),
                              disc->bytes_per_second,
                              MGE_FMV_DEFAULT_MARGIN_PERMILLE) == 1);
    {
        mge_fmv_track tracks[5];
        for (i = 0; i < count; i++) {
            tracks[i] = *mge_fmv_default_track(i);
        }
        assert(mge_fmv_select_track(tracks, count, disc->bytes_per_second,
                                    MGE_FMV_DEFAULT_MARGIN_PERMILLE) == 0);
        /* USB (750 KiB/s, ~4,9 Mb/s uteis) desce um degrau. */
        assert(mge_fmv_select_track(tracks, count, usb->bytes_per_second,
                                    MGE_FMV_DEFAULT_MARGIN_PERMILLE) == 1);
        /* Orcamento apertado de 500.000 B/s: cai para 3,16 Mb/s. */
        assert(mge_fmv_select_track(tracks, count, 500000u,
                                    MGE_FMV_DEFAULT_MARGIN_PERMILLE) == 2);
        /* Orcamento miseravel: nenhuma faixa cabe. */
        assert(mge_fmv_select_track(tracks, count, 100000u,
                                    MGE_FMV_DEFAULT_MARGIN_PERMILLE) == -1);
        assert(mge_fmv_select_track(NULL, count, disc->bytes_per_second,
                                    MGE_FMV_DEFAULT_MARGIN_PERMILLE) == -1);
        assert(mge_fmv_select_track(tracks, 0, disc->bytes_per_second,
                                    MGE_FMV_DEFAULT_MARGIN_PERMILLE) == -1);
    }

    /* Margem zero usa tudo; margem total nao usa nada. */
    assert(mge_fmv_usable_bps(disc->bytes_per_second, 0u) == 23068672u);
    assert(mge_fmv_usable_bps(disc->bytes_per_second, 1000u) == 0u);
    assert(mge_fmv_usable_bps(disc->bytes_per_second, 5000u) == 0u);
    printf("escada padrao e selecao por orcamento ok\n");
}

static void test_selection_unsorted_and_invalid(void)
{
    /* Lista fora de ordem, com uma faixa invalida no meio. */
    mge_fmv_track tracks[4];
    tracks[0] = *mge_fmv_default_track(3); /* 1,928 Mb/s */
    tracks[1] = track_hd;
    tracks[1].width = 100u;                /* invalida, mesmo cabendo */
    tracks[2] = *mge_fmv_default_track(1); /* 4,692 Mb/s: a melhor valida */
    tracks[3] = *mge_fmv_default_track(4); /* 0,996 Mb/s */

    assert(mge_fmv_select_track(tracks, 4, 2883584u,
                                MGE_FMV_DEFAULT_MARGIN_PERMILLE) == 2);
    printf("selecao fora de ordem/invalida ok\n");
}

static void test_buffer_math(void)
{
    const mge_media_profile *disc = mge_media_profile_get(MGE_MEDIA_DISC);

    /* 774.000 bytes/s: 2 s de video = 1.548.000 bytes. */
    assert(mge_fmv_bytes_for_ms(&track_hd, 2000u) == 1548000u);
    assert(mge_fmv_bytes_for_ms(&track_hd, 0u) == 0u);
    assert(mge_fmv_ms_for_bytes(&track_hd, 774000u) == 1000u);
    assert(mge_fmv_ms_for_bytes(&track_hd, 773999u) == 999u);
    assert(mge_fmv_bytes_for_ms(NULL, 2000u) == 0u);
    assert(mge_fmv_ms_for_bytes(NULL, 774000u) == 0u);

    /* Buffer recomendado: arredonda para blocos de 16 KiB. */
    assert(mge_fmv_recommended_buffer_bytes(&track_hd, 2000u, 0u, 0u) ==
           1556480u); /* 95 * 16384 */
    /* Piso e teto do chamador mandam. */
    assert(mge_fmv_recommended_buffer_bytes(&track_hd, 100u, 500000u, 0u) ==
           500000u);
    assert(mge_fmv_recommended_buffer_bytes(&track_hd, 10000u, 0u,
                                            1000000u) == 1000000u);
    assert(mge_fmv_recommended_buffer_bytes(NULL, 2000u, 0u, 0u) == 0u);

    /*
     * Pre-buffer em DISCO: sobram 2.883.584 - 774.000 = 2.109.584 B/s
     * alem do consumo, entao juntar 2 s de video leva ~734 ms mesmo
     * com o video ja tocando.
     */
    assert(disc != NULL);
    assert(mge_fmv_fill_time_ms(&track_hd, 2000u,
                                disc->bytes_per_second) == 734u);
    /* Orcamento igual ou menor que o consumo: nunca enche. */
    assert(mge_fmv_fill_time_ms(&track_hd, 2000u, 774000u) == UINT32_MAX);
    assert(mge_fmv_fill_time_ms(&track_hd, 2000u, 100000u) == UINT32_MAX);
    printf("conta de buffer ok\n");
}

static void test_size_duration_estimates(void)
{
    /* 60 s a 774.000 bytes/s = 46.440.000 bytes. */
    assert(mge_fmv_estimated_size_bytes(&track_hd, 60000u) ==
           (uint64_t)46440000u);
    assert(mge_fmv_estimated_duration_ms(&track_hd, 46440000u) == 60000u);
    assert(mge_fmv_estimated_size_bytes(&track_hd, 0u) == (uint64_t)0u);
    assert(mge_fmv_estimated_duration_ms(&track_hd, 0u) == 0u);
    assert(mge_fmv_estimated_size_bytes(NULL, 60000u) == (uint64_t)0u);
    assert(mge_fmv_estimated_duration_ms(NULL, 46440000u) == 0u);
    printf("estimativa tamanho/duracao ok\n");
}

static void test_player_clock_and_buffering(void)
{
    mge_fmv_player player;

    mge_fmv_init(&player);
    assert(player.state == MGE_FMV_STOPPED);
    assert(mge_fmv_play(&player) == 0); /* nada aberto */

    assert(mge_fmv_open(&player, &track_hd, 0, 10000u, 2000000u, 1) == 1);
    assert(player.state == MGE_FMV_STOPPED);
    assert(mge_fmv_position_ms(&player) == 0u);
    assert(mge_fmv_remaining_ms(&player) == 10000u);
    assert(mge_fmv_progress_permille(&player) == 0u);

    /* Feed aceita so o que cabe na capacidade. */
    assert(mge_fmv_feed(&player, 1548000u) == 1548000u);
    assert(mge_fmv_feed(&player, 1000000u) == 452000u);
    assert(mge_fmv_buffered_bytes(&player) == 2000000u);
    assert(mge_fmv_buffered_ms(&player) == 2583u);

    /* Parado, o relogio nao anda. */
    assert(mge_fmv_update(&player, 1000u) == MGE_FMV_STOPPED);
    assert(mge_fmv_position_ms(&player) == 0u);

    assert(mge_fmv_play(&player) == 1);
    assert(mge_fmv_play(&player) == 0); /* ja esta tocando */
    assert(mge_fmv_update(&player, 1000u) == MGE_FMV_PLAYING);
    assert(mge_fmv_position_ms(&player) == 1000u);
    assert(mge_fmv_frame_index(&player) == 30u); /* 1 s a 30 fps */
    assert(mge_fmv_progress_permille(&player) == 100u);
    assert(mge_fmv_remaining_ms(&player) == 9000u);
    assert(mge_fmv_buffered_bytes(&player) == 2000000u - 774000u);
    assert(player.buffering == 0 && player.underrun_count == 0u);

    /* Pausa congela o relogio; play retoma de onde parou. */
    assert(mge_fmv_pause(&player) == 1);
    assert(mge_fmv_pause(&player) == 0);
    assert(mge_fmv_update(&player, 5000u) == MGE_FMV_PAUSED);
    assert(mge_fmv_position_ms(&player) == 1000u);
    assert(mge_fmv_play(&player) == 1);

    /*
     * Buffer so sustenta mais 1.583 ms: update gigante avanca so isso,
     * marca buffering e conta underrun, sem pular tempo.
     */
    assert(mge_fmv_update(&player, 999999u) == MGE_FMV_PLAYING);
    assert(mge_fmv_position_ms(&player) == 2583u);
    assert(player.buffering == 1 && player.underrun_count == 1u);

    /* Midia entregou tudo: relogio vai ate o fim sem esperar buffer. */
    mge_fmv_mark_end_of_stream(&player);
    assert(mge_fmv_update(&player, 999999u) == MGE_FMV_FINISHED);
    assert(mge_fmv_position_ms(&player) == 10000u);
    assert(mge_fmv_progress_permille(&player) == 1000u);
    assert(mge_fmv_remaining_ms(&player) == 0u);
    assert(player.skipped == 0);

    /* Fim e final: update nao anda e feed nao aceita. */
    assert(mge_fmv_update(&player, 1000u) == MGE_FMV_FINISHED);
    assert(mge_fmv_feed(&player, 1000u) == 0u);
    assert(mge_fmv_play(&player) == 0);
    printf("relogio, pausa e buffering ok\n");
}

static void test_skip_and_stop(void)
{
    mge_fmv_player player;

    /* Pulavel: skip tocando termina na hora, marcado como pulado. */
    assert(mge_fmv_open(&player, &track_hd, 0, 60000u, 2000000u, 1) == 1);
    assert(mge_fmv_skip(&player) == 0); /* parado nao pula */
    assert(mge_fmv_feed(&player, 1548000u) == 1548000u);
    assert(mge_fmv_play(&player) == 1);
    assert(mge_fmv_update(&player, 2000u) == MGE_FMV_PLAYING);
    assert(mge_fmv_skip(&player) == 1);
    assert(player.state == MGE_FMV_FINISHED && player.skipped == 1);
    assert(mge_fmv_position_ms(&player) == 60000u);

    /* Nao pulavel: skip e recusado e o video continua. */
    assert(mge_fmv_open(&player, &track_hd, 0, 60000u, 2000000u, 0) == 1);
    assert(mge_fmv_feed(&player, 1548000u) == 1548000u);
    assert(mge_fmv_play(&player) == 1);
    assert(mge_fmv_skip(&player) == 0);
    assert(player.state == MGE_FMV_PLAYING && player.skipped == 0);

    /* Stop rebobina e limpa o buffer, mantendo a cutscene aberta. */
    assert(mge_fmv_update(&player, 1000u) == MGE_FMV_PLAYING);
    mge_fmv_stop(&player);
    assert(player.state == MGE_FMV_STOPPED);
    assert(mge_fmv_position_ms(&player) == 0u);
    assert(mge_fmv_buffered_bytes(&player) == 0u);
    assert(mge_fmv_play(&player) == 1);
    printf("skip e stop ok\n");
}

static void test_error_state(void)
{
    mge_fmv_player player;

    /* Abertura invalida cai em ERROR e nao toca. */
    assert(mge_fmv_open(&player, &track_hd, 0, 0u, 2000000u, 1) == 0);
    assert(player.state == MGE_FMV_ERROR);
    assert(mge_fmv_play(&player) == 0);
    assert(mge_fmv_update(&player, 1000u) == MGE_FMV_ERROR);
    assert(mge_fmv_feed(&player, 1000u) == 0u);
    assert(mge_fmv_open(&player, NULL, -1, 10000u, 2000000u, 1) == 0);
    assert(player.state == MGE_FMV_ERROR);
    assert(mge_fmv_open(&player, &track_hd, 0, 10000u, 0u, 1) == 0);
    assert(player.state == MGE_FMV_ERROR);

    /* Falha da plataforma no meio: ERROR; stop recupera para STOPPED. */
    assert(mge_fmv_open(&player, &track_hd, 0, 10000u, 2000000u, 1) == 1);
    assert(mge_fmv_feed(&player, 1548000u) == 1548000u);
    assert(mge_fmv_play(&player) == 1);
    mge_fmv_fail(&player);
    assert(player.state == MGE_FMV_ERROR);
    assert(mge_fmv_update(&player, 1000u) == MGE_FMV_ERROR);
    mge_fmv_stop(&player);
    assert(player.state == MGE_FMV_STOPPED);

    assert(strcmp(mge_fmv_state_text(MGE_FMV_PLAYING), "tocando") == 0);
    assert(mge_fmv_state_text((mge_fmv_state)99) != NULL);
    printf("estado de erro ok\n");
}

static void test_av_sync(void)
{
    mge_fmv_player player;

    assert(mge_fmv_open(&player, &track_hd, 0, 60000u, 4000000u, 1) == 1);
    assert(mge_fmv_feed(&player, 4000000u) == 4000000u);
    assert(mge_fmv_play(&player) == 1);
    assert(mge_fmv_update(&player, 1000u) == MGE_FMV_PLAYING);

    /* Audio acompanhando o video: drift zero, sem correcao. */
    assert(mge_fmv_drift_ms(&player) == 0);
    assert(mge_fmv_sync_action_for(&player) == MGE_FMV_SYNC_OK);

    /* Dentro da tolerancia (40 ms) ainda e OK, nos dois sentidos. */
    mge_fmv_set_audio_position(&player, 1040u);
    assert(mge_fmv_drift_ms(&player) == 40);
    assert(mge_fmv_sync_action_for(&player) == MGE_FMV_SYNC_OK);
    mge_fmv_set_audio_position(&player, 960u);
    assert(mge_fmv_drift_ms(&player) == -40);
    assert(mge_fmv_sync_action_for(&player) == MGE_FMV_SYNC_OK);

    /* Audio na frente: video atrasado, descartar quadros. */
    mge_fmv_set_audio_position(&player, 1100u);
    assert(mge_fmv_drift_ms(&player) == 100);
    assert(mge_fmv_sync_action_for(&player) == MGE_FMV_SYNC_DROP_VIDEO);

    /* Audio atras: segurar o video. */
    mge_fmv_set_audio_position(&player, 900u);
    assert(mge_fmv_drift_ms(&player) == -100);
    assert(mge_fmv_sync_action_for(&player) == MGE_FMV_SYNC_HOLD_VIDEO);

    assert(mge_fmv_drift_ms(NULL) == 0);
    assert(mge_fmv_sync_action_for(NULL) == MGE_FMV_SYNC_OK);
    printf("sincronia audio/video ok\n");
}

int main(void)
{
    test_track_validation();
    test_default_tracks_and_selection();
    test_selection_unsorted_and_invalid();
    test_buffer_math();
    test_size_duration_estimates();
    test_player_clock_and_buffering();
    test_skip_and_stop();
    test_error_state();
    test_av_sync();
    printf("MGEPS2 fmv: todos os testes passaram\n");
    return 0;
}
