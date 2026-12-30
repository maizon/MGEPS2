#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/save.h"

/* Testes do bloco do mundo ("MGEW") e da gestao de slots.
 * Compilar: gcc -std=c99 -Wall -Wextra -Werror -O2 -Iinclude
 *   tests/test_save_world.c src/save.c src/math3d.c -lm */

static void fill_world(mge_world_state *state, uint8_t slot,
                       uint32_t sequence)
{
    mge_world_state_init(state, slot);
    state->sequence = sequence;
    state->time_of_day = 21.75f;
    state->weather = MGE_WEATHER_RAIN;
    state->player_position = mge_vec3_make(123.5f, 4.25f, -987.125f);
    state->player_heading = -1.5707963f;
    state->vehicle_id = 42;
    state->vehicle_position = mge_vec3_make(120.0f, 4.0f, -980.0f);
    state->vehicle_heading = 0.7853981f;
    state->vehicle_zone_damage[0] = 35;  /* frente */
    state->vehicle_zone_damage[1] = 0;   /* tras */
    state->vehicle_zone_damage[2] = 100; /* esquerda, no limite */
    state->vehicle_zone_damage[3] = 7;   /* direita */

    state->entity_count = 3;
    state->entities[0].id = 1001;
    state->entities[0].type = 5;
    state->entities[0].state = 0xdeadbeefu;
    state->entities[0].position = mge_vec3_make(1.0f, 2.0f, 3.0f);
    state->entities[1].id = 1002;
    state->entities[1].type = 9;
    state->entities[1].state = 0;
    state->entities[1].position = mge_vec3_make(-40.5f, 0.0f, 77.25f);
    state->entities[2].id = 0xffffffffu;
    state->entities[2].type = 65535;
    state->entities[2].state = 123456789u;
    state->entities[2].position = mge_vec3_make(0.0f, -0.5f, 0.0f);

    state->inventory[0].item_id = 10;
    state->inventory[0].count = 3;
    state->inventory[1].item_id = 250;
    state->inventory[1].count = 65535;
    /* inventory[2] fica vazio de proposito (buraco no meio). */
    state->inventory[15].item_id = 1;
    state->inventory[15].count = 1;
}

static void assert_world_equal(const mge_world_state *a,
                               const mge_world_state *b)
{
    int i;
    assert(a->slot == b->slot);
    assert(a->weather == b->weather);
    assert(a->entity_count == b->entity_count);
    assert(a->sequence == b->sequence);
    /* Floats viajam em binario: igualdade exata, sem tolerancia. */
    assert(a->time_of_day == b->time_of_day);
    assert(a->player_position.x == b->player_position.x);
    assert(a->player_position.y == b->player_position.y);
    assert(a->player_position.z == b->player_position.z);
    assert(a->player_heading == b->player_heading);
    assert(a->vehicle_id == b->vehicle_id);
    assert(a->vehicle_position.x == b->vehicle_position.x);
    assert(a->vehicle_position.y == b->vehicle_position.y);
    assert(a->vehicle_position.z == b->vehicle_position.z);
    assert(a->vehicle_heading == b->vehicle_heading);
    for (i = 0; i < MGE_WORLD_VEHICLE_ZONE_COUNT; i++)
        assert(a->vehicle_zone_damage[i] == b->vehicle_zone_damage[i]);
    for (i = 0; i < a->entity_count; i++) {
        assert(a->entities[i].id == b->entities[i].id);
        assert(a->entities[i].type == b->entities[i].type);
        assert(a->entities[i].state == b->entities[i].state);
        assert(a->entities[i].position.x == b->entities[i].position.x);
        assert(a->entities[i].position.y == b->entities[i].position.y);
        assert(a->entities[i].position.z == b->entities[i].position.z);
    }
    for (i = 0; i < MGE_WORLD_INVENTORY_SIZE; i++) {
        assert(a->inventory[i].item_id == b->inventory[i].item_id);
        assert(a->inventory[i].count == b->inventory[i].count);
    }
}

/* Estado sentinela: se a desserializacao tocar na saida num erro,
 * o memcmp com a copia pega. */
static void fill_sentinel(mge_world_state *state)
{
    memset(state, 0xa5, sizeof(*state));
}

static void assert_untouched(const mge_world_state *state,
                             const mge_world_state *copy)
{
    assert(memcmp(state, copy, sizeof(*state)) == 0);
}

/* FNV-1a igual ao do formato, para forjar blocos com checksum valido
 * mas conteudo invalido (a validacao tem que pegar mesmo assim). */
static void fix_checksum(uint8_t *bytes)
{
    uint32_t hash = 2166136261u;
    int i;
    for (i = 0; i < MGE_WORLD_SAVE_SIZE - 4; i++) {
        hash ^= (uint32_t)bytes[i];
        hash *= 16777619u;
    }
    bytes[MGE_WORLD_SAVE_SIZE - 4] = (uint8_t)(hash & 0xffu);
    bytes[MGE_WORLD_SAVE_SIZE - 3] = (uint8_t)((hash >> 8) & 0xffu);
    bytes[MGE_WORLD_SAVE_SIZE - 2] = (uint8_t)((hash >> 16) & 0xffu);
    bytes[MGE_WORLD_SAVE_SIZE - 1] = (uint8_t)((hash >> 24) & 0xffu);
}

static void test_round_trip(void)
{
    mge_world_state state, loaded;
    uint8_t bytes[MGE_WORLD_SAVE_SIZE + 124]; /* sobra tipo cluster */
    int size;

    fill_world(&state, 2, 77);
    size = mge_world_serialize(&state, bytes, (int)sizeof(bytes));
    assert(size == MGE_WORLD_SAVE_SIZE);
    assert(bytes[0] == 'M' && bytes[1] == 'G' && bytes[2] == 'E' &&
           bytes[3] == 'W');
    assert(bytes[4] == MGE_WORLD_SAVE_VERSION);
    assert(bytes[5] == 2);
    /* Tamanho total gravado no bloco, little-endian. */
    assert(bytes[8] == (MGE_WORLD_SAVE_SIZE & 0xff));
    assert(bytes[9] == ((MGE_WORLD_SAVE_SIZE >> 8) & 0xff));
    assert(bytes[10] == 0 && bytes[11] == 0);

    memset(&loaded, 0, sizeof(loaded));
    assert(mge_world_deserialize(bytes, size, &loaded) == MGE_SAVE_OK);
    assert_world_equal(&state, &loaded);
    /* Buffer maior que o bloco tambem le (como no v1). */
    assert(mge_world_deserialize(bytes, (int)sizeof(bytes), &loaded) ==
           MGE_SAVE_OK);
    assert_world_equal(&state, &loaded);

    /* Mundo novo (init) tambem faz round-trip: a pe, sem entidades. */
    mge_world_state_init(&state, 0);
    assert(state.vehicle_id == MGE_WORLD_NO_VEHICLE);
    assert(state.entity_count == 0 && state.sequence == 0);
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_WORLD_SAVE_SIZE);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &loaded) ==
           MGE_SAVE_OK);
    assert_world_equal(&state, &loaded);

    /* Lotado: 32 entidades e 16 itens. */
    fill_world(&state, 7, 0xffffffffu);
    state.entity_count = MGE_WORLD_MAX_ENTITIES;
    {
        int i;
        for (i = 3; i < MGE_WORLD_MAX_ENTITIES; i++) {
            state.entities[i].id = (uint32_t)(2000 + i);
            state.entities[i].type = (uint16_t)i;
            state.entities[i].state = (uint32_t)i * 31u;
            state.entities[i].position =
                mge_vec3_make((float)i, (float)-i, 0.5f * (float)i);
        }
        for (i = 0; i < MGE_WORLD_INVENTORY_SIZE; i++) {
            state.inventory[i].item_id = (uint16_t)(100 + i);
            state.inventory[i].count = (uint16_t)(i + 1);
        }
    }
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_WORLD_SAVE_SIZE);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &loaded) ==
           MGE_SAVE_OK);
    assert_world_equal(&state, &loaded);
    printf("world round-trip ok\n");
}

static void test_v1_companion(void)
{
    /* O bloco v1 de 52 bytes continua igual e os magics nao se
     * confundem: um bloco nunca e aceito no lugar do outro. */
    mge_save_data data, data_loaded;
    mge_world_state state, loaded;
    uint8_t v1[MGE_SAVE_SIZE];
    uint8_t world[MGE_WORLD_SAVE_SIZE];

    mge_save_init(&data, 1);
    data.health = 55;
    assert(mge_save_serialize(&data, v1, MGE_SAVE_SIZE) == MGE_SAVE_SIZE);
    assert(v1[0] == 'M' && v1[3] == 'S');
    assert(mge_save_deserialize(v1, MGE_SAVE_SIZE, &data_loaded) ==
           MGE_SAVE_OK);
    assert(data_loaded.health == 55);

    fill_world(&state, 1, 5);
    assert(mge_world_serialize(&state, world, MGE_WORLD_SAVE_SIZE) ==
           MGE_WORLD_SAVE_SIZE);
    assert(mge_world_deserialize(v1, MGE_SAVE_SIZE, &loaded) ==
           MGE_SAVE_ERR_SIZE);
    assert(mge_save_deserialize(world, MGE_WORLD_SAVE_SIZE, &data_loaded) ==
           MGE_SAVE_ERR_MAGIC);
    printf("world v1 companion ok\n");
}

static void test_corruption(void)
{
    mge_world_state state, out, copy;
    uint8_t bytes[MGE_WORLD_SAVE_SIZE];
    int i;

    fill_world(&state, 2, 77);
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_WORLD_SAVE_SIZE);

    /* Um byte virado em QUALQUER posicao do bloco e rejeitado e a
     * saida fica intacta. */
    for (i = 0; i < MGE_WORLD_SAVE_SIZE; i++) {
        uint8_t saved = bytes[i];
        bytes[i] = (uint8_t)(bytes[i] ^ 0x01u);
        fill_sentinel(&out);
        copy = out;
        assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) !=
               MGE_SAVE_OK);
        assert_untouched(&out, &copy);
        bytes[i] = saved;
    }

    /* Codigos especificos nas posicoes nomeadas. */
    fill_sentinel(&out);
    copy = out;
    bytes[0] ^= 0xffu;
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_MAGIC);
    bytes[0] ^= 0xffu;
    bytes[5] = 200; /* slot fora da faixa */
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_SLOT);
    bytes[5] = 2;
    bytes[8] ^= 0x01u; /* tamanho gravado errado */
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_SIZE);
    bytes[8] ^= 0x01u;
    bytes[100] ^= 0x40u; /* meio das entidades: checksum pega */
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_CHECKSUM);
    bytes[100] ^= 0x40u;
    assert_untouched(&out, &copy);
    printf("world corruption ok\n");
}

static void test_truncation_and_version(void)
{
    mge_world_state state, out, copy;
    uint8_t bytes[MGE_WORLD_SAVE_SIZE];
    static const int truncations[] = {0, 1, 4, 51, 52, 500,
                                      MGE_WORLD_SAVE_SIZE - 1};
    unsigned int i;

    fill_world(&state, 0, 1);
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_WORLD_SAVE_SIZE);

    for (i = 0; i < sizeof(truncations) / sizeof(truncations[0]); i++) {
        fill_sentinel(&out);
        copy = out;
        assert(mge_world_deserialize(bytes, truncations[i], &out) ==
               MGE_SAVE_ERR_SIZE);
        assert_untouched(&out, &copy);
    }
    /* Capacidade curta na gravacao tambem e erro de tamanho. */
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE - 1) ==
           MGE_SAVE_ERR_SIZE);
    assert(mge_world_serialize(&state, bytes, 0) == MGE_SAVE_ERR_SIZE);
    assert(mge_world_serialize(NULL, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_SAVE_ERR_NULL);
    assert(mge_world_serialize(&state, NULL, MGE_WORLD_SAVE_SIZE) ==
           MGE_SAVE_ERR_NULL);
    fill_sentinel(&out);
    copy = out;
    assert(mge_world_deserialize(NULL, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_NULL);
    assert_untouched(&out, &copy);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, NULL) ==
           MGE_SAVE_ERR_NULL);

    /* Versao errada: rejeitada mesmo com checksum recalculado. */
    bytes[4] = (uint8_t)(MGE_WORLD_SAVE_VERSION + 1);
    fix_checksum(bytes);
    fill_sentinel(&out);
    copy = out;
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_VERSION);
    assert_untouched(&out, &copy);
    bytes[4] = 0;
    fix_checksum(bytes);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_VERSION);
    assert_untouched(&out, &copy);
    printf("world truncation/version ok\n");
}

static void test_forged_content(void)
{
    /* Checksum valido mas conteudo fora das regras: a validacao
     * semantica tem que rejeitar sem tocar na saida. */
    mge_world_state state, out, copy;
    uint8_t bytes[MGE_WORLD_SAVE_SIZE];

    fill_world(&state, 3, 9);
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_WORLD_SAVE_SIZE);
    fill_sentinel(&out);
    copy = out;

    bytes[6] = 99; /* clima inexistente */
    fix_checksum(bytes);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_DATA);
    bytes[6] = MGE_WEATHER_RAIN;

    bytes[7] = MGE_WORLD_MAX_ENTITIES + 1; /* entidades demais */
    fix_checksum(bytes);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_DATA);
    bytes[7] = 3;

    bytes[56] = 101; /* dano de zona acima de 100 */
    fix_checksum(bytes);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_DATA);
    bytes[56] = 35;

    bytes[60] = 1; /* byte reservado nao-zero */
    fix_checksum(bytes);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_DATA);
    bytes[60] = 0;

    /* Registro alem da contagem (entidade 10) com lixo. */
    bytes[64 + 10 * 24] = 1;
    fix_checksum(bytes);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_DATA);
    bytes[64 + 10 * 24] = 0;

    /* Inventario: posicao 2 vazia ganha quantidade sem item. */
    bytes[832 + 2 * 4 + 2] = 5;
    fix_checksum(bytes);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_DATA);
    bytes[832 + 2 * 4 + 2] = 0;

    /* Entidade 1 com o mesmo id da entidade 0 (1001). */
    bytes[64 + 24] = bytes[64];
    bytes[64 + 24 + 1] = bytes[64 + 1];
    bytes[64 + 24 + 2] = bytes[64 + 2];
    bytes[64 + 24 + 3] = bytes[64 + 3];
    fix_checksum(bytes);
    assert(mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &out) ==
           MGE_SAVE_ERR_DATA);
    assert_untouched(&out, &copy);
    printf("world forged content ok\n");
}

static void test_serialize_rejects_invalid(void)
{
    mge_world_state state;
    uint8_t bytes[MGE_WORLD_SAVE_SIZE];
    uint8_t before[MGE_WORLD_SAVE_SIZE];

    memset(bytes, 0x5a, sizeof(bytes));
    memcpy(before, bytes, sizeof(bytes));

    fill_world(&state, 0, 1);
    state.weather = MGE_WEATHER_COUNT;
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_SAVE_ERR_DATA);

    fill_world(&state, 0, 1);
    state.time_of_day = 24.0f;
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_SAVE_ERR_DATA);
    state.time_of_day = -0.5f;
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_SAVE_ERR_DATA);
    {
        uint32_t nan_bits = 0x7fc00000u;
        memcpy(&state.time_of_day, &nan_bits, sizeof(nan_bits));
    }
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_SAVE_ERR_DATA);

    fill_world(&state, 0, 1);
    state.entity_count = MGE_WORLD_MAX_ENTITIES + 1;
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_SAVE_ERR_DATA);

    fill_world(&state, 0, 1);
    state.entities[1].id = state.entities[0].id;
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_SAVE_ERR_DATA);

    fill_world(&state, 0, 1);
    state.vehicle_zone_damage[0] = 101;
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_SAVE_ERR_DATA);

    fill_world(&state, MGE_SAVE_MAX_SLOTS, 1);
    assert(mge_world_serialize(&state, bytes, MGE_WORLD_SAVE_SIZE) ==
           MGE_SAVE_ERR_SLOT);

    /* Nenhuma tentativa invalida tocou no buffer de saida. */
    assert(memcmp(bytes, before, sizeof(bytes)) == 0);
    printf("world serialize rejects ok\n");
}

/* Grava um estado valido no buffer do slot dado. */
static void write_slot(uint8_t *buffer, uint8_t slot, uint32_t sequence)
{
    mge_world_state state;
    fill_world(&state, slot, sequence);
    assert(mge_world_serialize(&state, buffer, MGE_WORLD_SAVE_SIZE) ==
           MGE_WORLD_SAVE_SIZE);
}

static void test_slot_rotation(void)
{
    static uint8_t storage[4][MGE_WORLD_SAVE_SIZE];
    mge_world_slot_buffer slots[4];
    mge_world_slot_report report;
    int i;

    for (i = 0; i < 4; i++) {
        memset(storage[i], 0, MGE_WORLD_SAVE_SIZE);
        slots[i].data = storage[i];
        slots[i].size = MGE_WORLD_SAVE_SIZE;
    }
    /* Slot 0: sequencia 10. Slot 1: corrompido no meio.
     * Slot 2: sequencia 12 (o mais recente). Slot 3: vazio. */
    write_slot(storage[0], 0, 10);
    write_slot(storage[1], 1, 11);
    storage[1][200] ^= 0xffu;
    write_slot(storage[2], 2, 12);

    assert(mge_world_scan_slots(slots, 4, &report) == MGE_SAVE_OK);
    assert(report.status[0] == MGE_WORLD_SLOT_VALID);
    assert(report.status[1] == MGE_WORLD_SLOT_CORRUPT);
    assert(report.status[2] == MGE_WORLD_SLOT_VALID);
    assert(report.status[3] == MGE_WORLD_SLOT_EMPTY);
    assert(report.valid_count == 2);
    assert(report.corrupt_count == 1);
    assert(report.empty_count == 1);
    assert(report.sequence[0] == 10 && report.sequence[2] == 12);
    assert(report.newest_slot == 2);
    assert(report.next_slot == 3); /* seguinte ao mais recente */
    assert(report.next_sequence == 13);

    /* Autosave grava no proximo slot com a proxima sequencia e a
     * rotacao anda: agora o mais recente e o 3 e o proximo volta
     * ao 0, sem nunca pisar no save bom anterior. */
    write_slot(storage[report.next_slot], (uint8_t)report.next_slot,
               report.next_sequence);
    assert(mge_world_scan_slots(slots, 4, &report) == MGE_SAVE_OK);
    assert(report.status[3] == MGE_WORLD_SLOT_VALID);
    assert(report.newest_slot == 3);
    assert(report.next_slot == 0);
    assert(report.next_sequence == 14);

    /* O slot corrompido continua sendo pulado na escolha do mais
     * recente, mas entra na rotacao quando chega a vez dele. */
    write_slot(storage[0], 0, 14);
    assert(mge_world_scan_slots(slots, 4, &report) == MGE_SAVE_OK);
    assert(report.newest_slot == 0);
    assert(report.next_slot == 1);
    assert(report.next_sequence == 15);
    write_slot(storage[1], 1, 15); /* regrava por cima do corrompido */
    assert(mge_world_scan_slots(slots, 4, &report) == MGE_SAVE_OK);
    assert(report.valid_count == 4 && report.corrupt_count == 0);
    assert(report.newest_slot == 1 && report.next_slot == 2);
    printf("world slot rotation ok\n");
}

static void test_slot_scan_edges(void)
{
    static uint8_t storage[3][MGE_WORLD_SAVE_SIZE];
    mge_world_slot_buffer slots[3];
    mge_world_slot_report report, copy;
    int i;

    for (i = 0; i < 3; i++) {
        memset(storage[i], 0, MGE_WORLD_SAVE_SIZE);
        slots[i].data = storage[i];
        slots[i].size = MGE_WORLD_SAVE_SIZE;
    }

    /* Tudo vazio: comeca do slot 0, sequencia 1. Buffer nulo com
     * tamanho zero tambem e vazio. */
    slots[1].data = NULL;
    slots[1].size = 0;
    assert(mge_world_scan_slots(slots, 3, &report) == MGE_SAVE_OK);
    assert(report.empty_count == 3 && report.valid_count == 0);
    assert(report.newest_slot == -1);
    assert(report.next_slot == 0 && report.next_sequence == 1);
    slots[1].data = storage[1];
    slots[1].size = MGE_WORLD_SAVE_SIZE;

    /* Tudo corrompido: nenhum mais recente, recomeca do 0. */
    for (i = 0; i < 3; i++) storage[i][0] = 'X';
    assert(mge_world_scan_slots(slots, 3, &report) == MGE_SAVE_OK);
    assert(report.corrupt_count == 3 && report.valid_count == 0);
    assert(report.newest_slot == -1 && report.next_slot == 0);
    assert(report.next_sequence == 1);
    for (i = 0; i < 3; i++) memset(storage[i], 0, MGE_WORLD_SAVE_SIZE);

    /* Bloco integro mas gravado para outro slot: fora do lugar
     * conta como corrompido, nao como valido. */
    write_slot(storage[0], 2, 50);
    assert(mge_world_scan_slots(slots, 3, &report) == MGE_SAVE_OK);
    assert(report.status[0] == MGE_WORLD_SLOT_CORRUPT);
    assert(report.newest_slot == -1);
    memset(storage[0], 0, MGE_WORLD_SAVE_SIZE);

    /* Truncado com dados: corrompido. Nulo com tamanho: corrompido. */
    write_slot(storage[0], 0, 3);
    slots[0].size = MGE_WORLD_SAVE_SIZE - 1;
    slots[1].data = NULL;
    slots[1].size = MGE_WORLD_SAVE_SIZE;
    assert(mge_world_scan_slots(slots, 3, &report) == MGE_SAVE_OK);
    assert(report.status[0] == MGE_WORLD_SLOT_CORRUPT);
    assert(report.status[1] == MGE_WORLD_SLOT_CORRUPT);
    assert(report.status[2] == MGE_WORLD_SLOT_EMPTY);
    slots[0].size = MGE_WORLD_SAVE_SIZE;
    slots[1].data = storage[1];

    /* Volta do contador: sequencia 0 depois de 0xFFFFFFFF e a mais
     * recente (aritmetica serial), e a proxima e 1. */
    write_slot(storage[0], 0, 0xffffffffu);
    write_slot(storage[1], 1, 0);
    write_slot(storage[2], 2, 0xfffffffeu);
    assert(mge_world_scan_slots(slots, 3, &report) == MGE_SAVE_OK);
    assert(report.valid_count == 3);
    assert(report.newest_slot == 1);
    assert(report.next_slot == 2);
    assert(report.next_sequence == 1);

    /* Argumentos invalidos nao tocam no relatorio. */
    memset(&report, 0xa5, sizeof(report));
    copy = report;
    assert(mge_world_scan_slots(NULL, 3, &report) == MGE_SAVE_ERR_NULL);
    assert(mge_world_scan_slots(slots, 3, NULL) == MGE_SAVE_ERR_NULL);
    assert(mge_world_scan_slots(slots, 0, &report) == MGE_SAVE_ERR_SIZE);
    assert(mge_world_scan_slots(slots, MGE_SAVE_MAX_SLOTS + 1, &report) ==
           MGE_SAVE_ERR_SIZE);
    assert(memcmp(&report, &copy, sizeof(report)) == 0);
    printf("world slot scan edges ok\n");
}

int main(void)
{
    test_round_trip();
    test_v1_companion();
    test_corruption();
    test_truncation_and_version();
    test_forged_content();
    test_serialize_rejects_invalid();
    test_slot_rotation();
    test_slot_scan_edges();
    printf("save world ok\n");
    return 0;
}
