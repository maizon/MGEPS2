#ifndef MGEPS2_FMV_H
#define MGEPS2_FMV_H

#include <stdint.h>

/*
 * Player de FMV/cutscene: so a logica, sem decodificar nada.
 *
 * O que este modulo faz (testavel no PC, sem alocacao dinamica):
 *   - maquina de estados do player (parado/tocando/pausado/fim/erro);
 *   - relogio de apresentacao em milissegundos e indice de quadro;
 *   - selecao de faixa (bitrate de video+audio) dentro do orcamento
 *     da midia, com margem de seguranca;
 *   - conta de buffer de streaming (bytes <-> milissegundos de video,
 *     tamanho recomendado, tempo de pre-buffer);
 *   - estimativa de tamanho/duracao a partir do bitrate;
 *   - pular a cutscene (skip) quando ela e pulavel;
 *   - sincronia audio/video simples por drift (diferenca de relogios).
 *
 * O que ele NAO faz: decodificar MPEG. No alvo (PS2) isso e trabalho
 * do IPU (decodificador de video do hardware) alimentado por DMA, com
 * o audio saindo pelo caminho de audio da plataforma; aqui so fica o
 * plano e a contabilidade. A plataforma entrega bytes com
 * mge_fmv_feed(), avanca o tempo com mge_fmv_update() e le o estado
 * para decidir o que mostrar. Se a decodificacao falhar no alvo, ela
 * chama mge_fmv_fail() e o player cai em MGE_FMV_ERROR.
 *
 * Orcamento de referencia: o dono roda a ISO via OPL (disco), com vazao sustentada
 * honesta de ~2,5 a 3 MB/s (ver perfil DISCO em chunk_io.h). Por isso a
 * selecao de faixa nunca usa o orcamento inteiro: reserva uma margem
 * (padrao 20%) para variacao da rede e para o resto do jogo.
 */

/* Margem padrao reservada do orcamento: 200 milesimos = 20%. */
#define MGE_FMV_DEFAULT_MARGIN_PERMILLE 200u

/* Teto de bitrate total aceito pela engine (limite nosso, nao do
 * hardware): acima disso a faixa e considerada invalida. */
#define MGE_FMV_MAX_TOTAL_BPS 25000000u

/* Buffer recomendado e arredondado para multiplo disto (16 KiB),
 * tamanho confortavel para leitura em blocos da midia. */
#define MGE_FMV_BUFFER_ALIGN_BYTES (16u * 1024u)

/* Drift tolerado sem correcao, em ms (cerca de 1 quadro a 25 fps). */
#define MGE_FMV_SYNC_TOLERANCE_MS 40

typedef enum {
    MGE_FMV_STOPPED = 0,  /* aberto e parado (ou nem aberto ainda) */
    MGE_FMV_PLAYING = 1,  /* tocando: o relogio anda no update */
    MGE_FMV_PAUSED = 2,   /* pausado: relogio congelado, buffer enche */
    MGE_FMV_FINISHED = 3, /* chegou ao fim ou foi pulado (skip) */
    MGE_FMV_ERROR = 4     /* pedido invalido ou falha da plataforma */
} mge_fmv_state;

/*
 * Uma faixa (versao) da cutscene. Bitrates em bits por segundo, como
 * e costume em video. Largura/altura precisam ser multiplos de 16
 * (macrobloco), e fps_x100 guarda o fps vezes 100 (3000 = 30 fps,
 * 2997 = 29,97 fps).
 */
typedef struct {
    uint32_t video_bps;
    uint32_t audio_bps;   /* pode ser 0: cutscene muda */
    uint16_t width;
    uint16_t height;
    uint16_t fps_x100;
} mge_fmv_track;

/* Faixa valida para abrir/selecionar? 1 sim, 0 nao. */
int mge_fmv_track_is_valid(const mge_fmv_track *track);

/* Bitrate total (video+audio) em bits/s. 0 se track for NULL. */
uint32_t mge_fmv_track_total_bps(const mge_fmv_track *track);

/* Consumo medio em bytes/s (total_bps / 8, arredondado para cima). */
uint32_t mge_fmv_track_bytes_per_second(const mge_fmv_track *track);

/*
 * Quanto do orcamento pode ser usado de verdade, em bits/s:
 * budget_bytes_per_second * 8 * (1000 - margin_permille) / 1000.
 * Margem acima de 1000 e limitada a 1000 (nada utilizavel).
 */
uint32_t mge_fmv_usable_bps(uint32_t budget_bytes_per_second,
                            uint32_t margin_permille);

/* A faixa cabe no orcamento com a margem dada? 1 sim, 0 nao. */
int mge_fmv_track_fits(const mge_fmv_track *track,
                       uint32_t budget_bytes_per_second,
                       uint32_t margin_permille);

/*
 * Escolhe a melhor faixa que cabe: maior bitrate total dentro do
 * orcamento com margem; empate fica com a primeira da lista. Faixas
 * invalidas sao ignoradas. Retorna o indice escolhido ou -1 se
 * nenhuma couber (ou argumentos invalidos).
 */
int mge_fmv_select_track(const mge_fmv_track *tracks, int track_count,
                         uint32_t budget_bytes_per_second,
                         uint32_t margin_permille);

/*
 * Escada de faixas padrao da engine, da melhor para a pior. Serve de
 * ponto de partida para codificar cutscenes e para a selecao acima:
 * em DISCO cabe a primeira com folga; em USB a selecao desce a escada.
 */
int mge_fmv_default_track_count(void);
const mge_fmv_track *mge_fmv_default_track(int index);

/* Bytes consumidos em `ms` de apresentacao (teto em UINT32_MAX). */
uint32_t mge_fmv_bytes_for_ms(const mge_fmv_track *track, uint32_t ms);

/* Milissegundos de apresentacao que `bytes` sustentam. */
uint32_t mge_fmv_ms_for_bytes(const mge_fmv_track *track, uint32_t bytes);

/* Tamanho estimado do arquivo: bitrate total x duracao. */
uint64_t mge_fmv_estimated_size_bytes(const mge_fmv_track *track,
                                      uint32_t duration_ms);

/* Duracao estimada a partir do tamanho do arquivo. */
uint32_t mge_fmv_estimated_duration_ms(const mge_fmv_track *track,
                                       uint64_t size_bytes);

/*
 * Tamanho de buffer recomendado para segurar `target_buffer_ms` de
 * video, arredondado para cima em blocos de MGE_FMV_BUFFER_ALIGN_BYTES
 * e limitado a [min_bytes, max_bytes] (max_bytes 0 = sem teto).
 * Retorna 0 se a faixa for invalida.
 */
uint32_t mge_fmv_recommended_buffer_bytes(const mge_fmv_track *track,
                                          uint32_t target_buffer_ms,
                                          uint32_t min_bytes,
                                          uint32_t max_bytes);

/*
 * Tempo para acumular `buffer_ms` de video antes de comecar, lendo a
 * budget_bytes_per_second enquanto nada e consumido. Se o orcamento
 * nao passa do consumo da faixa, o buffer nunca enche durante a
 * reproducao: retorna UINT32_MAX. (Antes de tocar, sem consumo, o
 * tempo e so bytes/orcamento; esta funcao e o caso pessimista, com o
 * video ja tocando e querendo recuperar buffer.)
 */
uint32_t mge_fmv_fill_time_ms(const mge_fmv_track *track,
                              uint32_t buffer_ms,
                              uint32_t budget_bytes_per_second);

/* Acao sugerida pela sincronia audio/video. */
typedef enum {
    MGE_FMV_SYNC_OK = 0,        /* drift dentro da tolerancia */
    MGE_FMV_SYNC_DROP_VIDEO = 1,/* audio na frente: video atrasado,
                                   descartar quadros para alcancar */
    MGE_FMV_SYNC_HOLD_VIDEO = 2 /* audio atras: segurar o video */
} mge_fmv_sync_action;

typedef struct {
    mge_fmv_state state;
    mge_fmv_track track;        /* copia da faixa aberta */
    int track_index;            /* indice na lista, ou -1 */
    uint32_t duration_ms;
    uint32_t position_ms;       /* relogio de apresentacao (video) */
    uint32_t audio_position_ms; /* relogio do audio, informado fora */
    uint32_t buffer_capacity_bytes;
    uint64_t bytes_received;    /* total entregue via mge_fmv_feed */
    uint64_t bytes_consumed;    /* total consumido pelo relogio */
    uint32_t underrun_count;    /* updates que travaram por falta
                                   de buffer (buffering) */
    int buffering;              /* 1 se o ultimo update travou */
    int end_of_stream;          /* 1 se a midia ja entregou tudo:
                                   o relogio nao espera mais buffer */
    int skippable;              /* 1 se o jogador pode pular */
    int skipped;                /* 1 se terminou por skip */
} mge_fmv_player;

/* Zera o player: STOPPED, sem faixa aberta. */
void mge_fmv_init(mge_fmv_player *player);

/*
 * Abre uma cutscene: guarda faixa/duracao/capacidade de buffer e fica
 * STOPPED no inicio, pronto para mge_fmv_play(). Retorna 1 se abriu;
 * 0 (e estado ERROR) se faixa/duracao/buffer forem invalidos.
 * track_index e so registro (pode ser -1).
 */
int mge_fmv_open(mge_fmv_player *player, const mge_fmv_track *track,
                 int track_index, uint32_t duration_ms,
                 uint32_t buffer_capacity_bytes, int skippable);

/* Toca (de STOPPED ou PAUSED). Retorna 1 se entrou em PLAYING. */
int mge_fmv_play(mge_fmv_player *player);

/* Pausa (de PLAYING). O buffer continua podendo encher. */
int mge_fmv_pause(mge_fmv_player *player);

/* Para e volta ao inicio (de qualquer estado, inclusive ERROR). */
void mge_fmv_stop(mge_fmv_player *player);

/* A plataforma avisa que a decodificacao falhou: estado ERROR. */
void mge_fmv_fail(mge_fmv_player *player);

/*
 * Pula a cutscene: se for pulavel e estiver tocando/pausada, vai para
 * FINISHED com skipped=1 e posicao no fim. Retorna 1 se pulou.
 */
int mge_fmv_skip(mge_fmv_player *player);

/*
 * Entrega bytes lidos da midia para o buffer. Aceita so o que cabe na
 * capacidade livre e retorna quantos bytes entraram; o resto o
 * chamador guarda para depois (nao leia alem do que cabe).
 */
uint32_t mge_fmv_feed(mge_fmv_player *player, uint32_t bytes);

/*
 * A midia acabou: tudo que havia ja foi entregue via feed. A partir
 * dai o relogio anda ate o fim mesmo se o arquivo real for menor que
 * a estimativa pela taxa media (trecho parado comprime bem).
 */
void mge_fmv_mark_end_of_stream(mge_fmv_player *player);

/* Bytes no buffer agora e quantos ms de video eles sustentam. */
uint32_t mge_fmv_buffered_bytes(const mge_fmv_player *player);
uint32_t mge_fmv_buffered_ms(const mge_fmv_player *player);

/*
 * Avanca o relogio em dt_ms, so se estiver PLAYING. O avanco consome
 * buffer na taxa da faixa: se nao houver buffer para o dt inteiro,
 * avanca so o que o buffer sustenta, marca buffering=1 e conta um
 * underrun (o video congela esperando a midia, sem pular tempo).
 * Ao alcancar a duracao, vai para FINISHED. Retorna o estado final.
 */
mge_fmv_state mge_fmv_update(mge_fmv_player *player, uint32_t dt_ms);

/* Posicao, restante e progresso em milesimos (0..1000). */
uint32_t mge_fmv_position_ms(const mge_fmv_player *player);
uint32_t mge_fmv_remaining_ms(const mge_fmv_player *player);
uint32_t mge_fmv_progress_permille(const mge_fmv_player *player);

/* Indice do quadro atual pela posicao e pelo fps da faixa. */
uint32_t mge_fmv_frame_index(const mge_fmv_player *player);

/*
 * Sincronia: a plataforma informa onde o audio esta de verdade
 * (ex.: amostras ja tocadas convertidas para ms). O drift e
 * audio - video: positivo = audio na frente do video.
 */
void mge_fmv_set_audio_position(mge_fmv_player *player,
                                uint32_t audio_position_ms);
int32_t mge_fmv_drift_ms(const mge_fmv_player *player);
mge_fmv_sync_action mge_fmv_sync_action_for(const mge_fmv_player *player);

/* Texto curto do estado, para log. Nunca retorna NULL. */
const char *mge_fmv_state_text(mge_fmv_state state);

#endif
