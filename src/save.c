#include "mgeps2/save.h"

#include <string.h>

/* Checksum FNV-1a de 32 bits sobre os bytes dados. */
static uint32_t checksum(const uint8_t *bytes, int count)
{
    uint32_t hash = 2166136261u;
    int i;
    for (i = 0; i < count; i++) {
        hash ^= (uint32_t)bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

static void put_u32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)(value & 0xffu);
    out[1] = (uint8_t)((value >> 8) & 0xffu);
    out[2] = (uint8_t)((value >> 16) & 0xffu);
    out[3] = (uint8_t)((value >> 24) & 0xffu);
}

static uint32_t get_u32(const uint8_t *in)
{
    return (uint32_t)in[0] | ((uint32_t)in[1] << 8) |
           ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
}

static void put_f32(uint8_t *out, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    put_u32(out, bits);
}

static float get_f32(const uint8_t *in)
{
    uint32_t bits = get_u32(in);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

void mge_save_init(mge_save_data *data, uint8_t slot)
{
    int i;
    if (!data) return;
    data->slot = slot;
    data->position = mge_vec3_make(0.0f, 0.0f, 0.0f);
    data->health = 100;
    data->money = 0;
    data->progress = 0;
    for (i = 0; i < MGE_SAVE_MISSION_FLAG_WORDS; i++)
        data->mission_flags[i] = 0;
}

void mge_save_set_mission_flag(mge_save_data *data, int index, int value)
{
    int word, bit;
    if (!data || index < 0 ||
        index >= MGE_SAVE_MISSION_FLAG_WORDS * 32)
        return;
    word = index / 32;
    bit = index % 32;
    if (value)
        data->mission_flags[word] |= (1u << bit);
    else
        data->mission_flags[word] &= ~(1u << bit);
}

int mge_save_get_mission_flag(const mge_save_data *data, int index)
{
    if (!data || index < 0 || index >= MGE_SAVE_MISSION_FLAG_WORDS * 32)
        return 0;
    return (data->mission_flags[index / 32] >> (index % 32)) & 1u;
}

int mge_save_serialize(const mge_save_data *data, uint8_t *out, int capacity)
{
    int i;
    if (!data || !out) return MGE_SAVE_ERR_NULL;
    if (capacity < MGE_SAVE_SIZE) return MGE_SAVE_ERR_SIZE;
    if (data->slot >= MGE_SAVE_MAX_SLOTS) return MGE_SAVE_ERR_SLOT;

    out[0] = 'M';
    out[1] = 'G';
    out[2] = 'E';
    out[3] = 'S';
    out[4] = (uint8_t)MGE_SAVE_VERSION;
    out[5] = data->slot;
    out[6] = 0;
    out[7] = 0;
    put_f32(out + 8, data->position.x);
    put_f32(out + 12, data->position.y);
    put_f32(out + 16, data->position.z);
    put_u32(out + 20, (uint32_t)data->health);
    put_u32(out + 24, (uint32_t)data->money);
    put_u32(out + 28, (uint32_t)data->progress);
    for (i = 0; i < MGE_SAVE_MISSION_FLAG_WORDS; i++)
        put_u32(out + 32 + i * 4, data->mission_flags[i]);
    put_u32(out + 48, checksum(out, 48));
    return MGE_SAVE_SIZE;
}

int mge_save_deserialize(const uint8_t *in, int size, mge_save_data *out)
{
    mge_save_data parsed;
    int i;
    if (!in || !out) return MGE_SAVE_ERR_NULL;
    if (size < MGE_SAVE_SIZE) return MGE_SAVE_ERR_SIZE;
    if (in[0] != 'M' || in[1] != 'G' || in[2] != 'E' || in[3] != 'S')
        return MGE_SAVE_ERR_MAGIC;
    if (in[4] != (uint8_t)MGE_SAVE_VERSION) return MGE_SAVE_ERR_VERSION;
    if (in[5] >= MGE_SAVE_MAX_SLOTS) return MGE_SAVE_ERR_SLOT;
    if (get_u32(in + 48) != checksum(in, 48)) return MGE_SAVE_ERR_CHECKSUM;

    /* So escreve na saida depois de validar tudo. */
    parsed.slot = in[5];
    parsed.position = mge_vec3_make(get_f32(in + 8), get_f32(in + 12),
                                    get_f32(in + 16));
    parsed.health = (int32_t)get_u32(in + 20);
    parsed.money = (int32_t)get_u32(in + 24);
    parsed.progress = (int32_t)get_u32(in + 28);
    for (i = 0; i < MGE_SAVE_MISSION_FLAG_WORDS; i++)
        parsed.mission_flags[i] = get_u32(in + 32 + i * 4);
    *out = parsed;
    return MGE_SAVE_OK;
}
