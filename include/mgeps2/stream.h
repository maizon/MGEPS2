#ifndef MGEPS2_STREAM_H
#define MGEPS2_STREAM_H

/*
 * Fila de pedidos de streaming (chunks, texturas, audio).
 * Capacidade fixa, sem alocacao: a fila vive num array do chamador.
 * Pedidos duplicados sao ignorados; o mais urgente sai primeiro.
 */
#define MGE_STREAM_MAX 128

typedef enum {
    MGE_STREAM_QUEUED = 0,
    MGE_STREAM_LOADING = 1,
    MGE_STREAM_READY = 2,
    MGE_STREAM_FAILED = 3
} mge_stream_state;

typedef struct {
    int id;                 /* identificador do recurso (ex.: chunk) */
    int kind;               /* tipo definido pelo jogo */
    float priority;         /* menor = mais urgente */
    mge_stream_state state;
} mge_stream_request;

typedef struct {
    mge_stream_request items[MGE_STREAM_MAX];
    int count;
} mge_stream_queue;

void mge_stream_init(mge_stream_queue *queue);

/* 1 se entrou (ou ja existia), 0 se a fila esta cheia. */
int mge_stream_push(mge_stream_queue *queue, int id, int kind, float priority);

/* Remove e retorna o pedido mais urgente em espera. NULL se vazio. */
mge_stream_request *mge_stream_pop(mge_stream_queue *queue, mge_stream_request *out);

int mge_stream_contains(const mge_stream_queue *queue, int id, int kind);

#endif
