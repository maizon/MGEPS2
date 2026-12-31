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
    {   /* NaN/infinito no save v1 nao envenena o mundo. */
        uint32_t bx = get_u32(in + 8), by = get_u32(in + 12),
                 bz = get_u32(in + 16);
        if ((bx & 0x7f800000u) == 0x7f800000u ||
            (by & 0x7f800000u) == 0x7f800000u ||
            (bz & 0x7f800000u) == 0x7f800000u)
            return MGE_SAVE_ERR_DATA;
    }
    parsed.health = (int32_t)get_u32(in + 20);
    parsed.money = (int32_t)get_u32(in + 24);
    parsed.progress = (int32_t)get_u32(in + 28);
    for (i = 0; i < MGE_SAVE_MISSION_FLAG_WORDS; i++)
        parsed.mission_flags[i] = get_u32(in + 32 + i * 4);
    *out = parsed;
    return MGE_SAVE_OK;
}

/* ---- Estado completo do mundo (bloco companheiro "MGEW") ---- */

/* Deslocamentos do layout documentado em save.h. */
enum {
    WORLD_OFF_VERSION = 4,
    WORLD_OFF_SLOT = 5,
    WORLD_OFF_WEATHER = 6,
    WORLD_OFF_ENTITY_COUNT = 7,
    WORLD_OFF_TOTAL_SIZE = 8,
    WORLD_OFF_SEQUENCE = 12,
    WORLD_OFF_TIME = 16,
    WORLD_OFF_PLAYER_POS = 20,
    WORLD_OFF_PLAYER_HEADING = 32,
    WORLD_OFF_VEHICLE_ID = 36,
    WORLD_OFF_VEHICLE_POS = 40,
    WORLD_OFF_VEHICLE_HEADING = 52,
    WORLD_OFF_ZONE_DAMAGE = 56,
    WORLD_OFF_RESERVED = 60,
    WORLD_OFF_ENTITIES = 64,
    WORLD_ENTITY_RECORD = 24,
    WORLD_OFF_INVENTORY = WORLD_OFF_ENTITIES +
                          MGE_WORLD_MAX_ENTITIES * WORLD_ENTITY_RECORD,
    WORLD_ITEM_RECORD = 4,
    WORLD_OFF_CHECKSUM = WORLD_OFF_INVENTORY +
                         MGE_WORLD_INVENTORY_SIZE * WORLD_ITEM_RECORD
};

/* O layout tem que fechar exatamente no tamanho publicado. */
typedef char mge_world_layout_check[
    (WORLD_OFF_CHECKSUM + 4 == MGE_WORLD_SAVE_SIZE) ? 1 : -1];

static void put_u16(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)(value & 0xffu);
    out[1] = (uint8_t)((value >> 8) & 0xffu);
}

static uint16_t get_u16(const uint8_t *in)
{
    return (uint16_t)((uint16_t)in[0] | (uint16_t)((uint16_t)in[1] << 8));
}

static void put_vec3(uint8_t *out, mge_vec3 value)
{
    put_f32(out, value.x);
    put_f32(out + 4, value.y);
    put_f32(out + 8, value.z);
}

static mge_vec3 get_vec3(const uint8_t *in)
{
    return mge_vec3_make(get_f32(in), get_f32(in + 4), get_f32(in + 8));
}

/* 1 se o float e finito (nem NaN nem infinito), pelos bits. */
static int float_finite(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return (bits & 0x7f800000u) != 0x7f800000u;
}

static int vec3_finite(mge_vec3 value)
{
    return float_finite(value.x) && float_finite(value.y) &&
           float_finite(value.z);
}

/* Valida as faixas e a consistencia do estado (sem olhar bytes).
 * Retorna MGE_SAVE_OK ou o codigo do primeiro problema. */
static int world_state_check(const mge_world_state *state)
{
    int i, j;
    if (state->slot >= MGE_SAVE_MAX_SLOTS) return MGE_SAVE_ERR_SLOT;
    if (state->weather >= MGE_WEATHER_COUNT) return MGE_SAVE_ERR_DATA;
    if (state->entity_count > MGE_WORLD_MAX_ENTITIES)
        return MGE_SAVE_ERR_DATA;
    if (!float_finite(state->time_of_day) || state->time_of_day < 0.0f ||
        state->time_of_day >= 24.0f)
        return MGE_SAVE_ERR_DATA;
    if (!vec3_finite(state->player_position) ||
        !float_finite(state->player_heading))
        return MGE_SAVE_ERR_DATA;
    if (state->vehicle_id < MGE_WORLD_NO_VEHICLE) return MGE_SAVE_ERR_DATA;
    if (!vec3_finite(state->vehicle_position) ||
        !float_finite(state->vehicle_heading))
        return MGE_SAVE_ERR_DATA;
    for (i = 0; i < MGE_WORLD_VEHICLE_ZONE_COUNT; i++)
        if (state->vehicle_zone_damage[i] > 100) return MGE_SAVE_ERR_DATA;
    for (i = 0; i < state->entity_count; i++) {
        const mge_world_entity *entity = &state->entities[i];
        if (entity->id == 0 || !vec3_finite(entity->position))
            return MGE_SAVE_ERR_DATA;
        for (j = 0; j < i; j++)
            if (state->entities[j].id == entity->id)
                return MGE_SAVE_ERR_DATA;
    }
    for (i = 0; i < MGE_WORLD_INVENTORY_SIZE; i++) {
        const mge_world_item *item = &state->inventory[i];
        /* Posicao vazia e id zero com quantidade zero, nada no meio. */
        if ((item->item_id == 0) != (item->count == 0))
            return MGE_SAVE_ERR_DATA;
        if (item->item_id == 0) continue;
        for (j = 0; j < i; j++)
            if (state->inventory[j].item_id == item->item_id)
                return MGE_SAVE_ERR_DATA;
    }
    return MGE_SAVE_OK;
}

void mge_world_state_init(mge_world_state *state, uint8_t slot)
{
    if (!state) return;
    memset(state, 0, sizeof(*state));
    state->slot = slot;
    state->weather = MGE_WEATHER_CLEAR;
    state->time_of_day = 8.0f;
    state->vehicle_id = MGE_WORLD_NO_VEHICLE;
}

int mge_world_serialize(const mge_world_state *state, uint8_t *out,
                        int capacity)
{
    int i, check;
    if (!state || !out) return MGE_SAVE_ERR_NULL;
    if (capacity < MGE_WORLD_SAVE_SIZE) return MGE_SAVE_ERR_SIZE;
    check = world_state_check(state);
    if (check != MGE_SAVE_OK) return check;

    /* Zera o bloco todo: reservados e entidades alem da contagem
     * saem zerados, como a leitura exige. */
    memset(out, 0, MGE_WORLD_SAVE_SIZE);
    out[0] = 'M';
    out[1] = 'G';
    out[2] = 'E';
    out[3] = 'W';
    out[WORLD_OFF_VERSION] = (uint8_t)MGE_WORLD_SAVE_VERSION;
    out[WORLD_OFF_SLOT] = state->slot;
    out[WORLD_OFF_WEATHER] = state->weather;
    out[WORLD_OFF_ENTITY_COUNT] = state->entity_count;
    put_u32(out + WORLD_OFF_TOTAL_SIZE, (uint32_t)MGE_WORLD_SAVE_SIZE);
    put_u32(out + WORLD_OFF_SEQUENCE, state->sequence);
    put_f32(out + WORLD_OFF_TIME, state->time_of_day);
    put_vec3(out + WORLD_OFF_PLAYER_POS, state->player_position);
    put_f32(out + WORLD_OFF_PLAYER_HEADING, state->player_heading);
    put_u32(out + WORLD_OFF_VEHICLE_ID, (uint32_t)state->vehicle_id);
    put_vec3(out + WORLD_OFF_VEHICLE_POS, state->vehicle_position);
    put_f32(out + WORLD_OFF_VEHICLE_HEADING, state->vehicle_heading);
    for (i = 0; i < MGE_WORLD_VEHICLE_ZONE_COUNT; i++)
        out[WORLD_OFF_ZONE_DAMAGE + i] = state->vehicle_zone_damage[i];
    for (i = 0; i < state->entity_count; i++) {
        uint8_t *record = out + WORLD_OFF_ENTITIES + i * WORLD_ENTITY_RECORD;
        put_u32(record, state->entities[i].id);
        put_u16(record + 4, state->entities[i].type);
        put_u32(record + 8, state->entities[i].state);
        put_vec3(record + 12, state->entities[i].position);
    }
    for (i = 0; i < MGE_WORLD_INVENTORY_SIZE; i++) {
        uint8_t *record = out + WORLD_OFF_INVENTORY + i * WORLD_ITEM_RECORD;
        put_u16(record, state->inventory[i].item_id);
        put_u16(record + 2, state->inventory[i].count);
    }
    put_u32(out + WORLD_OFF_CHECKSUM, checksum(out, WORLD_OFF_CHECKSUM));
    return MGE_WORLD_SAVE_SIZE;
}

int mge_world_deserialize(const uint8_t *in, int size, mge_world_state *out)
{
    mge_world_state parsed;
    int i, j, check;
    if (!in || !out) return MGE_SAVE_ERR_NULL;
    if (size < MGE_WORLD_SAVE_SIZE) return MGE_SAVE_ERR_SIZE;
    if (in[0] != 'M' || in[1] != 'G' || in[2] != 'E' || in[3] != 'W')
        return MGE_SAVE_ERR_MAGIC;
    if (in[WORLD_OFF_VERSION] != (uint8_t)MGE_WORLD_SAVE_VERSION)
        return MGE_SAVE_ERR_VERSION;
    if (in[WORLD_OFF_SLOT] >= MGE_SAVE_MAX_SLOTS) return MGE_SAVE_ERR_SLOT;
    if (get_u32(in + WORLD_OFF_TOTAL_SIZE) != (uint32_t)MGE_WORLD_SAVE_SIZE)
        return MGE_SAVE_ERR_SIZE;
    if (get_u32(in + WORLD_OFF_CHECKSUM) != checksum(in, WORLD_OFF_CHECKSUM))
        return MGE_SAVE_ERR_CHECKSUM;

    /* Bytes reservados e registros alem da contagem tem que ser zero:
     * bloco fora do formato canonico nao e aceito nem com checksum
     * recalculado por quem adulterou. */
    for (i = 0; i < 4; i++)
        if (in[WORLD_OFF_RESERVED + i] != 0) return MGE_SAVE_ERR_DATA;
    if (in[WORLD_OFF_ENTITY_COUNT] > MGE_WORLD_MAX_ENTITIES)
        return MGE_SAVE_ERR_DATA;
    for (i = 0; i < MGE_WORLD_MAX_ENTITIES; i++) {
        const uint8_t *record =
            in + WORLD_OFF_ENTITIES + i * WORLD_ENTITY_RECORD;
        if (record[6] != 0 || record[7] != 0) return MGE_SAVE_ERR_DATA;
        if (i >= in[WORLD_OFF_ENTITY_COUNT])
            for (j = 0; j < WORLD_ENTITY_RECORD; j++)
                if (record[j] != 0) return MGE_SAVE_ERR_DATA;
    }

    memset(&parsed, 0, sizeof(parsed));
    parsed.slot = in[WORLD_OFF_SLOT];
    parsed.weather = in[WORLD_OFF_WEATHER];
    parsed.entity_count = in[WORLD_OFF_ENTITY_COUNT];
    parsed.sequence = get_u32(in + WORLD_OFF_SEQUENCE);
    parsed.time_of_day = get_f32(in + WORLD_OFF_TIME);
    parsed.player_position = get_vec3(in + WORLD_OFF_PLAYER_POS);
    parsed.player_heading = get_f32(in + WORLD_OFF_PLAYER_HEADING);
    parsed.vehicle_id = (int32_t)get_u32(in + WORLD_OFF_VEHICLE_ID);
    parsed.vehicle_position = get_vec3(in + WORLD_OFF_VEHICLE_POS);
    parsed.vehicle_heading = get_f32(in + WORLD_OFF_VEHICLE_HEADING);
    for (i = 0; i < MGE_WORLD_VEHICLE_ZONE_COUNT; i++)
        parsed.vehicle_zone_damage[i] = in[WORLD_OFF_ZONE_DAMAGE + i];
    for (i = 0; i < parsed.entity_count; i++) {
        const uint8_t *record =
            in + WORLD_OFF_ENTITIES + i * WORLD_ENTITY_RECORD;
        parsed.entities[i].id = get_u32(record);
        parsed.entities[i].type = get_u16(record + 4);
        parsed.entities[i].state = get_u32(record + 8);
        parsed.entities[i].position = get_vec3(record + 12);
    }
    for (i = 0; i < MGE_WORLD_INVENTORY_SIZE; i++) {
        const uint8_t *record =
            in + WORLD_OFF_INVENTORY + i * WORLD_ITEM_RECORD;
        parsed.inventory[i].item_id = get_u16(record);
        parsed.inventory[i].count = get_u16(record + 2);
    }

    check = world_state_check(&parsed);
    if (check != MGE_SAVE_OK) return check;

    /* So escreve na saida depois de validar tudo. */
    *out = parsed;
    return MGE_SAVE_OK;
}

/* 1 se `a` e mais recente que `b` na aritmetica serial modulo 2^32:
 * a diferenca (com volta) menor que metade da faixa e "depois". */
static int sequence_newer(uint32_t a, uint32_t b)
{
    uint32_t diff = a - b;
    return diff != 0 && diff < 0x80000000u;
}

int mge_world_scan_slots(const mge_world_slot_buffer *slots, int count,
                         mge_world_slot_report *report)
{
    mge_world_slot_report result;
    int i, j;
    if (!slots || !report) return MGE_SAVE_ERR_NULL;
    if (count < 1 || count > MGE_SAVE_MAX_SLOTS) return MGE_SAVE_ERR_SIZE;

    memset(&result, 0, sizeof(result));
    result.newest_slot = -1;
    for (i = 0; i < count; i++) {
        const uint8_t *data = slots[i].data;
        int size = slots[i].size;
        int all_zero = 1;
        mge_world_state parsed;

        if (!data && size == 0) {
            result.status[i] = MGE_WORLD_SLOT_EMPTY;
            result.empty_count++;
            continue;
        }
        if (!data || size <= 0) {
            result.status[i] = MGE_WORLD_SLOT_CORRUPT;
            result.corrupt_count++;
            continue;
        }
        for (j = 0; j < size; j++)
            if (data[j] != 0) {
                all_zero = 0;
                break;
            }
        if (all_zero) {
            result.status[i] = MGE_WORLD_SLOT_EMPTY;
            result.empty_count++;
            continue;
        }
        /* Valido so se desserializa e o bloco diz ser deste slot. */
        if (mge_world_deserialize(data, slots[i].size, &parsed) !=
                MGE_SAVE_OK ||
            parsed.slot != (uint8_t)i) {
            result.status[i] = MGE_WORLD_SLOT_CORRUPT;
            result.corrupt_count++;
            continue;
        }
        result.status[i] = MGE_WORLD_SLOT_VALID;
        result.sequence[i] = parsed.sequence;
        result.valid_count++;
        if (result.newest_slot < 0 ||
            sequence_newer(parsed.sequence,
                           result.sequence[result.newest_slot]))
            result.newest_slot = i;
    }

    if (result.newest_slot < 0) {
        result.next_slot = 0;
        result.next_sequence = 1;
    } else {
        result.next_slot = (result.newest_slot + 1) % count;
        result.next_sequence = result.sequence[result.newest_slot] + 1u;
    }
    *report = result;
    return MGE_SAVE_OK;
}
