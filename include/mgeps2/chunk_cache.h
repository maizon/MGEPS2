#ifndef MGEPS2_CHUNK_CACHE_H
#define MGEPS2_CHUNK_CACHE_H

#include <stdint.h>

#include "mgeps2/chunk.h"
#include "mgeps2/math3d.h"

/*
 * Cache de chunks residentes + prefetch preditivo + scheduler de banda.
 *
 * O cache guarda apenas o registro de residencia (chave, tamanho, pin,
 * recencia): os bytes do chunk vivem onde o chamador decidir (arena,
 * buffers proprios). Capacidade fixa, sem alocacao dinamica, como o
 * resto da engine. Chave = (cx, cz, lod): o mesmo chunk pode estar
 * residente em LOD simples e em LOD detalhe ao mesmo tempo.
 *
 * Eviction e LRU (menos recentemente usado sai primeiro) e nunca
 * remove entrada fixada (pinned), ex.: o chunk do jogador. O orcamento
 * total de bytes limita a soma dos tamanhos residentes: insert expulsa
 * LRU nao fixados ate caber, ou falha sem tocar no cache se os fixados
 * nao deixarem espaco.
 */
#define MGE_CHUNK_CACHE_MAX 64
#define MGE_PREFETCH_MAX 128

/* Horizonte maximo aceito pelo prefetch, em segundos. */
#define MGE_PREFETCH_MAX_HORIZON_SECONDS 30.0f

typedef struct {
    int cx;
    int cz;
    int lod;               /* mge_lod da entrada */
    uint32_t bytes;        /* tamanho residente estimado/real */
    int pin_count;         /* > 0: nunca evicta */
    int used;              /* slot ocupado */
    uint32_t last_used;    /* relogio LRU do cache no ultimo uso */
} mge_chunk_cache_entry;

typedef struct {
    mge_chunk_cache_entry entries[MGE_CHUNK_CACHE_MAX];
    int count;                  /* entradas residentes */
    uint32_t budget_bytes;      /* teto da soma dos bytes residentes */
    uint32_t bytes_used;        /* soma atual dos bytes residentes */
    uint32_t peak_bytes;        /* maior bytes_used ja visto */
    uint32_t clock;             /* relogio LRU (incrementa a cada uso) */
    uint32_t hits;              /* lookups que acharam a entrada */
    uint32_t misses;            /* lookups que nao acharam */
    uint32_t evictions;         /* entradas expulsas por LRU/orcamento */
    uint32_t inserts;           /* inserts aceitos (novos ou atualizacao) */
} mge_chunk_cache;

/* Zera o cache e fixa o orcamento total de bytes. */
void mge_chunk_cache_init(mge_chunk_cache *cache, uint32_t budget_bytes);

/*
 * Insere (ou atualiza o tamanho de) um chunk residente e marca como
 * mais recente. Expulsa LRU nao fixados ate caber no orcamento e na
 * capacidade. Retorna 1 se entrou; 0 se bytes == 0, se bytes sozinho
 * estoura o orcamento, ou se entradas fixadas nao deixam espaco (neste
 * caso o cache fica como estava, sem eviction parcial).
 */
int mge_chunk_cache_insert(mge_chunk_cache *cache, int cx, int cz, int lod,
                           uint32_t bytes);

/*
 * Procura a entrada: conta hit/miss e, no hit, marca como mais
 * recente (uso de verdade, ex.: chunk desenhado neste frame).
 * Retorna a entrada ou NULL. O ponteiro vale ate a entrada ser
 * expulsa; inserts nao movem entradas de slot.
 */
mge_chunk_cache_entry *mge_chunk_cache_lookup(mge_chunk_cache *cache,
                                              int cx, int cz, int lod);

/* 1 se residente, sem contar hit/miss e sem mexer no LRU. */
int mge_chunk_cache_contains(const mge_chunk_cache *cache, int cx, int cz,
                             int lod);

/* Marca como mais recente sem contar hit. 1 se existia, 0 se nao. */
int mge_chunk_cache_touch(mge_chunk_cache *cache, int cx, int cz, int lod);

/*
 * Fixa/desfixa a entrada (contador: dois pins pedem dois unpins).
 * Entrada fixada nunca evicta. 1 se existia, 0 se nao (unpin de
 * entrada sem pin tambem retorna 1 e nao deixa o contador negativo).
 * O contador satura em INT_MAX em vez de estourar para negativo.
 */
int mge_chunk_cache_pin(mge_chunk_cache *cache, int cx, int cz, int lod);
int mge_chunk_cache_unpin(mge_chunk_cache *cache, int cx, int cz, int lod);

/*
 * Expulsa LRU nao fixados ate bytes_used <= budget_bytes.
 * Retorna quantas entradas sairam. Se tudo que sobra esta fixado, para
 * mesmo acima do orcamento (pin vence orcamento, nunca o contrario).
 */
int mge_chunk_cache_evict_to_budget(mge_chunk_cache *cache);

/* Troca o orcamento e ja evicta ate caber. Retorna quantas sairam. */
int mge_chunk_cache_set_budget(mge_chunk_cache *cache, uint32_t budget_bytes);

/*
 * Prefetch preditivo.
 *
 * Dado onde o observador esta e para onde vai, o plano lista os chunks
 * que vao entrar no raio de detalhe/simples ao longo do segmento
 * viewer -> viewer + velocity * horizon_seconds (capsula em volta do
 * trajeto, so a frente: nada atras alem de um chunk de margem para
 * viradas). Perto do trajeto (<= detail_radius) pede LOD detalhe,
 * no anel ate simple_radius pede LOD simples. Quem ja esta residente
 * no LOD pedido (ou em detalhe, para pedido simples) fica fora.
 *
 * A lista sai ordenada por urgencia usando mge_chunk_priority (menor
 * primeiro; pedido simples leva penalidade de simple_radius para o
 * detalhe sempre passar na frente). O total estimado do plano e
 * limitado ao que a midia entrega no horizonte
 * (bytes_per_second * horizon_seconds), com o primeiro pedido de
 * detalhe sempre incluido; horizon_seconds == 0 nao limita bytes
 * (lista do que ja e necessario agora).
 *
 * Admission anti-thrash: com cache nao NULL, o plano tambem nao pede
 * mais do que o cache comporta (orcamento de bytes e capacidade,
 * contando todos os residentes). Sem isso, pedir a capsula inteira
 * para um cache menor recarrega chunk expulso em loop e satura a
 * banda. Detalhe pode deslocar simples residente nessa conta; o anel
 * simples so usa a sobra. Conforme o observador anda e o LRU expulsa
 * o que ficou para tras, o espaco abre e o plano admite os proximos.
 * cache pode ser NULL (nada residente, sem admission).
 * Retorna quantos pedidos escreveu em out.
 *
 * Padrao de uso: a cada frame, toque (mge_chunk_cache_touch) os
 * chunks residentes do conjunto desejado (visiveis + capsula a
 * frente). Chunk pre-carregado que ninguem toca envelhece no LRU e
 * vira vitima antes do uso; tocando o conjunto desejado, quem evicta
 * e o que ficou para tras.
 */
typedef struct {
    int cx;
    int cz;
    int lod;                    /* mge_lod pedido */
    float priority;             /* menor = mais urgente */
    uint32_t estimated_bytes;   /* tamanho estimado da leitura */
} mge_prefetch_request;

int mge_chunk_prefetch_plan(const mge_chunk_cache *cache,
                            const mge_world_grid *grid,
                            mge_vec3 viewer, mge_vec3 velocity,
                            float horizon_seconds,
                            uint32_t bytes_per_second,
                            uint32_t detail_bytes, uint32_t simple_bytes,
                            mge_prefetch_request *out, int out_capacity);

/* Orcamento de bytes por frame derivado da vazao da midia. */
uint32_t mge_chunk_prefetch_frame_budget(uint32_t bytes_per_second, int fps);

/*
 * Quantos pedidos do inicio da lista cabem num orcamento de bytes,
 * sem estourar. Se out_bytes nao for NULL, recebe a soma liberada.
 */
int mge_chunk_prefetch_fit_count(const mge_prefetch_request *requests,
                                 int count, uint32_t budget_bytes,
                                 uint32_t *out_bytes);

/*
 * Scheduler de banda com credito.
 *
 * Um chunk detalhe (ex.: 128 KiB) e maior que o orcamento de um frame
 * DISCO (32 KiB no perfil, ~48 KiB a 2,75 MiB/s e 60 fps): liberar so o
 * que cabe num frame travaria para sempre. Em vez disso o credito
 * acumula um orcamento por frame enquanto ha pedido pendente e um
 * pedido so libera quando o credito cobre o tamanho estimado dele.
 * Invariante: a soma liberada nunca passa de frames * frame_budget,
 * ou seja, a vazao media liberada nunca passa a da midia. Chamar
 * release uma vez por frame, com a lista ordenada por urgencia;
 * ele libera um prefixo da lista (os mais urgentes primeiro).
 */
typedef struct {
    uint32_t frame_budget_bytes;
    uint32_t credit_bytes;          /* banda acumulada nao gasta */
    uint32_t frames;                /* frames com pedido pendente */
    uint32_t released_count;        /* pedidos liberados no total */
    uint64_t released_bytes;        /* bytes liberados no total */
} mge_prefetch_scheduler;

void mge_prefetch_scheduler_init(mge_prefetch_scheduler *scheduler,
                                 uint32_t frame_budget_bytes);

/*
 * Avanca um frame: acumula o orcamento (so se count > 0, para nao
 * juntar credito ocioso e liberar rajada depois) e libera o prefixo
 * que o credito cobre. Retorna quantos pedidos liberou; out_bytes,
 * se nao NULL, recebe a soma dos tamanhos liberados neste frame.
 */
int mge_prefetch_scheduler_release(mge_prefetch_scheduler *scheduler,
                                   const mge_prefetch_request *requests,
                                   int count, uint32_t *out_bytes);

#endif
