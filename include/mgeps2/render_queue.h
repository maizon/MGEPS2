#ifndef MGEPS2_RENDER_QUEUE_H
#define MGEPS2_RENDER_QUEUE_H

/* Fila de desenho: agrupa por material/textura para reduzir trocas
 * de estado no GS (cada troca custa um pacote de registradores),
 * dentro do grupo desenha do mais perto ao mais longe (early-z) e
 * transparentes vao por ultimo, do mais longe ao mais perto
 * (painter's algorithm, sem escrever profundidade util).
 * Capacidade fixa, sem alocacao dinamica. */

#define MGE_RENDER_MAX 1024

typedef struct {
    int mesh_id;
    int texture_id;
    int material_id;   /* estado GS: blending, fog, shading... */
    float depth;       /* distancia a camera */
    int transparent;   /* transparentes vao por ultimo, longe -> perto */
    unsigned char alpha; /* 0x80 = opaco no GS; menor = mais translucido */
} mge_draw_item;

typedef struct {
    mge_draw_item items[MGE_RENDER_MAX];
    int count;
    int dropped;
    int culled;        /* removidos por mge_render_queue_cull */
} mge_render_queue;

void mge_render_queue_init(mge_render_queue *queue);
int mge_render_queue_push(mge_render_queue *queue, mge_draw_item item);

/* Remove itens fora de [near_depth, far_depth] (alem do fog nao se
 * ve nada: nem vale mandar ao GS). Retorna quantos sairam. */
int mge_render_queue_cull(mge_render_queue *queue,
                          float near_depth, float far_depth);

void mge_render_queue_sort(mge_render_queue *queue);

/* Numero de batches apos ordenar: quantas vezes o estado
 * (material+textura+transparencia) muda ao percorrer a fila.
 * E o custo de trocas de estado que o batching minimiza. */
int mge_render_queue_batches(const mge_render_queue *queue);

#endif
