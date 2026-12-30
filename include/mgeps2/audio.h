#ifndef MGEPS2_AUDIO_H
#define MGEPS2_AUDIO_H

#include <stdint.h>

/* Mixer de audio por software: fontes PCM16 mono somadas em estereo
 * int16 intercalado (L,R,L,R...), com volume e pan por canal.
 * Sem alocacao dinamica; as amostras pertencem ao chamador. */

#define MGE_AUDIO_MAX_CHANNELS 16
#define MGE_AUDIO_RING_FRAMES 2048

typedef struct {
    const int16_t *samples; /* fonte mono PCM16, nao copiada */
    int length;             /* numero de amostras da fonte */
    int position;           /* proxima amostra a tocar */
    int loop;               /* 1 = repete ao chegar no fim */
    int active;             /* 1 = canal tocando */
    float volume;           /* 0..1 */
    float pan;              /* -1 esquerda, 0 centro, 1 direita */
    int priority;           /* maior = mais importante (musica > passo) */
    unsigned int started;   /* sequencia de inicio, p/ roubar o mais velho */
} mge_audio_channel;

typedef struct {
    mge_audio_channel channels[MGE_AUDIO_MAX_CHANNELS];
    float master_volume;    /* 0..1, aplicado apos a soma dos canais */
    unsigned int sequence;  /* contador de inicios */
    int stolen;             /* canais roubados por prioridade */
} mge_audio_mixer;

void mge_audio_mixer_init(mge_audio_mixer *mixer);

/* Inicia uma fonte no primeiro canal livre. Retorna o indice do canal
 * (0..MGE_AUDIO_MAX_CHANNELS-1) ou -1 se todos estiverem ocupados ou
 * os argumentos forem invalidos. volume e limitado a 0..1 e pan a -1..1. */
int mge_audio_play(mge_audio_mixer *mixer, const int16_t *samples,
                   int length, float volume, float pan, int loop);

/* Como mge_audio_play, com prioridade. Se todos os canais estiverem
 * ocupados, rouba o de menor prioridade (empate: o mais velho) se a
 * nova prioridade for maior; senao retorna -1 sem tocar em nada. */
int mge_audio_play_priority(mge_audio_mixer *mixer, const int16_t *samples,
                            int length, float volume, float pan, int loop,
                            int priority);

void mge_audio_stop(mge_audio_mixer *mixer, int channel);
void mge_audio_stop_all(mge_audio_mixer *mixer);
int mge_audio_is_active(const mge_audio_mixer *mixer, int channel);
void mge_audio_set_volume(mge_audio_mixer *mixer, int channel, float volume);
void mge_audio_set_pan(mge_audio_mixer *mixer, int channel, float pan);
void mge_audio_set_master_volume(mge_audio_mixer *mixer, float volume);

/* Mistura `frames` quadros estereo para `out` (2*frames int16).
 * A soma e feita em float e limitada (clamp) a faixa int16, sem
 * estourar nem inverter o sinal. Canais que terminam sao desativados
 * (ou reiniciados, se loop). Retorna o numero de canais ativos ao fim. */
int mge_audio_mix(mge_audio_mixer *mixer, int16_t *out, int frames);

/* Ring buffer de streaming estereo: o produtor empurra quadros ja
 * misturados e o consumidor (hardware/timer) puxa. Se faltar dado no
 * pull, o restante e preenchido com silencio e contado como underrun. */
typedef struct {
    int16_t buffer[MGE_AUDIO_RING_FRAMES * 2];
    int head;            /* indice de leitura, em quadros */
    int tail;            /* indice de escrita, em quadros */
    int count;           /* quadros disponiveis para leitura */
    unsigned int underrun_frames; /* total de quadros de silencio inseridos */
    unsigned int underrun_events; /* pulls que encontraram falta de dado */
} mge_audio_ring;

void mge_audio_ring_init(mge_audio_ring *ring);
int mge_audio_ring_available(const mge_audio_ring *ring);
int mge_audio_ring_free(const mge_audio_ring *ring);

/* Escreve ate `frames` quadros estereo; retorna quantos entraram
 * (menor que frames se o buffer estiver cheio). */
int mge_audio_ring_push(mge_audio_ring *ring, const int16_t *in, int frames);

/* Le `frames` quadros estereo para `out`. Se houver menos dado que o
 * pedido, completa com silencio e soma a falta aos contadores de
 * underrun. Retorna quantos quadros reais foram lidos. */
int mge_audio_ring_pull(mge_audio_ring *ring, int16_t *out, int frames);

/* Streaming de musica: mistura do mixer direto para o ring ate ele
 * encher ou `max_frames` acabar. E o que o loop do jogo chama por
 * frame para manter o SPU2 alimentado sem travar. Retorna quadros
 * produzidos. */
int mge_audio_stream_pump(mge_audio_mixer *mixer, mge_audio_ring *ring,
                          int max_frames);

#endif
