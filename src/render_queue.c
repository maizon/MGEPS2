#include "mgeps2/render_queue.h"

#include <stdlib.h>

void mge_render_queue_init(mge_render_queue *queue)
{
    queue->count = 0;
    queue->dropped = 0;
}

int mge_render_queue_push(mge_render_queue *queue, mge_draw_item item)
{
    if (queue->count >= MGE_RENDER_MAX) {
        queue->dropped++;
        return 0;
    }
    queue->items[queue->count++] = item;
    return 1;
}

static int draw_compare(const void *pa, const void *pb)
{
    const mge_draw_item *a = (const mge_draw_item *)pa;
    const mge_draw_item *b = (const mge_draw_item *)pb;
    if (a->transparent != b->transparent) {
        return a->transparent - b->transparent;
    }
    if (a->transparent) {
        if (a->depth > b->depth) return -1;
        if (a->depth < b->depth) return 1;
        return 0;
    }
    if (a->texture_id != b->texture_id) {
        return a->texture_id - b->texture_id;
    }
    if (a->depth < b->depth) return -1;
    if (a->depth > b->depth) return 1;
    return 0;
}

void mge_render_queue_sort(mge_render_queue *queue)
{
    qsort(queue->items, (size_t)queue->count, sizeof(mge_draw_item), draw_compare);
}
