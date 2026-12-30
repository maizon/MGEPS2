/*
 * MGEPS2 - programa de prova no PS2 (MAIZON GAME ENGINE PS2).
 * Escrito do zero sobre as bibliotecas publicas do PS2SDK.
 * Sem assets: toda geometria/textura/fonte e gerada por codigo.
 *
 * O que roda aqui:
 *   - Mundo de teste procedural: grade de chunks (16 m) com predios,
 *     fog, LOD por distancia e streaming simulado (chunks entram
 *     pela fila do nucleo conforme a camera anda).
 *   - Cubo texturizado girando desenhado pelo VU1: microprograma
 *     proprio (vu1_transform.vsm) enviado ao VU1 no boot via VIF1;
 *     a cada frame o EE manda matriz MVP + vertices e o VU1
 *     transforma, divide, mapeia e dispara o GIF (XGKICK).
 *     Fallback CPU automatico se o upload falhar, se algum vertice
 *     ficar atras da camera, ou se o jogador desligar (Quadrado).
 *   - Chunk real .mgck (melhor esforco): tenta abrir chunk0.mgck
 *     em host:/mass:/relativo, valida com mge_chunk_deserialize e
 *     desenha; se nao achar/validar, fica so a cena procedural.
 *     Via SMB/OPL o share nao vira device para o ELF, entao o
 *     caminho provavel no PS2 real e host: (ps2client) ou mass:
 *     (USB, se o loader tiver subido o driver). Status na tela.
 *   - Audio SPU2 via audsrv (melhor esforco): audsrv.irx do SDK
 *     embutido no ELF, tom seno gerado pelo mixer do nucleo.
 *     Se qualquer passo falhar, segue sem audio, sem travar.
 *   - Profiler na tela: FPS, ms de trabalho do frame (timer EE),
 *     status VU1/chunk/audio, barra de orcamento e radar de chunks.
 *   - Save no memory card (slot 0) com X, como antes.
 *   - Frustum culling por predio: planos reais extraidos da
 *     view-projection (mge_frustum_from_view_projection) e teste
 *     AABB x frustum (mge_aabb_visible); contador DRAW/CULL no
 *     overlay. Torre, pedestres, personagem e veiculo tambem
 *     passam pelo teste (fora da contagem de predios).
 *   - Personagem procedural articulado andando em circulo na
 *     praca: quadril/tronco/cabeca/bracos/antebracos/coxas/
 *     canelas em caixas orientadas, balanco de caminhada por
 *     seno (pernas em oposicao, bracos contrarios). Sem assets.
 *   - Veiculo dirigivel: Triangulo perto entra (camera chase,
 *     analogico esquerdo acelera/freia/vira via
 *     mge_vehicle_step), Triangulo de novo sai ao lado dele.
 *     Antes da primeira vez ele roda o circuito automatico;
 *     depois de dirigido, ao sair fica parado onde parou
 *     (sem teleporte de volta ao circuito). Colide com os
 *     predios pela mesma fonte deterministica do desenho.
 *   - Pedestres com steering local: desviam do veiculo
 *     (parado, no circuito ou dirigido) e dos predios, com
 *     resolucao dura para nunca atravessar nenhum dos dois.
 *
 * Controles (DualShock, porta 0):
 *   Analogico esquerdo .. mover camera (a pe) / dirigir (no carro:
 *                         cima acelera, baixo freia/re, lados viram)
 *   Analogico direito ... olhar (girar/inclinar; no carro, desvio
 *                         temporario da camera chase)
 *   L1 / R1 ............. descer / subir camera (no carro: altura
 *                         da camera chase)
 *   Triangulo ........... perto do veiculo: entra/sai dele;
 *                         longe: para / retoma o giro do cubo
 *   X (Cross) ........... grava save no memory card
 *   Circulo ............. toca o tom de audio (se audsrv subiu)
 *   Quadrado ............ alterna cubo VU1 / CPU (fallback manual)
 *   Start ............... volta a camera ao inicio
 *   Select .............. liga/desliga o profiler na tela
 *
 * Prova pendente: rodar no PCSX2/PS2 real via SMB (Maicon).
 * Nada aqui esta provado no alvo; so compilando.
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
#include <packet2.h>
#include <packet2_chain.h>
#include <packet2_utils.h>
#include <packet2_vif.h>
#include <sifrpc.h>
#include <audsrv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tamtypes.h>
#include <timer.h>

#include "mgeps2/audio.h"
#include "mgeps2/camera.h"
#include "mgeps2/chunk.h"
#include "mgeps2/chunk_io.h"
#include "mgeps2/collision.h"
#include "mgeps2/hud.h"
#include "mgeps2/mesh.h"
#include "mgeps2/mgtx.h"
#include "mgeps2/texquant.h"
#include "mgeps2/profiler.h"
#include "mgeps2/save.h"
#include "mgeps2/stream.h"
#include "mgeps2/vehicle.h"

/* 640x448: largura padrao dos samples do PS2SDK (cube/teapot/
 * texture usam 640). Com 512 o CRTC do ARMSX2 ficou em NTSC
 * 640x448 e nada apresentou (log 2026-12-30, ELF rodando a
 * 59 fps com tela preta): alinhar framebuffer e display. */
#define SCREEN_W 640
#define SCREEN_H 512 /* altura dos samples de desenho (640x512) */
#define TEX_SIZE 64
/* Origem do sistema de coordenadas do GS (centro em 2048,2048). */
#define GS_OX (2048.0f - SCREEN_W / 2.0f)
#define GS_OY (2048.0f - SCREEN_H / 2.0f)
/* Fog claro de horizonte, casando com o ceu gradiente. */
#define FOG_R 140
#define FOG_G 175
#define FOG_B 210
#define CHUNK_SIZE 16.0f
#define MAX_LOADED_CHUNKS 160
#define PACKET_QWORDS 16384
#define BATCH_MAX_SLOTS 24000

static framebuffer_t frame[2];
static zbuffer_t zbuffer;
static texbuffer_t texture;
static unsigned char tex_pixels[TEX_SIZE * TEX_SIZE * 4]
    __attribute__((aligned(64)));
static char pad_area[256] __attribute__((aligned(64)));
static int pad_ready = 0;

/* ---- VU1 ---- */
extern u32 mge_vu1_transform_start __attribute__((section(".vutext")));
extern u32 mge_vu1_transform_end __attribute__((section(".vutext")));
#define VU_CUBE_VERTS 36
#define VU_INPUT_QWORDS (7 + VU_CUBE_VERTS * 3)
typedef union {
    float f[4];
    u32 u[4];
    u64 d[2];
} vu_qword;
static vu_qword vu_input[VU_INPUT_QWORDS] __attribute__((aligned(64)));
static packet2_t *vu_packet = NULL;
static int vu_ready = 0;    /* microprograma enviado ao VU1 */
static int vu_enabled = 1;  /* Quadrado alterna */
static int vu_used = 0;     /* ultimo frame desenhou pelo VU1 */
static long vu_frames = 0;  /* frames do cubo pelo VU1 (diag) */
static long cpu_frames = 0; /* frames do cubo pela CPU (diag) */
static long vu_reject = 0;  /* VU1 recusou (w<=0.2): fallback */
static int tex_4bpp = 0;    /* textura .mgtx 4bpp via CLUT ativa */

/* ---- Chunk real .mgck (melhor esforco) ---- */
#define CHUNK_FILE_MAX (256 * 1024)
#define CHUNK_MAX_VERTS 4096
#define CHUNK_MAX_INDICES 12288
#define CHUNK_MAX_COLLIDERS 256
static unsigned char chunk_file_buf[CHUNK_FILE_MAX];
static mge_chunk_vertex chunk_verts[CHUNK_MAX_VERTS];
static uint32_t chunk_indices[CHUNK_MAX_INDICES];
static mge_aabb chunk_colliders[CHUNK_MAX_COLLIDERS];
static mge_chunk_target chunk_target;
static int chunk_loaded = 0;
static const char *chunk_origin = "PROC";

/* ---- Audio audsrv (melhor esforco) ---- */
extern unsigned char _binary_audsrv_irx_start[];
extern unsigned char _binary_audsrv_irx_end[];
#define TONE_RATE 22050
#define TONE_FRAMES 8820 /* 0,4 s */
static short tone_source[TONE_FRAMES];
static short tone_stereo[TONE_FRAMES * 2];
static int audio_ready = 0;

/* ---- Streaming simulado / profiler ---- */
static mge_stream_queue stream_queue;
static int loaded_cx[MAX_LOADED_CHUNKS];
static int loaded_cz[MAX_LOADED_CHUNKS];
static int loaded_count = 0;
static int loaded_ring = 0;
static mge_profiler profiler;

/* ---- Frustum culling (planos da view-projection do frame) ---- */
static mge_plane frustum_planes[6];
static int frustum_draw_count = 0; /* predios desenhados no frame */
static int frustum_cull_count = 0; /* predios cortados no frame */

/* ---- Veiculo: circuito automatico ate ser dirigido 1 vez ---- */
static mge_vehicle vehicle;
static int vehicle_driving = 1;    /* comeca ja dirigindo */
static int vehicle_ever_driven = 1;
static int demo_active = 1;  /* piloto automatico ate o 1o input */
static int manual_seen = 0;
static int demo_wp = 0;      /* waypoint atual do circuito demo */
static float demo_stuck = 0.0f;
static float demo_reverse = 0.0f;
static float wheel_angle = 0.0f;
static float last_steer = 0.0f;
/* Caixas-obstaculo fixas (colisao + desenho da mesma fonte). */
static const float crate_pos[5][2] = {
    {16.0f, -16.0f}, {-16.0f, 16.0f}, {48.0f, 0.0f},
    {0.0f, 48.0f}, {-48.0f, -32.0f}
};
static float vehicle_circuit_dist = 0.0f;

/* ---- Fonte 5x7 propria (bitmap gerado a mao, sem asset) ---- */
static const char font_charset[] =
    " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.:/%-+()";
static const unsigned char font_glyphs[][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* espaco */
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, /* 2 */
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, /* 3 */
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* 5 */
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* 6 */
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* 9 */
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* A */
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* B */
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* C */
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, /* D */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* E */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* F */
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0E}, /* G */
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* H */
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* I */
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, /* J */
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* K */
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* L */
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, /* M */
    {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, /* N */
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* O */
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* P */
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* Q */
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* R */
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* S */
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* T */
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* U */
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* V */
    {0x11,0x11,0x11,0x15,0x15,0x15,0x0A}, /* W */
    {0x11,0x0A,0x04,0x04,0x04,0x0A,0x11}, /* X */
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, /* Y */
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* Z */
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, /* . */
    {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}, /* : */
    {0x01,0x02,0x02,0x04,0x08,0x08,0x10}, /* / */
    {0x19,0x1A,0x02,0x04,0x08,0x0B,0x13}, /* % */
    {0x00,0x00,0x00,0x0E,0x00,0x00,0x00}, /* - */
    {0x00,0x04,0x04,0x0E,0x04,0x04,0x00}, /* + */
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, /* ( */
    {0x08,0x04,0x02,0x02,0x02,0x04,0x08}  /* ) */
};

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

    /* Ambiente de desenho UMA vez, como os samples cube/teapot.
     * Prova local no PCSX2 (2026-12-30, screenshots analisados):
     * chamar draw_setup_environment a cada frame deixa a tela
     * preta mesmo com o ELF a 59 fps; setup uma vez +
     * draw_framebuffer por frame apresenta. Era a causa da
     * tela preta no ARMSX2/PCSX2. */
    {
        packet_t *packet = packet_init(64, PACKET_NORMAL);
        if (packet != NULL) {
            qword_t *q = packet->data;
            q = draw_setup_environment(q, 0, &frame[0], &zbuffer);
            q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
            q = draw_finish(q);
            dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                    q - packet->data, 0, 0);
            dma_wait_fast();
            draw_wait_finish();
            packet_free(packet);
        }
    }
}


/* Configuracao de CLUT vigente (4bpp) ou neutra (RGBA32). */
static clutbuffer_t clut_cfg;

static void put_u16le(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

static void put_u32le(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

/* Textura do cubo/torre: checker procedural quantizado 4bpp,
 * empacotado como .mgtx em memoria, lido de volta pelo parser
 * do nucleo (mge_mgtx_parse) e enviado ao GS como PSMT4+CLUT.
 * Qualquer falha cai para o caminho RGBA32 antigo. */
static void upload_texture(void)
{
    static unsigned char mgtx_buf[32 + 16 * 4 + TEX_SIZE * TEX_SIZE / 2]
        __attribute__((aligned(64)));
    static unsigned char clut_pixels[16 * 4] __attribute__((aligned(64)));
    static uint32_t rgba[TEX_SIZE * TEX_SIZE];
    static uint32_t palette[16];
    static uint32_t scratch[TEX_SIZE * TEX_SIZE];
    static unsigned char packed[TEX_SIZE * TEX_SIZE / 2];
    packet_t *packet = packet_init(1200, PACKET_NORMAL);
    qword_t *q = packet->data;
    mge_mgtx_texture tex;
    unsigned int total;
    int i;

    /* Textura procedural unica (fachada/janela e piso): valores
     * em torno do neutro 128 do modulate do GS, para a cor do
     * vertice (predio/chao) continuar mandando no tom. Celulas
     * de 16 px: junta escura, janela recuada, algumas acesas. */
    {
        int tx, ty;
        for (ty = 0; ty < TEX_SIZE; ty++) {
            for (tx = 0; tx < TEX_SIZE; tx++) {
                int cx = tx / 16, cy = ty / 16;
                int lx = tx % 16, ly = ty % 16;
                int base = 148 + ((cx * 7 + cy * 13) % 3) * 14;
                int r = base, g = base, b = base;
                if (lx < 2 || ly < 2) {
                    r = g = b = 92; /* junta / contorno da celula */
                } else if (lx >= 5 && lx <= 11 && ly >= 4 && ly <= 12) {
                    if ((cx + cy * 3) % 7 == 0) {
                        r = 215; g = 180; b = 105; /* janela acesa */
                    } else {
                        r = 58; g = 78; b = 112; /* vidro */
                    }
                }
                tex_pixels[(ty * TEX_SIZE + tx) * 4 + 0] =
                    (unsigned char)r;
                tex_pixels[(ty * TEX_SIZE + tx) * 4 + 1] =
                    (unsigned char)g;
                tex_pixels[(ty * TEX_SIZE + tx) * 4 + 2] =
                    (unsigned char)b;
                tex_pixels[(ty * TEX_SIZE + tx) * 4 + 3] = 255;
            }
        }
    }
    clut_cfg.address = 0;
    clut_cfg.psm = 0;
    clut_cfg.storage_mode = CLUT_STORAGE_MODE1;
    clut_cfg.start = 0;
    clut_cfg.load_method = CLUT_NO_LOAD;
    tex_4bpp = 0;

    for (i = 0; i < TEX_SIZE * TEX_SIZE; i++) {
        rgba[i] = ((uint32_t)tex_pixels[i * 4] << 24) |
                  ((uint32_t)tex_pixels[i * 4 + 1] << 16) |
                  ((uint32_t)tex_pixels[i * 4 + 2] << 8) | 255u;
    }
    if (mge_texquant_quantize(rgba, TEX_SIZE, TEX_SIZE,
                              MGE_TEXQUANT_4BPP, palette, 16,
                              packed, (int)sizeof(packed),
                              scratch, TEX_SIZE * TEX_SIZE,
                              NULL) == MGE_TEXQUANT_OK) {
        total = 32 + 16 * 4 + TEX_SIZE * TEX_SIZE / 2;
        memcpy(mgtx_buf, "MGTX", 4);
        put_u16le(mgtx_buf + 4, MGE_MGTX_FORMAT_VERSION);
        put_u16le(mgtx_buf + 6, 32);
        put_u32le(mgtx_buf + 8, TEX_SIZE);
        put_u32le(mgtx_buf + 12, TEX_SIZE);
        put_u32le(mgtx_buf + 16, MGE_MGTX_FORMAT_4BPP);
        put_u32le(mgtx_buf + 20, 16);
        put_u32le(mgtx_buf + 24, total);
        put_u32le(mgtx_buf + 28, 0);
        for (i = 0; i < 16; i++) {
            mgtx_buf[32 + i * 4] = (unsigned char)(palette[i] >> 24);
            mgtx_buf[32 + i * 4 + 1] = (unsigned char)(palette[i] >> 16);
            mgtx_buf[32 + i * 4 + 2] = (unsigned char)(palette[i] >> 8);
            mgtx_buf[32 + i * 4 + 3] = 255;
        }
        memcpy(mgtx_buf + 32 + 16 * 4, packed, sizeof(packed));
        put_u32le(mgtx_buf + 28, mge_mgtx_checksum(mgtx_buf, total));
        if (mge_mgtx_parse(mgtx_buf, total, &tex) == MGE_MGTX_OK &&
            tex.format == MGE_MGTX_FORMAT_4BPP) {
            int clut_addr = graph_vram_allocate(8, 2, GS_PSM_32,
                                                GRAPH_ALIGN_BLOCK);
            if (clut_addr >= 0) {
                memcpy(clut_pixels, tex.palette, 16 * 4);
                for (i = 0; i < 16; i++) {
                    clut_pixels[i * 4 + 3] = 0x80; /* alfa GS opaco */
                }
                texture.psm = GS_PSM_4;
                q = draw_texture_transfer(q, (void *)tex.pixels,
                                          TEX_SIZE, TEX_SIZE,
                                          GS_PSM_4, texture.address,
                                          texture.width);
                q = draw_texture_transfer(q, clut_pixels, 8, 2,
                                          GS_PSM_32, clut_addr, 8);
                q = draw_texture_flush(q);
                clut_cfg.address = clut_addr;
                clut_cfg.psm = GS_PSM_32;
                clut_cfg.load_method = CLUT_LOAD;
                /* Transferencia de textura = DMA chain (sample
                 * draw/texture); send_normal trava o GIF. */
                dma_channel_send_chain(DMA_CHANNEL_GIF, packet->data,
                                       q - packet->data, 0, 0);
                dma_wait_fast();
                q = packet->data;
                q = draw_texturebuffer(q, 0, &texture, &clut_cfg);
                q = draw_finish(q);
                dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                        q - packet->data, 0, 0);
                dma_wait_fast();
                draw_wait_finish();
                packet_free(packet);
                tex_4bpp = 1;
                return;
            }
        }
    }

    /* Fallback RGBA32 (caminho antigo). */
    texture.psm = GS_PSM_32;
    q = draw_texture_transfer(q, tex_pixels, TEX_SIZE, TEX_SIZE,
                              GS_PSM_32, texture.address, texture.width);
    q = draw_texture_flush(q);
    dma_channel_send_chain(DMA_CHANNEL_GIF, packet->data,
                           q - packet->data, 0, 0);
    dma_wait_fast();
    q = packet->data;
    q = draw_texturebuffer(q, 0, &texture, &clut_cfg);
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
        int guard;
        pad_ready = 1;
        /* Sem modo analogico os sticks leem 0 (nao 128) e a
         * camera gira/anda sozinha: pede DualShock travado. */
        for (guard = 0; guard < 120; guard++) {
            if (padGetState(0, 0) == PAD_STATE_STABLE) {
                break;
            }
            graph_wait_vsync();
        }
        padSetMainMode(0, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK);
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
    if (ret != size) { /* P0 auditoria: escrita curta/erro */
        mcClose(fd);
        mcSync(0, NULL, &ret);
        return;
    }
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

/* ---- Emissor de triangulos CPU (mundo, chunk, cubo fallback) ---- */
typedef struct {
    unsigned long long *slots; /* registradores GS de 64 bits */
    int count;
    int limit;    /* teto de slots sem estourar o pacote */
    int textured; /* 1: ST+RGBAQ+XYZ2, 0: RGBAQ+XYZ2 */
} batch_t;

typedef struct {
    mge_vec3 pos;
    float u, v;
    unsigned char r, g, b;
} emit_vertex;

static void batch_vertex(batch_t *batch, const mge_mat4 *vp,
                         mge_vec3 cam_pos, const emit_vertex *v,
                         float sx, float sy, float depth)
{
    color_t color;
    xyz_t xyz;
    unsigned char r = v->r, g = v->g, b = v->b;
    float dist_sq = mge_vec3_distance_sq(v->pos, cam_pos);
    float fog = dist_sq <= 2025.0f ? 0.0f :
                dist_sq >= 13225.0f ? 1.0f :
                mge_fog_factor(sqrtf(dist_sq), 45.0f, 115.0f);
    /* STQ com correcao de perspectiva: q = 1/w do clip, s = u*q.
     * Com q=1 fixo a textura do chao/predio deformava afim. */
    float w = vp->m[3] * v->pos.x + vp->m[7] * v->pos.y +
              vp->m[11] * v->pos.z + vp->m[15];
    float q = (batch->textured && w > 0.001f) ? 1.0f / w : 1.0f;
    mge_fog_apply(&r, &g, &b, fog, FOG_R, FOG_G, FOG_B);

    if (batch->textured) {
        union {
            float f[2];
            unsigned long long dw;
        } st;
        st.f[0] = v->u * q;
        st.f[1] = v->v * q;
        batch->slots[batch->count++] = st.dw;
    }
    color.r = r;
    color.g = g;
    color.b = b;
    color.a = 0x80;
    color.q = q;
    xyz.x = (unsigned short)((GS_OX + sx) * 16.0f);
    xyz.y = (unsigned short)((GS_OY + sy) * 16.0f);
    xyz.z = (unsigned int)((1.0f - depth) * 16777215.0f);
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = xyz.xyz;
}


/* Clipping near/far de verdade (auditoria P1): triangulo que
 * cruza o near nao some mais inteiro; o nucleo recorta em
 * espaco homogeneo e devolve poligono de 3..5 vertices, que
 * emitimos em leque. Guarda contra coordenada de tela absurda
 * (planos laterais nao recortados) p/ nao estourar o cast GS. */
static void batch_triangle(batch_t *batch, const mge_mat4 *vp,
                           mge_vec3 cam_pos, const emit_vertex tri[3])
{
    mge_vertex in[3];
    mge_clipped_vertex out[MGE_CLIP_MAX_VERTICES];
    int i, n, need = batch->textured ? 9 : 6;
    /* Caminho rapido: triangulo todo entre near/far projeta
     * direto, sem o clipping generico do nucleo. */
    {
        float cx[3], cy[3], cz[3], cw[3];
        int inside = 1;
        for (i = 0; i < 3; i++) {
            const float *m = vp->m;
            mge_vec3 p = tri[i].pos;
            cx[i] = m[0]*p.x + m[4]*p.y + m[8]*p.z + m[12];
            cy[i] = m[1]*p.x + m[5]*p.y + m[9]*p.z + m[13];
            cz[i] = m[2]*p.x + m[6]*p.y + m[10]*p.z + m[14];
            cw[i] = m[3]*p.x + m[7]*p.y + m[11]*p.z + m[15];
            if (!(cw[i] > 0.05f) || cz[i] < -cw[i] ||
                cz[i] > cw[i]) {
                inside = 0;
            }
        }
        if (inside) {
            if (batch->count + need > batch->limit) {
                return;
            }
            for (i = 0; i < 3; i++) {
                float sx = (cx[i] / cw[i] * 0.5f + 0.5f) * SCREEN_W;
                float sy = (0.5f - cy[i] / cw[i] * 0.5f) * SCREEN_H;
                if (sx < -4096.0f || sx > 4096.0f ||
                    sy < -4096.0f || sy > 4096.0f) {
                    return;
                }
                batch_vertex(batch, vp, cam_pos, &tri[i], sx, sy,
                             cz[i] / cw[i] * 0.5f + 0.5f);
            }
            return;
        }
    }
    for (i = 0; i < 3; i++) {
        in[i].position = tri[i].pos;
        in[i].u = tri[i].u;
        in[i].v = tri[i].v;
        in[i].r = tri[i].r;
        in[i].g = tri[i].g;
        in[i].b = tri[i].b;
    }
    n = mge_clip_project_triangle(vp, in, SCREEN_W, SCREEN_H, out);
    if (n < 3) {
        return;
    }
    for (i = 1; i + 1 < n; i++) {
        int idx[3];
        int k, ok = 1;
        idx[0] = 0; idx[1] = i; idx[2] = i + 1;
        if (batch->count + need > batch->limit) {
            return;
        }
        for (k = 0; k < 3; k++) {
            float sx = out[idx[k]].x, sy = out[idx[k]].y;
            if (sx < -4096.0f || sx > 4096.0f ||
                sy < -4096.0f || sy > 4096.0f) {
                ok = 0;
            }
        }
        if (!ok) {
            continue;
        }
        for (k = 0; k < 3; k++) {
            emit_vertex v;
            v.pos = out[idx[k]].world;
            v.u = out[idx[k]].u;
            v.v = out[idx[k]].v;
            v.r = out[idx[k]].r;
            v.g = out[idx[k]].g;
            v.b = out[idx[k]].b;
            batch_vertex(batch, vp, cam_pos, &v,
                         out[idx[k]].x, out[idx[k]].y,
                         out[idx[k]].depth);
        }
    }
}

static emit_vertex ev(float x, float y, float z, float u, float v,
                      unsigned char r, unsigned char g, unsigned char b)
{
    emit_vertex out;
    out.pos = mge_vec3_make(x, y, z);
    out.u = u;
    out.v = v;
    out.r = r;
    out.g = g;
    out.b = b;
    return out;
}

/* Caixa procedural (predio): topo + 4 lados, sombreamento por face. */
static void emit_box(batch_t *batch, const mge_mat4 *vp, mge_vec3 cam,
                     float cx, float y_base, float cz, float half,
                     float height,
                     unsigned char r, unsigned char g, unsigned char b)
{
    float x0 = cx - half, x1 = cx + half;
    float z0 = cz - half, z1 = cz + half;
    float y0 = y_base, y1 = y_base + height;
    /* face: 4 cantos + fator de luz */
    static const float faces[5][13] = {
        /* topo */ {0,1,0, 1,1,0, 1,1,1, 0,1,1, 1.00f},
        /* +z   */ {0,0,1, 1,0,1, 1,1,1, 0,1,1, 0.84f},
        /* -z   */ {1,0,0, 0,0,0, 0,1,0, 1,1,0, 0.48f},
        /* +x   */ {1,0,1, 1,0,0, 1,1,0, 1,1,1, 0.66f},
        /* -x   */ {0,0,0, 0,0,1, 0,1,1, 0,1,0, 0.38f}
    };
    int f, i;
    for (f = 0; f < 5; f++) {
        emit_vertex corner[4];
        emit_vertex tri[3];
        float light = faces[f][12];
        unsigned char fr = (unsigned char)(r * light);
        unsigned char fg = (unsigned char)(g * light);
        unsigned char fb = (unsigned char)(b * light);
        /* UV por canto: repeticao escala com largura/altura da
         * face para a textura ler como janelas/andares. */
        float urep = (2.0f * half) / 3.2f;
        float vrep = height / 5.5f;
        if (urep < 0.7f) urep = 0.7f;
        if (vrep < 0.7f) vrep = 0.7f;
        if (f == 0) { /* telhado puxa para cinza */
            fr = (unsigned char)((fr + 105) / 2);
            fg = (unsigned char)((fg + 105) / 2);
            fb = (unsigned char)((fb + 112) / 2);
        }
        for (i = 0; i < 4; i++) {
            float fx = faces[f][i * 3 + 0];
            float fy = faces[f][i * 3 + 1];
            float fz = faces[f][i * 3 + 2];
            float px = fx ? x1 : x0;
            float py = fy ? y1 : y0;
            float pz = fz ? z1 : z0;
            float u, v;
            if (f == 0) {
                u = fx * urep;
                v = fz * urep;
            } else if (f == 1 || f == 2) {
                u = fx * urep;
                v = (1.0f - fy) * vrep;
            } else {
                u = fz * urep;
                v = (1.0f - fy) * vrep;
            }
            corner[i] = ev(px, py, pz, u, v, fr, fg, fb);
        }
        tri[0] = corner[0]; tri[1] = corner[1]; tri[2] = corner[2];
        batch_triangle(batch, vp, cam, tri);
        tri[0] = corner[0]; tri[1] = corner[2]; tri[2] = corner[3];
        batch_triangle(batch, vp, cam, tri);
    }
}

/* 1 se a caixa (centro + meias-extensoes) pode estar no frustum. */
static int box_visible(float cx, float cy, float cz,
                       float hx, float hy, float hz)
{
    mge_aabb box;
    box.min = mge_vec3_make(cx - hx, cy - hy, cz - hz);
    box.max = mge_vec3_make(cx + hx, cy + hy, cz + hz);
    return mge_aabb_visible(&box, frustum_planes, 6);
}

/* Caixa procedural orientada: centro + base ortonormal (bx,by,bz)
 * + meias-extensoes. Serve para membros do personagem, pedestres
 * virando e o veiculo com heading. 6 faces, luz por face local. */
static void emit_oriented_box(batch_t *batch, const mge_mat4 *vp,
                              mge_vec3 cam, mge_vec3 center,
                              mge_vec3 bx, mge_vec3 by, mge_vec3 bz,
                              float hx, float hy, float hz,
                              unsigned char r, unsigned char g,
                              unsigned char b)
{
    static const float shade[6] = {0.75f, 0.55f, 1.00f,
                                   0.45f, 0.85f, 0.65f};
    static const float combo[4][2] = {{-1, -1}, {1, -1},
                                      {1, 1}, {-1, 1}};
    mge_vec3 axis[3];
    float half[3];
    int f, k;
    axis[0] = bx; axis[1] = by; axis[2] = bz;
    half[0] = hx; half[1] = hy; half[2] = hz;
    for (f = 0; f < 6; f++) {
        int a = f / 2;
        int u = (a + 1) % 3, v = (a + 2) % 3;
        float sign = (f & 1) ? -1.0f : 1.0f;
        float light = shade[f];
        unsigned char fr = (unsigned char)(r * light);
        unsigned char fg = (unsigned char)(g * light);
        unsigned char fb = (unsigned char)(b * light);
        emit_vertex corner[4];
        emit_vertex tri[3];
        for (k = 0; k < 4; k++) {
            float c[3];
            mge_vec3 p = center;
            c[a] = sign * half[a];
            c[u] = combo[k][0] * half[u];
            c[v] = combo[k][1] * half[v];
            p = mge_vec3_add(p, mge_vec3_scale(axis[0], c[0]));
            p = mge_vec3_add(p, mge_vec3_scale(axis[1], c[1]));
            p = mge_vec3_add(p, mge_vec3_scale(axis[2], c[2]));
            corner[k] = ev(p.x, p.y, p.z, 0.0f, 0.0f, fr, fg, fb);
        }
        tri[0] = corner[0]; tri[1] = corner[1]; tri[2] = corner[2];
        batch_triangle(batch, vp, cam, tri);
        tri[0] = corner[0]; tri[1] = corner[2]; tri[2] = corner[3];
        batch_triangle(batch, vp, cam, tri);
    }
}

static unsigned int chunk_hash(int cx, int cz, int i)
{
    unsigned int h = (unsigned int)(cx * 374761393 + cz * 668265263 +
                                    i * 2246822519u);
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static float hash01(int cx, int cz, int i)
{
    return (float)(chunk_hash(cx, cz, i) & 0xFFFFu) / 65535.0f;
}

static unsigned char loaded_set[64 * 64];
static int loaded_index(int cx, int cz)
{
    if (cx < -32 || cx > 31 || cz < -32 || cz > 31) return -1;
    return (cx + 32) * 64 + (cz + 32);
}
static int chunk_is_loaded(int cx, int cz)
{
    int idx = loaded_index(cx, cz);
    return idx >= 0 && loaded_set[idx];
}

static int chunk_stream_id(int cx, int cz)
{
    return (cx + 512) * 1024 + (cz + 512);
}

/* Streaming simulado: pede os chunks ao redor, "carrega" ate 2 por
 * frame na ordem de prioridade do nucleo. */
static void streaming_update(const mge_world_grid *grid, mge_vec3 cam_pos,
                             mge_vec3 velocity)
{
    int ccx, ccz, dx, dz, n;
    mge_chunk_coords(grid, cam_pos.x, cam_pos.z, &ccx, &ccz);
    for (dz = -4; dz <= 4; dz++) {
        for (dx = -4; dx <= 4; dx++) {
            int cx = ccx + dx, cz = ccz + dz;
            if (!chunk_is_loaded(cx, cz)) {
                float prio = mge_chunk_priority(grid, cx, cz, cam_pos,
                                                velocity);
                mge_stream_push(&stream_queue, chunk_stream_id(cx, cz),
                                1, prio);
            }
        }
    }
    for (n = 0; n < 2; n++) {
        mge_stream_request out;
        mge_stream_request *req = mge_stream_pop(&stream_queue, &out);
        int cx, cz, slot;
        if (req == NULL) {
            break;
        }
        cx = req->id / 1024 - 512;
        cz = req->id % 1024 - 512;
        if (chunk_is_loaded(cx, cz)) {
            continue;
        }
        if (loaded_count < MAX_LOADED_CHUNKS) {
            slot = loaded_count++;
        } else {
            int old = loaded_index(loaded_cx[loaded_ring],
                                   loaded_cz[loaded_ring]);
            if (old >= 0) loaded_set[old] = 0;
            slot = loaded_ring;
            loaded_ring = (loaded_ring + 1) % MAX_LOADED_CHUNKS;
        }
        loaded_cx[slot] = cx;
        loaded_cz[slot] = cz;
        {
            int idx = loaded_index(cx, cz);
            if (idx >= 0) loaded_set[idx] = 1;
        }
    }
}

/* Parametros deterministicos do predio i do chunk: desenho e
 * colisao usam a mesma fonte, sem asset e sem estado guardado. */
static int building_params(int cx, int cz, int i, int detail,
                           float *bx, float *bz, float *half,
                           float *height)
{
    float ox = cx * CHUNK_SIZE, oz = cz * CHUNK_SIZE;
    if (detail) {
        *bx = ox + 5.5f + (i & 1) * 5.0f +
              (hash01(cx, cz, i) - 0.5f) * 1.2f;
        *bz = oz + 5.5f + (i >> 1) * 5.0f +
              (hash01(cx, cz, i + 10) - 0.5f) * 1.2f;
        *half = 1.5f + hash01(cx, cz, i + 20) * 0.8f;
        *height = 4.0f + hash01(cx, cz, i + 30) * 10.0f;
    } else {
        *bx = ox + 8.0f;
        *bz = oz + 8.0f;
        *half = 3.0f;
        *height = 8.0f;
    }
    return !(*bx * *bx + *bz * *bz < 100.0f); /* praca do cubo livre */
}

/* Colisao XZ com os predios detalhados ao redor, empurrando para
 * fora (mge_aabb_resolve_xz do nucleo) a partir da mesma fonte
 * deterministica do desenho (building_params). Acima do telhado
 * nao colide. only_loaded=1 ignora chunk ainda nao carregado (a
 * camera, cujo predio nem foi desenhado); o veiculo usa 0 para
 * nunca atravessar predio que ainda esta entrando no streaming.
 * out_push (opcional) recebe o empurrao total. Retorna impactos. */
static int collide_xz(const mge_world_grid *grid, mge_vec3 *pos,
                      float radius, int only_loaded,
                      mge_vec3 *out_push)
{
    int ccx, ccz, dx, dz, i, hits = 0;
    mge_vec3 total = mge_vec3_make(0.0f, 0.0f, 0.0f);
    mge_chunk_coords(grid, pos->x, pos->z, &ccx, &ccz);
    for (dz = -1; dz <= 1; dz++) {
        for (dx = -1; dx <= 1; dx++) {
            int cx = ccx + dx, cz = ccz + dz;
            if (only_loaded && !chunk_is_loaded(cx, cz)) {
                continue;
            }
            for (i = 0; i < 4; i++) {
                float bx, bz, half, height;
                mge_aabb solid, moving;
                int hit = 0;
                mge_vec3 push;
                if (!building_params(cx, cz, i, 1, &bx, &bz, &half,
                                     &height)) {
                    continue;
                }
                if (pos->y > height) {
                    continue;
                }
                solid.min = mge_vec3_make(bx - half, 0.0f, bz - half);
                solid.max = mge_vec3_make(bx + half, height, bz + half);
                moving.min = mge_vec3_make(pos->x - radius, 0.0f,
                                           pos->z - radius);
                moving.max = mge_vec3_make(pos->x + radius, 1.8f,
                                           pos->z + radius);
                push = mge_aabb_resolve_xz(moving, &solid, &hit);
                if (hit) {
                    pos->x += push.x;
                    pos->z += push.z;
                    total.x += push.x;
                    total.z += push.z;
                    hits++;
                }
            }
        }
    }
    if (out_push != NULL) {
        *out_push = total;
    }
    return hits;
}

static int collide_camera(const mge_world_grid *grid, mge_vec3 *cam_pos)
{
    return collide_xz(grid, cam_pos, 0.4f, 1, NULL);
}

/* ---- Pedestres com steering local, veiculo e personagem ----
 * Pedestres tem estado proprio: andam de um extremo ao outro da
 * sua rua (vai-e-volta), desviando do veiculo e dos predios com
 * repulsao suave e resolucao dura no fim do passo, para nunca
 * atravessar nenhum dos dois. Tudo local ao main.c, sem asset. */
#define PED_COUNT 12
typedef struct {
    float x, z;       /* posicao no plano XZ */
    float tx, tz;     /* alvo atual (extremo da rua) */
    float speed;      /* m/s */
    float heading;    /* radianos, convencao do veiculo */
    float phase;      /* fase do balanco das pernas */
    int axis;         /* 0: anda em X (rua z fixa), 1: em Z */
} ped_t;
static ped_t peds[PED_COUNT];

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void peds_init(void)
{
    int i;
    for (i = 0; i < PED_COUNT; i++) {
        float lane = (float)((i % 4) - 2) * CHUNK_SIZE + 1.5f;
        float along = -42.0f + fmodf((float)i * 17.0f, 84.0f);
        float target = along < 0.0f ? 44.0f : -44.0f;
        peds[i].axis = i & 1;
        peds[i].speed = 1.2f + (float)(i % 3) * 0.4f;
        peds[i].phase = (float)i * 1.7f;
        if (peds[i].axis) {
            peds[i].x = lane;   peds[i].z = along;
            peds[i].tx = lane;  peds[i].tz = target;
        } else {
            peds[i].x = along;  peds[i].z = lane;
            peds[i].tx = target; peds[i].tz = lane;
        }
        peds[i].heading = atan2f(peds[i].tx - peds[i].x,
                                 -(peds[i].tz - peds[i].z));
    }
}

/* Repulsao suave dos predios detalhados ao redor do pedestre:
 * empurra a velocidade para longe do ponto mais proximo de cada
 * AABB (mesma fonte deterministica do desenho/colisao). */
static void ped_avoid_buildings(const mge_world_grid *grid, ped_t *ped,
                                float *vx, float *vz)
{
    int ccx, ccz, dx, dz, i;
    mge_chunk_coords(grid, ped->x, ped->z, &ccx, &ccz);
    for (dz = -1; dz <= 1; dz++) {
        for (dx = -1; dx <= 1; dx++) {
            int cx = ccx + dx, cz = ccz + dz;
            for (i = 0; i < 4; i++) {
                float bx, bz, half, height, qx, qz, ex, ez, d2;
                if (!building_params(cx, cz, i, 1, &bx, &bz, &half,
                                     &height)) {
                    continue;
                }
                qx = clampf(ped->x, bx - half, bx + half);
                qz = clampf(ped->z, bz - half, bz + half);
                ex = ped->x - qx;
                ez = ped->z - qz;
                d2 = ex * ex + ez * ez;
                if (d2 > 1.6f * 1.6f) {
                    continue;
                }
                if (d2 > 0.0001f) {
                    float d = sqrtf(d2);
                    float strength = (1.6f - d) / 1.6f * 2.5f;
                    *vx += ex / d * strength;
                    *vz += ez / d * strength;
                } else {
                    /* Dentro da caixa: foge do centro. */
                    ex = ped->x - bx;
                    ez = ped->z - bz;
                    d2 = ex * ex + ez * ez;
                    if (d2 > 0.0001f) {
                        float d = sqrtf(d2);
                        *vx += ex / d * 2.5f;
                        *vz += ez / d * 2.5f;
                    }
                }
            }
        }
    }
}

/* Resolucao dura: pedestre nunca fica dentro de predio nem do
 * retangulo orientado do veiculo (expandido pela margem dele). */
static void ped_resolve_hard(const mge_world_grid *grid, ped_t *ped)
{
    mge_vec3 pos = mge_vec3_make(ped->x, 0.0f, ped->z);
    mge_vec3 rel, fwd, right;
    float lx, lf;
    collide_xz(grid, &pos, 0.35f, 0, NULL);
    ped->x = pos.x;
    ped->z = pos.z;

    fwd = mge_vehicle_forward(&vehicle);
    right = mge_vehicle_right(&vehicle);
    rel = mge_vec3_make(ped->x - vehicle.position.x, 0.0f,
                        ped->z - vehicle.position.z);
    lx = mge_vec3_dot(rel, right);
    lf = mge_vec3_dot(rel, fwd);
    if (lx > -1.35f && lx < 1.35f && lf > -2.45f && lf < 2.45f) {
        float pen_x = 1.35f - fabsf(lx);
        float pen_f = 2.45f - fabsf(lf);
        if (pen_x < pen_f) {
            lx = lx < 0.0f ? -1.35f : 1.35f;
        } else {
            lf = lf < 0.0f ? -2.45f : 2.45f;
        }
        ped->x = vehicle.position.x + right.x * lx + fwd.x * lf;
        ped->z = vehicle.position.z + right.z * lx + fwd.z * lf;
    }
}

static void update_pedestrians(const mge_world_grid *grid, float dt)
{
    int i;
    for (i = 0; i < PED_COUNT; i++) {
        ped_t *ped = &peds[i];
        float dx = ped->tx - ped->x;
        float dz = ped->tz - ped->z;
        float dist = sqrtf(dx * dx + dz * dz);
        float vx, vz, ex, ez, vd2;
        if (dist < 1.2f) {
            /* Chegou ao extremo: volta para o outro lado da rua. */
            if (ped->axis) {
                ped->tz = -ped->tz;
            } else {
                ped->tx = -ped->tx;
            }
            dx = ped->tx - ped->x;
            dz = ped->tz - ped->z;
            dist = sqrtf(dx * dx + dz * dz);
        }
        if (dist < 0.001f) {
            dist = 0.001f;
        }
        vx = dx / dist * ped->speed;
        vz = dz / dist * ped->speed;

        /* Desvio do veiculo: repulsao + tangente no sentido da
         * caminhada, comecando a 5 m (vale parado, no circuito
         * automatico ou dirigido pelo jogador). */
        ex = ped->x - vehicle.position.x;
        ez = ped->z - vehicle.position.z;
        vd2 = ex * ex + ez * ez;
        if (vd2 < 5.0f * 5.0f && vd2 > 0.0001f) {
            float vd = sqrtf(vd2);
            float strength = (5.0f - vd) / 5.0f;
            float ax = ex / vd, az = ez / vd;
            float px = -az, pz = ax;
            if (px * vx + pz * vz < 0.0f) {
                px = -px;
                pz = -pz;
            }
            vx += (ax * 3.0f + px * 1.8f) * strength;
            vz += (az * 3.0f + pz * 1.8f) * strength;
        }

        ped_avoid_buildings(grid, ped, &vx, &vz);

        ped->x += vx * dt;
        ped->z += vz * dt;
        ped_resolve_hard(grid, ped);
        if (vx * vx + vz * vz > 0.01f) {
            ped->heading = atan2f(vx, -vz);
        }
        ped->phase += dt * ped->speed * 4.2f;
    }
}

/* Membro articulado: caixa do pivo ate o comprimento dado, com
 * balanco angle em torno do eixo direito (positivo = para a
 * frente). Retorna a ponta (joelho/cotovelo/tornozelo/punho). */
static mge_vec3 emit_limb(batch_t *batch, const mge_mat4 *vp,
                          mge_vec3 cam, mge_vec3 pivot,
                          mge_vec3 right, mge_vec3 fwd,
                          float angle, float length, float thick,
                          unsigned char r, unsigned char g,
                          unsigned char b)
{
    mge_vec3 dir = mge_vec3_add(mge_vec3_scale(fwd, sinf(angle)),
                                mge_vec3_make(0.0f, -cosf(angle), 0.0f));
    mge_vec3 center = mge_vec3_add(pivot,
                                   mge_vec3_scale(dir, length * 0.5f));
    mge_vec3 by = mge_vec3_scale(dir, -1.0f);
    mge_vec3 bz = mge_vec3_cross(right, by);
    emit_oriented_box(batch, vp, cam, center, right, by, bz,
                      thick, length * 0.5f, thick, r, g, b);
    return mge_vec3_add(pivot, mge_vec3_scale(dir, length));
}

static void emit_pedestrians(batch_t *batch, const mge_mat4 *vp,
                             mge_vec3 cam_pos)
{
    static const unsigned char shirts[4][3] = {
        {220, 80, 80}, {80, 160, 220}, {240, 200, 80}, {120, 220, 140}
    };
    int i, side;
    for (i = 0; i < PED_COUNT; i++) {
        const ped_t *ped = &peds[i];
        const unsigned char *col = shirts[i % 4];
        mge_vec3 fwd = mge_vec3_make(sinf(ped->heading), 0.0f,
                                     -cosf(ped->heading));
        mge_vec3 right = mge_vec3_make(cosf(ped->heading), 0.0f,
                                       sinf(ped->heading));
        mge_vec3 back = mge_vec3_scale(fwd, -1.0f);
        mge_vec3 up = mge_vec3_make(0.0f, 1.0f, 0.0f);
        if (!box_visible(ped->x, 0.9f, ped->z, 1.0f, 1.0f, 1.0f)) {
            continue;
        }
        for (side = -1; side <= 1; side += 2) {
            mge_vec3 hip = mge_vec3_make(
                ped->x + right.x * side * 0.11f, 0.78f,
                ped->z + right.z * side * 0.11f);
            float swing = 0.45f * sinf(ped->phase +
                                       (side < 0 ? 0.0f : 3.14159265f));
            emit_limb(batch, vp, cam_pos, hip, right, fwd, swing,
                      0.76f, 0.09f, 50, 55, 80);
        }
        emit_oriented_box(batch, vp, cam_pos,
                          mge_vec3_make(ped->x, 1.10f, ped->z),
                          right, up, back, 0.27f, 0.35f, 0.17f,
                          col[0], col[1], col[2]);
        emit_oriented_box(batch, vp, cam_pos,
                          mge_vec3_make(ped->x, 1.62f, ped->z),
                          right, up, back, 0.17f, 0.17f, 0.17f,
                          232, 190, 160);
    }
}

/* Circuito retangular original ao redor da praca, agora com
 * heading de verdade por trecho (convencao: 0 olha -Z). */
static void vehicle_circuit_pose(float d, float *x, float *z,
                                 float *heading)
{
    float perimeter = 2.0f * (64.0f + 48.0f);
    d = fmodf(d, perimeter);
    if (d < 0.0f) {
        d += perimeter;
    }
    if (d < 64.0f) {
        *x = -32.0f + d; *z = -24.0f; *heading = 1.5707963f;
    } else if (d < 112.0f) {
        *x = 32.0f; *z = -24.0f + (d - 64.0f); *heading = 3.14159265f;
    } else if (d < 176.0f) {
        *x = 32.0f - (d - 112.0f); *z = 24.0f; *heading = -1.5707963f;
    } else {
        *x = -32.0f; *z = 24.0f - (d - 176.0f); *heading = 0.0f;
    }
}

static void vehicle_init_state(void)
{
    /* Spawn na rua sul (z=-32), olhando para leste (+X).
     * Direcao mais arcade: curva fechada p/ ruas de 6 m. */
    mge_vehicle_config cfg = mge_vehicle_config_default();
    cfg.max_turn_rate = 2.7f;
    cfg.turn_speed_ref = 15.0f;
    cfg.max_speed = 34.0f;
    mge_vehicle_init_with_config(&vehicle, &cfg,
        mge_vec3_make(0.0f, 0.0f, -32.0f), 1.5707963f);
    demo_wp = 0;
    wheel_angle = 0.0f;
    last_steer = 0.0f;
}

/* Sem jogador e nunca dirigido: segue o circuito a 9 m/s, com a
 * velocidade coerente para a entrada do jogador nao dar tranco.
 * Dirigido ou ja dirigido uma vez: nao mexe (fica onde parou). */
static void vehicle_update_circuit(float dt)
{
    float x, z, heading;
    if (vehicle_driving || vehicle_ever_driven) {
        return;
    }
    vehicle_circuit_dist += 9.0f * dt;
    vehicle_circuit_pose(vehicle_circuit_dist, &x, &z, &heading);
    vehicle.position = mge_vec3_make(x, 0.0f, z);
    vehicle.heading = heading;
    vehicle.velocity = mge_vec3_scale(mge_vehicle_forward(&vehicle),
                                      9.0f);
}

static void emit_vehicle(batch_t *batch, const mge_mat4 *vp,
                         mge_vec3 cam_pos)
{
    mge_vec3 fwd = mge_vehicle_forward(&vehicle);
    mge_vec3 right = mge_vehicle_right(&vehicle);
    mge_vec3 back = mge_vec3_scale(fwd, -1.0f);
    mge_vec3 up = mge_vec3_make(0.0f, 1.0f, 0.0f);
    mge_vec3 base = vehicle.position;
    int sx, sz;
    if (!box_visible(base.x, 0.7f, base.z, 2.8f, 1.2f, 2.8f)) {
        return;
    }
    /* Sombra simples no chao (quad escuro orientado). */
    {
        mge_vec3 c[4];
        emit_vertex tri[3];
        int k;
        const float combo[4][2] = {{-1.15f,-2.2f},{1.15f,-2.2f},
                                   {1.15f,2.2f},{-1.15f,2.2f}};
        for (k = 0; k < 4; k++) {
            c[k] = mge_vec3_add(base,
                mge_vec3_add(mge_vec3_scale(right, combo[k][0]),
                             mge_vec3_scale(back, combo[k][1])));
            c[k].y = 0.06f;
        }
        tri[0]=ev(c[0].x,c[0].y,c[0].z,0,0,28,30,34);
        tri[1]=ev(c[1].x,c[1].y,c[1].z,0,0,28,30,34);
        tri[2]=ev(c[2].x,c[2].y,c[2].z,0,0,28,30,34);
        batch_triangle(batch, vp, cam_pos, tri);
        tri[0]=ev(c[0].x,c[0].y,c[0].z,0,0,28,30,34);
        tri[1]=ev(c[2].x,c[2].y,c[2].z,0,0,28,30,34);
        tri[2]=ev(c[3].x,c[3].y,c[3].z,0,0,28,30,34);
        batch_triangle(batch, vp, cam_pos, tri);
    }
    /* Carroceria, nariz, cabine de vidro, teto e aerofolio. */
    emit_oriented_box(batch, vp, cam_pos,
                      mge_vec3_make(base.x, 0.52f, base.z),
                      right, up, back, 0.95f, 0.34f, 2.0f,
                      214, 52, 44);
    emit_oriented_box(batch, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, 0.42f, base.z),
                     mge_vec3_scale(fwd, 1.85f)),
        right, up, back, 0.88f, 0.24f, 0.45f, 190, 42, 36);
    emit_oriented_box(batch, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, 1.08f, base.z),
                     mge_vec3_scale(back, 0.25f)),
        right, up, back, 0.80f, 0.34f, 0.95f, 36, 52, 78);
    emit_oriented_box(batch, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, 1.44f, base.z),
                     mge_vec3_scale(back, 0.25f)),
        right, up, back, 0.84f, 0.07f, 1.0f, 214, 52, 44);
    emit_oriented_box(batch, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, 1.02f, base.z),
                     mge_vec3_scale(back, 1.95f)),
        right, up, back, 0.95f, 0.06f, 0.30f, 40, 40, 48);
    /* Rodas: giram com a velocidade; dianteiras viram c/ esterco. */
    for (sz = -1; sz <= 1; sz += 2) {
        for (sx = -1; sx <= 1; sx += 2) {
            mge_vec3 wheel = base;
            mge_vec3 wright = right, wfwd = fwd, wback, wup;
            float ca, sa;
            wheel = mge_vec3_add(wheel,
                                 mge_vec3_scale(right, sx * 0.95f));
            wheel = mge_vec3_add(wheel,
                                 mge_vec3_scale(fwd, sz * 1.35f));
            wheel.y = 0.36f;
            if (sz > 0) { /* dianteiras */
                float a = last_steer * 0.45f;
                float c = cosf(a), sn = sinf(a);
                wright = mge_vec3_add(mge_vec3_scale(right, c),
                                      mge_vec3_scale(back, sn));
                wfwd = mge_vec3_add(mge_vec3_scale(fwd, c),
                                    mge_vec3_scale(right, sn));
            }
            wback = mge_vec3_scale(wfwd, -1.0f);
            ca = cosf(wheel_angle); sa = sinf(wheel_angle);
            wup = mge_vec3_add(mge_vec3_scale(up, ca),
                               mge_vec3_scale(wfwd, sa));
            emit_oriented_box(batch, vp, cam_pos, wheel,
                              wright, wup, wback,
                              0.20f, 0.36f, 0.36f, 22, 22, 26);
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_add(wheel,
                             mge_vec3_scale(wright, sx * 0.21f)),
                wright, wup, wback, 0.03f, 0.18f, 0.18f,
                200, 205, 215);
        }
    }
    /* Farois e lanternas. */
    for (sx = -1; sx <= 1; sx += 2) {
        mge_vec3 lamp = mge_vec3_add(
            mge_vec3_add(base, mge_vec3_scale(right, sx * 0.6f)),
            mge_vec3_scale(fwd, 2.28f));
        lamp.y = 0.58f;
        emit_oriented_box(batch, vp, cam_pos, lamp,
                          right, up, back, 0.22f, 0.12f, 0.05f,
                          255, 240, 170);
        lamp = mge_vec3_add(
            mge_vec3_add(base, mge_vec3_scale(right, sx * 0.6f)),
            mge_vec3_scale(back, 2.02f));
        lamp.y = 0.62f;
        emit_oriented_box(batch, vp, cam_pos, lamp,
                          right, up, back, 0.22f, 0.12f, 0.05f,
                          255, 40, 40);
    }
}

/* Personagem procedural articulado andando em circulo na praca
 * (raio 7,5 m, dentro da area livre de predios). Balanco por
 * seno: pernas em oposicao de fase, bracos contrarios as pernas
 * do mesmo lado, joelho dobrando no avanco, cotovelo dobrado e
 * um leve sobe-e-desce do quadril. Heading = tangente do giro. */
static void emit_character(batch_t *batch, const mge_mat4 *vp,
                           mge_vec3 cam_pos, float t)
{
    float radius = 7.5f, speed = 1.6f;
    float ang = t * speed / radius;
    float x = sinf(ang) * radius;
    float z = cosf(ang) * radius;
    float vx = cosf(ang), vz = -sinf(ang);
    float heading = atan2f(vx, -vz);
    mge_vec3 fwd = mge_vec3_make(sinf(heading), 0.0f, -cosf(heading));
    mge_vec3 right = mge_vec3_make(cosf(heading), 0.0f, sinf(heading));
    mge_vec3 up = mge_vec3_make(0.0f, 1.0f, 0.0f);
    float phase = t * speed * 4.6f;
    float hip_y = 0.92f + 0.035f * fabsf(cosf(phase));
    float lean = 0.08f;
    mge_vec3 hip = mge_vec3_make(x, hip_y, z);
    mge_vec3 torso_up = mge_vec3_add(
        mge_vec3_scale(up, cosf(lean)),
        mge_vec3_scale(fwd, sinf(lean)));
    mge_vec3 torso_back = mge_vec3_cross(right, torso_up);
    mge_vec3 head;
    int side;
    if (!box_visible(x, 0.95f, z, 1.2f, 1.1f, 1.2f)) {
        return;
    }
    /* Quadril + tronco inclinado + cabeca + bone. */
    emit_oriented_box(batch, vp, cam_pos, hip, right, up,
                      mge_vec3_scale(fwd, -1.0f),
                      0.19f, 0.11f, 0.13f, 40, 60, 120);
    emit_oriented_box(batch, vp, cam_pos,
                      mge_vec3_add(hip, mge_vec3_scale(torso_up, 0.30f)),
                      right, torso_up, torso_back,
                      0.21f, 0.30f, 0.13f, 230, 120, 40);
    head = mge_vec3_add(hip, mge_vec3_scale(torso_up, 0.74f));
    emit_oriented_box(batch, vp, cam_pos, head,
                      right, torso_up, torso_back,
                      0.14f, 0.16f, 0.14f, 232, 190, 160);
    emit_oriented_box(batch, vp, cam_pos,
                      mge_vec3_add(
                          mge_vec3_add(head,
                                       mge_vec3_scale(torso_up, 0.15f)),
                          mge_vec3_scale(fwd, 0.05f)),
                      right, torso_up, torso_back,
                      0.16f, 0.05f, 0.19f, 200, 40, 40);
    for (side = -1; side <= 1; side += 2) {
        float leg_phase = phase + (side < 0 ? 0.0f : 3.14159265f);
        float thigh_angle = 0.65f * sinf(leg_phase);
        float bend = 0.20f + 0.70f *
            (sinf(leg_phase - 1.2f) > 0.0f ? sinf(leg_phase - 1.2f)
                                           : 0.0f);
        float arm_angle = -0.55f * sinf(leg_phase);
        mge_vec3 hip_pivot = mge_vec3_make(
            x + right.x * side * 0.11f, hip_y - 0.05f,
            z + right.z * side * 0.11f);
        mge_vec3 knee, ankle, shoulder, elbow, shoe;
        /* Coxa + canela + tenis. */
        knee = emit_limb(batch, vp, cam_pos, hip_pivot, right, fwd,
                         thigh_angle, 0.42f, 0.085f, 40, 60, 120);
        ankle = emit_limb(batch, vp, cam_pos, knee, right, fwd,
                          thigh_angle - bend, 0.42f, 0.07f,
                          35, 50, 105);
        shoe = mge_vec3_add(ankle, mge_vec3_scale(fwd, 0.07f));
        shoe.y = shoe.y - 0.04f > 0.05f ? shoe.y - 0.04f : 0.05f;
        emit_oriented_box(batch, vp, cam_pos, shoe, right, up,
                          mge_vec3_scale(fwd, -1.0f),
                          0.08f, 0.05f, 0.16f, 240, 240, 240);
        /* Braco (manga) + antebraco, contrario a perna do lado. */
        shoulder = mge_vec3_add(
            mge_vec3_add(hip, mge_vec3_scale(torso_up, 0.52f)),
            mge_vec3_scale(right, side * 0.27f));
        elbow = emit_limb(batch, vp, cam_pos, shoulder, right, fwd,
                          arm_angle, 0.30f, 0.065f, 200, 100, 35);
        emit_limb(batch, vp, cam_pos, elbow, right, fwd,
                  arm_angle + 0.55f + 0.15f * sinf(leg_phase),
                  0.28f, 0.055f, 232, 190, 160);
    }
}

static void emit_quad(batch_t *batch, const mge_mat4 *vp,
                      mge_vec3 cam, float x0, float z0, float x1,
                      float z1, float y, unsigned char r,
                      unsigned char g, unsigned char b)
{
    emit_vertex tri[3];
    float urep = (x1 - x0) / 4.0f, vrep = (z1 - z0) / 4.0f;
    tri[0] = ev(x0, y, z0, 0, 0, r, g, b);
    tri[1] = ev(x1, y, z0, urep, 0, r, g, b);
    tri[2] = ev(x1, y, z1, urep, vrep, r, g, b);
    batch_triangle(batch, vp, cam, tri);
    tri[0] = ev(x0, y, z0, 0, 0, r, g, b);
    tri[1] = ev(x1, y, z1, urep, vrep, r, g, b);
    tri[2] = ev(x0, y, z1, 0, vrep, r, g, b);
    batch_triangle(batch, vp, cam, tri);
}

static void emit_world(batch_t *batch, const mge_mat4 *vp,
                       const mge_world_grid *grid, mge_vec3 cam_pos)
{
    static const unsigned char palette[6][3] = {
        {196, 150, 104}, {128, 156, 196}, {206, 122, 92},
        {140, 186, 138}, {198, 180, 122}, {176, 140, 196}
    };
    int ccx, ccz, dx, dz;
    mge_chunk_coords(grid, cam_pos.x, cam_pos.z, &ccx, &ccz);
    for (dz = -4; dz <= 4; dz++) {
        for (dx = -4; dx <= 4; dx++) {
            int cx = ccx + dx, cz = ccz + dz;
            float ox = cx * CHUNK_SIZE, oz = cz * CHUNK_SIZE;
            int loaded = chunk_is_loaded(cx, cz);
            mge_lod lod = mge_chunk_lod(grid, cx, cz, cam_pos);
            unsigned char gr, gg, gb;
            int i, buildings;

            if (lod == MGE_LOD_HIDDEN) {
                continue;
            }
            if (!box_visible(ox + 8.0f, 7.0f, oz + 8.0f,
                             11.5f, 8.0f, 11.5f)) {
                continue; /* chunk inteiro fora do frustum */
            }
            if (box_visible(ox + 8.0f, 1.0f, oz + 8.0f,
                            11.5f, 2.0f, 11.5f)) {
                int d;
                if (cx == 0 && cz == 0) {
                    gr = 168; gg = 162; gb = 150; /* praca */
                } else if ((cx + cz) & 1) {
                    gr = 62; gg = 148; gb = 66; /* grama viva */
                } else {
                    gr = 52; gg = 128; gb = 58;
                }
                if (!loaded) {
                    gr = (unsigned char)((gr + 120) / 2);
                    gg = (unsigned char)((gg + 140) / 2);
                    gb = (unsigned char)((gb + 130) / 2);
                }
                emit_quad(batch, vp, cam_pos, ox, oz,
                          ox + CHUNK_SIZE, oz + CHUNK_SIZE, 0.0f,
                          gr, gg, gb);
                /* Ruas de 6 m centradas nas bordas do chunk. */
                emit_quad(batch, vp, cam_pos, ox - 3.0f, oz,
                          ox + 3.0f, oz + CHUNK_SIZE, 0.02f,
                          56, 60, 70);
                emit_quad(batch, vp, cam_pos, ox, oz - 3.0f,
                          ox + CHUNK_SIZE, oz + 3.0f, 0.02f,
                          56, 60, 70);
                /* Faixas centrais tracejadas. */
                for (d = 0; d < 4; d++) {
                    float a = d * 4.0f + 0.7f;
                    emit_quad(batch, vp, cam_pos, ox - 0.18f,
                              oz + a, ox + 0.18f, oz + a + 1.6f,
                              0.045f, 235, 220, 150);
                    emit_quad(batch, vp, cam_pos, ox + a,
                              oz - 0.18f, ox + a + 1.6f,
                              oz + 0.18f, 0.045f, 235, 220, 150);
                }
            }
            if (!loaded) {
                continue;
            }
            buildings = (lod == MGE_LOD_DETAIL) ? 4 : 1;
            for (i = 0; i < buildings; i++) {
                float bx, bz, half, height;
                const unsigned char *col =
                    palette[chunk_hash(cx, cz, i + 40) % 6];
                if (!building_params(cx, cz, i, buildings == 4,
                                     &bx, &bz, &half, &height)) {
                    continue; /* praca livre para o cubo */
                }
                if (!box_visible(bx, height * 0.5f, bz,
                                 half, height * 0.5f, half)) {
                    frustum_cull_count++;
                    continue; /* fora do frustum: nem desenha */
                }
                frustum_draw_count++;
                emit_box(batch, vp, cam_pos, bx, 0.0f, bz, half, height,
                         col[0], col[1], col[2]);
            }
        }
    }
}

/* Caixas-obstaculo e barreiras do limite do mundo (flat). */
static void emit_obstacles(batch_t *batch, const mge_mat4 *vp,
                           mge_vec3 cam_pos)
{
    int i;
    for (i = 0; i < 5; i++) {
        float x = crate_pos[i][0], z = crate_pos[i][1];
        if (box_visible(x, 1.1f, z, 1.6f, 1.2f, 1.6f)) {
            emit_box(batch, vp, cam_pos, x, 0.0f, z, 1.1f, 2.2f,
                     190, 140, 80);
        }
    }
    for (i = -7; i < 7; i++) {
        float c = i * 8.0f + 4.0f;
        unsigned char r = (i & 1) ? 230 : 210;
        unsigned char g = (i & 1) ? 230 : 50;
        unsigned char b = (i & 1) ? 230 : 50;
        mge_vec3 up = mge_vec3_make(0, 1, 0);
        mge_vec3 ax = mge_vec3_make(1, 0, 0);
        mge_vec3 az = mge_vec3_make(0, 0, 1);
        if (box_visible(c, 0.5f, -56.0f, 4.2f, 0.7f, 0.6f))
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_make(c, 0.5f, -56.0f), ax, up, az,
                4.0f, 0.5f, 0.4f, r, g, b);
        if (box_visible(c, 0.5f, 56.0f, 4.2f, 0.7f, 0.6f))
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_make(c, 0.5f, 56.0f), ax, up, az,
                4.0f, 0.5f, 0.4f, r, g, b);
        if (box_visible(-56.0f, 0.5f, c, 0.6f, 0.7f, 4.2f))
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_make(-56.0f, 0.5f, c), az, up, ax,
                4.0f, 0.5f, 0.4f, r, g, b);
        if (box_visible(56.0f, 0.5f, c, 0.6f, 0.7f, 4.2f))
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_make(56.0f, 0.5f, c), az, up, ax,
                4.0f, 0.5f, 0.4f, r, g, b);
    }
}

/* Chunk real .mgck desenhado no seu lugar da grade. */
static void emit_chunk_file(batch_t *batch, const mge_mat4 *vp,
                            mge_vec3 cam_pos)
{
    float ox = chunk_target.coord_x * CHUNK_SIZE;
    float oz = chunk_target.coord_z * CHUNK_SIZE;
    u32 i;
    if (!chunk_loaded) {
        return;
    }
    for (i = 0; i + 2 < chunk_target.index_count; i += 3) {
        emit_vertex tri[3];
        int k;
        for (k = 0; k < 3; k++) {
            const mge_chunk_vertex *v =
                &chunk_verts[chunk_indices[i + k]];
            unsigned char shade =
                v->normal.y > 0.5f ? 255 : 175;
            tri[k] = ev(v->position.x + ox, v->position.y,
                        v->position.z + oz, v->u, v->v,
                        shade, shade, shade);
        }
        batch_triangle(batch, vp, cam_pos, tri);
    }
}

/* ---- VU1: upload no boot + desenho do cubo ---- */
static void vu1_upload_program(void)
{
    packet2_t *packet;
    u32 size;
    if (&mge_vu1_transform_end <= &mge_vu1_transform_start) {
        vu_ready = 0;
        return;
    }
    size = packet2_utils_get_packet_size_for_program(
               &mge_vu1_transform_start, &mge_vu1_transform_end) + 2;
    packet = packet2_create((u16)size, P2_TYPE_NORMAL, P2_MODE_CHAIN, 1);
    if (packet == NULL) {
        vu_ready = 0;
        return;
    }
    packet2_vif_add_micro_program(packet, 0, &mge_vu1_transform_start,
                                  &mge_vu1_transform_end);
    packet2_utils_vu_add_end_tag(packet);
    dma_channel_send_packet2(packet, DMA_CHANNEL_VIF1, 1);
    dma_channel_wait(DMA_CHANNEL_VIF1, 0);
    packet2_free(packet);

    vu_packet = packet2_create(16, P2_TYPE_NORMAL, P2_MODE_CHAIN, 1);
    vu_ready = (vu_packet != NULL);
}

/* Monta o bloco de entrada do VU1 e dispara. Retorna 0 (sem enviar
 * nada) se algum vertice estiver atras da camera: o chamador usa
 * o fallback CPU nesse frame. */
static int vu1_draw_cube(const mge_mesh *cube, const mge_mat4 *mvp,
                         const mge_mat4 *model, mge_vec3 cam_pos)
{
    int i, c;
    if (!vu_ready || cube->index_count != VU_CUBE_VERTS) {
        return 0;
    }
    for (c = 0; c < 4; c++) {
        vu_input[c].f[0] = mvp->m[c * 4 + 0];
        vu_input[c].f[1] = mvp->m[c * 4 + 1];
        vu_input[c].f[2] = mvp->m[c * 4 + 2];
        vu_input[c].f[3] = mvp->m[c * 4 + 3];
    }
    vu_input[4].f[0] = SCREEN_W / 2.0f;
    vu_input[4].f[1] = -SCREEN_H / 2.0f;
    vu_input[4].f[2] = -8388608.0f;
    vu_input[4].f[3] = 0.0f;
    vu_input[5].f[0] = 2048.0f;
    vu_input[5].f[1] = 2048.0f;
    vu_input[5].f[2] = 8388608.0f;
    vu_input[5].u[3] = VU_CUBE_VERTS;
    /* GIFtag packed: NLOOP=36, EOP, PRE com PRIM triangulo
     * gouraud texturizado com AA, regs ST/RGBAQ/XYZ2. */
    vu_input[6].d[0] = (u64)VU_CUBE_VERTS | (1ULL << 15) |
                       (1ULL << 46) | (155ULL << 47) | (3ULL << 60);
    vu_input[6].d[1] = 0x02ULL | (0x01ULL << 4) | (0x05ULL << 8);

    for (i = 0; i < VU_CUBE_VERTS; i++) {
        mge_vertex v = cube->vertices[cube->indices[i]];
        mge_vec3 world;
        float w, dist, fog;
        unsigned char r = v.r, g = v.g, b = v.b;
        vu_qword *stq = &vu_input[7 + i * 3];
        vu_qword *rgba = &vu_input[8 + i * 3];
        vu_qword *pos = &vu_input[9 + i * 3];

        w = mvp->m[3] * v.position.x + mvp->m[7] * v.position.y +
            mvp->m[11] * v.position.z + mvp->m[15];
        if (w <= 0.2f) {
            return 0; /* atras da camera: fallback CPU */
        }
        if (!mge_mat4_transform_point(model, v.position, &world)) {
            return 0;
        }
        dist = sqrtf(mge_vec3_distance_sq(world, cam_pos));
        fog = mge_fog_factor(dist, 45.0f, 115.0f);
        mge_fog_apply(&r, &g, &b, fog, FOG_R, FOG_G, FOG_B);

        stq->f[0] = v.u / w;
        stq->f[1] = v.v / w;
        stq->f[2] = 1.0f / w;
        stq->f[3] = 0.0f;
        rgba->u[0] = r; /* RGBAQ packed: inteiro no byte baixo */
        rgba->u[1] = g;
        rgba->u[2] = b;
        rgba->u[3] = 128;
        pos->f[0] = v.position.x;
        pos->f[1] = v.position.y;
        pos->f[2] = v.position.z;
        pos->f[3] = 1.0f;
    }

    packet2_reset(vu_packet, 0);
    packet2_utils_vu_add_unpack_data(vu_packet, 0, vu_input,
                                     VU_INPUT_QWORDS, 0);
    packet2_utils_vu_add_start_program(vu_packet, 0);
    packet2_utils_vu_add_end_tag(vu_packet);
    dma_channel_send_packet2(vu_packet, DMA_CHANNEL_VIF1, 1);
    dma_channel_wait(DMA_CHANNEL_VIF1, 0);

    /* FLUSH: espera o XGKICK terminar de entregar ao GS antes do
     * proximo pacote GIF (overlay) entrar na fila. */
    packet2_reset(vu_packet, 0);
    packet2_chain_open_cnt(vu_packet, 0, 0, 0);
    packet2_vif_flush(vu_packet, 0);
    /* NOP de alinhamento: com tte=1 a tag avanca 8 bytes e o
     * FLUSH 4; sem o NOP o close_tag cai no assert de
     * alinhamento de 16 do packet2_chain.h e o programa aborta
     * para o browser no 1o frame do cubo pelo VU1 (prova:
     * log PCSX2 fixed8 2026-12-30 + ARMSX2 do Maicon). */
    packet2_vif_nop(vu_packet, 0);
    packet2_chain_close_tag(vu_packet);
    packet2_utils_vu_add_end_tag(vu_packet);
    dma_channel_send_packet2(vu_packet, DMA_CHANNEL_VIF1, 1);
    dma_channel_wait(DMA_CHANNEL_VIF1, 0);
    return 1;
}

/* Cubo pelo caminho CPU (fallback e comparacao com Quadrado). */
static void cpu_draw_mesh(batch_t *batch, const mge_mesh *cube,
                          const mge_mat4 *vp, const mge_mat4 *model,
                          mge_vec3 cam_pos)
{
    int i;
    for (i = 0; i + 2 < cube->index_count; i += 3) {
        emit_vertex tri[3];
        int k;
        for (k = 0; k < 3; k++) {
            mge_vertex v = cube->vertices[cube->indices[i + k]];
            mge_vec3 world;
            if (!mge_mat4_transform_point(model, v.position, &world)) {
                world = v.position;
            }
            tri[k] = ev(world.x, world.y, world.z, v.u, v.v,
                        v.r, v.g, v.b);
        }
        batch_triangle(batch, vp, cam_pos, tri);
    }
}

/* ---- Chunk real .mgck: melhor esforco, sem travar ---- */
static void try_load_chunk_file(void)
{
    static const char *paths[] = {
        "host:chunk0.mgck",  /* ps2client / PCSX2 */
        "mass:chunk0.mgck",  /* USB, se o loader subiu o driver */
        "mass:/chunk0.mgck",
        "chunk0.mgck"        /* relativo ao ELF, se houver device */
    };
    static const char *labels[] = {"HOST", "MASS", "MASS", "REL"};
    size_t p;
    chunk_target.vertices = chunk_verts;
    chunk_target.vertex_capacity = CHUNK_MAX_VERTS;
    chunk_target.indices = chunk_indices;
    chunk_target.index_capacity = CHUNK_MAX_INDICES;
    chunk_target.colliders = chunk_colliders;
    chunk_target.collider_capacity = CHUNK_MAX_COLLIDERS;

    for (p = 0; p < sizeof(paths) / sizeof(paths[0]); p++) {
        FILE *file = fopen(paths[p], "rb");
        long size;
        size_t read;
        if (file == NULL) {
            continue;
        }
        if (fseek(file, 0, SEEK_END) != 0) {
            fclose(file);
            continue;
        }
        size = ftell(file);
        if (size < (long)MGE_CHUNK_HEADER_BYTES ||
            size > CHUNK_FILE_MAX || fseek(file, 0, SEEK_SET) != 0) {
            fclose(file);
            continue;
        }
        read = fread(chunk_file_buf, 1, (size_t)size, file);
        fclose(file);
        if (read != (size_t)size) {
            continue;
        }
        if (mge_chunk_deserialize(chunk_file_buf, (size_t)size,
                                  &chunk_target) == MGE_CHUNK_OK) {
            chunk_loaded = 1;
            chunk_origin = labels[p];
            return;
        }
    }
    chunk_loaded = 0;
    chunk_origin = "PROC";
}


/* ---- Audio audsrv: feeder nao-bloqueante + status completo ----
 * Auditoria 2026-12-30 (sample playwav + binario do IRX): o ring
 * do audsrv a 22050/16/estereo tem 9400 bytes; o gate antigo
 * available() >= 35280 nunca abria e nenhum byte era enfileirado.
 * Agora: chunks de 2048 por polling (wait_audio nao tem timeout),
 * retornos registrados e beep curto distinto por etapa do boot. */
static int aud_libsd = 0, aud_mod_id = 0;
static int aud_init_ret = 0, aud_fmt_ret = 0, aud_vol_ret = 0;
static int aud_last_avail = -1, aud_last_err = 0, aud_sent_total = 0;
static int beep_bytes = 0, beep_offset = 0, beep_pending_hz = 0;
#define BEEP_FRAMES 2646 /* 0,12 s a 22050 Hz */

static void audio_beep(int hz);

static void audio_pump(void)
{
    if (!audio_ready) {
        return;
    }
    while (beep_offset < beep_bytes) {
        int avail = audsrv_available();
        int n, ret;
        aud_last_avail = avail;
        if (avail <= 0) {
            break;
        }
        n = beep_bytes - beep_offset;
        if (n > 2048) n = 2048;
        if (n > avail) n = avail;
        ret = audsrv_play_audio((const char *)tone_stereo + beep_offset, n);
        if (ret <= 0) {
            aud_last_err = audsrv_get_error();
            beep_bytes = beep_offset;
            break;
        }
        beep_offset += ret;
        aud_sent_total += ret;
    }
    if (beep_offset >= beep_bytes && beep_pending_hz) {
        int hz = beep_pending_hz;
        beep_pending_hz = 0;
        audio_beep(hz);
    }
}

static void audio_beep(int hz)
{
    mge_audio_mixer mixer;
    int i;
    if (!audio_ready) {
        return;
    }
    if (beep_offset < beep_bytes) {
        beep_pending_hz = hz;
        return;
    }
    for (i = 0; i < BEEP_FRAMES; i++) {
        float t = (float)i / (float)TONE_RATE;
        float env = 1.0f - 0.5f * (float)i / (float)BEEP_FRAMES;
        tone_source[i] = (short)(sinf(6.2831853f * (float)hz * t) *
                                 env * 16000.0f);
    }
    mge_audio_mixer_init(&mixer);
    mge_audio_play(&mixer, tone_source, BEEP_FRAMES, 1.0f, 0.0f, 0);
    mge_audio_mix(&mixer, tone_stereo, BEEP_FRAMES);
    beep_bytes = BEEP_FRAMES * 2 * (int)sizeof(short);
    beep_offset = 0;
    audio_pump();
}

static void audio_play_tone(void)
{
    audio_beep(880); /* Circulo */
}

static void audio_init_best_effort(void)
{
    audsrv_fmt_t format;
    aud_libsd = SifLoadModule("rom0:LIBSD", 0, NULL);
    /* Prova local PCSX2 2026-12-30: SifExecModuleBuffer do
     * audsrv embutido "carrega" mas o servidor RPC nunca
     * registra e audsrv_init() trava para sempre. Carregar o
     * AUDSRV.IRX do disco (sample playwav) funciona:
     * init=0, available=4700. Sem disco, tenta host:/mass:;
     * se nada carregar, segue sem audio, sem travar. */
    aud_mod_id = SifLoadModule("cdrom0:\\AUDSRV.IRX;1", 0, NULL);
    if (aud_mod_id < 0) {
        aud_mod_id = SifLoadModule("host:audsrv.irx", 0, NULL);
    }
    if (aud_mod_id < 0) {
        aud_mod_id = SifLoadModule("mass:audsrv.irx", 0, NULL);
    }
    if (aud_mod_id < 0) {
        audio_ready = 0;
        return;
    }
    aud_init_ret = audsrv_init();
    if (aud_init_ret != AUDSRV_ERR_NOERROR) {
        aud_last_err = audsrv_get_error();
        audio_ready = 0;
        return;
    }
    format.freq = TONE_RATE;
    format.bits = 16;
    format.channels = 2;
    aud_fmt_ret = audsrv_set_format(&format);
    if (aud_fmt_ret != AUDSRV_ERR_NOERROR) {
        aud_last_err = audsrv_get_error();
        audio_ready = 0;
        return;
    }
    aud_vol_ret = audsrv_set_volume(MAX_VOLUME);
    aud_last_avail = audsrv_available(); /* esperado ~4700 */
    audio_ready = 1;
    audio_beep(440);
}

/* ---- Overlay 2D: sprites + fonte propria ---- */
typedef struct {
    unsigned long long *slots;
    int count;
    int limit;
} sprite_batch;

static void sprite_rect(sprite_batch *batch, float x, float y,
                        float w, float h,
                        unsigned char r, unsigned char g,
                        unsigned char b)
{
    color_t color;
    xyz_t a, c;
    if (batch->count + 4 > batch->limit) {
        return;
    }
    color.r = r;
    color.g = g;
    color.b = b;
    color.a = 0x80;
    color.q = 1.0f;
    a.x = (unsigned short)((GS_OX + x) * 16.0f);
    a.y = (unsigned short)((GS_OY + y) * 16.0f);
    a.z = 0xFFFFFF;
    c.x = (unsigned short)((GS_OX + x + w) * 16.0f);
    c.y = (unsigned short)((GS_OY + y + h) * 16.0f);
    c.z = 0xFFFFFF;
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = a.xyz;
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = c.xyz;
}

/* Faixa de ceu: sprite com z=0 (fundo absoluto) para o mundo
 * desenhado depois passar no teste de profundidade. */
static void sky_band(sprite_batch *batch, float y, float h,
                     unsigned char r, unsigned char g,
                     unsigned char b)
{
    color_t color;
    xyz_t a, c;
    if (batch->count + 4 > batch->limit) {
        return;
    }
    color.r = r;
    color.g = g;
    color.b = b;
    color.a = 0x80;
    color.q = 1.0f;
    a.x = (unsigned short)(GS_OX * 16.0f);
    a.y = (unsigned short)((GS_OY + y) * 16.0f);
    a.z = 0;
    c.x = (unsigned short)((GS_OX + SCREEN_W) * 16.0f);
    c.y = (unsigned short)((GS_OY + y + h) * 16.0f);
    c.z = 0;
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = a.xyz;
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = c.xyz;
}

static void draw_text(sprite_batch *batch, float x, float y, int scale,
                      unsigned char r, unsigned char g, unsigned char b,
                      const char *text)
{
    float cursor = x;
    const char *p;
    for (p = text; *p != '\0'; p++) {
        const char *hit = strchr(font_charset, *p);
        const unsigned char *glyph;
        int row;
        if (hit == NULL) {
            cursor += 6.0f * scale;
            continue;
        }
        glyph = font_glyphs[hit - font_charset];
        for (row = 0; row < 7; row++) {
            int col = 0;
            while (col < 5) {
                int start, len;
                if (!(glyph[row] & (0x10 >> col))) {
                    col++;
                    continue;
                }
                start = col;
                while (col < 5 && (glyph[row] & (0x10 >> col))) {
                    col++;
                }
                len = col - start;
                sprite_rect(batch, cursor + start * scale,
                            y + row * scale, len * scale, scale,
                            r, g, b);
            }
        }
        cursor += 6.0f * scale;
    }
}

/* ---- Boot com estagios visiveis (nunca tela preta muda) ----
 * Prova real 2026-12-30: a ISO deu boot no ARMSX2 e ficou tela
 * preta total. Antes de cada passo arriscado do boot desenhamos
 * esta tela e apresentamos de verdade (finish + vsync + flip do
 * framebuffer exibido). Se travar, a ultima etapa fica na tela
 * para fotografar. Chunk e audio sairam do caminho critico:
 * rodam depois do primeiro frame da cena, tambem com estagio. */


/* ---- Teste minimo de apresentacao: duas variantes ----
 * Tela preta persistiu a 640x448 com etapas coloridas (foto
 * 2026-12-30, ARMSX2). Antes de tudo, single buffer, clear
 * solido redesenhado a cada frame, ordem do sample teapot
 * (send -> vsync -> draw_wait_finish -> set_framebuffer):
 *   A (vermelho, ~3 s): estilo sample draw/cube: 640x512,
 *      framebuffer 32-bit, depth 32-bit.
 *   B (verde, ~3 s): estilo referencia estudada (conceito, sem
 *      copia): 512x448, framebuffer 16-bit, depth 24-bit,
 *      layout de VRAM fixo sequencial desde o bloco 0.
 * Fundo do merge circuit magenta nas duas: magenta = so o
 * merge aparece; vermelho/verde = aquela variante apresenta;
 * preto = nem merge. Depois limpa a VRAM e o init_gs da cena
 * aloca do zero. */
static void minimal_variant(int width, int height, int psm,
                            int zsm, unsigned char r,
                            unsigned char g, unsigned char b)
{
    framebuffer_t fb;
    zbuffer_t zb;
    packet_t *packet = packet_init(64, PACKET_NORMAL);
    int i;
    if (packet == NULL) {
        return;
    }
    graph_vram_clear();
    fb.width = width;
    fb.height = height;
    fb.mask = 0;
    fb.psm = psm;
    fb.address = graph_vram_allocate(width, height, psm,
                                     GRAPH_ALIGN_PAGE);
    zb.enable = DRAW_ENABLE;
    zb.mask = 0;
    zb.method = ZTEST_METHOD_GREATER_EQUAL;
    zb.zsm = zsm;
    zb.address = graph_vram_allocate(width, height, zsm,
                                     GRAPH_ALIGN_PAGE);
    graph_initialize(fb.address, width, height, psm, 0, 0);
    graph_set_bgcolor(255, 0, 255);
    {
        qword_t *q = packet->data;
        q = draw_setup_environment(q, 0, &fb, &zb);
        q = draw_primitive_xyoffset(q, 0, 2048.0f - width / 2.0f,
                                    2048.0f - height / 2.0f);
        q = draw_finish(q);
        dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                q - packet->data, 0, 0);
        dma_wait_fast();
        draw_wait_finish();
    }
    for (i = 0; i < 60; i++) {
        qword_t *q = packet->data;
        float ox = 2048.0f - width / 2.0f;
        float oy = 2048.0f - height / 2.0f;
        q = draw_framebuffer(q, 0, &fb);
        q = draw_primitive_xyoffset(q, 0, ox, oy);
        q = draw_disable_tests(q, 0, &zb);
        q = draw_clear(q, 0, ox, oy, width, height, r, g, b);
        q = draw_finish(q);
        dma_wait_fast();
        dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                q - packet->data, 0, 0);
        graph_wait_vsync();
        draw_wait_finish();
        graph_set_framebuffer_filtered(fb.address, width, psm, 0, 0);
    }
    graph_set_bgcolor(0, 0, 0);
    packet_free(packet);
}

static void minimal_present_test(void)
{
    minimal_variant(640, 512, GS_PSM_32, GS_ZBUF_32, 255, 0, 0);
    minimal_variant(512, 448, GS_PSM_16, GS_ZBUF_24, 0, 220, 0);
    graph_vram_clear();
}

static void boot_stage(const char *stage, int step)
{
    static packet_t *boot_packet = NULL;
    prim_t prim_sprite;
    color_t prim_color;
    sprite_batch sprites;
    qword_t *q;
    char line[48];

    if (boot_packet == NULL) {
        boot_packet = packet_init(1024, PACKET_NORMAL);
        if (boot_packet == NULL) {
            return;
        }
    }
    prim_sprite.type = PRIM_SPRITE;
    prim_sprite.shading = PRIM_SHADE_FLAT;
    prim_sprite.mapping = DRAW_DISABLE;
    prim_sprite.fogging = DRAW_DISABLE;
    prim_sprite.blending = DRAW_DISABLE;
    prim_sprite.antialiasing = DRAW_DISABLE;
    prim_sprite.mapping_type = PRIM_MAP_ST;
    prim_sprite.colorfix = PRIM_UNFIXED;
    prim_color.r = 0x80;
    prim_color.g = 0x80;
    prim_color.b = 0x80;
    prim_color.a = 0x80;
    prim_color.q = 1.0f;

    /* Cor forte de tela cheia por etapa (diagnostico de
     * apresentacao, log ARMSX2 2026-12-30: ELF a 59 fps, tela
     * preta). A foto separa "nada apresenta" de "cena preta":
     * vermelho 2 s = clear+flip puro; depois uma cor por etapa. */
    {
        static const unsigned char stage_rgb[8][3] = {
            {255, 0, 0},     /* 1 GS OK: vermelho */
            {255, 128, 0},   /* 2 TEXTURA: laranja */
            {255, 220, 0},   /* 3 PAD: amarelo */
            {0, 220, 0},     /* 4 VU1: verde */
            {0, 220, 220},   /* 5 CENA: ciano */
            {0, 80, 255},    /* 6 CHUNK: azul */
            {220, 0, 220},   /* 7 AUDIO: magenta */
            {240, 240, 240}  /* 8 PRONTO: branco */
        };
        int idx = (step >= 1 && step <= 8) ? step - 1 : 0;
        q = boot_packet->data;
        q = draw_framebuffer(q, 0, &frame[0]);
        q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
        q = draw_disable_tests(q, 0, &zbuffer);
        q = draw_clear(q, 0, GS_OX, GS_OY, SCREEN_W, SCREEN_H,
                       stage_rgb[idx][0], stage_rgb[idx][1],
                       stage_rgb[idx][2]);
    }
    q = draw_prim_start(q, 0, &prim_sprite, &prim_color);
    sprites.slots = (unsigned long long *)q;
    sprites.count = 0;
    sprites.limit = 1800;
    draw_text(&sprites, 56, 120, 4, 0, 0, 0, "MGEPS2 BOOT");
    draw_text(&sprites, 56, 180, 3, 0, 0, 0, stage);
    snprintf(line, sizeof(line), "ETAPA %d DE 8", step);
    draw_text(&sprites, 56, 230, 2, 0, 0, 0, line);
    draw_text(&sprites, 56, 270, 2, 0, 0, 0,
              "SE TRAVAR FOTOGRAFE ESTA TELA");
    q += (sprites.count + 1) / 2;
    q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);
    q = draw_enable_tests(q, 0, &zbuffer);
    q = draw_finish(q);
    dma_wait_fast();
    dma_channel_send_normal(DMA_CHANNEL_GIF, boot_packet->data,
                            q - boot_packet->data, 0, 0);
    draw_wait_finish();
    graph_wait_vsync();
    graph_set_framebuffer_filtered(frame[0].address, SCREEN_W,
                                   GS_PSM_32, 0, 0);
    /* Segura a etapa na tela: etapa 1 (vermelho) por ~2 s como
     * diagnostico puro de clear+flip; as outras ~0,5 s cada,
     * para dar tempo de ver/fotografar a sequencia de cores. */
    {
        int hold = (step == 1) ? 45 : 12;
        int i;
        for (i = 0; i < hold; i++) {
            graph_wait_vsync();
        }
    }
}

static float ticks_to_ms(u32 delta)
{
    return (float)delta / 147456.0f; /* COP0 count: busclk */
}

int main(void)
{
    static mge_mesh cube;
    static mge_mesh tower;
    packet_t *packet;
    prim_t prim_tex, prim_flat, prim_sprite;
    color_t prim_color;
    mge_world_grid grid;
    mge_hud_layout hud;
    mge_vec3 cam_pos = mge_vec3_make(-11.0f, 5.2f, -32.0f);
    float yaw = 1.5707963f, pitch = -0.22f;
    float angle_y = 0.0f, angle_x = 0.4f, speed = 0.02f;
    int current = 0;
    int overlay_on = 1;
    unsigned short prev_btns = 0xFFFF;
    u32 last_ticks, fps_ticks;
    int fps_frames = 0;
    float fps = 0.0f, work_ms = 0.0f, elapsed = 0.0f;
    float drive_throttle = 0.0f, drive_steer = 0.0f;
    int drive_handbrake = 0;
    float drive_acc = 0.0f;      /* acumulador do passo fixo */
    float chase_height = 5.2f;   /* altura da camera chase */
    float look_offset = 0.0f;    /* desvio do olhar dirigindo */
    long frame_count = 0;
    int deferred_done = 0; /* chunk+audio apos o 1o frame */

    /* RPC do IOP antes de qualquer SifLoadModule (PAD/audio):
     * sem isso, carregar modulo pode travar dependendo do loader. */
    SifInitRpc(0);
    dma_channel_initialize(DMA_CHANNEL_GIF, NULL, 0);
    dma_channel_fast_waits(DMA_CHANNEL_GIF);
    dma_channel_initialize(DMA_CHANNEL_VIF1, NULL, 0);
    dma_channel_fast_waits(DMA_CHANNEL_VIF1);

    /* Prova local no PCSX2 (2026-12-30, bisect com screenshots):
     * inicializar o canal VIF1 e nao completar nenhuma
     * transferencia deixa o caminho GIF sem apresentar (tela
     * preta a 59 fps). Enviar um packet2 so com end tag e
     * esperar destrava. O sample draw/vu1 sempre envia o
     * microprograma logo apos o init, por isso nunca viu isso. */
    {
        packet2_t *kick = packet2_create(4, P2_TYPE_NORMAL,
                                         P2_MODE_CHAIN, 1);
        if (kick != NULL) {
            packet2_utils_vu_add_end_tag(kick);
            dma_channel_send_packet2(kick, DMA_CHANNEL_VIF1, 1);
            dma_channel_wait(DMA_CHANNEL_VIF1, 0);
            packet2_free(kick);
        }
    }

    minimal_present_test();
    init_gs();
    boot_stage("GS OK", 1);
    /* audio_init adiado p/ etapa AUDIO (apos 1o frame): prova
     * local PCSX2 2026-12-30 travou aqui, na etapa 1. */
    boot_stage("TEXTURA", 2);
    audio_beep(550);
    upload_texture();
    boot_stage("PAD", 3);
    audio_beep(660);
    init_pad();
    boot_stage("VU1", 4);
    audio_beep(770);
    vu1_upload_program();
    boot_stage("CENA", 5);
    audio_beep(880);
    /* CHUNK (6) e AUDIO (7) foram adiados para depois do
     * primeiro frame da cena: ver deferred_done no loop. */
    mge_mesh_make_cube(&cube, 2.0f);
    mge_mesh_make_cylinder(&tower, 2.2f, 14.0f, 12, 190, 190, 210);
    mge_stream_init(&stream_queue);
    mge_profiler_init(&profiler);
    vehicle_init_state();
    peds_init();
    mge_hud_layout_compute(SCREEN_W, SCREEN_H, &hud);

    grid.chunk_size = CHUNK_SIZE;
    grid.detail_radius = 32.0f;
    grid.simple_radius = 64.0f;

    prim_tex.type = PRIM_TRIANGLE;
    prim_tex.shading = PRIM_SHADE_GOURAUD;
    prim_tex.mapping = DRAW_ENABLE;
    prim_tex.fogging = DRAW_DISABLE;
    prim_tex.blending = DRAW_DISABLE;
    prim_tex.antialiasing = DRAW_DISABLE;
    prim_tex.mapping_type = PRIM_MAP_ST;
    prim_tex.colorfix = PRIM_UNFIXED;

    prim_flat = prim_tex;
    prim_flat.mapping = DRAW_DISABLE;

    prim_sprite.type = PRIM_SPRITE;
    prim_sprite.shading = PRIM_SHADE_FLAT;
    prim_sprite.mapping = DRAW_DISABLE;
    prim_sprite.fogging = DRAW_DISABLE;
    prim_sprite.blending = DRAW_DISABLE;
    prim_sprite.antialiasing = DRAW_DISABLE;
    prim_sprite.mapping_type = PRIM_MAP_ST;
    prim_sprite.colorfix = PRIM_UNFIXED;

    prim_color.r = 0x80;
    prim_color.g = 0x80;
    prim_color.b = 0x80;
    prim_color.a = 0x80;
    prim_color.q = 1.0f;

    packet = packet_init(PACKET_QWORDS, PACKET_NORMAL);
    last_ticks = cpu_ticks();
    fps_ticks = last_ticks;

    for (;;) {
        u32 frame_start;
        if (frame_count == 1 && !deferred_done) {
            /* Cena ja apresentou 1 frame: agora sim os passos
             * arriscados fora do caminho critico, com estagio
             * visivel antes de cada um. */
            boot_stage("CHUNK", 6);
            audio_beep(990);
            try_load_chunk_file();
            boot_stage("AUDIO", 7);
            audio_init_best_effort();
            audio_beep(1100);
            boot_stage("PRONTO", 8);
            audio_beep(1320);
            deferred_done = 1;
        }
        audio_pump();
        frame_start = cpu_ticks();
        float dt = ticks_to_ms(frame_start - last_ticks) / 1000.0f;
        qword_t *q;
        mge_camera cam;
        mge_mat4 vp, model, mvp, translate;
        mge_vec3 forward, right, velocity;
        clutbuffer_t clut;
        batch_t batch;
        u32 t0;

        last_ticks = frame_start;
        if (dt <= 0.0f || dt > 0.05f) {
            dt = 0.016f;
        }
        fps_frames++;
        if (ticks_to_ms(frame_start - fps_ticks) >= 500.0f) {
            fps = fps_frames * 1000.0f /
                  ticks_to_ms(frame_start - fps_ticks);
            fps_frames = 0;
            fps_ticks = frame_start;
        }

        velocity = mge_vec3_make(0.0f, 0.0f, 0.0f);
        drive_throttle = 0.0f;
        drive_steer = 0.0f;
        drive_handbrake = 0;
        if (pad_ready && padGetState(0, 0) == PAD_STATE_STABLE) {
            struct padButtonStatus buttons;
            if (padRead(0, 0, &buttons) != 0) {
                unsigned short pressed =
                    (unsigned short)(~buttons.btns);
                unsigned short edge =
                    (unsigned short)(pressed & prev_btns);
                float lx = ((float)buttons.ljoy_h - 128.0f) / 128.0f;
                float ly = ((float)buttons.ljoy_v - 128.0f) / 128.0f;
                float rx = ((float)buttons.rjoy_h - 128.0f) / 128.0f;
                float ry = ((float)buttons.rjoy_v - 128.0f) / 128.0f;
                if (buttons.mode != 0x73 && buttons.mode != 0x79) {
                    lx = ly = rx = ry = 0.0f; /* digital: stick = 0 */
                }
                if (lx > -0.2f && lx < 0.2f) lx = 0.0f;
                if (ly > -0.2f && ly < 0.2f) ly = 0.0f;
                if (rx > -0.2f && rx < 0.2f) rx = 0.0f;
                if (ry > -0.2f && ry < 0.2f) ry = 0.0f;

                if (vehicle_driving) {
                    /* Dirigindo: esquerdo acelera/freia e vira,
                     * direito desvia o olhar (recentraliza sozinho),
                     * L1/R1 ajustam a altura da camera chase. */
                    drive_throttle = -ly;
                    drive_steer = lx;
                    if (pressed & PAD_UP) drive_throttle = 1.0f;
                    if (pressed & PAD_DOWN) drive_throttle = -1.0f;
                    if (pressed & PAD_LEFT) drive_steer = -1.0f;
                    if (pressed & PAD_RIGHT) drive_steer = 1.0f;
                    if (pressed & PAD_CROSS) drive_handbrake = 1;
                    if (drive_throttle != 0.0f ||
                        drive_steer != 0.0f || drive_handbrake) {
                        demo_active = 0; /* 1o input: manual p/ sempre */
                        manual_seen = 1;
                    }
                    look_offset += rx * 1.8f * dt;
                    if (look_offset > 2.5f) look_offset = 2.5f;
                    if (look_offset < -2.5f) look_offset = -2.5f;
                    pitch -= ry * 1.2f * dt;
                    if (pitch > 0.3f) pitch = 0.3f;
                    if (pitch < -0.6f) pitch = -0.6f;
                    if (pressed & PAD_R1) chase_height += 4.0f * dt;
                    if (pressed & PAD_L1) chase_height -= 4.0f * dt;
                    if (chase_height > 9.0f) chase_height = 9.0f;
                    if (chase_height < 2.0f) chase_height = 2.0f;
                } else {
                    yaw += rx * 1.8f * dt;
                    pitch -= ry * 1.2f * dt;
                    if (pitch > 1.2f) pitch = 1.2f;
                    if (pitch < -1.2f) pitch = -1.2f;

                    forward = mge_vec3_make(sinf(yaw), 0.0f, -cosf(yaw));
                    right = mge_vec3_make(cosf(yaw), 0.0f, sinf(yaw));
                    velocity = mge_vec3_add(
                        mge_vec3_scale(forward, -ly * 12.0f),
                        mge_vec3_scale(right, lx * 12.0f));
                    if (pressed & PAD_R1) velocity.y += 6.0f;
                    if (pressed & PAD_L1) velocity.y -= 6.0f;
                }

                if (edge & PAD_TRIANGLE) {
                    float vdx = cam_pos.x - vehicle.position.x;
                    float vdz = cam_pos.z - vehicle.position.z;
                    if (vehicle_driving) {
                        /* Sai ao lado do veiculo; ele fica parado
                         * onde parou (sem voltar ao circuito). */
                        mge_vec3 vright = mge_vehicle_right(&vehicle);
                        vehicle_driving = 0;
                        demo_active = 0;
                        drive_throttle = 0.0f;
                        drive_steer = 0.0f;
                        vehicle.velocity =
                            mge_vec3_make(0.0f, 0.0f, 0.0f);
                        cam_pos = mge_vec3_make(
                            vehicle.position.x + vright.x * 3.2f, 1.8f,
                            vehicle.position.z + vright.z * 3.2f);
                        yaw = vehicle.heading;
                        pitch = -0.08f;
                    } else if (vdx * vdx + vdz * vdz < 6.0f * 6.0f) {
                        /* Entra: mantem a velocidade atual (no
                         * circuito sao 9 m/s; freie com o esquerdo
                         * para baixo se quiser parar). */
                        vehicle_driving = 1;
                        vehicle_ever_driven = 1;
                        look_offset = 0.0f;
                        pitch = -0.22f;
                    } else {
                        speed = (speed == 0.0f) ? 0.02f : 0.0f;
                    }
                }
                if ((edge & PAD_CROSS) && !vehicle_driving) {
                    save_to_memory_card(angle_y);
                }
                if (edge & PAD_CIRCLE) {
                    audio_play_tone();
                }
                if (edge & PAD_SQUARE) {
                    vu_enabled = !vu_enabled;
                }
                if (edge & PAD_START) {
                    vehicle_init_state();
                    vehicle_driving = 1;
                    vehicle_ever_driven = 1;
                    demo_active = !manual_seen;
                    cam_pos = mge_vec3_make(-11.0f, 5.2f, -32.0f);
                    yaw = 1.5707963f;
                    pitch = -0.22f;
                }
                if (edge & PAD_SELECT) {
                    overlay_on = !overlay_on;
                }
                prev_btns = buttons.btns;
            }
        }
        elapsed += dt;
        if (vehicle_driving) {
            /* Passo fixo de 1/60 do nucleo, quantos couberem no
             * dt do frame (teto de 4 para nao espiralar). */
            mge_vehicle_input vin;
            mge_vec3 push, fwd, desired;
            float k;
            int guard = 0;
            if (demo_active) {
                static const float wp[4][2] = {
                    {32.0f,-32.0f},{32.0f,32.0f},
                    {-32.0f,32.0f},{-32.0f,-32.0f}
                };
                float dx = wp[demo_wp][0] - vehicle.position.x;
                float dz = wp[demo_wp][1] - vehicle.position.z;
                float dist = sqrtf(dx * dx + dz * dz);
                float want, err, spd, target;
                if (dist < 5.0f) {
                    demo_wp = (demo_wp + 1) & 3;
                    dx = wp[demo_wp][0] - vehicle.position.x;
                    dz = wp[demo_wp][1] - vehicle.position.z;
                }
                want = atan2f(dx, -dz);
                err = want - vehicle.heading;
                while (err > 3.14159265f) err -= 6.2831853f;
                while (err < -3.14159265f) err += 6.2831853f;
                drive_steer = err * 1.5f;
                if (drive_steer > 1.0f) drive_steer = 1.0f;
                if (drive_steer < -1.0f) drive_steer = -1.0f;
                spd = mge_vehicle_forward_speed(&vehicle);
                target = (err > 0.35f || err < -0.35f) ? 5.5f : 11.0f;
                if (dist < 20.0f && target > 6.5f) target = 6.5f;
                drive_throttle = (spd < target) ? 0.85f : -0.45f;
                /* Preso na parede: re com esterco contrario. */
                if (demo_reverse > 0.0f) {
                    demo_reverse -= dt;
                    drive_throttle = -0.8f;
                    drive_steer = -drive_steer;
                } else if (spd < 0.6f && spd > -0.6f) {
                    demo_stuck += dt;
                    if (demo_stuck > 1.2f) {
                        demo_reverse = 1.0f;
                        demo_stuck = 0.0f;
                    }
                } else {
                    demo_stuck = 0.0f;
                }
            }
            last_steer = drive_steer;
            wheel_angle += mge_vehicle_forward_speed(&vehicle) *
                           dt / 0.36f;
            vin.throttle = drive_throttle;
            vin.brake = 0.0f;
            vin.steer = drive_steer;
            vin.handbrake = drive_handbrake;
            drive_acc += dt;
            while (drive_acc >= MGE_VEHICLE_FIXED_DT && guard < 4) {
                mge_vehicle_step(&vehicle, vin, MGE_VEHICLE_FIXED_DT);
                drive_acc -= MGE_VEHICLE_FIXED_DT;
                guard++;
            }
            if (guard == 4) {
                drive_acc = 0.0f;
            }
            if (vehicle.position.x > 54.0f) {
                vehicle.position.x = 54.0f;
                if (vehicle.velocity.x > 0) vehicle.velocity.x = 0;
            }
            if (vehicle.position.x < -54.0f) {
                vehicle.position.x = -54.0f;
                if (vehicle.velocity.x < 0) vehicle.velocity.x = 0;
            }
            if (vehicle.position.z > 54.0f) {
                vehicle.position.z = 54.0f;
                if (vehicle.velocity.z > 0) vehicle.velocity.z = 0;
            }
            if (vehicle.position.z < -54.0f) {
                vehicle.position.z = -54.0f;
                if (vehicle.velocity.z < 0) vehicle.velocity.z = 0;
            }
            {
                int ci;
                for (ci = 0; ci < 5; ci++) {
                    mge_aabb solid, moving;
                    int hit = 0;
                    mge_vec3 push;
                    solid.min = mge_vec3_make(crate_pos[ci][0] - 1.1f,
                                              0, crate_pos[ci][1] - 1.1f);
                    solid.max = mge_vec3_make(crate_pos[ci][0] + 1.1f,
                                              2.2f, crate_pos[ci][1] + 1.1f);
                    moving.min = mge_vec3_make(
                        vehicle.position.x - 1.15f, 0,
                        vehicle.position.z - 1.15f);
                    moving.max = mge_vec3_make(
                        vehicle.position.x + 1.15f, 1.8f,
                        vehicle.position.z + 1.15f);
                    push = mge_aabb_resolve_xz(moving, &solid, &hit);
                    if (hit) {
                        float plen = sqrtf(push.x * push.x +
                                           push.z * push.z);
                        vehicle.position.x += push.x;
                        vehicle.position.z += push.z;
                        if (plen > 0.001f) {
                            float nx = push.x / plen;
                            float nz = push.z / plen;
                            float vn = vehicle.velocity.x * nx +
                                       vehicle.velocity.z * nz;
                            if (vn < 0.0f) {
                                vehicle.velocity.x -= nx * vn;
                                vehicle.velocity.z -= nz * vn;
                            }
                        }
                    }
                }
            }
            /* Predios: mesma fonte deterministica, sem atravessar;
             * a componente da velocidade contra a parede morre. */
            if (collide_xz(&grid, &vehicle.position, 1.15f, 0, &push)) {
                float plen = sqrtf(push.x * push.x + push.z * push.z);
                if (plen > 0.001f) {
                    float nx = push.x / plen, nz = push.z / plen;
                    float vn = vehicle.velocity.x * nx +
                               vehicle.velocity.z * nz;
                    if (vn < 0.0f) {
                        vehicle.velocity.x -= nx * vn;
                        vehicle.velocity.z -= nz * vn;
                    }
                }
            }
            /* Camera chase suave atras do veiculo. */
            fwd = mge_vehicle_forward(&vehicle);
            desired = mge_vec3_make(
                vehicle.position.x - fwd.x * 11.0f, chase_height,
                vehicle.position.z - fwd.z * 11.0f);
            k = dt * 4.0f;
            if (k > 1.0f) k = 1.0f;
            cam_pos = mge_vec3_add(
                cam_pos,
                mge_vec3_scale(mge_vec3_sub(desired, cam_pos), k));
            collide_camera(&grid, &cam_pos); /* nao entra no predio */
            yaw = vehicle.heading + look_offset;
            look_offset *= 1.0f - (dt * 0.8f > 1.0f ? 1.0f : dt * 0.8f);
            velocity = vehicle.velocity;
        } else {
            vehicle_update_circuit(dt);
            cam_pos = mge_vec3_add(cam_pos,
                                   mge_vec3_scale(velocity, dt));
            if (cam_pos.y < 1.0f) cam_pos.y = 1.0f;
            if (cam_pos.y > 60.0f) cam_pos.y = 60.0f;
            if (cam_pos.x > 200.0f) cam_pos.x = 200.0f;
            if (cam_pos.x < -200.0f) cam_pos.x = -200.0f;
            if (cam_pos.z > 200.0f) cam_pos.z = 200.0f;
            if (cam_pos.z < -200.0f) cam_pos.z = -200.0f;
            collide_camera(&grid, &cam_pos);
        }
        streaming_update(&grid, cam_pos, velocity);
        update_pedestrians(&grid, dt);

        cam.position = cam_pos;
        cam.target = mge_vec3_make(
            cam_pos.x + sinf(yaw) * cosf(pitch) * 10.0f,
            cam_pos.y + sinf(pitch) * 10.0f,
            cam_pos.z - cosf(yaw) * cosf(pitch) * 10.0f);
        cam.fov_y_deg = 55.0f;
        cam.aspect = (float)SCREEN_W / (float)SCREEN_H;
        cam.near_z = 0.1f;
        cam.far_z = 120.0f;
        mge_camera_view_projection(&cam, &vp);
        mge_frustum_from_view_projection(&vp, frustum_planes);
        frustum_draw_count = 0;
        frustum_cull_count = 0;

        translate = mge_mat4_identity();
        translate.m[12] = 0.0f;
        translate.m[13] = 2.2f;
        translate.m[14] = 0.0f;
        {
            mge_mat4 rot = rotation_yx(angle_y, angle_x);
            model = mge_mat4_multiply(&translate, &rot);
        }
        mvp = mge_mat4_multiply(&vp, &model);

        clut = clut_cfg;

        /* Pacote A (GIF): ambiente, clear, mundo e chunk. O cubo
         * texturizado entra depois pelo VU1 (ou aqui, no fallback
         * forcado com Quadrado / VU indisponivel). */
        t0 = cpu_ticks();
        q = packet->data;
        q = draw_framebuffer(q, 0, &frame[current]);
        q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
        q = draw_texturebuffer(q, 0, &texture, &clut);
        q = draw_disable_tests(q, 0, &zbuffer);
        /* Clear bem visivel (azul medio) enquanto a apresentacao
         * nao esta provada no alvo: se a cena falhar, o fundo
         * azul separa "apresenta mas nao desenha" de tela preta. */
        /* Clear na cor do horizonte (fog); ceu gradiente por cima. */
        q = draw_clear(q, 0, GS_OX, GS_OY, SCREEN_W, SCREEN_H,
                       FOG_R, FOG_G, FOG_B);
        q = draw_enable_tests(q, 0, &zbuffer);
        {
            texwrap_t wrap;
            lod_t lod;
            wrap.horizontal = WRAP_REPEAT;
            wrap.vertical = WRAP_REPEAT;
            wrap.minu = wrap.maxu = wrap.minv = wrap.maxv = 0;
            q = draw_texture_wrapping(q, 0, &wrap);
            lod.calculation = LOD_FORMULAIC;
            lod.max_level = 0;
            lod.mag_filter = LOD_MAG_NEAREST;
            lod.min_filter = LOD_MIN_NEAREST;
            lod.mipmap_select = LOD_MIPMAP_REGISTER;
            lod.l = 0;
            lod.k = 0.0f;
            q = draw_texture_sampling(q, 0, &lod);
        }
        /* Ceu: faixas 2D do azul forte ao horizonte claro. */
        q = draw_prim_start(q, 0, &prim_sprite, &prim_color);
        {
            sprite_batch sky;
            int band;
            sky.slots = (unsigned long long *)q;
            sky.count = 0;
            sky.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
            for (band = 0; band < 16; band++) {
                float t = (float)band / 15.0f;
                float e = t * t * (3.0f - 2.0f * t);
                sky_band(&sky, band * (SCREEN_H / 16.0f),
                         SCREEN_H / 16.0f + 1.0f,
                         (unsigned char)(38 + (FOG_R - 38) * e),
                         (unsigned char)(96 + (FOG_G - 96) * e),
                         (unsigned char)(196 + (FOG_B - 196) * e));
            }
            q += (sky.count + 1) / 2;
        }
        q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);

        /* Mundo texturizado (chao + predios com UV). */
        q = draw_prim_start(q, 0, &prim_tex, &prim_color);
        batch.slots = (unsigned long long *)q;
        batch.count = 0;
        batch.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 4096;
        if (batch.limit > BATCH_MAX_SLOTS) batch.limit = BATCH_MAX_SLOTS;
        batch.textured = 1;
        emit_world(&batch, &vp, &grid, cam_pos);
        q += (batch.count + 1) / 2;
        q = draw_prim_end(q, 3, DRAW_STQ2_REGLIST);

        /* Atores flat (pedestres/veiculo/personagem). */
        q = draw_prim_start(q, 0, &prim_flat, &prim_color);
        batch.slots = (unsigned long long *)q;
        batch.count = 0;
        batch.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 1024;
        if (batch.limit > BATCH_MAX_SLOTS) batch.limit = BATCH_MAX_SLOTS;
        batch.textured = 0;
        emit_obstacles(&batch, &vp, cam_pos);
        emit_pedestrians(&batch, &vp, cam_pos);
        emit_vehicle(&batch, &vp, cam_pos);
        emit_character(&batch, &vp, cam_pos, elapsed);
        q += (batch.count + 1) / 2;
        q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);

        q = draw_prim_start(q, 0, &prim_tex, &prim_color);
        batch.slots = (unsigned long long *)q;
        batch.count = 0;
        batch.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
        if (batch.limit > BATCH_MAX_SLOTS) batch.limit = BATCH_MAX_SLOTS;
        batch.textured = 1;
        emit_chunk_file(&batch, &vp, cam_pos);
        {
            mge_mat4 tower_model = mge_mat4_identity();
            tower_model.m[12] = 10.0f;
            tower_model.m[13] = 7.0f;
            tower_model.m[14] = -10.0f;
            if (box_visible(10.0f, 7.0f, -10.0f, 2.4f, 7.2f, 2.4f)) {
                cpu_draw_mesh(&batch, &tower, &vp, &tower_model,
                              cam_pos);
            }
        }
        if (!vu_ready || !vu_enabled || frame_count <= 60) {
            cpu_draw_mesh(&batch, &cube, &vp, &model, cam_pos);
            vu_used = 0;
            cpu_frames++;
        }
        q += (batch.count + 1) / 2;
        q = draw_prim_end(q, 3, DRAW_STQ2_REGLIST);
        q = draw_finish(q);

        mge_profiler_record(&profiler, "emit",
                            ticks_to_ms(cpu_ticks() - t0));
        dma_wait_fast();
        dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                q - packet->data, 0, 0);
        draw_wait_finish();
        mge_profiler_record(&profiler, "world",
                            ticks_to_ms(cpu_ticks() - t0));

        /* Cubo pelo VU1 (com fallback CPU se ele recusar). */
        t0 = cpu_ticks();
        vu_used = 0;
        if (vu_ready && vu_enabled && frame_count > 60) {
            if (vu1_draw_cube(&cube, &mvp, &model, cam_pos)) {
                vu_used = 1;
                vu_frames++;
            } else {
                vu_reject++;
                q = packet->data;
                q = draw_framebuffer(q, 0, &frame[current]);
                q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
                q = draw_texturebuffer(q, 0, &texture, &clut);
                q = draw_prim_start(q, 0, &prim_tex, &prim_color);
                batch.slots = (unsigned long long *)q;
                batch.count = 0;
                batch.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
                if (batch.limit > BATCH_MAX_SLOTS) batch.limit = BATCH_MAX_SLOTS;
                batch.textured = 1;
                cpu_draw_mesh(&batch, &cube, &vp, &model, cam_pos);
                q += (batch.count + 1) / 2;
                q = draw_prim_end(q, 3, DRAW_STQ2_REGLIST);
                q = draw_finish(q);
                dma_wait_fast();
                dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                        q - packet->data, 0, 0);
                draw_wait_finish();
            }
        }
        mge_profiler_record(&profiler, "vu1",
                            ticks_to_ms(cpu_ticks() - t0));

        /* Pacote B (GIF): profiler/radar por cima de tudo. */
        t0 = cpu_ticks();
        if (overlay_on) {
            sprite_batch sprites;
            char line[64];
            mge_hud_rect bar_bg, bar_fill, bar_area;
            float radar_cx, radar_cy, radar_r;
            int i;

            q = packet->data;
            q = draw_framebuffer(q, 0, &frame[current]);
            q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
            q = draw_disable_tests(q, 0, &zbuffer);
            q = draw_prim_start(q, 0, &prim_sprite, &prim_color);
            sprites.slots = (unsigned long long *)q;
            sprites.count = 0;
            sprites.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
            if (sprites.limit > BATCH_MAX_SLOTS) sprites.limit = BATCH_MAX_SLOTS;

            sprite_rect(&sprites, 6, 6, 420, 124, 8, 10, 18);
            snprintf(line, sizeof(line), "FPS %d MS %.1f",
                     (int)(fps + 0.5f), work_ms);
            draw_text(&sprites, 12, 10, 2, 120, 255, 140, line);
            snprintf(line, sizeof(line), "VU1 %s CHK %s AUD %s",
                     !vu_ready ? "FAIL" :
                     (vu_used ? "ON" : "CPU"),
                     chunk_origin,
                     audio_ready ? "OK" : "OFF");
            draw_text(&sprites, 12, 26, 2, 255, 220, 120, line);
            snprintf(line, sizeof(line), "POS %d %d LOAD %d",
                     (int)cam_pos.x, (int)cam_pos.z, loaded_count);
            draw_text(&sprites, 12, 42, 2, 160, 200, 255, line);
            snprintf(line, sizeof(line), "DRAW %d CULL %d %s",
                     frustum_draw_count, frustum_cull_count,
                     vehicle_driving ? "CARRO" : "PE");
            draw_text(&sprites, 12, 58, 2, 255, 160, 220, line);
            snprintf(line, sizeof(line), "VUF %ld CPUF %ld REJ %ld %s",
                     vu_frames, cpu_frames, vu_reject,
                     tex_4bpp ? "4BPP" : "RGBA");
            draw_text(&sprites, 12, 74, 2, 255, 255, 160, line);
            snprintf(line, sizeof(line), "E%.1f W%.1f V%.1f O%.1f",
                     profiler.sections[0].average_ms,
                     profiler.sections[1].average_ms,
                     profiler.sections[2].average_ms,
                     profiler.sections[3].average_ms);
            draw_text(&sprites, 12, 90, 2, 255, 180, 180, line);
            snprintf(line, sizeof(line), "AV%d S%d E%d",
                     aud_last_avail, aud_sent_total, aud_last_err);
            draw_text(&sprites, 12, 106, 2, 180, 255, 220, line);

            /* Barra de orcamento de frame (layout do nucleo). */
            bar_area.x = 6;
            bar_area.y = 134;
            bar_area.w = 336;
            bar_area.h = 8;
            mge_hud_bar_rects(bar_area,
                              mge_hud_bar_fraction(
                                  work_ms, MGE_FRAME_BUDGET_MS),
                              &bar_bg, &bar_fill);
            sprite_rect(&sprites, bar_bg.x, bar_bg.y, bar_bg.w,
                        bar_bg.h, 40, 40, 48);
            sprite_rect(&sprites, bar_fill.x, bar_fill.y, bar_fill.w,
                        bar_fill.h,
                        mge_profiler_over_budget(&profiler) ? 255 : 90,
                        mge_profiler_over_budget(&profiler) ? 70 : 220,
                        70);

            /* Radar de chunks carregados (geometria do nucleo). */
            radar_cx = hud.radar.x + hud.radar.w / 2.0f;
            radar_cy = hud.radar.y + hud.radar.h / 2.0f;
            radar_r = hud.radar.w / 2.0f;
            sprite_rect(&sprites, hud.radar.x, hud.radar.y,
                        hud.radar.w, hud.radar.h, 8, 10, 18);
            for (i = 0; i < loaded_count; i++) {
                float px, py;
                mge_vec3 target = mge_vec3_make(
                    loaded_cx[i] * CHUNK_SIZE + CHUNK_SIZE / 2.0f, 0,
                    loaded_cz[i] * CHUNK_SIZE + CHUNK_SIZE / 2.0f);
                mge_hud_radar_point(radar_cx, radar_cy, radar_r,
                                    cam_pos, yaw, target, 80.0f,
                                    &px, &py);
                sprite_rect(&sprites, px - 2, py - 2, 4, 4,
                            90, 200, 120);
            }
            {
                float px, py;
                mge_hud_radar_point(radar_cx, radar_cy, radar_r,
                                    cam_pos, yaw,
                                    mge_vec3_make(0, 0, 0), 80.0f,
                                    &px, &py);
                sprite_rect(&sprites, px - 3, py - 3, 6, 6,
                            255, 210, 60);
            }
            sprite_rect(&sprites, radar_cx - 2, radar_cy - 2, 4, 4,
                        255, 255, 255);
            /* Instrucoes + velocimetro do mini-game. */
            sprite_rect(&sprites, 6, 146, 452, 22, 8, 10, 18);
            draw_text(&sprites, 12, 150, 2, 255, 240, 170,
                      demo_active ?
                      "DEMO: MEXA ANALOGICO P/ DIRIGIR" :
                      "ANALOGICO/SETAS DIRIGE X FREIO START RESET");
            sprite_rect(&sprites, 452, 352, 182, 82, 8, 10, 18);
            snprintf(line, sizeof(line), "%d",
                     (int)(mge_vehicle_speed(&vehicle) * 3.6f + 0.5f));
            draw_text(&sprites, 466, 360, 6, 120, 255, 140, line);
            draw_text(&sprites, 466, 406, 2, 200, 220, 255,
                      vehicle_driving ? "KM/H" : "KM/H A PE");

            q += (sprites.count + 1) / 2;
            q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);
            q = draw_enable_tests(q, 0, &zbuffer);
            q = draw_finish(q);
            dma_wait_fast();
            dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                    q - packet->data, 0, 0);
            draw_wait_finish();
        }
        mge_profiler_record(&profiler, "overlay",
                            ticks_to_ms(cpu_ticks() - t0));
        work_ms = ticks_to_ms(cpu_ticks() - frame_start);

        graph_wait_vsync();
        graph_set_framebuffer_filtered(frame[current].address, SCREEN_W,
                                       GS_PSM_32, 0, 0);
        current ^= 1;
        frame_count++;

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
