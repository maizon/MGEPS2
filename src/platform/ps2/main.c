/*
 * MGEPS2 - programa de prova no PS2 (fase 2, rodada renderer).
 * Cubo texturizado girando: double buffer 512x448, textura procedural
 * enviada a VRAM, camera/fog/malha da propria engine compilados para
 * o EE, pad DualShock opcional (analogico esquerdo gira o cubo).
 * Escrito do zero sobre as bibliotecas publicas do PS2SDK.
 * Prova pendente: rodar no PCSX2/PS2 real (Maicon).
 */

#include <dma.h>
#include <draw.h>
#include <graph.h>
#include <gs_psm.h>
#include <kernel.h>
#include <fcntl.h>
#include <libmc.h>
#include <libpad.h>
#include <loadfile.h>
#include <math.h>
#include <packet.h>
#include <tamtypes.h>

#include "mgeps2/camera.h"
#include "mgeps2/mesh.h"
#include "mgeps2/save.h"

#define SCREEN_W 512
#define SCREEN_H 448
#define TEX_SIZE 64

static framebuffer_t frame[2];
static zbuffer_t zbuffer;
static texbuffer_t texture;
static unsigned char tex_pixels[TEX_SIZE * TEX_SIZE * 4]
    __attribute__((aligned(64)));
static char pad_area[256] __attribute__((aligned(64)));
static int pad_ready = 0;

static void init_gs(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        frame[i].width = SCREEN_W;
        frame[i].height = SCREEN_H;
        frame[i].mask = 0;
        frame[i].psm = GS_PSM_32;
        frame[i].address = graph_vram_allocate(frame[i].width,
                                               frame[i].height,
                                               frame[i].psm,
                                               GRAPH_ALIGN_PAGE);
    }

    zbuffer.enable = DRAW_ENABLE;
    zbuffer.mask = 0;
    zbuffer.method = ZTEST_METHOD_GREATER_EQUAL;
    zbuffer.zsm = GS_ZBUF_32;
    zbuffer.address = graph_vram_allocate(SCREEN_W, SCREEN_H,
                                          zbuffer.zsm, GRAPH_ALIGN_PAGE);

    texture.address = graph_vram_allocate(TEX_SIZE, TEX_SIZE, GS_PSM_32,
                                          GRAPH_ALIGN_BLOCK);
    texture.width = TEX_SIZE;
    texture.psm = GS_PSM_32;
    texture.info.width = draw_log2(TEX_SIZE);
    texture.info.height = draw_log2(TEX_SIZE);
    texture.info.components = TEXTURE_COMPONENTS_RGBA;
    texture.info.function = TEXTURE_FUNCTION_MODULATE;

    graph_initialize(frame[0].address, SCREEN_W, SCREEN_H,
                     GS_PSM_32, 0, 0);
}

static void upload_texture(void)
{
    packet_t *packet = packet_init(1200, PACKET_NORMAL);
    qword_t *q = packet->data;
    clutbuffer_t clut;

    mge_texture_checker(tex_pixels, TEX_SIZE, TEX_SIZE, 8,
                        240, 240, 240, 30, 90, 200);

    clut.address = 0;
    clut.psm = 0;
    clut.storage_mode = CLUT_STORAGE_MODE1;
    clut.start = 0;
    clut.load_method = CLUT_NO_LOAD;

    q = draw_texture_transfer(q, tex_pixels, TEX_SIZE, TEX_SIZE,
                              GS_PSM_32, texture.address, texture.width);
    q = draw_texture_flush(q);
    q = draw_texturebuffer(q, 0, &texture, &clut);
    q = draw_finish(q);

    dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                            q - packet->data, 0, 0);
    dma_wait_fast();
    draw_wait_finish();
    packet_free(packet);
}

static void init_pad(void)
{
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:PADMAN", 0, NULL);
    padInit(0);
    if (padPortOpen(0, 0, pad_area) != 0) {
        pad_ready = 1;
    }
}

/* Save no memory card (melhor esforco): X no pad grava o slot 0.
 * Sem cartao, falha em silencio e o programa continua. */
static void save_to_memory_card(float angle_y)
{
    mge_save_data data;
    unsigned char bytes[MGE_SAVE_SIZE];
    int size, ret, fd;

    SifLoadModule("rom0:MCMAN", 0, NULL);
    SifLoadModule("rom0:MCSERV", 0, NULL);
    if (mcInit(MC_TYPE_MC) < 0) {
        return;
    }
    mcMkDir(0, 0, "MGEPS2");
    mcSync(0, NULL, &ret);

    mge_save_init(&data, 0);
    data.position = mge_vec3_make(angle_y, 0.0f, 0.0f);
    data.health = 100;
    size = mge_save_serialize(&data, bytes, MGE_SAVE_SIZE);
    if (size != MGE_SAVE_SIZE) {
        return;
    }
    mcOpen(0, 0, "MGEPS2/save.bin", O_CREAT | O_WRONLY);
    mcSync(0, NULL, &fd);
    if (fd < 0) {
        return;
    }
    mcWrite(fd, bytes, size);
    mcSync(0, NULL, &ret);
    mcClose(fd);
    mcSync(0, NULL, &ret);
}

static mge_mat4 rotation_yx(float ay, float ax)
{
    mge_mat4 ry = mge_mat4_identity();
    mge_mat4 rx = mge_mat4_identity();
    float cy = cosf(ay), sy = sinf(ay);
    float cx = cosf(ax), sx = sinf(ax);
    ry.m[0] = cy;  ry.m[8] = sy;
    ry.m[2] = -sy; ry.m[10] = cy;
    rx.m[5] = cx;  rx.m[9] = -sx;
    rx.m[6] = sx;  rx.m[10] = cx;
    return mge_mat4_multiply(&ry, &rx);
}

int main(void)
{
    static mge_mesh cube;
    packet_t *packet;
    prim_t prim;
    color_t prim_color;
    float angle_y = 0.0f;
    float angle_x = 0.4f;
    float speed = 0.02f;
    int current = 0;
    int i;

    dma_channel_initialize(DMA_CHANNEL_GIF, NULL, 0);
    dma_channel_fast_waits(DMA_CHANNEL_GIF);

    init_gs();
    upload_texture();
    init_pad();
    mge_mesh_make_cube(&cube, 2.0f);

    prim.type = PRIM_TRIANGLE;
    prim.shading = PRIM_SHADE_GOURAUD;
    prim.mapping = DRAW_ENABLE;
    prim.fogging = DRAW_DISABLE;
    prim.blending = DRAW_DISABLE;
    prim.antialiasing = DRAW_ENABLE;
    prim.mapping_type = PRIM_MAP_ST;
    prim.colorfix = PRIM_UNFIXED;

    prim_color.r = 0x80;
    prim_color.g = 0x80;
    prim_color.b = 0x80;
    prim_color.a = 0x80;
    prim_color.q = 1.0f;

    packet = packet_init(512, PACKET_NORMAL);

    for (;;) {
        qword_t *q = packet->data;
        mge_camera cam;
        mge_mat4 vp, model, mvp;
        clutbuffer_t clut;

        if (pad_ready && padGetState(0, 0) == PAD_STATE_STABLE) {
            struct padButtonStatus buttons;
            if (padRead(0, 0, &buttons) != 0) {
                float lx = ((float)buttons.ljoy_h - 128.0f) / 128.0f;
                float ly = ((float)buttons.ljoy_v - 128.0f) / 128.0f;
                if (lx > 0.2f || lx < -0.2f) {
                    speed = lx * 0.05f;
                }
                if (ly > 0.2f || ly < -0.2f) {
                    angle_x += ly * 0.02f;
                }
                if ((~buttons.btns) & PAD_TRIANGLE) {
                    speed = 0.0f;
                }
                if ((~buttons.btns) & PAD_CROSS) {
                    save_to_memory_card(angle_y);
                }
            }
        }

        cam.position = mge_vec3_make(0.0f, 1.2f, 5.5f);
        cam.target = mge_vec3_make(0.0f, 0.0f, 0.0f);
        cam.fov_y_deg = 55.0f;
        cam.aspect = (float)SCREEN_W / (float)SCREEN_H;
        cam.near_z = 0.1f;
        cam.far_z = 100.0f;
        mge_camera_view_projection(&cam, &vp);
        model = rotation_yx(angle_y, angle_x);
        mvp = mge_mat4_multiply(&vp, &model);

        clut.address = 0;
        clut.psm = 0;
        clut.storage_mode = CLUT_STORAGE_MODE1;
        clut.start = 0;
        clut.load_method = CLUT_NO_LOAD;

        q = draw_setup_environment(q, 0, &frame[current], &zbuffer);
        q = draw_primitive_xyoffset(q, 0, 2048.0f - SCREEN_W / 2.0f,
                                    2048.0f - SCREEN_H / 2.0f);
        q = draw_texturebuffer(q, 0, &texture, &clut);
        q = draw_disable_tests(q, 0, &zbuffer);
        q = draw_clear(q, 0, 2048.0f - SCREEN_W / 2.0f,
                       2048.0f - SCREEN_H / 2.0f,
                       SCREEN_W, SCREEN_H, 0x10, 0x18, 0x30);
        q = draw_enable_tests(q, 0, &zbuffer);

        q = draw_prim_start(q, 0, &prim, &prim_color);
        {
            /* 3 registradores de 64 bits por vertice (ST, RGBAQ, XYZ),
             * empacotados em fluxo continuo de qwords. */
            unsigned long long *slots = (unsigned long long *)q;
            int slot_count = 0;
        for (i = 0; i < cube.index_count; i++) {
            mge_vertex v = cube.vertices[cube.indices[i]];
            mge_vec3 world;
            float sx, sy, depth, dist, fog;
            unsigned char r = v.r, g = v.g, b = v.b;
            color_t color;
            xyz_t xyz;
            union {
                float f[4];
                unsigned long long dw[2];
            } stq;

            if (!mge_mat4_transform_point(&model, v.position, &world)) {
                continue;
            }
            if (!mge_project_vertex(&mvp, v.position, SCREEN_W, SCREEN_H,
                                    &sx, &sy, &depth)) {
                continue;
            }
            dist = sqrtf(mge_vec3_distance_sq(world, cam.position));
            fog = mge_fog_factor(dist, 4.0f, 9.0f);
            mge_fog_apply(&r, &g, &b, fog, 0x10, 0x18, 0x30);

            stq.f[0] = v.u;
            stq.f[1] = v.v;
            stq.f[2] = 1.0f;
            stq.f[3] = 0.0f;
            slots[slot_count++] = stq.dw[0];

            color.r = r;
            color.g = g;
            color.b = b;
            color.a = 0x80;
            color.q = 1.0f;
            xyz.x = (unsigned short)((2048.0f - SCREEN_W / 2.0f + sx) * 16.0f);
            xyz.y = (unsigned short)((2048.0f - SCREEN_H / 2.0f + sy) * 16.0f);
            xyz.z = (unsigned int)((1.0f - depth) * 16777215.0f);
            slots[slot_count++] = color.rgbaq;
            slots[slot_count++] = xyz.xyz;
        }
            q += (slot_count + 1) / 2;
        }
        q = draw_prim_end(q, 3, DRAW_STQ2_REGLIST);
        q = draw_finish(q);

        dma_wait_fast();
        dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                q - packet->data, 0, 0);
        draw_wait_finish();
        graph_wait_vsync();
        graph_set_framebuffer_filtered(frame[current].address, SCREEN_W,
                                       GS_PSM_32, 0, 0);
        current ^= 1;

        angle_y += speed;
        if (angle_y > 6.2831853f) {
            angle_y -= 6.2831853f;
        }
        if (angle_y < 0.0f) {
            angle_y += 6.2831853f;
        }
    }

    return 0;
}
