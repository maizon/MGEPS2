#include "mgeps2/audio.h"

static float clampf(float value, float low, float high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static int16_t clamp_sample(float value)
{
    if (value > 32767.0f) return 32767;
    if (value < -32768.0f) return -32768;
    return (int16_t)value;
}

void mge_audio_mixer_init(mge_audio_mixer *mixer)
{
    int i;
    if (!mixer) return;
    for (i = 0; i < MGE_AUDIO_MAX_CHANNELS; i++) {
        mixer->channels[i].samples = 0;
        mixer->channels[i].length = 0;
        mixer->channels[i].position = 0;
        mixer->channels[i].loop = 0;
        mixer->channels[i].active = 0;
        mixer->channels[i].volume = 1.0f;
        mixer->channels[i].pan = 0.0f;
        mixer->channels[i].priority = 0;
        mixer->channels[i].started = 0;
    }
    mixer->master_volume = 1.0f;
    mixer->sequence = 0;
    mixer->stolen = 0;
}

static int start_channel(mge_audio_mixer *mixer, int index,
                         const int16_t *samples, int length,
                         float volume, float pan, int loop, int priority)
{
    mge_audio_channel *ch = &mixer->channels[index];
    ch->samples = samples;
    ch->length = length;
    ch->position = 0;
    ch->loop = loop ? 1 : 0;
    ch->active = 1;
    ch->volume = clampf(volume, 0.0f, 1.0f);
    ch->pan = clampf(pan, -1.0f, 1.0f);
    ch->priority = priority;
    ch->started = ++mixer->sequence;
    return index;
}

int mge_audio_play(mge_audio_mixer *mixer, const int16_t *samples,
                   int length, float volume, float pan, int loop)
{
    return mge_audio_play_priority(mixer, samples, length, volume, pan,
                                   loop, 0);
}

int mge_audio_play_priority(mge_audio_mixer *mixer, const int16_t *samples,
                            int length, float volume, float pan, int loop,
                            int priority)
{
    int i, victim = -1;
    if (!mixer || !samples || length <= 0) return -1;
    for (i = 0; i < MGE_AUDIO_MAX_CHANNELS; i++) {
        if (!mixer->channels[i].active) {
            return start_channel(mixer, i, samples, length, volume, pan,
                                 loop, priority);
        }
    }
    /* Cheio: vitima = menor prioridade, empate = mais velho. */
    for (i = 0; i < MGE_AUDIO_MAX_CHANNELS; i++) {
        mge_audio_channel *ch = &mixer->channels[i];
        if (victim < 0 ||
            ch->priority < mixer->channels[victim].priority ||
            (ch->priority == mixer->channels[victim].priority &&
             ch->started < mixer->channels[victim].started)) {
            victim = i;
        }
    }
    if (victim < 0 || priority <= mixer->channels[victim].priority) {
        return -1;
    }
    mixer->stolen++;
    return start_channel(mixer, victim, samples, length, volume, pan,
                         loop, priority);
}

static mge_audio_channel *channel_at(mge_audio_mixer *mixer, int channel)
{
    if (!mixer || channel < 0 || channel >= MGE_AUDIO_MAX_CHANNELS)
        return 0;
    return &mixer->channels[channel];
}

void mge_audio_stop(mge_audio_mixer *mixer, int channel)
{
    mge_audio_channel *ch = channel_at(mixer, channel);
    if (ch) ch->active = 0;
}

void mge_audio_stop_all(mge_audio_mixer *mixer)
{
    int i;
    if (!mixer) return;
    for (i = 0; i < MGE_AUDIO_MAX_CHANNELS; i++)
        mixer->channels[i].active = 0;
}

int mge_audio_is_active(const mge_audio_mixer *mixer, int channel)
{
    if (!mixer || channel < 0 || channel >= MGE_AUDIO_MAX_CHANNELS)
        return 0;
    return mixer->channels[channel].active;
}

void mge_audio_set_volume(mge_audio_mixer *mixer, int channel, float volume)
{
    mge_audio_channel *ch = channel_at(mixer, channel);
    if (ch) ch->volume = clampf(volume, 0.0f, 1.0f);
}

void mge_audio_set_pan(mge_audio_mixer *mixer, int channel, float pan)
{
    mge_audio_channel *ch = channel_at(mixer, channel);
    if (ch) ch->pan = clampf(pan, -1.0f, 1.0f);
}

void mge_audio_set_master_volume(mge_audio_mixer *mixer, float volume)
{
    if (mixer) mixer->master_volume = clampf(volume, 0.0f, 1.0f);
}

int mge_audio_mix(mge_audio_mixer *mixer, int16_t *out, int frames)
{
    int f, i, active = 0;
    if (!mixer || !out || frames <= 0) return 0;

    /* Quadro a quadro: soma em float e limita so no fim, para canais
     * que se cancelam nao perderem precisao no meio do caminho. */
    for (f = 0; f < frames; f++) {
        float left = 0.0f, right = 0.0f;
        for (i = 0; i < MGE_AUDIO_MAX_CHANNELS; i++) {
            mge_audio_channel *ch = &mixer->channels[i];
            float sample, gain_l, gain_r;
            if (!ch->active || !ch->samples || ch->length <= 0) continue;
            if (ch->position >= ch->length) {
                if (ch->loop)
                    ch->position = 0;
                else {
                    ch->active = 0;
                    continue;
                }
            }
            sample = (float)ch->samples[ch->position++];
            /* Pan linear: o lado oposto ao pan perde ganho ate zerar. */
            gain_l = ch->volume * (ch->pan > 0.0f ? 1.0f - ch->pan : 1.0f);
            gain_r = ch->volume * (ch->pan < 0.0f ? 1.0f + ch->pan : 1.0f);
            left += sample * gain_l;
            right += sample * gain_r;
            if (ch->position >= ch->length && !ch->loop) ch->active = 0;
        }
        out[f * 2] = clamp_sample(left * mixer->master_volume);
        out[f * 2 + 1] = clamp_sample(right * mixer->master_volume);
    }

    for (i = 0; i < MGE_AUDIO_MAX_CHANNELS; i++)
        if (mixer->channels[i].active) active++;
    return active;
}

void mge_audio_ring_init(mge_audio_ring *ring)
{
    int i;
    if (!ring) return;
    for (i = 0; i < MGE_AUDIO_RING_FRAMES * 2; i++) ring->buffer[i] = 0;
    ring->head = 0;
    ring->tail = 0;
    ring->count = 0;
    ring->underrun_frames = 0;
    ring->underrun_events = 0;
}

int mge_audio_ring_available(const mge_audio_ring *ring)
{
    return ring ? ring->count : 0;
}

int mge_audio_ring_free(const mge_audio_ring *ring)
{
    return ring ? MGE_AUDIO_RING_FRAMES - ring->count : 0;
}

int mge_audio_ring_push(mge_audio_ring *ring, const int16_t *in, int frames)
{
    int written = 0;
    if (!ring || !in || frames <= 0) return 0;
    while (written < frames && ring->count < MGE_AUDIO_RING_FRAMES) {
        ring->buffer[ring->tail * 2] = in[written * 2];
        ring->buffer[ring->tail * 2 + 1] = in[written * 2 + 1];
        ring->tail = (ring->tail + 1) % MGE_AUDIO_RING_FRAMES;
        ring->count++;
        written++;
    }
    return written;
}

int mge_audio_ring_pull(mge_audio_ring *ring, int16_t *out, int frames)
{
    int read = 0;
    if (!ring || !out || frames <= 0) return 0;
    while (read < frames && ring->count > 0) {
        out[read * 2] = ring->buffer[ring->head * 2];
        out[read * 2 + 1] = ring->buffer[ring->head * 2 + 1];
        ring->head = (ring->head + 1) % MGE_AUDIO_RING_FRAMES;
        ring->count--;
        read++;
    }
    if (read < frames) {
        int missing = frames - read;
        int f;
        for (f = read; f < frames; f++) {
            out[f * 2] = 0;
            out[f * 2 + 1] = 0;
        }
        ring->underrun_frames += (unsigned int)missing;
        ring->underrun_events++;
    }
    return read;
}

int mge_audio_stream_pump(mge_audio_mixer *mixer, mge_audio_ring *ring,
                          int max_frames)
{
    int16_t scratch[256 * 2];
    int produced = 0;
    if (!mixer || !ring || max_frames <= 0) return 0;
    while (produced < max_frames) {
        int want = max_frames - produced;
        int room = mge_audio_ring_free(ring);
        int chunk, pushed;
        if (room <= 0) break;
        if (want > room) want = room;
        if (want > 256) want = 256;
        chunk = want;
        mge_audio_mix(mixer, scratch, chunk);
        pushed = mge_audio_ring_push(ring, scratch, chunk);
        produced += pushed;
        if (pushed < chunk) break;
    }
    return produced;
}
