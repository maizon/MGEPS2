#include "mgeps2/stream.h"

#include <stddef.h>

/*
 * Itens ficam ordenados por prioridade decrescente: o mais urgente
 * (menor valor) fica no fim do array, entao pop e O(1). Push insere
 * na posicao certa deslocando no maximo MGE_STREAM_MAX itens.
 */

void mge_stream_init(mge_stream_queue *queue)
{
    queue->count = 0;
}

int mge_stream_contains(const mge_stream_queue *queue, int id, int kind)
{
    int i;
    for (i = 0; i < queue->count; i++) {
        if (queue->items[i].id == id && queue->items[i].kind == kind) {
            return 1;
        }
    }
    return 0;
}

int mge_stream_push(mge_stream_queue *queue, int id, int kind, float priority)
{
    int pos;

    if (mge_stream_contains(queue, id, kind)) {
        return 1;
    }
    if (queue->count >= MGE_STREAM_MAX) {
        return 0;
    }

    pos = queue->count;
    while (pos > 0 && queue->items[pos - 1].priority < priority) {
        queue->items[pos] = queue->items[pos - 1];
        pos--;
    }

    queue->items[pos].id = id;
    queue->items[pos].kind = kind;
    queue->items[pos].priority = priority;
    queue->items[pos].state = MGE_STREAM_QUEUED;
    queue->count++;
    return 1;
}

mge_stream_request *mge_stream_pop(mge_stream_queue *queue, mge_stream_request *out)
{
    if (queue->count == 0) {
        return NULL;
    }

    queue->count--;
    *out = queue->items[queue->count];
    return out;
}
