#ifndef MGEPS2_SAVE_H
#define MGEPS2_SAVE_H

#include <stdint.h>

#include "mgeps2/math3d.h"

/* Formato proprio de save, binario e de tamanho fixo, little-endian:
 *   0..3   magic "MGES"
 *   4      versao do formato
 *   5      slot (0..MGE_SAVE_MAX_SLOTS-1)
 *   6..7   reservado (zero)
 *   8..19  posicao do jogador (3 floats)
 *   20..23 saude (int32)
 *   24..27 dinheiro (int32)
 *   28..31 progresso geral (int32, ex.: porcentagem ou capitulo)
 *   32..47 flags de missoes (4 x uint32 = 128 flags)
 *   48..51 checksum FNV-1a 32 de todos os bytes anteriores
 * A leitura valida magic, versao, slot e checksum; qualquer
 * corrupcao faz a desserializacao ser rejeitada sem tocar na saida. */

#define MGE_SAVE_VERSION 1
#define MGE_SAVE_MAX_SLOTS 8
#define MGE_SAVE_MISSION_FLAG_WORDS 4
#define MGE_SAVE_SIZE 52

enum {
    MGE_SAVE_OK = 0,
    MGE_SAVE_ERR_NULL = -1,
    MGE_SAVE_ERR_SIZE = -2,
    MGE_SAVE_ERR_MAGIC = -3,
    MGE_SAVE_ERR_VERSION = -4,
    MGE_SAVE_ERR_SLOT = -5,
    MGE_SAVE_ERR_CHECKSUM = -6,
    MGE_SAVE_ERR_DATA = -7 /* campo fora da faixa ou inconsistente */
};

typedef struct {
    uint8_t slot;
    mge_vec3 position;
    int32_t health;
    int32_t money;
    int32_t progress;
    uint32_t mission_flags[MGE_SAVE_MISSION_FLAG_WORDS];
} mge_save_data;

/* Preenche com valores iniciais de jogo novo no slot dado. */
void mge_save_init(mge_save_data *data, uint8_t slot);

/* Flags de missao por indice 0..127. Fora da faixa: set ignora,
 * get retorna 0. */
void mge_save_set_mission_flag(mge_save_data *data, int index, int value);
int mge_save_get_mission_flag(const mge_save_data *data, int index);

/* Serializa para `out` (capacidade `capacity`). Retorna MGE_SAVE_SIZE
 * em sucesso ou um codigo MGE_SAVE_ERR_* negativo. */
int mge_save_serialize(const mge_save_data *data, uint8_t *out, int capacity);

/* Desserializa `size` bytes de `in` para `out`. Retorna MGE_SAVE_OK ou
 * um codigo de erro; em erro, `out` nao e modificado. */
int mge_save_deserialize(const uint8_t *in, int size, mge_save_data *out);

/* ---- Estado completo do mundo (bloco companheiro do save v1) ----
 *
 * Bloco binario proprio, de tamanho fixo e little-endian, gravado ao
 * lado do bloco v1 de 52 bytes (que nao muda): o v1 guarda o basico
 * (posicao, saude, dinheiro, progresso, flags) e este guarda o resto
 * do mundo. Magic distinto ("MGEW") para um bloco nunca ser aceito
 * no lugar do outro.
 *
 * Layout (MGE_WORLD_SAVE_SIZE = 900 bytes):
 *   0..3    magic "MGEW"
 *   4       versao do formato do mundo
 *   5       slot (0..MGE_SAVE_MAX_SLOTS-1)
 *   6       clima (enum MGE_WEATHER_*)
 *   7       numero de entidades persistentes (0..32)
 *   8..11   tamanho total do bloco (uint32, sempre 900)
 *   12..15  contador de sequencia do autosave (uint32)
 *   16..19  hora do dia (float, 0 <= hora < 24)
 *   20..31  posicao do jogador (3 floats)
 *   32..35  rotacao do jogador (float, radianos)
 *   36..39  id do veiculo atual (int32, -1 = nenhum, a pe)
 *   40..51  posicao do veiculo (3 floats)
 *   52..55  rotacao do veiculo (float, radianos)
 *   56..59  dano resumido por zona (4 x uint8, 0..100; mesma ordem
 *           de vehicle.h: frente, tras, esquerda, direita)
 *   60..63  reservado (zero)
 *   64..831 entidades persistentes (32 registros de 24 bytes):
 *             +0..3 id (uint32, nunca zero num registro ativo)
 *             +4..5 tipo (uint16)
 *             +6..7 reservado (zero)
 *             +8..11 estado (uint32, significado do jogo)
 *             +12..23 posicao (3 floats)
 *           Registros alem do numero de entidades sao todos zero.
 *   832..895 inventario (16 registros de 4 bytes):
 *             +0..1 id do item (uint16, zero = posicao vazia)
 *             +2..3 quantidade (uint16, zero so com id zero)
 *   896..899 checksum FNV-1a 32 de todos os bytes anteriores
 *
 * A leitura valida magic, versao, slot, tamanho, checksum, faixas
 * (hora, clima, dano, contagens), floats finitos, ids duplicados e
 * bytes reservados; qualquer falha rejeita sem tocar na saida. */

#define MGE_WORLD_SAVE_VERSION 1
#define MGE_WORLD_SAVE_SIZE 900
#define MGE_WORLD_MAX_ENTITIES 32
#define MGE_WORLD_INVENTORY_SIZE 16
#define MGE_WORLD_VEHICLE_ZONE_COUNT 4
#define MGE_WORLD_NO_VEHICLE (-1)

enum {
    MGE_WEATHER_CLEAR = 0,
    MGE_WEATHER_CLOUDY = 1,
    MGE_WEATHER_RAIN = 2,
    MGE_WEATHER_STORM = 3,
    MGE_WEATHER_FOG = 4,
    MGE_WEATHER_COUNT = 5
};

/* Entidade persistente: o que precisa sobreviver ao save/load.
 * `state` e livre para o jogo (ex.: vida, flags, etapa de missao). */
typedef struct {
    uint32_t id;
    uint16_t type;
    uint32_t state;
    mge_vec3 position;
} mge_world_entity;

/* Posicao do inventario: item_id zero (e quantidade zero) = vazia. */
typedef struct {
    uint16_t item_id;
    uint16_t count;
} mge_world_item;

typedef struct {
    uint8_t slot;
    uint8_t weather;      /* enum MGE_WEATHER_* */
    uint8_t entity_count; /* 0..MGE_WORLD_MAX_ENTITIES */
    /* Contador de sequencia do autosave: maior = mais recente.
     * A comparacao usa aritmetica serial (diferenca modulo 2^32),
     * entao a volta de 0xFFFFFFFF para 0 continua sendo "mais novo".
     * Quem grava usa o next_sequence do relatorio de slots. */
    uint32_t sequence;
    float time_of_day; /* horas, 0 <= hora < 24 */
    mge_vec3 player_position;
    float player_heading; /* radianos */
    int32_t vehicle_id;   /* MGE_WORLD_NO_VEHICLE = a pe */
    mge_vec3 vehicle_position;
    float vehicle_heading; /* radianos */
    uint8_t vehicle_zone_damage[MGE_WORLD_VEHICLE_ZONE_COUNT]; /* 0..100 */
    mge_world_entity entities[MGE_WORLD_MAX_ENTITIES];
    mge_world_item inventory[MGE_WORLD_INVENTORY_SIZE];
} mge_world_state;

/* Preenche com valores iniciais de mundo novo no slot dado:
 * manha limpa, jogador na origem, a pe, sem entidades nem itens,
 * sequencia zero. */
void mge_world_state_init(mge_world_state *state, uint8_t slot);

/* Serializa para `out` (capacidade `capacity`). Retorna
 * MGE_WORLD_SAVE_SIZE em sucesso ou um codigo MGE_SAVE_ERR_*
 * negativo; em erro, `out` nao e modificado. Registros de entidade
 * alem de entity_count sao gravados zerados. */
int mge_world_serialize(const mge_world_state *state, uint8_t *out,
                        int capacity);

/* Desserializa `size` bytes de `in` para `out` (aceita buffer maior
 * que o bloco, como o v1; o tamanho gravado no bloco tem que ser
 * MGE_WORLD_SAVE_SIZE). Retorna MGE_SAVE_OK ou um codigo de erro;
 * em erro, `out` nao e modificado. */
int mge_world_deserialize(const uint8_t *in, int size,
                          mge_world_state *out);

/* ---- Gestao de slots (autosave rotativo) ---- */

enum {
    MGE_WORLD_SLOT_EMPTY = 0,   /* sem dados (nulo, tamanho 0 ou zeros) */
    MGE_WORLD_SLOT_VALID = 1,   /* bloco do mundo integro neste slot */
    MGE_WORLD_SLOT_CORRUPT = 2  /* tem dados, mas nao valida */
};

/* Um buffer de slot como lido do memory card/arquivo. */
typedef struct {
    const uint8_t *data;
    int size;
} mge_world_slot_buffer;

typedef struct {
    /* Por slot, so os `count` primeiros valem; o resto fica
     * MGE_WORLD_SLOT_EMPTY com sequencia zero. */
    int status[MGE_SAVE_MAX_SLOTS];
    uint32_t sequence[MGE_SAVE_MAX_SLOTS]; /* so slots validos */
    int valid_count;
    int corrupt_count;
    int empty_count;
    int newest_slot; /* slot valido mais recente, ou -1 se nenhum */
    /* Proximo slot do autosave rotativo: o seguinte ao mais recente
     * valido (dando a volta), ou 0 se nenhum slot e valido. Gravar
     * nele preserva o save bom anterior se a gravacao falhar no meio. */
    int next_slot;
    /* Sequencia a gravar no proximo autosave: a do mais recente
     * mais um (com volta), ou 1 se nenhum slot e valido. */
    uint32_t next_sequence;
} mge_world_slot_report;

/* Examina `count` buffers de slot (1..MGE_SAVE_MAX_SLOTS) e preenche
 * `report`. Um buffer so e valido se desserializa e o slot gravado
 * no bloco e o proprio indice do buffer (bloco fora do lugar conta
 * como corrompido). Retorna MGE_SAVE_OK ou um codigo de erro; em
 * erro, `report` nao e modificado. */
int mge_world_scan_slots(const mge_world_slot_buffer *slots, int count,
                         mge_world_slot_report *report);

#endif
