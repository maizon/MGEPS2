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
    MGE_SAVE_ERR_CHECKSUM = -6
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

#endif
