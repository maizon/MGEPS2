#include "mgeps2/fmv.h"

#include <stddef.h>
#include <string.h>

/*
 * Logica do player de FMV (ver fmv.h). Tudo inteiro, sem alocacao:
 * o relogio anda em milissegundos e o buffer e contabilidade de
 * bytes recebidos menos consumidos, nao um buffer de verdade — os
 * bytes em si vivem na plataforma (leitura da midia + IPU no PS2).
 */

int mge_fmv_track_is_valid(const mge_fmv_track *track)
{
    uint32_t total;

    if (track == NULL) {
        return 0;
    }
    if (track->video_bps == 0u || track->fps_x100 == 0u) {
        return 0;
    }
    /* Macrobloco de 16x16: dimensao fora disso nao codifica direito. */
    if (track->width == 0u || track->height == 0u ||
        (track->width % 16u) != 0u || (track->height % 16u) != 0u) {
        return 0;
    }
    total = track->video_bps + track->audio_bps;
    if (total < track->video_bps || total > MGE_FMV_MAX_TOTAL_BPS) {
        return 0; /* overflow ou acima do teto da engine */
    }
    return 1;
}

uint32_t mge_fmv_track_total_bps(const mge_fmv_track *track)
{
    if (track == NULL) {
        return 0;
    }
    return track->video_bps + track->audio_bps;
}

uint32_t mge_fmv_track_bytes_per_second(const mge_fmv_track *track)
{
    uint32_t total = mge_fmv_track_total_bps(track);

    /* Teto: subestimar consumo e o que faz o buffer secar. */
    return (total + 7u) / 8u;
}

uint32_t mge_fmv_usable_bps(uint32_t budget_bytes_per_second,
                            uint32_t margin_permille)
{
    uint64_t usable;

    if (margin_permille > 1000u) {
        margin_permille = 1000u;
    }
    usable = (uint64_t)budget_bytes_per_second * 8u *
             (uint64_t)(1000u - margin_permille) / 1000u;
    if (usable > (uint64_t)UINT32_MAX) {
        return UINT32_MAX;
    }
    return (uint32_t)usable;
}

int mge_fmv_track_fits(const mge_fmv_track *track,
                       uint32_t budget_bytes_per_second,
                       uint32_t margin_permille)
{
    if (!mge_fmv_track_is_valid(track)) {
        return 0;
    }
    return mge_fmv_track_total_bps(track) <=
           mge_fmv_usable_bps(budget_bytes_per_second, margin_permille);
}

int mge_fmv_select_track(const mge_fmv_track *tracks, int track_count,
                         uint32_t budget_bytes_per_second,
                         uint32_t margin_permille)
{
    int best = -1;
    uint32_t best_bps = 0;
    int i;

    if (tracks == NULL || track_count <= 0) {
        return -1;
    }
    for (i = 0; i < track_count; i++) {
        uint32_t total;

        if (!mge_fmv_track_fits(&tracks[i], budget_bytes_per_second,
                                margin_permille)) {
            continue;
        }
        total = mge_fmv_track_total_bps(&tracks[i]);
        if (best < 0 || total > best_bps) {
            best = i;
            best_bps = total;
        }
    }
    return best;
}

/*
 * Escada padrao: video de 6 Mb/s ate 0,9 Mb/s. Com a margem padrao,
 * DISCO (~2,75 MiB/s) pega a primeira com folga de sobra para o disco
 * variar; USB (~750 KiB/s) cai para a faixa de 4,5 Mb/s.
 */
static const mge_fmv_track mge_fmv_default_tracks[] = {
    { 6000000u, 192000u, 640u, 448u, 3000u },
    { 4500000u, 192000u, 512u, 384u, 3000u },
    { 3000000u, 160000u, 512u, 288u, 3000u },
    { 1800000u, 128000u, 384u, 288u, 3000u },
    { 900000u, 96000u, 320u, 240u, 3000u }
};

int mge_fmv_default_track_count(void)
{
    return (int)(sizeof(mge_fmv_default_tracks) /
                 sizeof(mge_fmv_default_tracks[0]));
}

const mge_fmv_track *mge_fmv_default_track(int index)
{
    if (index < 0 || index >= mge_fmv_default_track_count()) {
        return NULL;
    }
    return &mge_fmv_default_tracks[index];
}

uint32_t mge_fmv_bytes_for_ms(const mge_fmv_track *track, uint32_t ms)
{
    uint64_t bytes;

    if (!mge_fmv_track_is_valid(track)) {
        return 0;
    }
    /* Teto, para o buffer calculado nunca ficar curto por arredondar. */
    bytes = ((uint64_t)mge_fmv_track_bytes_per_second(track) * ms +
             999u) / 1000u;
    if (bytes > (uint64_t)UINT32_MAX) {
        return UINT32_MAX;
    }
    return (uint32_t)bytes;
}

uint32_t mge_fmv_ms_for_bytes(const mge_fmv_track *track, uint32_t bytes)
{
    uint32_t rate;

    if (!mge_fmv_track_is_valid(track)) {
        return 0;
    }
    rate = mge_fmv_track_bytes_per_second(track);
    /* Piso: prometer mais tempo do que o buffer tem e mentira. */
    return (uint32_t)(((uint64_t)bytes * 1000u) / rate);
}

uint64_t mge_fmv_estimated_size_bytes(const mge_fmv_track *track,
                                      uint32_t duration_ms)
{
    if (!mge_fmv_track_is_valid(track)) {
        return 0;
    }
    return (uint64_t)mge_fmv_track_bytes_per_second(track) *
           (uint64_t)duration_ms / 1000u;
}

uint32_t mge_fmv_estimated_duration_ms(const mge_fmv_track *track,
                                       uint64_t size_bytes)
{
    uint32_t rate;
    uint64_t ms;

    if (!mge_fmv_track_is_valid(track)) {
        return 0;
    }
    rate = mge_fmv_track_bytes_per_second(track);
    ms = size_bytes * 1000u / rate;
    if (ms > (uint64_t)UINT32_MAX) {
        return UINT32_MAX;
    }
    return (uint32_t)ms;
}

uint32_t mge_fmv_recommended_buffer_bytes(const mge_fmv_track *track,
                                          uint32_t target_buffer_ms,
                                          uint32_t min_bytes,
                                          uint32_t max_bytes)
{
    uint64_t bytes;

    if (!mge_fmv_track_is_valid(track)) {
        return 0;
    }
    bytes = mge_fmv_bytes_for_ms(track, target_buffer_ms);
    /* Arredonda para cima em blocos de leitura. */
    bytes = ((bytes + MGE_FMV_BUFFER_ALIGN_BYTES - 1u) /
             MGE_FMV_BUFFER_ALIGN_BYTES) * MGE_FMV_BUFFER_ALIGN_BYTES;
    if (bytes < (uint64_t)min_bytes) {
        bytes = min_bytes;
    }
    if (max_bytes != 0u && bytes > (uint64_t)max_bytes) {
        bytes = max_bytes;
    }
    if (bytes > (uint64_t)UINT32_MAX) {
        return UINT32_MAX;
    }
    return (uint32_t)bytes;
}

uint32_t mge_fmv_fill_time_ms(const mge_fmv_track *track,
                              uint32_t buffer_ms,
                              uint32_t budget_bytes_per_second)
{
    uint32_t rate;
    uint32_t wanted;
    uint32_t surplus;

    if (!mge_fmv_track_is_valid(track)) {
        return UINT32_MAX;
    }
    rate = mge_fmv_track_bytes_per_second(track);
    if (budget_bytes_per_second <= rate) {
        return UINT32_MAX; /* lendo no maximo o que consome: nao enche */
    }
    wanted = mge_fmv_bytes_for_ms(track, buffer_ms);
    surplus = budget_bytes_per_second - rate;
    /* Teto: tempo de espera arredonda para cima. */
    return (uint32_t)(((uint64_t)wanted * 1000u + surplus - 1u) / surplus);
}

void mge_fmv_init(mge_fmv_player *player)
{
    if (player == NULL) {
        return;
    }
    memset(player, 0, sizeof(*player));
    player->state = MGE_FMV_STOPPED;
    player->track_index = -1;
}

int mge_fmv_open(mge_fmv_player *player, const mge_fmv_track *track,
                 int track_index, uint32_t duration_ms,
                 uint32_t buffer_capacity_bytes, int skippable)
{
    if (player == NULL) {
        return 0;
    }
    mge_fmv_init(player);
    if (!mge_fmv_track_is_valid(track) || duration_ms == 0u ||
        buffer_capacity_bytes == 0u) {
        player->state = MGE_FMV_ERROR;
        return 0;
    }
    player->track = *track;
    player->track_index = track_index;
    player->duration_ms = duration_ms;
    player->buffer_capacity_bytes = buffer_capacity_bytes;
    player->skippable = skippable ? 1 : 0;
    player->state = MGE_FMV_STOPPED;
    return 1;
}

int mge_fmv_play(mge_fmv_player *player)
{
    if (player == NULL) {
        return 0;
    }
    if (player->state != MGE_FMV_STOPPED &&
        player->state != MGE_FMV_PAUSED) {
        return 0;
    }
    if (player->duration_ms == 0u) {
        return 0; /* nada aberto */
    }
    player->state = MGE_FMV_PLAYING;
    return 1;
}

int mge_fmv_pause(mge_fmv_player *player)
{
    if (player == NULL || player->state != MGE_FMV_PLAYING) {
        return 0;
    }
    player->state = MGE_FMV_PAUSED;
    player->buffering = 0;
    return 1;
}

void mge_fmv_stop(mge_fmv_player *player)
{
    mge_fmv_track track;
    int track_index;
    uint32_t duration_ms;
    uint32_t capacity;
    int skippable;

    if (player == NULL) {
        return;
    }
    /* Para e rebobina, mas mantem a cutscene aberta. */
    track = player->track;
    track_index = player->track_index;
    duration_ms = player->duration_ms;
    capacity = player->buffer_capacity_bytes;
    skippable = player->skippable;
    mge_fmv_init(player);
    player->track = track;
    player->track_index = track_index;
    player->duration_ms = duration_ms;
    player->buffer_capacity_bytes = capacity;
    player->skippable = skippable;
    player->state = MGE_FMV_STOPPED;
}

void mge_fmv_fail(mge_fmv_player *player)
{
    if (player != NULL) {
        player->state = MGE_FMV_ERROR;
        player->buffering = 0;
    }
}

int mge_fmv_skip(mge_fmv_player *player)
{
    if (player == NULL || !player->skippable) {
        return 0;
    }
    if (player->state != MGE_FMV_PLAYING &&
        player->state != MGE_FMV_PAUSED) {
        return 0;
    }
    player->position_ms = player->duration_ms;
    player->audio_position_ms = player->duration_ms;
    player->skipped = 1;
    player->buffering = 0;
    player->state = MGE_FMV_FINISHED;
    return 1;
}

void mge_fmv_mark_end_of_stream(mge_fmv_player *player)
{
    if (player != NULL && player->state != MGE_FMV_ERROR) {
        player->end_of_stream = 1;
    }
}

uint32_t mge_fmv_buffered_bytes(const mge_fmv_player *player)
{
    uint64_t buffered;

    if (player == NULL || player->bytes_received <= player->bytes_consumed) {
        return 0;
    }
    buffered = player->bytes_received - player->bytes_consumed;
    if (buffered > (uint64_t)player->buffer_capacity_bytes) {
        buffered = player->buffer_capacity_bytes;
    }
    return (uint32_t)buffered;
}

uint32_t mge_fmv_buffered_ms(const mge_fmv_player *player)
{
    if (player == NULL) {
        return 0;
    }
    return mge_fmv_ms_for_bytes(&player->track,
                                mge_fmv_buffered_bytes(player));
}

uint32_t mge_fmv_feed(mge_fmv_player *player, uint32_t bytes)
{
    uint32_t free_bytes;
    uint32_t accepted;

    if (player == NULL || player->state == MGE_FMV_ERROR ||
        player->state == MGE_FMV_FINISHED) {
        return 0;
    }
    free_bytes = player->buffer_capacity_bytes -
                 mge_fmv_buffered_bytes(player);
    accepted = bytes < free_bytes ? bytes : free_bytes;
    player->bytes_received += accepted;
    return accepted;
}

mge_fmv_state mge_fmv_update(mge_fmv_player *player, uint32_t dt_ms)
{
    uint32_t advance_ms;
    uint32_t buffered_ms;

    if (player == NULL) {
        return MGE_FMV_ERROR;
    }
    if (player->state != MGE_FMV_PLAYING || dt_ms == 0u) {
        return player->state; /* pausado/parado/fim/erro: relogio parado */
    }

    /*
     * O relogio so anda o que o buffer sustenta. Perto do fim nao
     * exige buffer alem da duracao: o ultimo pedaco pode ser menor
     * que a taxa media (creditos parados comprimem bem).
     */
    advance_ms = dt_ms;
    if (advance_ms > player->duration_ms - player->position_ms) {
        advance_ms = player->duration_ms - player->position_ms;
    }
    buffered_ms = mge_fmv_buffered_ms(player);
    player->buffering = 0;
    if (!player->end_of_stream && buffered_ms < advance_ms) {
        advance_ms = buffered_ms;
        player->buffering = 1;
        player->underrun_count++;
    }

    player->position_ms += advance_ms;
    player->audio_position_ms += advance_ms;
    if (player->audio_position_ms > player->duration_ms) {
        player->audio_position_ms = player->duration_ms;
    }
    /*
     * Consumo pela posicao absoluta, nao somando dt: assim o erro de
     * arredondamento nao acumula ao longo da cutscene. No fim, consome
     * tudo que chegou (o arquivo inteiro ja foi apresentado).
     */
    if (player->position_ms >= player->duration_ms) {
        player->bytes_consumed = player->bytes_received;
        player->buffering = 0;
        player->state = MGE_FMV_FINISHED;
    } else {
        uint64_t consumed = (uint64_t)mge_fmv_track_bytes_per_second(
                                &player->track) *
                            player->position_ms / 1000u;
        if (consumed > player->bytes_received) {
            consumed = player->bytes_received;
        }
        player->bytes_consumed = consumed;
    }
    return player->state;
}

uint32_t mge_fmv_position_ms(const mge_fmv_player *player)
{
    return player == NULL ? 0u : player->position_ms;
}

uint32_t mge_fmv_remaining_ms(const mge_fmv_player *player)
{
    if (player == NULL || player->position_ms >= player->duration_ms) {
        return 0;
    }
    return player->duration_ms - player->position_ms;
}

uint32_t mge_fmv_progress_permille(const mge_fmv_player *player)
{
    if (player == NULL || player->duration_ms == 0u) {
        return 0;
    }
    return (uint32_t)(((uint64_t)player->position_ms * 1000u) /
                      player->duration_ms);
}

uint32_t mge_fmv_frame_index(const mge_fmv_player *player)
{
    if (player == NULL) {
        return 0;
    }
    /* posicao_ms * fps / 1000, com fps guardado vezes 100. */
    return (uint32_t)(((uint64_t)player->position_ms *
                       player->track.fps_x100) /
                      100000u);
}

void mge_fmv_set_audio_position(mge_fmv_player *player,
                                uint32_t audio_position_ms)
{
    if (player != NULL) {
        player->audio_position_ms = audio_position_ms;
    }
}

int32_t mge_fmv_drift_ms(const mge_fmv_player *player)
{
    if (player == NULL) {
        return 0;
    }
    return (int32_t)player->audio_position_ms -
           (int32_t)player->position_ms;
}

mge_fmv_sync_action mge_fmv_sync_action_for(const mge_fmv_player *player)
{
    int32_t drift = mge_fmv_drift_ms(player);

    if (drift > MGE_FMV_SYNC_TOLERANCE_MS) {
        return MGE_FMV_SYNC_DROP_VIDEO;
    }
    if (drift < -MGE_FMV_SYNC_TOLERANCE_MS) {
        return MGE_FMV_SYNC_HOLD_VIDEO;
    }
    return MGE_FMV_SYNC_OK;
}

const char *mge_fmv_state_text(mge_fmv_state state)
{
    switch (state) {
    case MGE_FMV_STOPPED: return "parado";
    case MGE_FMV_PLAYING: return "tocando";
    case MGE_FMV_PAUSED: return "pausado";
    case MGE_FMV_FINISHED: return "fim";
    case MGE_FMV_ERROR: return "erro";
    default: return "erro desconhecido";
    }
}
