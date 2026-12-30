#include "mgeps2/render_queue.h"

#include <stdlib.h>

void mge_render_queue_init(mge_render_queue *queue)
{
    queue->count = 0;
    queue->dropped = 0;
    queue->culled = 0;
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

int mge_render_queue_cull(mge_render_queue *queue,
                          float near_depth, float far_depth)
{
    int read, write = 0, removed = 0;
    for (read = 0; read < queue->count; read++) {
        float d = queue->items[read].depth;
        if (d < near_depth || d > far_depth) {
            removed++;
            continue;
        }
        queue->items[write++] = queue->items[read];
    }
    queue->count = write;
    queue->culled += removed;
    return removed;
}

static int draw_compare(const void *pa, const void *pb)
{
    const mge_draw_item *a = (const mge_draw_item *)pa;
    const mge_draw_item *b = (const mge_draw_item *)pb;
    if (a->transparent != b->transparent) {
        return a->transparent - b->transparent;
    }
    if (a->transparent) {
        /* Painter: longe primeiro, sem agrupar por estado (a ordem
         * de mistura manda mais que a troca de textura). */
        if (a->depth > b->depth) return -1;
        if (a->depth < b->depth) return 1;
        return a->mesh_id - b->mesh_id;
    }
    if (a->material_id != b->material_id) {
        return a->material_id - b->material_id;
    }
    if (a->texture_id != b->texture_id) {
        return a->texture_id - b->texture_id;
    }
    if (a->depth < b->depth) return -1;
    if (a->depth > b->depth) return 1;
    return a->mesh_id - b->mesh_id;
}

void mge_render_queue_sort(mge_render_queue *queue)
{
    qsort(queue->items, (size_t)queue->count, sizeof(mge_draw_item),
          draw_compare);
}

int mge_render_queue_batches(const mge_render_queue *queue)
{
    int i, batches = 0;
    for (i = 0; i < queue->count; i++) {
        const mge_draw_item *it = &queue->items[i];
        if (i == 0) {
            batches = 1;
            continue;
        }
        if (it->transparent) {
            /* Cada transparente pode trocar estado: conta sempre
             * que material/textura muda em relacao ao anterior. */
            const mge_draw_item *prev = &queue->items[i - 1];
            if (!prev->transparent ||
                prev->material_id != it->material_id ||
                prev->texture_id != it->texture_id) {
                batches++;
            }
            continue;
        }
        {
            const mge_draw_item *prev = &queue->items[i - 1];
            if (prev->transparent ||
                prev->material_id != it->material_id ||
                prev->texture_id != it->texture_id) {
                batches++;
            }
        }
    }
    return batches;
}
