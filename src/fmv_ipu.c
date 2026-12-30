#include "mgeps2/fmv_ipu.h"

#include <string.h>

/*
 * Implementacao do modelo FMV/IPU: orcamento, GOP modelado, maquina
 * de estados de decode por macroblocos, double buffer conceitual e
 * sincronia pelo relogio de audio. Sem alocacao dinamica, sem float
 * no caminho quente (contas em inteiros de 64 bits onde precisa).
 * Isto nao decodifica MPEG-2; ver o cabecalho fmv_ipu.h.
 */

/* Pesos do GOP modelado, em milesimos da media de video.
 * GOP de 12: I=3600, P=1300 (indices 3,6,9), B=550 (os outros 8).
 * Media = (3600 + 3*1300 + 8*550) / 12 = 11900/12 = 991,6 milesimos:
 * abaixo da media da faixa, como um encoder com VBV entregaria. */
#define MGE_IPU_WEIGHT_I_PERMILLE 3600u
#define MGE_IPU_WEIGHT_P_PERMILLE 1300u
#define MGE_IPU_WEIGHT_B_PERMILLE 550u

static uint32_t clamp_u32(uint64_t value)
{
    return value > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)value;
}

uint32_t mge_ipu_macroblocks_x(uint16_t width)
{
    return (uint32_t)width / MGE_IPU_MACROBLOCK_SIZE;
}

uint32_t mge_ipu_macroblocks_y(uint16_t height)
{
    return (uint32_t)height / MGE_IPU_MACROBLOCK_SIZE;
}

uint32_t mge_ipu_macroblocks_total(uint16_t width, uint16_t height)
{
    return mge_ipu_macroblocks_x(width) * mge_ipu_macroblocks_y(height);
}

uint32_t mge_ipu_yuv420_bytes(uint16_t width, uint16_t height)
{
    /* Luma cheio + dois planos de croma a 1/4: 1,5 byte/pixel. */
    return (uint32_t)width * (uint32_t)height * 3u / 2u;
}

uint32_t mge_ipu_rgb565_bytes(uint16_t width, uint16_t height)
{
    return (uint32_t)width * (uint32_t)height * 2u;
}

uint32_t mge_ipu_double_buffer_bytes(uint16_t width, uint16_t height)
{
    return 2u * (mge_ipu_yuv420_bytes(width, height) +
                 mge_ipu_rgb565_bytes(width, height));
}

uint32_t mge_ipu_frame_duration_us(const mge_fmv_track *track)
{
    if (track == NULL || track->fps_x100 == 0) {
        return 0;
    }
    /* fps_x100 quadros por 100 s: duracao = 100 s / fps_x100. */
    return (uint32_t)(100000000ull / track->fps_x100);
}

uint32_t mge_ipu_usable_bits_per_frame(const mge_fmv_track *track,
                                       uint32_t budget_bytes_per_second,
                                       uint32_t margin_permille)
{
    uint32_t usable_bps;

    if (track == NULL || track->fps_x100 == 0) {
        return 0;
    }
    usable_bps = mge_fmv_usable_bps(budget_bytes_per_second,
                                    margin_permille);
    return clamp_u32((uint64_t)usable_bps * 100ull / track->fps_x100);
}

uint32_t mge_ipu_avg_frame_bits(const mge_fmv_track *track)
{
    if (track == NULL || track->fps_x100 == 0) {
        return 0;
    }
    return clamp_u32((uint64_t)mge_fmv_track_total_bps(track) * 100ull /
                     track->fps_x100);
}

uint32_t mge_ipu_avg_video_frame_bits(const mge_fmv_track *track)
{
    if (track == NULL || track->fps_x100 == 0) {
        return 0;
    }
    return clamp_u32((uint64_t)track->video_bps * 100ull /
                     track->fps_x100);
}

uint32_t mge_ipu_bits_per_macroblock_x1000(const mge_fmv_track *track)
{
    uint32_t macroblocks;

    if (track == NULL) {
        return 0;
    }
    macroblocks = mge_ipu_macroblocks_total(track->width, track->height);
    if (macroblocks == 0) {
        return 0;
    }
    return clamp_u32((uint64_t)mge_ipu_avg_video_frame_bits(track) *
                     1000ull / macroblocks);
}

uint32_t mge_ipu_mb_rate_needed(const mge_fmv_track *track)
{
    uint32_t macroblocks;

    if (track == NULL || track->fps_x100 == 0) {
        return 0;
    }
    macroblocks = mge_ipu_macroblocks_total(track->width, track->height);
    return clamp_u32(((uint64_t)macroblocks * track->fps_x100 + 99ull) /
                     100ull);
}

uint32_t mge_ipu_capacity_headroom_permille(const mge_ipu_config *config)
{
    uint32_t needed;

    if (config == NULL) {
        return 0;
    }
    needed = mge_ipu_mb_rate_needed(&config->track);
    if (needed == 0) {
        return 0;
    }
    return clamp_u32((uint64_t)config->mb_capacity_per_second * 1000ull /
                     needed);
}

static uint32_t frame_weight_permille(uint32_t frame_index)
{
    uint32_t in_gop = frame_index % MGE_IPU_GOP_FRAMES;

    if (in_gop == 0) {
        return MGE_IPU_WEIGHT_I_PERMILLE;
    }
    if (in_gop % 3u == 0) {
        return MGE_IPU_WEIGHT_P_PERMILLE;
    }
    return MGE_IPU_WEIGHT_B_PERMILLE;
}

uint32_t mge_ipu_modeled_frame_bits(const mge_fmv_track *track,
                                    uint32_t frame_index)
{
    uint64_t video_bits;
    uint64_t audio_bits;

    if (track == NULL || track->fps_x100 == 0) {
        return 0;
    }
    video_bits = (uint64_t)mge_ipu_avg_video_frame_bits(track) *
                 frame_weight_permille(frame_index) / 1000ull;
    audio_bits = (uint64_t)track->audio_bps * 100ull / track->fps_x100;
    return clamp_u32(video_bits + audio_bits);
}

uint32_t mge_ipu_modeled_frame_bytes(const mge_fmv_track *track,
                                     uint32_t frame_index)
{
    uint32_t bits = mge_ipu_modeled_frame_bits(track, frame_index);

    return (bits + 7u) / 8u;
}

uint32_t mge_ipu_peak_frame_bytes(const mge_fmv_track *track)
{
    /* O quadro I (indice 0 de cada GOP) e o pico do modelo. */
    return mge_ipu_modeled_frame_bytes(track, 0);
}

static int clamp_0_255(int value)
{
    if (value < 0) {
        return 0;
    }
    if (value > 255) {
        return 255;
    }
    return value;
}

uint16_t mge_ipu_yuv_to_rgb565(uint8_t y, uint8_t u, uint8_t v)
{
    /*
     * BT.601 faixa limitada, coeficientes inteiros x256:
     *   R = 1,164*(Y-16) + 1,596*(V-128)
     *   G = 1,164*(Y-16) - 0,813*(V-128) - 0,391*(U-128)
     *   B = 1,164*(Y-16) + 2,018*(U-128)
     */
    int yy = (int)y - 16;
    int uu = (int)u - 128;
    int vv = (int)v - 128;
    int r = clamp_0_255((298 * yy + 409 * vv + 128) >> 8);
    int g = clamp_0_255((298 * yy - 208 * vv - 100 * uu + 128) >> 8);
    int b = clamp_0_255((298 * yy + 517 * uu + 128) >> 8);

    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static uint32_t prebuffer_bytes_for(const mge_ipu_config *config)
{
    uint32_t bytes_per_second =
        mge_fmv_track_bytes_per_second(&config->track);

    return clamp_u32((uint64_t)bytes_per_second * config->prebuffer_ms /
                     1000ull);
}

mge_ipu_status mge_ipu_validate_config(const mge_ipu_config *config)
{
    const mge_fmv_track *track;

    if (config == NULL) {
        return MGE_IPU_ERR_NULL;
    }
    track = &config->track;
    if (track->width == 0 || track->height == 0 ||
        track->width % MGE_IPU_MACROBLOCK_SIZE != 0 ||
        track->height % MGE_IPU_MACROBLOCK_SIZE != 0 ||
        track->width > MGE_IPU_MAX_WIDTH ||
        track->height > MGE_IPU_MAX_HEIGHT) {
        return MGE_IPU_ERR_DIMENSIONS;
    }
    if (track->fps_x100 < 100 || track->fps_x100 > 6000) {
        return MGE_IPU_ERR_FPS;
    }
    if (!mge_fmv_track_is_valid(track) ||
        config->budget_bytes_per_second == 0 ||
        config->mb_capacity_per_second == 0 ||
        config->margin_permille >= 1000 ||
        (config->audio_rate_permille != 0 &&
         (config->audio_rate_permille < 100 ||
          config->audio_rate_permille > 3000))) {
        return MGE_IPU_ERR_CONFIG;
    }
    if (mge_ipu_avg_frame_bits(track) >
        mge_ipu_usable_bits_per_frame(track,
                                      config->budget_bytes_per_second,
                                      config->margin_permille)) {
        return MGE_IPU_ERR_BITRATE_BUDGET;
    }
    if (config->input_capacity_bytes < mge_ipu_peak_frame_bytes(track) ||
        config->input_capacity_bytes < prebuffer_bytes_for(config)) {
        return MGE_IPU_ERR_BUFFER;
    }
    return MGE_IPU_OK;
}

mge_ipu_status mge_ipu_init(mge_ipu_pipeline *pipeline,
                            const mge_ipu_config *config)
{
    mge_ipu_status status;

    if (pipeline == NULL) {
        return MGE_IPU_ERR_NULL;
    }
    memset(pipeline, 0, sizeof(*pipeline));
    pipeline->state = MGE_IPU_ERROR;
    pipeline->last_slot_used = 1; /* primeiro quadro vai ao slot 0 */
    status = mge_ipu_validate_config(config);
    if (status != MGE_IPU_OK) {
        return status;
    }
    pipeline->config = *config;
    if (pipeline->config.audio_rate_permille == 0) {
        pipeline->config.audio_rate_permille = 1000;
    }
    if (pipeline->config.sync_tolerance_us == 0) {
        pipeline->config.sync_tolerance_us =
            MGE_IPU_DEFAULT_SYNC_TOLERANCE_US;
    }
    pipeline->prebuffer_bytes = prebuffer_bytes_for(config);
    pipeline->state = MGE_IPU_PRIMING;
    return MGE_IPU_OK;
}

uint32_t mge_ipu_feed(mge_ipu_pipeline *pipeline, uint32_t bytes)
{
    uint32_t free_bytes;
    uint32_t accepted;

    if (pipeline == NULL || pipeline->state == MGE_IPU_IDLE ||
        pipeline->state == MGE_IPU_FINISHED ||
        pipeline->state == MGE_IPU_ERROR) {
        return 0;
    }
    free_bytes = pipeline->config.input_capacity_bytes -
                 pipeline->input_buffered_bytes;
    accepted = bytes < free_bytes ? bytes : free_bytes;
    pipeline->input_buffered_bytes += accepted;
    pipeline->stats.bytes_fed += accepted;
    return accepted;
}

static int stream_done(const mge_ipu_pipeline *pipeline)
{
    uint32_t resolved;

    if (pipeline->config.total_frames == 0) {
        return 0;
    }
    resolved = pipeline->stats.frames_presented +
               pipeline->stats.frames_dropped +
               pipeline->stats.frames_skipped;
    return resolved >= pipeline->config.total_frames &&
           pipeline->slots[0].state == MGE_IPU_SLOT_EMPTY &&
           pipeline->slots[1].state == MGE_IPU_SLOT_EMPTY;
}

static uint64_t frame_pts_us(const mge_ipu_pipeline *pipeline,
                             uint32_t frame_index)
{
    return (uint64_t)frame_index *
           mge_ipu_frame_duration_us(&pipeline->config.track);
}

static int free_slot_index(const mge_ipu_pipeline *pipeline)
{
    int preferred = pipeline->last_slot_used ^ 1;

    if (pipeline->slots[preferred].state == MGE_IPU_SLOT_EMPTY) {
        return preferred;
    }
    if (pipeline->slots[preferred ^ 1].state == MGE_IPU_SLOT_EMPTY) {
        return preferred ^ 1;
    }
    return -1;
}

/*
 * Comeca o proximo quadro se houver slot e bytes. Quadro cujo PTS
 * ja venceu alem da tolerancia e pulado sem decodificar (skip),
 * consumindo os bytes dele para o stream nao dessincronizar.
 * Retorna 1 se comecou ou pulou algum quadro, 0 se travou.
 */
static int begin_next_frame(mge_ipu_pipeline *pipeline)
{
    uint32_t frame_index = pipeline->next_frame_index;
    uint32_t frame_bytes;
    int slot_index;
    mge_ipu_slot *slot;

    if (pipeline->config.total_frames != 0 &&
        frame_index >= pipeline->config.total_frames) {
        return 0;
    }
    frame_bytes = mge_ipu_modeled_frame_bytes(&pipeline->config.track,
                                              frame_index);
    if (pipeline->input_buffered_bytes < frame_bytes) {
        return 0;
    }
    if ((pipeline->state == MGE_IPU_RUNNING ||
         pipeline->state == MGE_IPU_STARVED) &&
        frame_pts_us(pipeline, frame_index) +
                pipeline->config.sync_tolerance_us <
            pipeline->audio_clock_us +
                (uint64_t)mge_ipu_macroblocks_total(
                    pipeline->config.track.width,
                    pipeline->config.track.height) *
                    1000000ull /
                    pipeline->config.mb_capacity_per_second) {
        /*
         * Skip mirando o live-edge com lead de decode: pula ate o
         * primeiro quadro que ainda completa dentro da tolerancia
         * (PTS + tolerancia >= audio + tempo de decode estimado).
         * Pular so ate o PTS atual comecaria um quadro ja condenado
         * a drop quando o decode terminasse.
         */
        pipeline->input_buffered_bytes -= frame_bytes;
        pipeline->stats.bytes_consumed += frame_bytes;
        pipeline->stats.frames_skipped++;
        pipeline->next_frame_index++;
        return 1;
    }
    /*
     * Um decode por vez: o outro slot do double buffer guarda o
     * quadro decodificado esperando o PTS. Comecar dois decodes
     * em paralelo so enfileira latencia (o orcamento de
     * macroblocos e serial de qualquer jeito) e o quadro chega
     * vencido mesmo quando a taxa media bastaria para metade.
     */
    if (pipeline->slots[0].state == MGE_IPU_SLOT_DECODING ||
        pipeline->slots[1].state == MGE_IPU_SLOT_DECODING) {
        return 0;
    }
    slot_index = free_slot_index(pipeline);
    if (slot_index < 0) {
        return 0;
    }
    slot = &pipeline->slots[slot_index];
    slot->state = MGE_IPU_SLOT_DECODING;
    slot->frame_index = frame_index;
    slot->pts_us = frame_pts_us(pipeline, frame_index);
    slot->compressed_bytes = frame_bytes;
    slot->mb_done = 0;
    slot->mb_total = mge_ipu_macroblocks_total(
        pipeline->config.track.width, pipeline->config.track.height);
    pipeline->input_buffered_bytes -= frame_bytes;
    pipeline->stats.bytes_consumed += frame_bytes;
    pipeline->stats.frames_started++;
    pipeline->next_frame_index++;
    pipeline->last_slot_used = slot_index;
    return 1;
}

/* Pixels sinteticos deterministicos por macrobloco (modelo). */
static void fill_macroblock(mge_ipu_slot *slot, uint32_t mb_index)
{
    uint32_t seed = slot->frame_index * 37u + mb_index * 17u;

    slot->yuv_y[mb_index] = (uint8_t)(16u + seed % 220u);
    slot->yuv_u[mb_index] =
        (uint8_t)(96u + (seed / 7u) % 64u);
    slot->yuv_v[mb_index] =
        (uint8_t)(96u + (seed / 13u) % 64u);
}

static void convert_slot(mge_ipu_slot *slot)
{
    uint32_t i;

    for (i = 0; i < slot->mb_total; i++) {
        slot->rgb565[i] = mge_ipu_yuv_to_rgb565(slot->yuv_y[i],
                                                slot->yuv_u[i],
                                                slot->yuv_v[i]);
    }
}

/*
 * Gasta ate budget_mb macroblocos de decode neste tick, comecando
 * quadros novos conforme slots liberam. Retorna o que sobrou.
 */
static uint32_t decode_with_budget(mge_ipu_pipeline *pipeline,
                                   uint32_t budget_mb)
{
    while (budget_mb > 0) {
        mge_ipu_slot *slot = NULL;
        uint32_t step;
        uint32_t i;
        int s;

        for (s = 0; s < 2; s++) {
            if (pipeline->slots[s].state == MGE_IPU_SLOT_DECODING &&
                (slot == NULL ||
                 pipeline->slots[s].frame_index < slot->frame_index)) {
                slot = &pipeline->slots[s];
            }
        }
        if (slot == NULL) {
            if (!begin_next_frame(pipeline)) {
                break;
            }
            continue; /* skip nao gasta orcamento; decode sim */
        }
        step = slot->mb_total - slot->mb_done;
        if (step > budget_mb) {
            step = budget_mb;
        }
        for (i = 0; i < step; i++) {
            fill_macroblock(slot, slot->mb_done + i);
        }
        slot->mb_done += step;
        budget_mb -= step;
        pipeline->stats.macroblocks_decoded += step;
        if (slot->mb_done >= slot->mb_total) {
            convert_slot(slot);
            slot->state = MGE_IPU_SLOT_DECODED;
            pipeline->stats.frames_decoded++;
            pipeline->stats.conversions++;
        }
    }
    return budget_mb;
}

/*
 * Apresenta/descarta quadros decodificados pelo relogio de audio:
 * drop se atrasado alem da tolerancia, hold se adiantado mais de
 * meio quadro, senao apresenta e registra o drift. No maximo um
 * quadro apresentado por tick (o refresh do display nao mostra
 * dois quadros no mesmo instante); drops podem ser varios.
 */
static void present_due(mge_ipu_pipeline *pipeline)
{
    uint32_t half_frame =
        mge_ipu_frame_duration_us(&pipeline->config.track) / 2u;

    for (;;) {
        mge_ipu_slot *slot = NULL;
        int s;

        for (s = 0; s < 2; s++) {
            if (pipeline->slots[s].state == MGE_IPU_SLOT_DECODED &&
                (slot == NULL ||
                 pipeline->slots[s].frame_index < slot->frame_index)) {
                slot = &pipeline->slots[s];
            }
        }
        if (slot == NULL) {
            return;
        }
        if (pipeline->audio_clock_us >
            slot->pts_us + pipeline->config.sync_tolerance_us) {
            slot->state = MGE_IPU_SLOT_EMPTY;
            pipeline->stats.frames_dropped++;
            continue;
        }
        if (slot->pts_us > pipeline->audio_clock_us + half_frame) {
            pipeline->stats.held_ticks++;
            return;
        }
        {
            int64_t drift = (int64_t)pipeline->audio_clock_us -
                            (int64_t)slot->pts_us;
            uint64_t abs_drift =
                drift < 0 ? (uint64_t)(-drift) : (uint64_t)drift;

            pipeline->stats.last_drift_us = drift;
            if (abs_drift > pipeline->stats.max_abs_drift_us) {
                pipeline->stats.max_abs_drift_us = abs_drift;
            }
        }
        slot->state = MGE_IPU_SLOT_EMPTY;
        pipeline->stats.frames_presented++;
        return; /* um quadro por tick */
    }
}

static uint32_t tick_mb_budget(mge_ipu_pipeline *pipeline, uint32_t dt_us)
{
    uint32_t mb_total = mge_ipu_macroblocks_total(
        pipeline->config.track.width, pipeline->config.track.height);
    uint64_t credit_cap = (uint64_t)mb_total * 2ull * 1000ull;
    uint32_t budget_mb;

    pipeline->mb_credit_milli +=
        (uint64_t)pipeline->config.mb_capacity_per_second * dt_us / 1000ull;
    if (pipeline->mb_credit_milli > credit_cap) {
        pipeline->mb_credit_milli = credit_cap;
    }
    budget_mb = (uint32_t)(pipeline->mb_credit_milli / 1000ull);
    pipeline->mb_credit_milli %= 1000ull;
    return budget_mb;
}

static int any_slot_busy(const mge_ipu_pipeline *pipeline)
{
    return pipeline->slots[0].state != MGE_IPU_SLOT_EMPTY ||
           pipeline->slots[1].state != MGE_IPU_SLOT_EMPTY;
}

mge_ipu_state mge_ipu_tick(mge_ipu_pipeline *pipeline, uint32_t dt_us,
                           uint32_t feed_bytes)
{
    if (pipeline == NULL) {
        return MGE_IPU_ERROR;
    }
    if (pipeline->state == MGE_IPU_IDLE ||
        pipeline->state == MGE_IPU_FINISHED ||
        pipeline->state == MGE_IPU_ERROR) {
        return pipeline->state;
    }
    mge_ipu_feed(pipeline, feed_bytes);
    if (pipeline->state == MGE_IPU_PAUSED) {
        return pipeline->state;
    }

    if (pipeline->state == MGE_IPU_PRIMING) {
        uint32_t primed_bytes;
        int s;

        /* Decode adiantado: os dois slots enchem antes do play. O
         * limiar conta buffer + quadros ja decodificados nos slots,
         * senao o decode adiantado drena o buffer e o priming
         * nunca atinge o limiar. */
        decode_with_budget(pipeline, tick_mb_budget(pipeline, dt_us));
        primed_bytes = pipeline->input_buffered_bytes;
        for (s = 0; s < 2; s++) {
            if (pipeline->slots[s].state != MGE_IPU_SLOT_EMPTY) {
                primed_bytes += pipeline->slots[s].compressed_bytes;
            }
        }
        if (primed_bytes >= pipeline->prebuffer_bytes ||
            stream_done(pipeline)) {
            pipeline->audio_clock_us = 0;
            pipeline->state = MGE_IPU_RUNNING;
        }
        if (stream_done(pipeline)) {
            pipeline->state = MGE_IPU_FINISHED;
        }
        return pipeline->state;
    }

    /*
     * RUNNING ou STARVED. Decode antes de apresentar: quadro que
     * completa neste tick pode ser apresentado neste tick, sem um
     * tick extra de latencia empurrando o drift.
     */
    decode_with_budget(pipeline, tick_mb_budget(pipeline, dt_us));
    present_due(pipeline);
    /* Comecar o proximo mesmo sem orcamento de decode restante,
     * para o slot nao ficar ocioso esperando o proximo tick. */
    while (free_slot_index(pipeline) >= 0 && begin_next_frame(pipeline)) {
    }

    if (stream_done(pipeline)) {
        pipeline->state = MGE_IPU_FINISHED;
        return pipeline->state;
    }
    if (!any_slot_busy(pipeline) &&
        (pipeline->config.total_frames == 0 ||
         pipeline->next_frame_index < pipeline->config.total_frames)) {
        pipeline->state = MGE_IPU_STARVED;
        pipeline->stats.starved_ticks++;
    } else {
        pipeline->state = MGE_IPU_RUNNING;
    }
    /*
     * STARVED congela o relogio de audio (rebuffer, mesma semantica
     * do player em fmv.h): cutscene espera a midia em vez de pular
     * o stream inteiro para alcancar um relogio que nao esperou.
     */
    if (pipeline->state == MGE_IPU_RUNNING) {
        pipeline->audio_clock_us += (uint64_t)dt_us *
                                     pipeline->config.audio_rate_permille /
                                     1000ull;
    }
    return pipeline->state;
}

int mge_ipu_pause(mge_ipu_pipeline *pipeline)
{
    if (pipeline == NULL || pipeline->state == MGE_IPU_IDLE ||
        pipeline->state == MGE_IPU_PAUSED ||
        pipeline->state == MGE_IPU_FINISHED ||
        pipeline->state == MGE_IPU_ERROR) {
        return 0;
    }
    pipeline->state_before_pause = pipeline->state;
    pipeline->state = MGE_IPU_PAUSED;
    return 1;
}

int mge_ipu_resume(mge_ipu_pipeline *pipeline)
{
    if (pipeline == NULL || pipeline->state != MGE_IPU_PAUSED) {
        return 0;
    }
    pipeline->state = pipeline->state_before_pause;
    return 1;
}

void mge_ipu_stop(mge_ipu_pipeline *pipeline)
{
    if (pipeline == NULL) {
        return;
    }
    memset(pipeline, 0, sizeof(*pipeline));
    pipeline->state = MGE_IPU_IDLE;
    pipeline->last_slot_used = 1;
}

uint32_t mge_ipu_buffered_bytes(const mge_ipu_pipeline *pipeline)
{
    return pipeline == NULL ? 0 : pipeline->input_buffered_bytes;
}

mge_ipu_slot_state mge_ipu_slot_state_at(const mge_ipu_pipeline *pipeline,
                                         int slot_index)
{
    if (pipeline == NULL || slot_index < 0 || slot_index > 1) {
        return MGE_IPU_SLOT_EMPTY;
    }
    return pipeline->slots[slot_index].state;
}

uint32_t mge_ipu_slot_mb_done(const mge_ipu_pipeline *pipeline,
                               int slot_index)
{
    if (pipeline == NULL || slot_index < 0 || slot_index > 1) {
        return 0;
    }
    return pipeline->slots[slot_index].mb_done;
}

const char *mge_ipu_state_text(mge_ipu_state state)
{
    switch (state) {
    case MGE_IPU_IDLE: return "idle";
    case MGE_IPU_PRIMING: return "priming";
    case MGE_IPU_RUNNING: return "running";
    case MGE_IPU_STARVED: return "starved";
    case MGE_IPU_PAUSED: return "paused";
    case MGE_IPU_FINISHED: return "finished";
    case MGE_IPU_ERROR: return "error";
    }
    return "unknown";
}

const char *mge_ipu_status_text(mge_ipu_status status)
{
    switch (status) {
    case MGE_IPU_OK: return "ok";
    case MGE_IPU_ERR_NULL: return "null";
    case MGE_IPU_ERR_DIMENSIONS: return "dimensions";
    case MGE_IPU_ERR_FPS: return "fps";
    case MGE_IPU_ERR_BITRATE_BUDGET: return "bitrate-budget";
    case MGE_IPU_ERR_BUFFER: return "buffer";
    case MGE_IPU_ERR_CONFIG: return "config";
    }
    return "unknown";
}
