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
 *
 * Controles (DualShock, porta 0):
 *   Analogico esquerdo .. mover camera (frente/tras/lados)
 *   Analogico direito ... olhar (girar/inclinar)
 *   L1 / R1 ............. descer / subir camera
 *   Triangulo ........... para / retoma o giro do cubo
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
#include "mgeps2/profiler.h"
#include "mgeps2/save.h"
#include "mgeps2/stream.h"

#define SCREEN_W 512
#define SCREEN_H 448
#define TEX_SIZE 64
/* Origem do sistema de coordenadas do GS (centro em 2048,2048). */
#define GS_OX (2048.0f - SCREEN_W / 2.0f)
#define GS_OY (2048.0f - SCREEN_H / 2.0f)
#define FOG_R 0x10
#define FOG_G 0x18
#define FOG_B 0x30
#define CHUNK_SIZE 16.0f
#define MAX_LOADED_CHUNKS 96
#define PACKET_QWORDS 8192
#define BATCH_MAX_SLOTS 12000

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
    float dist = sqrtf(mge_vec3_distance_sq(v->pos, cam_pos));
    float fog = mge_fog_factor(dist, 18.0f, 68.0f);
    (void)vp;
    mge_fog_apply(&r, &g, &b, fog, FOG_R, FOG_G, FOG_B);

    if (batch->textured) {
        union {
            float f[2];
            unsigned long long dw;
        } st;
        st.f[0] = v->u;
        st.f[1] = v->v;
        batch->slots[batch->count++] = st.dw;
    }
    color.r = r;
    color.g = g;
    color.b = b;
    color.a = 0x80;
    color.q = 1.0f;
    xyz.x = (unsigned short)((GS_OX + sx) * 16.0f);
    xyz.y = (unsigned short)((GS_OY + sy) * 16.0f);
    xyz.z = (unsigned int)((1.0f - depth) * 16777215.0f);
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = xyz.xyz;
}

/* Projeta os 3 vertices; se algum estiver atras/fora, descarta o
 * triangulo inteiro (sem clipping de verdade nesta fase). */
static void batch_triangle(batch_t *batch, const mge_mat4 *vp,
                           mge_vec3 cam_pos, const emit_vertex tri[3])
{
    float sx[3], sy[3], depth[3];
    int i, need = batch->textured ? 9 : 6;
    if (batch->count + need > batch->limit) {
        return;
    }
    for (i = 0; i < 3; i++) {
        if (!mge_project_vertex(vp, tri[i].pos, SCREEN_W, SCREEN_H,
                                &sx[i], &sy[i], &depth[i])) {
            return;
        }
    }
    for (i = 0; i < 3; i++) {
        batch_vertex(batch, vp, cam_pos, &tri[i], sx[i], sy[i], depth[i]);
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
        /* +z   */ {0,0,1, 1,0,1, 1,1,1, 0,1,1, 0.85f},
        /* -z   */ {1,0,0, 0,0,0, 0,1,0, 1,1,0, 0.65f},
        /* +x   */ {1,0,1, 1,0,0, 1,1,0, 1,1,1, 0.75f},
        /* -x   */ {0,0,0, 0,0,1, 0,1,1, 0,1,0, 0.55f}
    };
    int f, i;
    for (f = 0; f < 5; f++) {
        emit_vertex corner[4];
        emit_vertex tri[3];
        float light = faces[f][12];
        unsigned char fr = (unsigned char)(r * light);
        unsigned char fg = (unsigned char)(g * light);
        unsigned char fb = (unsigned char)(b * light);
        for (i = 0; i < 4; i++) {
            float px = faces[f][i * 3 + 0] ? x1 : x0;
            float py = faces[f][i * 3 + 1] ? y1 : y0;
            float pz = faces[f][i * 3 + 2] ? z1 : z0;
            corner[i] = ev(px, py, pz, 0.0f, 0.0f, fr, fg, fb);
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

static int chunk_is_loaded(int cx, int cz)
{
    int i;
    for (i = 0; i < loaded_count; i++) {
        if (loaded_cx[i] == cx && loaded_cz[i] == cz) {
            return 1;
        }
    }
    return 0;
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
    for (dz = -3; dz <= 3; dz++) {
        for (dx = -3; dx <= 3; dx++) {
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
            slot = loaded_ring;
            loaded_ring = (loaded_ring + 1) % MAX_LOADED_CHUNKS;
        }
        loaded_cx[slot] = cx;
        loaded_cz[slot] = cz;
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
        *bx = ox + 4.0f + (i & 1) * 8.0f +
              (hash01(cx, cz, i) - 0.5f) * 2.0f;
        *bz = oz + 4.0f + (i >> 1) * 8.0f +
              (hash01(cx, cz, i + 10) - 0.5f) * 2.0f;
        *half = 1.6f + hash01(cx, cz, i + 20) * 1.4f;
        *height = 4.0f + hash01(cx, cz, i + 30) * 10.0f;
    } else {
        *bx = ox + 8.0f;
        *bz = oz + 8.0f;
        *half = 3.0f;
        *height = 8.0f;
    }
    return !(*bx * *bx + *bz * *bz < 100.0f); /* praca do cubo livre */
}

/* Colisao ativa da camera com os predios detalhados ao redor:
 * empurra para fora no plano XZ (mge_aabb_resolve_xz do nucleo).
 * Acima do telhado nao colide. Retorna quantos impactos resolveu. */
static int collide_camera(const mge_world_grid *grid, mge_vec3 *cam_pos)
{
    int ccx, ccz, dx, dz, i, hits = 0;
    mge_chunk_coords(grid, cam_pos->x, cam_pos->z, &ccx, &ccz);
    for (dz = -1; dz <= 1; dz++) {
        for (dx = -1; dx <= 1; dx++) {
            int cx = ccx + dx, cz = ccz + dz;
            if (!chunk_is_loaded(cx, cz)) {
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
                if (cam_pos->y > height) {
                    continue;
                }
                solid.min = mge_vec3_make(bx - half, 0.0f, bz - half);
                solid.max = mge_vec3_make(bx + half, height, bz + half);
                moving.min = mge_vec3_make(cam_pos->x - 0.4f, 0.0f,
                                           cam_pos->z - 0.4f);
                moving.max = mge_vec3_make(cam_pos->x + 0.4f, 1.8f,
                                           cam_pos->z + 0.4f);
                push = mge_aabb_resolve_xz(moving, &solid, &hit);
                if (hit) {
                    cam_pos->x += push.x;
                    cam_pos->z += push.z;
                    hits++;
                }
            }
        }
    }
    return hits;
}

/* Entidades de prova: pedestres andando nas ruas da grade e um
 * veiculo em circuito retangular, geometria procedural. Sem IA
 * de verdade ainda: prova desenho + movimento + escala. */
static void emit_entities(batch_t *batch, const mge_mat4 *vp,
                          mge_vec3 cam_pos, float t)
{
    static const unsigned char shirts[4][3] = {
        {220, 80, 80}, {80, 160, 220}, {240, 200, 80}, {120, 220, 140}
    };
    int i;
    for (i = 0; i < 12; i++) {
        float lane = (float)((i % 4) - 2) * CHUNK_SIZE + 1.5f;
        float speed = 1.2f + (float)(i % 3) * 0.4f;
        float span = 96.0f;
        float along = fmodf(t * speed + (float)i * 17.0f, span * 2.0f);
        float x, z;
        const unsigned char *col = shirts[i % 4];
        if (along > span) {
            along = span * 2.0f - along;
        }
        along -= span * 0.5f;
        if (i & 1) {
            x = lane;
            z = along;
        } else {
            x = along;
            z = lane;
        }
        /* corpo + cabeca */
        emit_box(batch, vp, cam_pos, x, 0.0f, z, 0.28f, 1.25f,
                 col[0], col[1], col[2]);
        emit_box(batch, vp, cam_pos, x, 1.25f, z, 0.2f, 0.45f,
                 232, 190, 160);
    }
    /* Veiculo: circuito retangular ao redor da praca. */
    {
        float perimeter = 2.0f * (64.0f + 48.0f);
        float d = fmodf(t * 9.0f, perimeter);
        float x, z, heading;
        if (d < 64.0f) {
            x = -32.0f + d; z = -24.0f; heading = 0.0f;
        } else if (d < 64.0f + 48.0f) {
            x = 32.0f; z = -24.0f + (d - 64.0f); heading = 1.0f;
        } else if (d < 128.0f + 48.0f) {
            x = 32.0f - (d - 112.0f); z = 24.0f; heading = 0.0f;
        } else {
            x = -32.0f; z = 24.0f - (d - 176.0f); heading = 1.0f;
        }
        (void)heading;
        emit_box(batch, vp, cam_pos, x, 0.25f, z, 1.0f, 0.75f,
                 200, 60, 60);
        emit_box(batch, vp, cam_pos, x, 1.0f, z, 0.8f, 0.6f,
                 40, 50, 70);
    }
}

static void emit_world(batch_t *batch, const mge_mat4 *vp,
                       const mge_world_grid *grid, mge_vec3 cam_pos)
{
    static const unsigned char palette[5][3] = {
        {150, 120, 90}, {110, 130, 160}, {170, 100, 80},
        {120, 160, 120}, {160, 150, 110}
    };
    int ccx, ccz, dx, dz;
    mge_chunk_coords(grid, cam_pos.x, cam_pos.z, &ccx, &ccz);
    for (dz = -3; dz <= 3; dz++) {
        for (dx = -3; dx <= 3; dx++) {
            int cx = ccx + dx, cz = ccz + dz;
            float ox = cx * CHUNK_SIZE, oz = cz * CHUNK_SIZE;
            int loaded = chunk_is_loaded(cx, cz);
            mge_lod lod = mge_chunk_lod(grid, cx, cz, cam_pos);
            unsigned char gr, gg, gb;
            emit_vertex tri[3];
            int i, buildings;

            if (lod == MGE_LOD_HIDDEN) {
                continue;
            }
            if (!loaded) {
                gr = 30; gg = 34; gb = 52; /* ainda "carregando" */
            } else if ((cx + cz) & 1) {
                gr = 44; gg = 60; gb = 44;
            } else {
                gr = 38; gg = 52; gb = 38;
            }
            tri[0] = ev(ox, 0, oz, 0, 0, gr, gg, gb);
            tri[1] = ev(ox + CHUNK_SIZE, 0, oz, 0, 0, gr, gg, gb);
            tri[2] = ev(ox + CHUNK_SIZE, 0, oz + CHUNK_SIZE, 0, 0,
                        gr, gg, gb);
            batch_triangle(batch, vp, cam_pos, tri);
            tri[0] = ev(ox, 0, oz, 0, 0, gr, gg, gb);
            tri[1] = ev(ox + CHUNK_SIZE, 0, oz + CHUNK_SIZE, 0, 0,
                        gr, gg, gb);
            tri[2] = ev(ox, 0, oz + CHUNK_SIZE, 0, 0, gr, gg, gb);
            batch_triangle(batch, vp, cam_pos, tri);

            if (!loaded) {
                continue;
            }
            buildings = (lod == MGE_LOD_DETAIL) ? 4 : 1;
            for (i = 0; i < buildings; i++) {
                float bx, bz, half, height;
                const unsigned char *col =
                    palette[chunk_hash(cx, cz, i + 40) % 5];
                if (!building_params(cx, cz, i, buildings == 4,
                                     &bx, &bz, &half, &height)) {
                    continue; /* praca livre para o cubo */
                }
                emit_box(batch, vp, cam_pos, bx, 0.0f, bz, half, height,
                         col[0], col[1], col[2]);
            }
        }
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
        fog = mge_fog_factor(dist, 18.0f, 68.0f);
        mge_fog_apply(&r, &g, &b, fog, FOG_R, FOG_G, FOG_B);

        stq->f[0] = v.u / w;
        stq->f[1] = v.v / w;
        stq->f[2] = 1.0f / w;
        stq->f[3] = 0.0f;
        rgba->f[0] = (float)r;
        rgba->f[1] = (float)g;
        rgba->f[2] = (float)b;
        rgba->f[3] = 128.0f;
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

/* ---- Audio: audsrv embutido + tom do mixer do nucleo ---- */
static void audio_play_tone(void)
{
    int bytes = TONE_FRAMES * 2 * (int)sizeof(short);
    if (!audio_ready) {
        return;
    }
    if (audsrv_available() >= bytes) {
        audsrv_play_audio((const char *)tone_stereo, bytes);
    }
}

static void audio_init_best_effort(void)
{
    audsrv_fmt_t format;
    mge_audio_mixer mixer;
    int mod_res = 0;
    int i;

    /* Tom seno 440 Hz com envelope, misturado pelo nucleo. */
    for (i = 0; i < TONE_FRAMES; i++) {
        float t = (float)i / (float)TONE_RATE;
        float envelope = 1.0f - (float)i / (float)TONE_FRAMES;
        tone_source[i] = (short)(sinf(6.2831853f * 440.0f * t) *
                                 envelope * 12000.0f);
    }
    mge_audio_mixer_init(&mixer);
    mge_audio_play(&mixer, tone_source, TONE_FRAMES, 0.9f, 0.0f, 0);
    mge_audio_mix(&mixer, tone_stereo, TONE_FRAMES);

    SifLoadModule("rom0:LIBSD", 0, NULL);
    if (SifExecModuleBuffer(_binary_audsrv_irx_start,
                            (u32)(_binary_audsrv_irx_end -
                                  _binary_audsrv_irx_start),
                            0, NULL, &mod_res) < 0) {
        audio_ready = 0;
        return;
    }
    if (audsrv_init() != AUDSRV_ERR_NOERROR) {
        audio_ready = 0;
        return;
    }
    format.freq = TONE_RATE;
    format.bits = 16;
    format.channels = 2;
    if (audsrv_set_format(&format) != AUDSRV_ERR_NOERROR) {
        audio_ready = 0;
        return;
    }
    audsrv_set_volume(70);
    audio_ready = 1;
    audio_play_tone(); /* beep de prova no boot */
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
    mge_vec3 cam_pos = mge_vec3_make(0.0f, 3.0f, 14.0f);
    float yaw = 0.0f, pitch = -0.08f;
    float angle_y = 0.0f, angle_x = 0.4f, speed = 0.02f;
    int current = 0;
    int overlay_on = 1;
    unsigned short prev_btns = 0xFFFF;
    u32 last_ticks, fps_ticks;
    int fps_frames = 0;
    float fps = 0.0f, work_ms = 0.0f, elapsed = 0.0f;

    dma_channel_initialize(DMA_CHANNEL_GIF, NULL, 0);
    dma_channel_fast_waits(DMA_CHANNEL_GIF);
    dma_channel_initialize(DMA_CHANNEL_VIF1, NULL, 0);
    dma_channel_fast_waits(DMA_CHANNEL_VIF1);

    init_gs();
    upload_texture();
    init_pad();
    vu1_upload_program();
    try_load_chunk_file();
    audio_init_best_effort();
    mge_mesh_make_cube(&cube, 2.0f);
    mge_mesh_make_cylinder(&tower, 2.2f, 14.0f, 12, 190, 190, 210);
    mge_stream_init(&stream_queue);
    mge_profiler_init(&profiler);
    mge_hud_layout_compute(SCREEN_W, SCREEN_H, &hud);

    grid.chunk_size = CHUNK_SIZE;
    grid.detail_radius = 36.0f;
    grid.simple_radius = 72.0f;

    prim_tex.type = PRIM_TRIANGLE;
    prim_tex.shading = PRIM_SHADE_GOURAUD;
    prim_tex.mapping = DRAW_ENABLE;
    prim_tex.fogging = DRAW_DISABLE;
    prim_tex.blending = DRAW_DISABLE;
    prim_tex.antialiasing = DRAW_ENABLE;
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
        u32 frame_start = cpu_ticks();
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
                if (lx > -0.2f && lx < 0.2f) lx = 0.0f;
                if (ly > -0.2f && ly < 0.2f) ly = 0.0f;
                if (rx > -0.2f && rx < 0.2f) rx = 0.0f;
                if (ry > -0.2f && ry < 0.2f) ry = 0.0f;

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

                if (edge & PAD_TRIANGLE) {
                    speed = (speed == 0.0f) ? 0.02f : 0.0f;
                }
                if (edge & PAD_CROSS) {
                    save_to_memory_card(angle_y);
                }
                if (edge & PAD_CIRCLE) {
                    audio_play_tone();
                }
                if (edge & PAD_SQUARE) {
                    vu_enabled = !vu_enabled;
                }
                if (edge & PAD_START) {
                    cam_pos = mge_vec3_make(0.0f, 3.0f, 14.0f);
                    yaw = 0.0f;
                    pitch = -0.08f;
                }
                if (edge & PAD_SELECT) {
                    overlay_on = !overlay_on;
                }
                prev_btns = buttons.btns;
            }
        }
        cam_pos = mge_vec3_add(cam_pos, mge_vec3_scale(velocity, dt));
        if (cam_pos.y < 1.0f) cam_pos.y = 1.0f;
        if (cam_pos.y > 30.0f) cam_pos.y = 30.0f;
        if (cam_pos.x > 200.0f) cam_pos.x = 200.0f;
        if (cam_pos.x < -200.0f) cam_pos.x = -200.0f;
        if (cam_pos.z > 200.0f) cam_pos.z = 200.0f;
        if (cam_pos.z < -200.0f) cam_pos.z = -200.0f;

        elapsed += dt;
        collide_camera(&grid, &cam_pos);
        streaming_update(&grid, cam_pos, velocity);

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

        translate = mge_mat4_identity();
        translate.m[12] = 0.0f;
        translate.m[13] = 2.2f;
        translate.m[14] = 0.0f;
        {
            mge_mat4 rot = rotation_yx(angle_y, angle_x);
            model = mge_mat4_multiply(&translate, &rot);
        }
        mvp = mge_mat4_multiply(&vp, &model);

        clut.address = 0;
        clut.psm = 0;
        clut.storage_mode = CLUT_STORAGE_MODE1;
        clut.start = 0;
        clut.load_method = CLUT_NO_LOAD;

        /* Pacote A (GIF): ambiente, clear, mundo e chunk. O cubo
         * texturizado entra depois pelo VU1 (ou aqui, no fallback
         * forcado com Quadrado / VU indisponivel). */
        t0 = cpu_ticks();
        q = packet->data;
        q = draw_setup_environment(q, 0, &frame[current], &zbuffer);
        q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
        q = draw_texturebuffer(q, 0, &texture, &clut);
        q = draw_disable_tests(q, 0, &zbuffer);
        q = draw_clear(q, 0, GS_OX, GS_OY, SCREEN_W, SCREEN_H,
                       FOG_R, FOG_G, FOG_B);
        q = draw_enable_tests(q, 0, &zbuffer);

        q = draw_prim_start(q, 0, &prim_flat, &prim_color);
        batch.slots = (unsigned long long *)q;
        batch.count = 0;
        batch.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
        if (batch.limit > 9000) batch.limit = 9000; /* reserva p/ texturizado */
        batch.textured = 0;
        emit_world(&batch, &vp, &grid, cam_pos);
        emit_entities(&batch, &vp, cam_pos, elapsed);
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
            cpu_draw_mesh(&batch, &tower, &vp, &tower_model, cam_pos);
        }
        if (!vu_ready || !vu_enabled) {
            cpu_draw_mesh(&batch, &cube, &vp, &model, cam_pos);
            vu_used = 0;
        }
        q += (batch.count + 1) / 2;
        q = draw_prim_end(q, 3, DRAW_STQ2_REGLIST);
        q = draw_finish(q);

        dma_wait_fast();
        dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                q - packet->data, 0, 0);
        draw_wait_finish();
        mge_profiler_record(&profiler, "world",
                            ticks_to_ms(cpu_ticks() - t0));

        /* Cubo pelo VU1 (com fallback CPU se ele recusar). */
        t0 = cpu_ticks();
        vu_used = 0;
        if (vu_ready && vu_enabled) {
            if (vu1_draw_cube(&cube, &mvp, &model, cam_pos)) {
                vu_used = 1;
            } else {
                q = packet->data;
                q = draw_setup_environment(q, 0, &frame[current],
                                           &zbuffer);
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
            q = draw_setup_environment(q, 0, &frame[current], &zbuffer);
            q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
            q = draw_disable_tests(q, 0, &zbuffer);
            q = draw_prim_start(q, 0, &prim_sprite, &prim_color);
            sprites.slots = (unsigned long long *)q;
            sprites.count = 0;
            sprites.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
            if (sprites.limit > BATCH_MAX_SLOTS) sprites.limit = BATCH_MAX_SLOTS;

            sprite_rect(&sprites, 6, 6, 336, 58, 8, 10, 18);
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

            /* Barra de orcamento de frame (layout do nucleo). */
            bar_area.x = 6;
            bar_area.y = 68;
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
