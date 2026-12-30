#include "mgeps2/disc_stream.h"

#include <limits.h>
#include <math.h>
#include <string.h>

/* Sem malloc, sem I/O: so escalonamento sobre arrays fixos. */

static int finite_float(float value)
{
    return isfinite(value) != 0;
}

static int stream_valid(const mge_disc_stream *stream)
{
    return stream != NULL && stream->config.read != NULL &&
           stream->config.frame_budget_bytes > 0 &&
           stream->config.chunk_size > 0.0f &&
           finite_float(stream->config.chunk_size);
}

static int lod_valid(int lod)
{
    return lod == MGE_LOD_DETAIL || lod == MGE_LOD_SIMPLE;
}

static int find_slot(const mge_disc_stream *stream, int cx, int cz, int lod)
{
    int i;

    for (i = 0; i < MGE_DISC_STREAM_MAX; i++) {
        const mge_disc_stream_entry *entry = &stream->entries[i];
        if (entry->state != MGE_DISC_EMPTY && entry->cx == cx &&
            entry->cz == cz && entry->lod == lod) {
            return i;
        }
    }
    return -1;
}

static void fill_info(const mge_disc_stream_entry *entry,
                      mge_disc_read_info *info)
{
    info->cx = entry->cx;
    info->cz = entry->cz;
    info->lod = entry->lod;
    info->name = entry->name;
    info->total_bytes = entry->total_bytes;
    info->attempt = entry->attempts + 1;
}

/* Remove a entrada avisando on_release. Nao conta como eviction
 * quando o chamador pediu (forget). */
static void remove_entry(mge_disc_stream *stream, int slot, int is_eviction)
{
    mge_disc_stream_entry *entry = &stream->entries[slot];
    mge_disc_read_info info;

    if (entry->state == MGE_DISC_EMPTY) {
        return;
    }
    if (stream->config.on_release != NULL) {
        fill_info(entry, &info);
        stream->config.on_release(stream->config.user, &info, entry->state);
    }
    if (entry->state == MGE_DISC_READY) {
        stream->resident_bytes -= entry->total_bytes;
    }
    if (is_eviction) {
        stream->evictions++;
    }
    if (stream->active_slot == slot) {
        stream->active_slot = -1;
    }
    memset(entry, 0, sizeof(*entry));
    entry->state = MGE_DISC_EMPTY;
    stream->count--;
}

/* Vitima LRU nao fixada num estado; -1 se nao ha. exclude_slot
 * protege uma entrada (ex.: a que acabou de ficar pronta). */
static int lru_victim(const mge_disc_stream *stream,
                      mge_disc_stream_state state, int exclude_slot)
{
    int best = -1;
    int i;

    for (i = 0; i < MGE_DISC_STREAM_MAX; i++) {
        const mge_disc_stream_entry *entry = &stream->entries[i];
        if (i == exclude_slot || entry->state != state ||
            entry->pin_count > 0) {
            continue;
        }
        if (best < 0 ||
            entry->last_used < stream->entries[best].last_used ||
            (entry->last_used == stream->entries[best].last_used &&
             entry->sequence < stream->entries[best].sequence)) {
            best = i;
        }
    }
    return best;
}

/* Expulsa prontos LRU nao fixados ate caber no teto residente.
 * Se so restam fixados (ou o protegido), fica acima do teto:
 * pin e chunk recem-carregado vencem o orcamento, nunca o contrario. */
static void evict_to_resident_budget(mge_disc_stream *stream,
                                     int protect_slot)
{
    if (stream->config.resident_budget_bytes == 0) {
        return;
    }
    while (stream->resident_bytes > stream->config.resident_budget_bytes) {
        int victim = lru_victim(stream, MGE_DISC_READY, protect_slot);
        if (victim < 0) {
            break;
        }
        remove_entry(stream, victim, 1);
    }
}

void mge_disc_stream_config_default(mge_disc_stream_config *config,
                                    mge_disc_read_fn read)
{
    if (config == NULL) {
        return;
    }
    memset(config, 0, sizeof(*config));
    config->read = read;
    config->chunk_size = 64.0f;
    config->lookahead_seconds = 2.0f;
    /* Perfil DISCO de chunk_io.h: 32 KiB/frame a 60 Hz. */
    config->frame_budget_bytes = 32u * 1024u;
    config->max_slice_bytes = 0;
    config->max_read_calls_per_frame = 8;
    config->max_retries = 3;
    config->retry_delay_frames = 30;
    config->preempt_margin = 0.0f;
    config->resident_budget_bytes = 8u * 1024u * 1024u;
}

int mge_disc_stream_init(mge_disc_stream *stream,
                         const mge_disc_stream_config *config)
{
    if (stream == NULL) {
        return 0;
    }
    memset(stream, 0, sizeof(*stream));
    stream->active_slot = -1;
    if (config == NULL || config->read == NULL ||
        !finite_float(config->chunk_size) || config->chunk_size <= 0.0f ||
        !finite_float(config->lookahead_seconds) ||
        config->lookahead_seconds < 0.0f ||
        config->frame_budget_bytes == 0 ||
        config->frame_budget_bytes > (uint32_t)INT_MAX ||
        config->max_read_calls_per_frame <= 0 ||
        config->max_retries < 0 ||
        !finite_float(config->preempt_margin) ||
        config->preempt_margin < 0.0f ||
        config->grid_width < 0 || config->grid_height < 0) {
        return 0;
    }
    stream->config = *config;
    return 1;
}

float mge_disc_stream_priority(float chunk_size, float lookahead_seconds,
                               int cx, int cz,
                               mge_vec3 viewer, mge_vec3 velocity)
{
    float center_x = ((float)cx + 0.5f) * chunk_size;
    float center_z = ((float)cz + 0.5f) * chunk_size;
    float dx = center_x - viewer.x;
    float dz = center_z - viewer.z;
    float ahead = dx * velocity.x + dz * velocity.z;

    /* |centro - (viewer + v*t)|^2 sem o termo constante |v*t|^2. */
    return dx * dx + dz * dz - 2.0f * lookahead_seconds * ahead;
}

int mge_disc_stream_name_for_index(uint32_t index, char *out,
                                   size_t out_capacity)
{
    if (out == NULL || out_capacity < 13u ||
        index > MGE_DISC_STREAM_MAX_INDEX) {
        return 0;
    }
    memcpy(out, "CHUNK", 5);
    out[5] = (char)('0' + (int)(index / 100u));
    out[6] = (char)('0' + (int)((index / 10u) % 10u));
    out[7] = (char)('0' + (int)(index % 10u));
    memcpy(out + 8, ".MGC", 5); /* inclui o '\0' */
    return 1;
}

int mge_disc_stream_index_for_coords(const mge_disc_stream_config *config,
                                     int cx, int cz, int lod,
                                     uint32_t *out_index)
{
    int64_t local_x;
    int64_t local_z;
    int64_t index;

    if (config == NULL || out_index == NULL || !lod_valid(lod) ||
        config->grid_width <= 0 || config->grid_height <= 0) {
        return 0;
    }
    local_x = (int64_t)cx - (int64_t)config->grid_origin_x;
    local_z = (int64_t)cz - (int64_t)config->grid_origin_z;
    if (local_x < 0 || local_x >= config->grid_width ||
        local_z < 0 || local_z >= config->grid_height) {
        return 0;
    }
    index = (((int64_t)lod * config->grid_height) + local_z) *
                config->grid_width +
            local_x;
    if (index < 0 || index > (int64_t)MGE_DISC_STREAM_MAX_INDEX) {
        return 0;
    }
    *out_index = (uint32_t)index;
    return 1;
}

mge_disc_request_result mge_disc_stream_request(mge_disc_stream *stream,
                                                int cx, int cz, int lod,
                                                uint32_t estimated_bytes)
{
    int slot;
    int i;
    char name[MGE_DISC_STREAM_NAME_MAX];

    if (!stream_valid(stream) || !lod_valid(lod) ||
        estimated_bytes > MGE_CHUNK_MAX_BYTES) {
        if (stream != NULL && stream->config.read != NULL) {
            stream->requests_rejected++;
        }
        return MGE_DISC_REQ_INVALID;
    }

    slot = find_slot(stream, cx, cz, lod);
    if (slot >= 0) {
        mge_disc_stream_entry *entry = &stream->entries[slot];
        if (entry->state == MGE_DISC_ERROR) {
            stream->requests_rejected++;
            return MGE_DISC_REQ_ERROR_STATE;
        }
        entry->last_used = ++stream->clock;
        if ((entry->state == MGE_DISC_QUEUED ||
             entry->state == MGE_DISC_LOADING) &&
            entry->total_bytes == 0 && estimated_bytes > 0) {
            entry->total_bytes = estimated_bytes;
        }
        stream->requests_duplicate++;
        return MGE_DISC_REQ_DUPLICATE;
    }

    /* Nome antes de evictar: pedido impossivel nao expulsa ninguem. */
    name[0] = '\0';
    if (stream->config.grid_width > 0 && stream->config.grid_height > 0) {
        uint32_t index;
        if (!mge_disc_stream_index_for_coords(&stream->config, cx, cz, lod,
                                              &index) ||
            !mge_disc_stream_name_for_index(index, name, sizeof(name))) {
            stream->requests_rejected++;
            return MGE_DISC_REQ_OUT_OF_GRID;
        }
    }

    slot = -1;
    for (i = 0; i < MGE_DISC_STREAM_MAX; i++) {
        if (stream->entries[i].state == MGE_DISC_EMPTY) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        /* Erro residente vale menos que pronto: sai primeiro. */
        slot = lru_victim(stream, MGE_DISC_ERROR, -1);
        if (slot < 0) {
            slot = lru_victim(stream, MGE_DISC_READY, -1);
        }
        if (slot < 0) {
            stream->requests_rejected++;
            return MGE_DISC_REQ_FULL;
        }
        remove_entry(stream, slot, 1);
    }

    memset(&stream->entries[slot], 0, sizeof(stream->entries[slot]));
    stream->entries[slot].cx = cx;
    stream->entries[slot].cz = cz;
    stream->entries[slot].lod = lod;
    stream->entries[slot].state = MGE_DISC_QUEUED;
    memcpy(stream->entries[slot].name, name, sizeof(name));
    stream->entries[slot].total_bytes = estimated_bytes;
    stream->entries[slot].sequence = stream->next_sequence++;
    stream->entries[slot].last_used = ++stream->clock;
    stream->count++;
    stream->requests_accepted++;
    return MGE_DISC_REQ_ACCEPTED;
}

/* Melhor candidato fora o ativo: pedido elegivel ou carregando
 * pausado (preemptado antes). Desempate FIFO, depois coordenada. */
static int best_candidate(const mge_disc_stream *stream,
                          mge_vec3 viewer, mge_vec3 velocity,
                          float *out_priority)
{
    int best = -1;
    float best_priority = 0.0f;
    int i;

    for (i = 0; i < MGE_DISC_STREAM_MAX; i++) {
        const mge_disc_stream_entry *entry = &stream->entries[i];
        float priority;

        if (i == stream->active_slot) {
            continue;
        }
        if (entry->state == MGE_DISC_QUEUED) {
            if (stream->frame < entry->retry_not_before) {
                continue;
            }
        } else if (entry->state != MGE_DISC_LOADING) {
            continue;
        }
        priority = mge_disc_stream_priority(stream->config.chunk_size,
                                            stream->config.lookahead_seconds,
                                            entry->cx, entry->cz,
                                            viewer, velocity);
        if (best < 0 || priority < best_priority ||
            (priority == best_priority &&
             (entry->sequence < stream->entries[best].sequence ||
              (entry->sequence == stream->entries[best].sequence &&
               (entry->cx < stream->entries[best].cx ||
                (entry->cx == stream->entries[best].cx &&
                 (entry->cz < stream->entries[best].cz ||
                  (entry->cz == stream->entries[best].cz &&
                   entry->lod < stream->entries[best].lod)))))))) {
            best = i;
            best_priority = priority;
        }
    }
    if (best >= 0 && out_priority != NULL) {
        *out_priority = best_priority;
    }
    return best;
}

static void complete_entry(mge_disc_stream *stream, int slot)
{
    mge_disc_stream_entry *entry = &stream->entries[slot];
    mge_disc_read_info info;

    entry->state = MGE_DISC_READY;
    entry->total_bytes = entry->bytes_done;
    entry->last_used = ++stream->clock;
    stream->resident_bytes += entry->total_bytes;
    if (stream->resident_bytes > stream->peak_resident_bytes) {
        stream->peak_resident_bytes = stream->resident_bytes;
    }
    stream->completed++;
    if (stream->active_slot == slot) {
        stream->active_slot = -1;
    }
    if (stream->config.on_ready != NULL) {
        fill_info(entry, &info);
        stream->config.on_ready(stream->config.user, &info,
                                entry->bytes_done);
    }
    evict_to_resident_budget(stream, slot);
}

static void fail_entry(mge_disc_stream *stream, int slot)
{
    mge_disc_stream_entry *entry = &stream->entries[slot];
    uint32_t wait;

    entry->attempts++;
    entry->bytes_done = 0; /* retry recomeca do zero, sobrescrevendo */
    if (stream->active_slot == slot) {
        stream->active_slot = -1;
    }
    if (entry->attempts > stream->config.max_retries) {
        entry->state = MGE_DISC_ERROR;
        entry->last_used = ++stream->clock;
        stream->failed++;
        return;
    }
    if (stream->config.retry_delay_frames >
        UINT32_MAX / (uint32_t)entry->attempts) {
        wait = UINT32_MAX / 2u;
    } else {
        wait = stream->config.retry_delay_frames * (uint32_t)entry->attempts;
    }
    if (wait == 0) {
        wait = 1; /* nunca retenta no mesmo frame da falha */
    }
    entry->state = MGE_DISC_QUEUED;
    entry->retry_not_before = stream->frame + wait;
    stream->retries++;
}

int mge_disc_stream_pump(mge_disc_stream *stream,
                         mge_vec3 viewer, mge_vec3 velocity)
{
    uint32_t remaining;
    int frame_bytes = 0;
    int calls = 0;

    if (!stream_valid(stream) ||
        !finite_float(viewer.x) || !finite_float(viewer.y) ||
        !finite_float(viewer.z) || !finite_float(velocity.x) ||
        !finite_float(velocity.y) || !finite_float(velocity.z)) {
        return -1;
    }
    stream->frame++;
    remaining = stream->config.frame_budget_bytes;

    while (remaining > 0 &&
           calls < stream->config.max_read_calls_per_frame) {
        int slot;
        mge_disc_stream_entry *entry;
        mge_disc_read_info info;
        uint32_t slice;
        int32_t result;

        if (stream->active_slot >= 0 &&
            stream->entries[stream->active_slot].state != MGE_DISC_LOADING) {
            stream->active_slot = -1;
        }
        if (stream->active_slot >= 0 &&
            stream->config.preempt_margin > 0.0f) {
            float candidate_priority = 0.0f;
            int candidate = best_candidate(stream, viewer, velocity,
                                           &candidate_priority);
            if (candidate >= 0) {
                const mge_disc_stream_entry *active =
                    &stream->entries[stream->active_slot];
                float active_priority = mge_disc_stream_priority(
                    stream->config.chunk_size,
                    stream->config.lookahead_seconds,
                    active->cx, active->cz, viewer, velocity);
                if (candidate_priority + stream->config.preempt_margin <
                    active_priority) {
                    stream->active_slot = candidate;
                }
            }
        }
        if (stream->active_slot < 0) {
            stream->active_slot =
                best_candidate(stream, viewer, velocity, NULL);
            if (stream->active_slot < 0) {
                break;
            }
        }
        slot = stream->active_slot;
        entry = &stream->entries[slot];
        entry->state = MGE_DISC_LOADING;

        /* Tamanho aprendido depois, ja coberto pelo que leu. */
        if (entry->total_bytes > 0 &&
            entry->bytes_done >= entry->total_bytes) {
            entry->bytes_done = entry->total_bytes;
            complete_entry(stream, slot);
            continue;
        }

        slice = remaining;
        if (stream->config.max_slice_bytes > 0 &&
            slice > stream->config.max_slice_bytes) {
            slice = stream->config.max_slice_bytes;
        }
        if (entry->total_bytes > 0 &&
            slice > entry->total_bytes - entry->bytes_done) {
            slice = entry->total_bytes - entry->bytes_done;
        }

        fill_info(entry, &info);
        result = stream->config.read(stream->config.user, &info,
                                     entry->bytes_done, slice);
        calls++;
        stream->read_calls++;

        /* O callback nao pode mutar o streamer, mas se a entrada
         * sumiu mesmo assim, nao mexe em memoria alheia. */
        entry = &stream->entries[slot];
        if (entry->state != MGE_DISC_LOADING) {
            stream->active_slot = -1;
            continue;
        }

        if (result < 0 || (uint32_t)result > slice) {
            fail_entry(stream, slot);
            continue;
        }
        if (result == 0) {
            if (entry->total_bytes == 0 && entry->bytes_done > 0) {
                complete_entry(stream, slot); /* EOF, tamanho era livre */
            } else {
                fail_entry(stream, slot); /* vazio ou truncado */
            }
            continue;
        }

        entry->bytes_done += (uint32_t)result;
        entry->last_used = ++stream->clock;
        remaining -= (uint32_t)result;
        frame_bytes += (int)result;
        stream->bytes_read_total += (uint64_t)(uint32_t)result;

        if (entry->total_bytes > 0 &&
            entry->bytes_done >= entry->total_bytes) {
            complete_entry(stream, slot);
        }
        /* Leitura curta ou fatia cheia: o loop continua no mesmo
         * ativo enquanto houver orcamento e chamadas. */
    }
    return frame_bytes;
}

const mge_disc_stream_entry *mge_disc_stream_find(
    const mge_disc_stream *stream, int cx, int cz, int lod)
{
    int slot;

    if (stream == NULL) {
        return NULL;
    }
    slot = find_slot(stream, cx, cz, lod);
    return slot >= 0 ? &stream->entries[slot] : NULL;
}

const mge_disc_stream_entry *mge_disc_stream_entry_at(
    const mge_disc_stream *stream, int slot)
{
    if (stream == NULL || slot < 0 || slot >= MGE_DISC_STREAM_MAX ||
        stream->entries[slot].state == MGE_DISC_EMPTY) {
        return NULL;
    }
    return &stream->entries[slot];
}

int mge_disc_stream_count_state(const mge_disc_stream *stream,
                                mge_disc_stream_state state)
{
    int total = 0;
    int i;

    if (stream == NULL) {
        return 0;
    }
    if (state == MGE_DISC_EMPTY) {
        return MGE_DISC_STREAM_MAX - stream->count;
    }
    for (i = 0; i < MGE_DISC_STREAM_MAX; i++) {
        if (stream->entries[i].state == state) {
            total++;
        }
    }
    return total;
}

int mge_disc_stream_touch(mge_disc_stream *stream, int cx, int cz, int lod)
{
    int slot;

    if (!stream_valid(stream)) {
        return 0;
    }
    slot = find_slot(stream, cx, cz, lod);
    if (slot < 0) {
        return 0;
    }
    stream->entries[slot].last_used = ++stream->clock;
    return 1;
}

int mge_disc_stream_pin(mge_disc_stream *stream, int cx, int cz, int lod)
{
    int slot;

    if (!stream_valid(stream)) {
        return 0;
    }
    slot = find_slot(stream, cx, cz, lod);
    if (slot < 0) {
        return 0;
    }
    if (stream->entries[slot].pin_count < INT_MAX) {
        stream->entries[slot].pin_count++;
    }
    return 1;
}

int mge_disc_stream_unpin(mge_disc_stream *stream, int cx, int cz, int lod)
{
    int slot;

    if (!stream_valid(stream)) {
        return 0;
    }
    slot = find_slot(stream, cx, cz, lod);
    if (slot < 0) {
        return 0;
    }
    if (stream->entries[slot].pin_count > 0) {
        stream->entries[slot].pin_count--;
    }
    return 1;
}

int mge_disc_stream_forget(mge_disc_stream *stream, int cx, int cz, int lod)
{
    int slot;

    if (!stream_valid(stream)) {
        return 0;
    }
    slot = find_slot(stream, cx, cz, lod);
    if (slot < 0) {
        return 0;
    }
    remove_entry(stream, slot, 0);
    return 1;
}

int mge_disc_stream_retry(mge_disc_stream *stream, int cx, int cz, int lod)
{
    int slot;
    mge_disc_stream_entry *entry;

    if (!stream_valid(stream)) {
        return 0;
    }
    slot = find_slot(stream, cx, cz, lod);
    if (slot < 0) {
        return 0;
    }
    entry = &stream->entries[slot];
    if (entry->state == MGE_DISC_ERROR) {
        entry->attempts = 0;
        entry->bytes_done = 0;
        entry->state = MGE_DISC_QUEUED;
        entry->retry_not_before = stream->frame;
        entry->last_used = ++stream->clock;
        return 1;
    }
    if (entry->state == MGE_DISC_QUEUED) {
        entry->retry_not_before = stream->frame;
        return 1;
    }
    return 0;
}

int mge_disc_stream_set_frame_budget(mge_disc_stream *stream,
                                     uint32_t frame_budget_bytes)
{
    if (!stream_valid(stream) || frame_budget_bytes == 0 ||
        frame_budget_bytes > (uint32_t)INT_MAX) {
        return 0;
    }
    stream->config.frame_budget_bytes = frame_budget_bytes;
    return 1;
}
