#ifndef MGEPS2_DISC_STREAM_H
#define MGEPS2_DISC_STREAM_H

#include <stddef.h>
#include <stdint.h>

#include "mgeps2/chunk.h"
#include "mgeps2/chunk_io.h"
#include "mgeps2/math3d.h"

/*
 * Streaming continuo de chunks do disco (ISO/OPL via cdrom0: no PS2).
 *
 * Este modulo e so o nucleo de escalonamento, testavel no host:
 * fila de pedidos com prioridade por distancia/direcao, orcamento de
 * bytes por frame, estados pedido/carregando/pronto/erro, retry
 * limitado com espera entre tentativas e nomes deterministicos
 * CHUNKxxx.MGC (8.3, compativel com ISO9660).
 *
 * Nao ha I/O real aqui, nem SMB, nem malloc em nenhum caminho: a
 * leitura e um callback injetado pelo chamador. No PS2 o callback
 * abre "cdrom0:\CHUNK042.MGC;1", busca o offset pedido e le a fatia
 * para o buffer do chunk (arena/cache do chamador); nos testes o
 * callback e um leitor falso em memoria. Os bytes lidos vivem onde
 * o chamador decidir, como no chunk_cache: este modulo guarda so o
 * registro (chave, estado, progresso, pin, recencia).
 *
 * Capacidade fixa: MGE_DISC_STREAM_MAX entradas somando pedidos,
 * carregando, prontos residentes e erros. Quando falta slot, um
 * pedido novo expulsa o residente (pronto ou erro) nao fixado menos
 * recentemente usado; pedido/carregando e fixado nunca evictam.
 * Um orcamento opcional de bytes residentes tambem expulsa LRU
 * quando um chunk termina e estoura o teto.
 *
 * Uma leitura ativa por vez (disco odeia seek): o chunk que comecou
 * continua nos frames seguintes ate terminar ou falhar, mesmo que
 * chegue pedido mais urgente, salvo preempcao configurada
 * (preempt_margin > 0). Dentro de um frame, se o ativo termina e
 * sobra orcamento, o proximo mais urgente ja comeca no mesmo frame.
 *
 * Callbacks (read/on_ready/on_release) nao podem chamar funcoes que
 * mutam o streamer (request/pump/forget/pin/...): so ler estado e
 * mexer nos buffers proprios do chamador.
 */
#define MGE_DISC_STREAM_MAX 64

/* "CHUNK999.MGC" + '\0' = 13; folga para o chamador concatenar. */
#define MGE_DISC_STREAM_NAME_MAX 16

/* Maior indice nomeavel em CHUNKxxx.MGC (xxx = 000..999). */
#define MGE_DISC_STREAM_MAX_INDEX 999u

typedef enum {
    MGE_DISC_EMPTY = 0,    /* slot livre (nao e um pedido) */
    MGE_DISC_QUEUED = 1,   /* pedido: esperando a vez (ou o retry) */
    MGE_DISC_LOADING = 2,  /* carregando: ja leu parte, continua */
    MGE_DISC_READY = 3,    /* pronto: residente, pode desenhar */
    MGE_DISC_ERROR = 4     /* erro: retries esgotados, ver retry() */
} mge_disc_stream_state;

typedef enum {
    MGE_DISC_REQ_ACCEPTED = 0,   /* entrou na fila */
    MGE_DISC_REQ_DUPLICATE = 1,  /* ja existia (pedido/carregando/pronto) */
    MGE_DISC_REQ_FULL = 2,       /* sem slot e nada evictavel */
    MGE_DISC_REQ_ERROR_STATE = 3,/* existe em erro; nao reenfileira sozinho */
    MGE_DISC_REQ_OUT_OF_GRID = 4,/* fora da grade nomeada / indice > 999 */
    MGE_DISC_REQ_INVALID = 5     /* argumento invalido */
} mge_disc_request_result;

/*
 * O que o callback de leitura recebe sobre o pedido. name e o nome
 * CHUNKxxx.MGC calculado da grade ("" se a nomeacao esta desligada,
 * caso em que o callback mapeia cx/cz/lod do seu jeito). attempt e
 * 1 na primeira tentativa, 2 no primeiro retry, etc.
 */
typedef struct {
    int cx;
    int cz;
    int lod;                    /* mge_lod: DETAIL ou SIMPLE */
    const char *name;
    uint32_t total_bytes;       /* tamanho esperado; 0 = desconhecido */
    int attempt;
} mge_disc_read_info;

/*
 * Callback de leitura: le ate max_bytes a partir de offset.
 * Retorna:
 *   > 0  bytes lidos de fato (pode ser menos que max_bytes: leitura
 *        curta; o streamer chama de novo se sobrar orcamento)
 *     0  fim do arquivo. So e sucesso se total_bytes era 0
 *        (desconhecido) e algo ja foi lido; arquivo vazio ou fim
 *        antes do total esperado e truncado e conta como erro.
 *   < 0  erro de leitura (conta para o retry limitado)
 * Retornar mais que max_bytes viola o contrato e conta como erro.
 * Em retry a leitura recomeca do offset 0: o callback deve
 * sobrescrever o buffer, nao anexar.
 */
typedef int32_t (*mge_disc_read_fn)(void *user,
                                    const mge_disc_read_info *info,
                                    uint32_t offset, uint32_t max_bytes);

/* Avisos opcionais (podem ser NULL na config). */
typedef void (*mge_disc_ready_fn)(void *user,
                                  const mge_disc_read_info *info,
                                  uint32_t bytes_loaded);
typedef void (*mge_disc_release_fn)(void *user,
                                    const mge_disc_read_info *info,
                                    mge_disc_stream_state old_state);

typedef struct {
    mge_disc_read_fn read;      /* obrigatorio */
    void *user;                 /* passado aos tres callbacks */
    mge_disc_ready_fn on_ready;     /* chunk ficou pronto (opcional) */
    mge_disc_release_fn on_release; /* entrada saiu: liberar buffer/FILE */

    float chunk_size;           /* metros por lado do chunk (> 0) */
    float lookahead_seconds;    /* peso da direcao na prioridade (>= 0) */
    uint32_t frame_budget_bytes;/* teto de bytes lidos por pump (> 0) */
    uint32_t max_slice_bytes;   /* teto por chamada de leitura; 0 = budget */
    int max_read_calls_per_frame; /* trava contra callback de 1 byte */
    int max_retries;            /* retries apos a 1a falha (>= 0) */
    uint32_t retry_delay_frames;/* espera base entre tentativas, em frames;
                                   cresce x tentativas (backoff linear);
                                   0 = ja no frame seguinte, nunca no mesmo */
    float preempt_margin;       /* 0 = nunca preempta o ativo; > 0: pedido
                                   com prioridade melhor que ativo - margem
                                   assume (prioridade em m^2, ver abaixo) */
    uint32_t resident_budget_bytes; /* teto de bytes prontos; 0 = sem teto */

    /*
     * Grade nomeada (opcional): com grid_width e grid_height > 0, o
     * nome do chunk sai de um indice row-major deterministico:
     *   indice = ((lod * grid_height) + (cz - grid_origin_z))
     *            * grid_width + (cx - grid_origin_x)
     * e o nome e CHUNK<indice com 3 digitos>.MGC. Pedido fora da
     * grade ou com indice > 999 e recusado (OUT_OF_GRID), porque o
     * arquivo nao pode existir na ISO. Ex.: grade 22x22 com detalhe
     * e simples usa 968 indices. Com largura ou altura 0 a nomeacao
     * desliga (name == "") e qualquer coordenada e aceita.
     */
    int grid_origin_x;
    int grid_origin_z;
    int grid_width;
    int grid_height;
} mge_disc_stream_config;

typedef struct {
    int cx;
    int cz;
    int lod;
    mge_disc_stream_state state;
    char name[MGE_DISC_STREAM_NAME_MAX];
    uint32_t total_bytes;       /* esperado; apos pronto, o real */
    uint32_t bytes_done;        /* bytes ja lidos nesta tentativa */
    int attempts;               /* falhas acumuladas nesta rodada */
    int pin_count;              /* > 0: nunca evicta */
    uint32_t sequence;          /* ordem de chegada (desempate FIFO) */
    uint32_t last_used;         /* relogio LRU no ultimo uso */
    uint32_t retry_not_before;  /* frame minimo da proxima tentativa */
} mge_disc_stream_entry;

typedef struct {
    mge_disc_stream_config config;
    mge_disc_stream_entry entries[MGE_DISC_STREAM_MAX];
    int count;                  /* entradas ocupadas (todos os estados) */
    int active_slot;            /* slot carregando agora, ou -1 */
    uint32_t frame;             /* pumps executados */
    uint32_t clock;             /* relogio LRU */
    uint32_t next_sequence;
    uint32_t resident_bytes;    /* soma dos bytes dos prontos */
    uint32_t peak_resident_bytes;
    uint32_t requests_accepted;
    uint32_t requests_duplicate;
    uint32_t requests_rejected; /* FULL + ERROR_STATE + OUT_OF_GRID + INVALID */
    uint32_t completed;         /* chunks que ficaram prontos */
    uint32_t failed;            /* chunks que esgotaram os retries */
    uint32_t retries;           /* falhas que voltaram para a fila */
    uint32_t evictions;         /* residentes expulsos por slot/orcamento */
    uint32_t read_calls;        /* chamadas ao callback de leitura */
    uint64_t bytes_read_total;  /* bytes lidos, incluindo retrabalho */
} mge_disc_stream;

/*
 * Preenche a config com padroes do perfil DISCO (ver chunk_io.h):
 * chunk de 64 m, orcamento de 32 KiB/frame, lookahead de 2 s,
 * 3 retries com espera base de 30 frames, teto residente de 8 MiB,
 * nomeacao desligada. read/user precisam ser ajustados pelo chamador
 * (read pode vir aqui; user fica NULL).
 */
void mge_disc_stream_config_default(mge_disc_stream_config *config,
                                    mge_disc_read_fn read);

/*
 * Valida a config e zera o streamer. Retorna 1 se ok; 0 se config
 * invalida (sem read, chunk_size <= 0, budget 0, valores negativos
 * ou nao finitos, grade negativa). Em erro o streamer fica zerado e
 * qualquer operacao nele falha com seguranca.
 */
int mge_disc_stream_init(mge_disc_stream *stream,
                         const mge_disc_stream_config *config);

/*
 * Pede um chunk (cx, cz, lod DETAIL ou SIMPLE). estimated_bytes e o
 * tamanho esperado do arquivo (ex.: do manifesto da ISO); 0 = nao
 * sabe, o fim vem do callback retornar 0. Acima de
 * MGE_CHUNK_MAX_BYTES e INVALID.
 *
 * Duplicado nao cria outra entrada: pedido/carregando continua como
 * esta (e aprende o tamanho se ainda nao sabia), pronto renova o
 * LRU -- pedir o conjunto desejado a cada frame e o padrao de uso,
 * igual ao chunk_cache. Duplicado em ERROR nao reenfileira (senao
 * pedir a cada frame furaria o limite de retry): retorna
 * ERROR_STATE ate o chamador chamar retry() ou forget().
 */
mge_disc_request_result mge_disc_stream_request(mge_disc_stream *stream,
                                                int cx, int cz, int lod,
                                                uint32_t estimated_bytes);

/*
 * Avanca um frame de streaming: le no maximo frame_budget_bytes,
 * na ordem de prioridade (menor primeiro) calculada da posicao e
 * velocidade atuais do observador. Retorna os bytes lidos neste
 * frame (>= 0), ou -1 se stream/viewer/velocity forem invalidos
 * (nulo ou nao finito). Chamar uma vez por frame, mesmo sem pedidos
 * (o relogio de retry anda junto).
 */
int mge_disc_stream_pump(mge_disc_stream *stream,
                         mge_vec3 viewer, mge_vec3 velocity);

/* Entrada da chave, ou NULL. Somente leitura; vale ate ela sair. */
const mge_disc_stream_entry *mge_disc_stream_find(
    const mge_disc_stream *stream, int cx, int cz, int lod);

/* Entrada do slot i (0..MGE_DISC_STREAM_MAX-1), ou NULL se livre/fora. */
const mge_disc_stream_entry *mge_disc_stream_entry_at(
    const mge_disc_stream *stream, int slot);

/* Quantas entradas estao num estado (EMPTY conta slots livres). */
int mge_disc_stream_count_state(const mge_disc_stream *stream,
                                mge_disc_stream_state state);

/* Renova o LRU (chunk desenhado neste frame). 1 se existia. */
int mge_disc_stream_touch(mge_disc_stream *stream, int cx, int cz, int lod);

/*
 * Fixa/desfixa (contador, satura em vez de estourar): fixado nunca
 * evicta, ex.: o chunk do jogador. Fixe uma vez, nao a cada frame.
 * 1 se existia, 0 se nao.
 */
int mge_disc_stream_pin(mge_disc_stream *stream, int cx, int cz, int lod);
int mge_disc_stream_unpin(mge_disc_stream *stream, int cx, int cz, int lod);

/*
 * Remove a entrada em qualquer estado (cancela pedido/carregando,
 * libera pronto/erro) e avisa on_release. E assim que o chamador
 * desiste de chunk que ficou para tras. 1 se existia.
 */
int mge_disc_stream_forget(mge_disc_stream *stream, int cx, int cz, int lod);

/*
 * Reenfileira manualmente: ERROR volta para a fila com tentativas
 * zeradas; pedido esperando backoff fica elegivel ja. 1 se aplicou.
 */
int mge_disc_stream_retry(mge_disc_stream *stream, int cx, int cz, int lod);

/* Troca o orcamento por frame (ex.: troca de perfil de midia). */
int mge_disc_stream_set_frame_budget(mge_disc_stream *stream,
                                     uint32_t frame_budget_bytes);

/*
 * Prioridade de um chunk: menor = mais urgente. E a distancia ao
 * quadrado do centro do chunk ate onde o observador estara em
 * lookahead_seconds (viewer + velocity * lookahead), a menos de uma
 * constante igual para todos: dist^2 - 2*lookahead*dot(centro-viewer,
 * velocidade). Sem raiz quadrada, deterministica, e o que esta a
 * frente do movimento passa na frente do que ficou para tras.
 * Unidade: m^2 (e a unidade de preempt_margin).
 */
float mge_disc_stream_priority(float chunk_size, float lookahead_seconds,
                               int cx, int cz,
                               mge_vec3 viewer, mge_vec3 velocity);

/* Indice row-major da grade nomeada. 1 e *out_index, ou 0 se fora. */
int mge_disc_stream_index_for_coords(const mge_disc_stream_config *config,
                                     int cx, int cz, int lod,
                                     uint32_t *out_index);

/*
 * Nome CHUNKxxx.MGC de um indice 0..999. Retorna 1 se escreveu
 * (com '\0'), 0 se indice fora da faixa ou buffer pequeno demais.
 */
int mge_disc_stream_name_for_index(uint32_t index, char *out,
                                   size_t out_capacity);

#endif
