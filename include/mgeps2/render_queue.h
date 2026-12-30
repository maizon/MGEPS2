#ifndef MGEPS2_RENDER_QUEUE_H
#define MGEPS2_RENDER_QUEUE_H

/* Fila de desenho: agrupa por textura/material para reduzir trocas de
 * estado no GS, e dentro do grupo desenha do mais perto ao mais longe
 * (early-z). Capacidade fixa, sem alocacao dinamica. */

#define MGE_RENDER_MAX 1024

typedef struct {
    int mesh_id;
    int texture_id;
    float depth;       /* distancia a camera */
    int transparent;   /* transparentes vao por ultimo, longe -> perto */
} mge_draw_item;

typedef struct {
    mge_draw_item items[MGE_RENDER_MAX];
    int count;
    int dropped;
} mge_render_queue;

void mge_render_queue_init(mge_render_queue *queue);
int mge_render_queue_push(mge_render_queue *queue, mge_draw_item item);
void mge_render_queue_sort(mge_render_queue *queue);

#endif
