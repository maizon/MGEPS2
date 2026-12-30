/*
 * MGEPS2 - primeiro programa no PS2: triangulo girando no GS via DMA.
 * Escrito do zero sobre as bibliotecas publicas do PS2SDK (graph/draw/dma).
 * Prova da fase 2: ELF compila para o EE e desenha com double... (sem
 * double buffer ainda: um framebuffer 640x448, zbuffer ligado).
 */

#include <dma.h>
#include <draw.h>
#include <graph.h>
#include <gs_psm.h>
#include <kernel.h>
#include <math.h>
#include <packet.h>
#include <tamtypes.h>

#define SCREEN_W 640
#define SCREEN_H 448

static framebuffer_t frame;
static zbuffer_t zbuffer;

static void init_gs(void)
{
    frame.width = SCREEN_W;
    frame.height = SCREEN_H;
    frame.mask = 0;
    frame.psm = GS_PSM_32;
    frame.address = graph_vram_allocate(frame.width, frame.height,
                                        frame.psm, GRAPH_ALIGN_PAGE);

    zbuffer.enable = DRAW_ENABLE;
    zbuffer.mask = 0;
    zbuffer.method = ZTEST_METHOD_GREATER_EQUAL;
    zbuffer.zsm = GS_ZBUF_32;
    zbuffer.address = graph_vram_allocate(frame.width, frame.height,
                                          zbuffer.zsm, GRAPH_ALIGN_PAGE);

    graph_initialize(frame.address, frame.width, frame.height,
                     frame.psm, 0, 0);
}

static void init_environment(void)
{
    packet_t *packet = packet_init(16, PACKET_NORMAL);
    qword_t *q = packet->data;

    q = draw_setup_environment(q, 0, &frame, &zbuffer);
    q = draw_primitive_xyoffset(q, 0, 2048.0f - SCREEN_W / 2.0f,
                                2048.0f - SCREEN_H / 2.0f);
    q = draw_finish(q);

    dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                            q - packet->data, 0, 0);
    dma_wait_fast();
    packet_free(packet);
}

static void put_vertex(qword_t **q, float x, float y,
                       unsigned char r, unsigned char g, unsigned char b)
{
    color_t color;
    xyz_t xyz;

    color.r = r;
    color.g = g;
    color.b = b;
    color.a = 0x80;
    color.q = 1.0f;

    xyz.x = (unsigned short)((2048.0f + x) * 16.0f);
    xyz.y = (unsigned short)((2048.0f + y) * 16.0f);
    xyz.z = 0x00FFFFFF;

    (*q)->dw[0] = color.rgbaq;
    (*q)->dw[1] = xyz.xyz;
    (*q)++;
}

int main(void)
{
    packet_t *packet;
    prim_t prim;
    color_t color;
    float angle = 0.0f;
    int i;

    dma_channel_initialize(DMA_CHANNEL_GIF, NULL, 0);
    dma_channel_fast_waits(DMA_CHANNEL_GIF);

    init_gs();
    init_environment();

    prim.type = PRIM_TRIANGLE;
    prim.shading = PRIM_SHADE_GOURAUD;
    prim.mapping = DRAW_DISABLE;
    prim.fogging = DRAW_DISABLE;
    prim.blending = DRAW_DISABLE;
    prim.antialiasing = DRAW_ENABLE;
    prim.mapping_type = PRIM_MAP_ST;
    prim.colorfix = PRIM_UNFIXED;

    color.r = 0x80;
    color.g = 0x80;
    color.b = 0x80;
    color.a = 0x80;
    color.q = 1.0f;

    packet = packet_init(64, PACKET_NORMAL);

    for (;;) {
        qword_t *q = packet->data;
        float radius = 150.0f;

        q = draw_disable_tests(q, 0, &zbuffer);
        q = draw_clear(q, 0, 2048.0f - SCREEN_W / 2.0f,
                       2048.0f - SCREEN_H / 2.0f,
                       SCREEN_W, SCREEN_H, 0x10, 0x18, 0x30);
        q = draw_enable_tests(q, 0, &zbuffer);

        q = draw_prim_start(q, 0, &prim, &color);
        for (i = 0; i < 3; i++) {
            float a = angle + i * 2.0943951f;
            unsigned char r = i == 0 ? 255 : 40;
            unsigned char g = i == 1 ? 255 : 40;
            unsigned char b = i == 2 ? 255 : 40;
            put_vertex(&q, cosf(a) * radius, sinf(a) * radius, r, g, b);
        }
        q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);
        q = draw_finish(q);

        dma_wait_fast();
        dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                q - packet->data, 0, 0);
        draw_wait_finish();
        graph_wait_vsync();

        angle += 0.02f;
        if (angle > 6.2831853f) {
            angle -= 6.2831853f;
        }
    }

    return 0;
}
