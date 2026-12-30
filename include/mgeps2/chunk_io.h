#ifndef MGEPS2_CHUNK_IO_H
#define MGEPS2_CHUNK_IO_H

#include <stddef.h>
#include <stdint.h>

#include "mgeps2/math3d.h"

/*
 * Formato binario proprio de chunk de mundo (arquivo .mgck), versao 1.
 * Codigo original da MGEPS2, pensado para leitura em midia lenta
 * (USB/DISCO/HDD no PS2): header fixo, secoes contiguas, sem ponteiros,
 * sem alocacao dinamica. Todos os inteiros e floats sao little-endian
 * (ordem nativa do EE), gravados byte a byte para o formato ser
 * identico no PC e no console.
 *
 * Layout exato (offsets em bytes):
 *
 *   Header (40 bytes):
 *     0  char[4]  magic "MGCK"
 *     4  u16      versao do formato (MGE_CHUNK_FORMAT_VERSION)
 *     6  u16      tamanho do header (MGE_CHUNK_HEADER_BYTES = 40)
 *     8  i32      coordenada X do chunk na grade do mundo
 *    12  i32      coordenada Z do chunk na grade do mundo
 *    16  u32      vertex_count
 *    20  u32      index_count (multiplo de 3: triangulos)
 *    24  u32      collider_count
 *    28  u32      total_bytes (header + payload, = tamanho do arquivo)
 *    32  u32      checksum FNV-1a 32 bits de TODO o arquivo, com estes
 *                 4 bytes tratados como zero durante o calculo
 *    36  u32      flags (bits desconhecidos sao rejeitados)
 *
 *   Payload, nesta ordem, sem padding entre secoes:
 *    40  vertices:  vertex_count * 32 bytes
 *                   (posicao 3xf32, normal 3xf32, uv 2xf32)
 *        indices:   index_count * 4 bytes (u32, < vertex_count)
 *        colisores: collider_count * 24 bytes
 *                   (AABB: min 3xf32, max 3xf32, com min <= max)
 *
 * total_bytes = 40 + vertex_count*32 + index_count*4 + collider_count*24
 *
 * Validacao total na leitura: magic, versao, header, flags, limites de
 * contagem, overflow de tamanho, total_bytes contra o buffer, checksum,
 * indices dentro da faixa, floats finitos e colisores coerentes.
 * Nada e escrito no destino se qualquer checagem falhar.
 */

#define MGE_CHUNK_MAGIC_0 'M'
#define MGE_CHUNK_MAGIC_1 'G'
#define MGE_CHUNK_MAGIC_2 'C'
#define MGE_CHUNK_MAGIC_3 'K'
#define MGE_CHUNK_FORMAT_VERSION 1
#define MGE_CHUNK_HEADER_BYTES 40u
#define MGE_CHUNK_VERTEX_BYTES 32u
#define MGE_CHUNK_INDEX_BYTES 4u
#define MGE_CHUNK_COLLIDER_BYTES 24u

/* Limites de sanidade: um chunk nunca pode comer a RAM inteira (32 MB). */
#define MGE_CHUNK_MAX_VERTICES 262144u
#define MGE_CHUNK_MAX_INDICES 786432u
#define MGE_CHUNK_MAX_COLLIDERS 16384u
#define MGE_CHUNK_MAX_BYTES (8u * 1024u * 1024u)

/* Flags conhecidas (bit 0: chunk estatico, nunca muda em runtime). */
#define MGE_CHUNK_FLAG_STATIC 0x00000001u
#define MGE_CHUNK_FLAGS_KNOWN MGE_CHUNK_FLAG_STATIC

typedef enum {
    MGE_CHUNK_OK = 0,
    MGE_CHUNK_ERR_NULL = 1,       /* ponteiro nulo onde nao pode */
    MGE_CHUNK_ERR_MAGIC = 2,      /* magic errado: nao e um chunk */
    MGE_CHUNK_ERR_VERSION = 3,    /* versao/header de outro formato */
    MGE_CHUNK_ERR_TRUNCATED = 4,  /* buffer menor que o declarado */
    MGE_CHUNK_ERR_SIZE = 5,       /* total_bytes nao bate com as secoes */
    MGE_CHUNK_ERR_CHECKSUM = 6,   /* conteudo corrompido */
    MGE_CHUNK_ERR_OVERFLOW = 7,   /* contagens estouram os limites */
    MGE_CHUNK_ERR_COUNT = 8,      /* contagem/indice/flag invalido */
    MGE_CHUNK_ERR_CAPACITY = 9,   /* buffer do chamador pequeno demais */
    MGE_CHUNK_ERR_DATA = 10       /* float nao finito ou AABB invertida */
} mge_chunk_status;

typedef struct {
    mge_vec3 position;
    mge_vec3 normal;
    float u;
    float v;
} mge_chunk_vertex;

/* Origem para serializar: arrays do chamador, so leitura. */
typedef struct {
    int coord_x;
    int coord_z;
    uint32_t flags;
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t collider_count;
    const mge_chunk_vertex *vertices;
    const uint32_t *indices;
    const mge_aabb *colliders;
} mge_chunk_source;

/*
 * Destino para desserializar: arrays e capacidades do chamador.
 * Em caso de sucesso, coord/flags/contagens sao preenchidos e os dados
 * copiados para os arrays. Em caso de erro, nada e alterado.
 */
typedef struct {
    int coord_x;
    int coord_z;
    uint32_t flags;
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t collider_count;
    mge_chunk_vertex *vertices;
    uint32_t vertex_capacity;
    uint32_t *indices;
    uint32_t index_capacity;
    mge_aabb *colliders;
    uint32_t collider_capacity;
} mge_chunk_target;

/* FNV-1a 32 bits sobre um buffer qualquer. */
uint32_t mge_chunk_checksum(const void *data, size_t size);

/*
 * Tamanho serializado para as contagens dadas, com checagem de
 * overflow e dos limites. MGE_CHUNK_OK e *out_bytes preenchido,
 * ou erro (e *out_bytes zerado).
 */
mge_chunk_status mge_chunk_serialized_size(uint32_t vertex_count,
                                           uint32_t index_count,
                                           uint32_t collider_count,
                                           uint32_t *out_bytes);

/*
 * Serializa para o buffer do chamador. Valida tudo antes de escrever:
 * em erro, *out_written (se nao nulo) fica 0 e o buffer nao e tocado.
 */
mge_chunk_status mge_chunk_serialize(const mge_chunk_source *source,
                                     uint8_t *out_buffer,
                                     size_t out_capacity,
                                     size_t *out_written);

/*
 * Desserializa e valida tudo (ver layout acima). O buffer precisa ter
 * exatamente total_bytes: menor e truncado, maior e tamanho errado.
 */
mge_chunk_status mge_chunk_deserialize(const uint8_t *data, size_t size,
                                       mge_chunk_target *target);

/* Texto curto do erro, para log. Nunca retorna NULL. */
const char *mge_chunk_status_text(mge_chunk_status status);

/*
 * Perfis de midia: quanto da para ler e ate onde vale detalhar.
 * Valores estimados e conservadores para o PS2: USB 1.1 e o gargalo
 * classico, DISCO (ISO/OPL via cdrom0:, perfil padrao) fica no meio, HDD interno e o mais rapido.
 * frame_budget_bytes limita a leitura por frame (tick) para o
 * streaming nao travar o jogo: 1 tick = 1 frame a 60 Hz.
 */
typedef enum {
    MGE_MEDIA_USB = 0,
    MGE_MEDIA_DISC = 1,
    MGE_MEDIA_HDD = 2,
    MGE_MEDIA_COUNT = 3
} mge_media_kind;

typedef struct {
    const char *name;              /* "USB", "DISCO", "HDD" */
    uint32_t bytes_per_second;     /* vazao estimada sustentada */
    float detail_radius_m;         /* raio de detalhe recomendado */
    uint32_t frame_budget_bytes;   /* maximo lido por frame/tick */
} mge_media_profile;

/* Perfil da midia, ou NULL se o tipo for invalido. */
const mge_media_profile *mge_media_profile_get(mge_media_kind kind);

/* Segundos estimados para ler `bytes` nessa midia. */
float mge_media_estimated_seconds(const mge_media_profile *profile,
                                  uint32_t bytes);

/* Ticks (frames) para ler `bytes` respeitando o orcamento por frame. */
uint32_t mge_media_ticks_for_bytes(const mge_media_profile *profile,
                                   uint32_t bytes);

/*
 * Simulador de leitura assincrona: um job avanca um tick por frame,
 * lendo no maximo frame_budget_bytes do perfil. Serve para planejar
 * streaming (e testar) sem tocar em disco de verdade; a leitura real
 * da plataforma depois segue o mesmo contrato de estados.
 */
typedef enum {
    MGE_CHUNK_READ_IDLE = 0,      /* job nao iniciado */
    MGE_CHUNK_READ_READING = 1,   /* lendo, tick a tick */
    MGE_CHUNK_READ_DONE = 2,      /* terminou: bytes_read == total */
    MGE_CHUNK_READ_FAILED = 3,    /* pedido invalido (ex.: 0 bytes) */
    MGE_CHUNK_READ_CANCELLED = 4  /* cancelado pelo chamador */
} mge_chunk_read_state;

typedef struct {
    const mge_media_profile *profile;
    int coord_x;
    int coord_z;
    uint32_t total_bytes;
    uint32_t bytes_read;
    uint32_t ticks_elapsed;
    mge_chunk_read_state state;
} mge_chunk_read_job;

/*
 * Inicia um job de leitura de um chunk. total_bytes precisa ser pelo
 * menos o header e no maximo MGE_CHUNK_MAX_BYTES. Retorna 1 se o job
 * entrou em READING, 0 se falhou (estado FAILED).
 */
int mge_chunk_read_start(mge_chunk_read_job *job, mge_media_kind kind,
                         int coord_x, int coord_z, uint32_t total_bytes);

/*
 * Avanca um frame de leitura. Retorna o estado apos o tick.
 * Job que nao esta READING nao muda (DONE/FAILED/CANCELLED sao finais).
 */
mge_chunk_read_state mge_chunk_read_tick(mge_chunk_read_job *job);

/* Cancela um job em leitura. Job final nao muda. */
void mge_chunk_read_cancel(mge_chunk_read_job *job);

/* Progresso em milesimos: 0..1000 (1000 = completo). */
uint32_t mge_chunk_read_progress_permille(const mge_chunk_read_job *job);

#endif
