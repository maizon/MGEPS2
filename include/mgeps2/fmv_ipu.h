#ifndef MGEPS2_FMV_IPU_H
#define MGEPS2_FMV_IPU_H

#include <stdint.h>

#include "mgeps2/fmv.h"

/*
 * Modelo executavel do pipeline FMV/IPU (orcamento + estados).
 *
 * O que isto E: uma maquina de estados testavel no host do caminho
 * que a cutscene pre-renderizada vai percorrer no alvo:
 *
 *   midia (DISCO) -> buffer de entrada (VBV) -> decode por macroblocos
 *   16x16 -> double buffer de frames YUV -> conversao YUV->RGB565 ->
 *   apresentacao sincronizada pelo relogio de audio (master), com
 *   drop de quadro atrasado, hold de quadro adiantado e skip de
 *   quadro que ja nasceu vencido.
 *
 * O que isto NAO e: um decoder MPEG-2. Nenhum bitstream real e
 * parseado; o tamanho comprimido de cada quadro e um modelo
 * deterministico de GOP (I/P/B) derivado do bitrate da faixa, e os
 * pixels YUV sao sinteticos por macrobloco (um tripleto Y/U/V por
 * macrobloco, nao planos em resolucao cheia). A conversao
 * YUV->RGB565 em si e matematica real (BT.601 faixa limitada) e
 * testavel; o resto e contabilidade de orcamento e de estados.
 *
 * No alvo, quem decodifica e o IPU do PS2 via libmpeg/DMA e quem
 * apresenta e o GS; este modelo existe para provar ANTES, no PC,
 * que a faixa escolhida cabe na vazao DISCO honesta (2,75 MiB/s com
 * margem), que o buffer de entrada segura o pico do quadro I, que
 * a taxa de macroblocos pedida e a que a configuracao assume, e
 * que a sincronia A/V se mantem (ou degrada com drops contados,
 * nunca com drift infinito) sob relogio de audio com skew, decode
 * lento ou midia faminta. Capacidade de macroblocos/segundo e um
 * parametro assumido da configuracao, nao um fato de hardware:
 * provar no PCSX2/PS2 real continua pendente (docs/FMV_CUTSCENES.md).
 */

#define MGE_IPU_MACROBLOCK_SIZE 16
#define MGE_IPU_MAX_WIDTH 720
#define MGE_IPU_MAX_HEIGHT 480
#define MGE_IPU_MAX_MB_X (MGE_IPU_MAX_WIDTH / MGE_IPU_MACROBLOCK_SIZE)
#define MGE_IPU_MAX_MB_Y (MGE_IPU_MAX_HEIGHT / MGE_IPU_MACROBLOCK_SIZE)
#define MGE_IPU_MAX_MACROBLOCKS (MGE_IPU_MAX_MB_X * MGE_IPU_MAX_MB_Y)

/* GOP modelado: 1 I a cada 12 quadros, P a cada 3, resto B. */
#define MGE_IPU_GOP_FRAMES 12

/* Tolerancia padrao de sincronia: 40 ms (ver fmv.h). */
#define MGE_IPU_DEFAULT_SYNC_TOLERANCE_US 40000u

typedef enum {
    MGE_IPU_OK = 0,
    MGE_IPU_ERR_NULL = 1,          /* ponteiro nulo onde nao pode */
    MGE_IPU_ERR_DIMENSIONS = 2,    /* nao multiplo de 16 ou > 720x480 */
    MGE_IPU_ERR_FPS = 3,           /* fps fora de 1..60 */
    MGE_IPU_ERR_BITRATE_BUDGET = 4,/* faixa nao cabe na midia c/ margem */
    MGE_IPU_ERR_BUFFER = 5,        /* buffer < pico I ou < pre-buffer */
    MGE_IPU_ERR_CONFIG = 6         /* outro parametro invalido */
} mge_ipu_status;

typedef enum {
    MGE_IPU_IDLE = 0,     /* nao iniciado (ou parado) */
    MGE_IPU_PRIMING = 1,  /* enchendo pre-buffer, audio parado */
    MGE_IPU_RUNNING = 2,  /* tocando, relogio de audio anda */
    MGE_IPU_STARVED = 3,  /* sem bytes p/ proximo quadro: rebuffer,
                             relogio de audio congelado (ver fmv.h) */
    MGE_IPU_PAUSED = 4,   /* pausado: feed entra, nada anda */
    MGE_IPU_FINISHED = 5, /* todos os quadros apresentados/descartados */
    MGE_IPU_ERROR = 6     /* configuracao invalida no init */
} mge_ipu_state;

typedef enum {
    MGE_IPU_SLOT_EMPTY = 0,
    MGE_IPU_SLOT_DECODING = 1, /* macroblocos em andamento */
    MGE_IPU_SLOT_DECODED = 2   /* YUV pronto e convertido, espera PTS */
} mge_ipu_slot_state;

typedef struct {
    mge_fmv_track track;              /* faixa (ver fmv.h) */
    uint32_t budget_bytes_per_second; /* vazao da midia (DISCO: 2,75 MiB/s) */
    uint32_t margin_permille;         /* margem reservada (200 = 20%) */
    uint32_t mb_capacity_per_second;  /* decode assumido, macroblocos/s */
    uint32_t input_capacity_bytes;    /* buffer de entrada (VBV) */
    uint32_t prebuffer_ms;            /* ms de stream antes de tocar */
    uint32_t sync_tolerance_us;       /* drift tolerado sem drop/hold */
    uint32_t audio_rate_permille;     /* skew do relogio de audio;
                                         0 ou 1000 = exato */
    uint32_t total_frames;            /* 0 = stream sem fim conhecido */
} mge_ipu_config;

/*
 * Um slot do double buffer. Os buffers sao fixos no tamanho maximo
 * de macroblocos (720x480 = 45x30 = 1350): um tripleto Y/U/V e um
 * RGB565 por macrobloco. Isto e o modelo conceitual; a conta de
 * RAM em resolucao cheia esta em mge_ipu_double_buffer_bytes().
 */
typedef struct {
    mge_ipu_slot_state state;
    uint32_t frame_index;
    uint64_t pts_us;            /* instante de apresentacao (video) */
    uint32_t compressed_bytes;  /* bytes modelados deste quadro */
    uint32_t mb_done;           /* macroblocos ja decodificados */
    uint32_t mb_total;
    uint8_t yuv_y[MGE_IPU_MAX_MACROBLOCKS];
    uint8_t yuv_u[MGE_IPU_MAX_MACROBLOCKS];
    uint8_t yuv_v[MGE_IPU_MAX_MACROBLOCKS];
    uint16_t rgb565[MGE_IPU_MAX_MACROBLOCKS];
} mge_ipu_slot;

typedef struct {
    uint32_t frames_started;    /* quadros que entraram em decode */
    uint32_t frames_decoded;    /* quadros que completaram o decode */
    uint32_t frames_presented;  /* quadros mostrados no PTS */
    uint32_t frames_dropped;    /* decodificados tarde demais: drop */
    uint32_t frames_skipped;    /* vencidos antes do decode: skip */
    uint32_t held_ticks;        /* ticks segurando quadro adiantado */
    uint32_t starved_ticks;     /* ticks sem bytes p/ o proximo */
    uint32_t conversions;       /* conversoes YUV->RGB565 feitas */
    uint64_t macroblocks_decoded;
    uint64_t bytes_fed;         /* bytes aceitos pelo buffer */
    uint64_t bytes_consumed;    /* bytes gastos em quadros */
    int64_t last_drift_us;      /* audio - PTS do ultimo apresentado */
    uint64_t max_abs_drift_us;  /* maior |drift| apresentado */
} mge_ipu_stats;

typedef struct {
    mge_ipu_config config;
    mge_ipu_state state;
    mge_ipu_state state_before_pause;
    mge_ipu_slot slots[2];      /* double buffer */
    int last_slot_used;         /* alternancia dos slots */
    uint32_t input_buffered_bytes;
    uint32_t prebuffer_bytes;   /* limiar calculado no init */
    uint64_t audio_clock_us;    /* relogio master (audio) */
    uint32_t next_frame_index;  /* proximo quadro a decodificar */
    uint64_t mb_credit_milli;   /* credito fracionario de decode */
    mge_ipu_stats stats;
} mge_ipu_pipeline;

/* --- Geometria e orcamento (funcoes puras) --- */

uint32_t mge_ipu_macroblocks_x(uint16_t width);
uint32_t mge_ipu_macroblocks_y(uint16_t height);
uint32_t mge_ipu_macroblocks_total(uint16_t width, uint16_t height);

/* Bytes de um frame YUV420 e de um RGB565 em resolucao cheia. */
uint32_t mge_ipu_yuv420_bytes(uint16_t width, uint16_t height);
uint32_t mge_ipu_rgb565_bytes(uint16_t width, uint16_t height);

/* RAM dos dois slots em resolucao cheia: 2 * (YUV420 + RGB565). */
uint32_t mge_ipu_double_buffer_bytes(uint16_t width, uint16_t height);

/* Duracao de um quadro em microssegundos pelo fps da faixa. */
uint32_t mge_ipu_frame_duration_us(const mge_fmv_track *track);

/*
 * Orcamento utilizavel por quadro, em bits: vazao da midia com a
 * margem reservada, dividida pelo fps. E o teto da MEDIA; quadro I
 * pode passar dele se o buffer de entrada suavizar (VBV).
 */
uint32_t mge_ipu_usable_bits_per_frame(const mge_fmv_track *track,
                                       uint32_t budget_bytes_per_second,
                                       uint32_t margin_permille);

/* Bits medios por quadro: video+audio, e so video. */
uint32_t mge_ipu_avg_frame_bits(const mge_fmv_track *track);
uint32_t mge_ipu_avg_video_frame_bits(const mge_fmv_track *track);

/* Bits medios de video por macrobloco, vezes 1000 (sem float). */
uint32_t mge_ipu_bits_per_macroblock_x1000(const mge_fmv_track *track);

/* Macroblocos/s que a faixa exige; compare com a capacidade assumida. */
uint32_t mge_ipu_mb_rate_needed(const mge_fmv_track *track);

/*
 * Folga da capacidade assumida sobre a exigida, em milesimos
 * (1000 = exatamente o necessario, 1480 = 48% de folga).
 */
uint32_t mge_ipu_capacity_headroom_permille(const mge_ipu_config *config);

/*
 * Tamanho comprimido modelado do quadro (video pelo GOP I/P/B,
 * audio pela media). Deterministico: mesmo indice, mesmo tamanho.
 * A media de um GOP fica <= media da faixa; o I e o pico.
 */
uint32_t mge_ipu_modeled_frame_bits(const mge_fmv_track *track,
                                    uint32_t frame_index);
uint32_t mge_ipu_modeled_frame_bytes(const mge_fmv_track *track,
                                     uint32_t frame_index);
uint32_t mge_ipu_peak_frame_bytes(const mge_fmv_track *track);

/* Conversao BT.601 faixa limitada para RGB565 (matematica real). */
uint16_t mge_ipu_yuv_to_rgb565(uint8_t y, uint8_t u, uint8_t v);

/*
 * Valida a configuracao: dimensoes multiplas de 16 ate 720x480,
 * fps 1..60, bitrate medio dentro do orcamento com margem, buffer
 * de entrada >= pico do quadro I e >= pre-buffer pedido.
 * Capacidade de macroblocos abaixo da exigida NAO e erro: o
 * pipeline roda e degrada com drops contados (e o que o teste de
 * decode lento mede). Use mge_ipu_capacity_headroom_permille().
 */
mge_ipu_status mge_ipu_validate_config(const mge_ipu_config *config);

/* --- Pipeline --- */

/*
 * Inicializa e entra em PRIMING (ou ERROR, retornando o motivo).
 * audio_rate_permille 0 vira 1000. O pipeline e grande (double
 * buffer): aloque estatico/global, nao na pilha de uma thread
 * pequena do alvo.
 */
mge_ipu_status mge_ipu_init(mge_ipu_pipeline *pipeline,
                            const mge_ipu_config *config);

/*
 * Entrega bytes da midia ao buffer de entrada. Aceita so o que
 * cabe e retorna quantos entraram (o resto fica com o chamador).
 * Em IDLE/FINISHED/ERROR aceita 0.
 */
uint32_t mge_ipu_feed(mge_ipu_pipeline *pipeline, uint32_t bytes);

/*
 * Avanca o modelo em dt_us oferecendo feed_bytes da midia.
 * Ordem dentro do tick: feed; em PRIMING, decode adiantado e, ao
 * atingir o pre-buffer, entra em RUNNING com o relogio de audio
 * em zero; em RUNNING/STARVED, gasta o orcamento de macroblocos
 * do tick (capacidade * dt, com credito fracionario e teto de 2
 * quadros; um decode por vez, o outro slot guarda o quadro
 * pronto), apresenta ou descarta quadros vencidos pelo relogio
 * de audio (drop se audio > PTS + tolerancia, hold se PTS esta
 * mais de meio quadro a frente, no maximo um quadro apresentado
 * por tick) e comeca quadros seguintes (skip, consumindo
 * os bytes, de quadro que nao completaria dentro da tolerancia),
 * marca STARVED se nao ha bytes para o proximo quadro e so avanca
 * o relogio de audio (com o skew configurado) fora de STARVED:
 * em rebuffer o relogio congela, como no player de fmv.h.
 * Retorna o estado final.
 */
mge_ipu_state mge_ipu_tick(mge_ipu_pipeline *pipeline, uint32_t dt_us,
                           uint32_t feed_bytes);

int mge_ipu_pause(mge_ipu_pipeline *pipeline);
int mge_ipu_resume(mge_ipu_pipeline *pipeline);

/* Para e volta a IDLE, zerando slots, buffer, relogio e stats. */
void mge_ipu_stop(mge_ipu_pipeline *pipeline);

uint32_t mge_ipu_buffered_bytes(const mge_ipu_pipeline *pipeline);
mge_ipu_slot_state mge_ipu_slot_state_at(const mge_ipu_pipeline *pipeline,
                                         int slot_index);
uint32_t mge_ipu_slot_mb_done(const mge_ipu_pipeline *pipeline,
                               int slot_index);

/* Texto curto de estado/status para log. Nunca retorna NULL. */
const char *mge_ipu_state_text(mge_ipu_state state);
const char *mge_ipu_status_text(mge_ipu_status status);

#endif
