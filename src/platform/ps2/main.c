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
 *     proprio REBIRTH (rebirth_vu1.vsm) enviado ao VU1 no boot via VIF1;
 *     a cada frame o EE manda matriz MVP + vertices e o VU1
 *     transforma, divide, mapeia e dispara o GIF (XGKICK).
 *     Fallback CPU automatico se o upload falhar, se algum vertice
 *     ficar atras da camera, ou se o jogador desligar (Quadrado).
 *   - Chunk real .mgck (melhor esforco): tenta abrir chunk0.mgck
 *     em host:/mass:/relativo, valida com mge_chunk_deserialize e
 *     desenha; se nao achar/validar, fica so a cena procedural.
 *     Alvo: ISO via OPL como disco normal; streaming le de
 *     cdrom0: como jogo comercial (sem share de rede). host:/mass:
 *     sao so fallback de desenvolvimento. Status na tela.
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
 * Prova pendente: rodar a ISO no ARMSX2/OPL (Maicon).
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

#include "mgeps2/animation.h"
#include "mgeps2/batch_capacity.h"
#include "mgeps2/audio.h"
#include "mgeps2/character.h"
#include "mgeps2/camera.h"
#include "mgeps2/clip.h"
#include "mgeps2/disc_stream.h"
#include "mgeps2/fx.h"
#include "mgeps2/sky.h"
#include "mgeps2/terrain.h"
#include "mgeps2/chunk.h"
#include "mgeps2/chunk_io.h"
#include "mgeps2/collision.h"
#include "mgeps2/hud.h"
#include "mgeps2/mesh.h"
#include "mgeps2/mgtx.h"
#include "mgeps2/texquant.h"
#include "mgeps2/profiler.h"
#include "mgeps2/quality_governor.h"
#include "mgeps2/race.h"
#include "mgeps2/save.h"
#include "mgeps2/stream.h"
#include "mgeps2/vehicle.h"

/* 640x448: largura padrao dos samples do PS2SDK (cube/teapot/
 * texture usam 640). Com 512 o CRTC do ARMSX2 ficou em NTSC
 * 640x448 e nada apresentou (log 2026-12-30, ELF rodando a
 * 59 fps com tela preta): alinhar framebuffer e display. */
#define SCREEN_W 640
#define SCREEN_H 448 /* NTSC real; 512 desperdicava ~491KB VRAM (ULTIMATE) */
#define TEX_SIZE 128
/* Origem do sistema de coordenadas do GS (centro em 2048,2048). */
#define GS_OX (2048.0f - SCREEN_W / 2.0f)
#define GS_OY (2048.0f - SCREEN_H / 2.0f)
/* Golden hour: fog pessego casando com o horizonte do ceu.
 * Sistema de luz da engine: sol baixo quente de um lado, faces
 * opostas frias (ver tint por face em emit_box), sombra assada
 * longa projetada no chao e oclusao na base (vitrine escura). */
#define FOG_R 192
#define FOG_G 206
#define FOG_B 218
/* Direcao unica PARA o sol: Gouraud CPU/VU1, projecao de sombra
 * e reflexo especular leem daqui (antes cada sistema repetia os
 * numeros e podia divergir). */
#define SUN_DIR_X 0.65f
#define SUN_DIR_Y 0.60f
#define SUN_DIR_Z 0.47f
#define CHUNK_SIZE 16.0f
#define MAX_LOADED_CHUNKS 160
#define PACKET_QWORDS 16384
#define BATCH_MAX_SLOTS 24000 /* limite de HUD/sprites */
#define GROUND_CPU_SLOTS 96000
#define ROAD_CPU_SLOTS 24000
#define BUILD_CPU_SLOTS 88000
#define FLAT_CPU_SLOTS 120000
#define ENV_CPU_SLOTS 12000
#define ALPHA_CPU_SLOTS 20000
#define SHADOW_CPU_SLOTS 12000
#define GLOW_CPU_SLOTS 16000
/* GIF DMA REF QWC is a 16-bit field. Keep every collector below
 * that hardware ceiling even when capacities are enlarged. */
#if ((GROUND_CPU_SLOTS + 1) / 2 > 0xFFFF) || \
    ((ROAD_CPU_SLOTS + 1) / 2 > 0xFFFF) || \
    ((BUILD_CPU_SLOTS + 1) / 2 > 0xFFFF) || \
    ((FLAT_CPU_SLOTS + 1) / 2 > 0xFFFF) || \
    ((ENV_CPU_SLOTS + 1) / 2 > 0xFFFF) || \
    ((ALPHA_CPU_SLOTS + 1) / 2 > 0xFFFF) || \
    ((SHADOW_CPU_SLOTS + 1) / 2 > 0xFFFF) || \
    ((GLOW_CPU_SLOTS + 1) / 2 > 0xFFFF)
#error "Renderer CPU slot capacity exceeds GIF DMA REF QWC"
#endif

static framebuffer_t frame[2];
static zbuffer_t zbuffer;
static texbuffer_t texture;      /* fachada 4bpp */
static texbuffer_t tex_asphalt;  /* asfalto RGBA32 */
static texbuffer_t tex_ground;   /* grama/calcada RGBA32 */
static texbuffer_t tex_env;      /* envmap compartilhado 128 RGBA32 */
static mipmap_t mip_asphalt;     /* niveis 64/32/16 do asfalto */
static mipmap_t mip_ground;      /* niveis 64/32/16 da grama */
static mipmap_t mip2_asphalt;    /* niveis 8/4 (MXL5) */
static mipmap_t mip2_ground;
/* Enderecos VRAM em bytes p/ upload; mipmap_t guarda TBP (>>6),
 * que e o que draw_mipmap1 escreve cru no MIPTBP1 (conferido no
 * disassembly da libdraw: address & 0x3fff, sem shift). Guardar o
 * endereco em bytes ali fazia o GS amostrar VRAM errada (rua verde). */
static int mip_vram[2][5];
static mipmap_t mip_facade;      /* fachada 4bpp, niveis 64/32/16 */
static mipmap_t mip2_facade;     /* fachada niveis 8/4 (MXL5) */
static int mip_facade_vram[5];
static unsigned char tex_pixels[TEX_SIZE * TEX_SIZE * 4]
    __attribute__((aligned(64)));
static char pad_area[256] __attribute__((aligned(64)));
static int pad_ready = 0;

/* ---- VU1 ---- */
extern u32 mge_vu1_world_start __attribute__((section(".vutext")));
extern u32 mge_vu1_world_end __attribute__((section(".vutext")));
#define VU_WORLD_MAX_VERTS 163 /* entrada 22q const + 163*3q, saida 512 */
#define VU_INPUT_QWORDS (22 + VU_WORLD_MAX_VERTS * 3)
typedef union {
    float f[4];
    u32 u[4];
    u64 d[2];
} vu_qword;
static vu_qword vu_input[2][VU_INPUT_QWORDS] __attribute__((aligned(64)));
static packet2_t *vu_packet[2] = {NULL, NULL};
static int vu_stage = 0; /* double-buffer EE staging */
static int vu_inflight = 0;
static int vu_ready = 0;    /* microprograma enviado ao VU1 */
static int vu_enabled = 1;  /* debug: Select+Quadrado alterna */
static int vu_used = 0;     /* ultimo frame desenhou pelo VU1 */
static long vu_frames = 0;  /* frames do cubo pelo VU1 (diag) */
static long cpu_frames = 0; /* frames do cubo pela CPU (diag) */
static long vu_reject = 0;  /* triangulos near/far no clipping CPU */
static int vu_world_enabled = 0;
static int pending_gs = 0; /* passe GS sem FINISH aguardando */ /* geometria opaca pelo VU1 neste frame */
static int vu_world_verts = 0;   /* vertices VU1 do ultimo frame */
static int vu_world_tris = 0;    /* triangulos VU1 do ultimo frame */
static int vu_cpu_clip_tris = 0; /* fallback clipping CPU no frame */
static int batch_drop_tris = 0; /* overflow/clip: nunca silencioso */
/* Fase 2 EE x VU: onde cada triangulo de lista pagou guarda.
 * SKP = skip-guard por objeto (sem vu0_clip3), GRD = guarda
 * por triangulo no EE, CPU = caiu p/ caminho CPU. Soma dos
 * tres = tris de lista submetidos; meta e GRD+CPU -> SKP/VU. */
static int fase2_skip_tris = 0;
static int fase2_guard_tris = 0;
static int fase2_cpu_tris = 0;
static int fase2_vu_batches = 0; /* lotes VU1 enviados/frame */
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
static const char *save_status = "SAV -";
static int disc_ready_count;
static int disc_valid_count;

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
/* Frame pacing: p95 dos ultimos 120 frames (nao media).
 * OPT30: histograma de bins de 0,5 ms (0..100 ms + overflow)
 * com janela deslizante O(1) por frame; o p95 e recalculado
 * a cada 15 frames varrendo 201 bins. Antes: copia + insertion
 * sort de 120 floats TODO frame no EE so p/ alimentar o HUD. */
#define FRAME_MS_BINS 201 /* 200 bins de 0,5 ms + overflow */
static unsigned char frame_ms_ring[120]; /* bin de cada frame */
static unsigned short frame_ms_hist[FRAME_MS_BINS];
static int frame_ms_idx, frame_ms_n, frame_ms_since_calc;
static float frame_ms_p95;
static void frame_ms_push(float ms)
{
    int bin = (int)(ms * 2.0f);
    if (bin < 0) bin = 0;
    if (bin >= FRAME_MS_BINS) bin = FRAME_MS_BINS - 1;
    if (frame_ms_n == 120)
        frame_ms_hist[frame_ms_ring[frame_ms_idx]]--;
    else
        frame_ms_n++;
    frame_ms_ring[frame_ms_idx] = (unsigned char)bin;
    frame_ms_hist[bin]++;
    frame_ms_idx = (frame_ms_idx + 1) % 120;
    if (++frame_ms_since_calc < 15 && frame_ms_n >= 15) return;
    frame_ms_since_calc = 0;
    {
        int rank = (frame_ms_n * 95) / 100;
        int acc = 0, b;
        if (rank >= frame_ms_n) rank = frame_ms_n - 1;
        for (b = 0; b < FRAME_MS_BINS; b++) {
            acc += frame_ms_hist[b];
            if (acc > rank) break;
        }
        if (b >= FRAME_MS_BINS) b = FRAME_MS_BINS - 1;
        frame_ms_p95 = b * 0.5f + 0.25f; /* centro do bin */
    }
}

/* ---- Frustum culling (planos da view-projection do frame) ---- */
static mge_plane frustum_planes[6];
static int frustum_draw_count = 0; /* predios desenhados no frame */
static int frustum_cull_count = 0; /* predios cortados no frame */

/* ---- Veiculo: circuito automatico ate ser dirigido 1 vez ---- */
static mge_vehicle vehicle;
static int vehicle_driving = 0;    /* comeca a pe, 3a pessoa */
static int vehicle_ever_driven = 0;
static int demo_active = 0;  /* piloto automatico ate o 1o input */
static int manual_seen = 0;
static mge_race race;        /* checkpoints/volta/contagem */
/* Jogador a pe (pacote animation+character do nucleo): esqueleto
 * de caminhada mge_walk_pose + controlador com gravidade/pulo. */
static mge_character player;
static float player_heading = 1.5707963f;
static float player_phase = 0.0f;
static float player_punch = 0.0f;
static int player_ready = 0;
static float player_move_x = 0.0f, player_move_z = 0.0f;
static int player_run = 0, player_jump = 0;
/* Menu Start + configuracoes */
static int menu_open = 0, menu_cat = 0, menu_item = 0;
/* REBIRTH compatibilidade primeiro (Maicon 2026-12-31 12:08):
 * sombras e efeitos nao essenciais DESLIGADOS, foco total em
 * equivalencia CPUxVU1 no mundo aberto. Beleza/suavidade/
 * desempenho depois, efeitos voltam um por um provados. */
static int cfg_effects = 0;
static int cfg_fps_cap = 60;     /* alvo padrao: 60 Hz (um vsync por frame) */
static int cfg_shadows = 0;      /* desativadas por padrao: estabilidade/EE budget */
/* Menu inicial TESTE/JOGAR (Maicon 2026-12-31 12:34): toda
 * build abre no menu; TESTE = laboratorio deterministico do
 * agente (cenas CPUxVU1 + marcador), JOGAR = jogavel normal
 * (controle/audio, sem marcador). Uma build p/ os dois. */
static int app_mode = 0; /* 0 menu, 1 teste, 2 jogar */
static long teste_frame = 0;
static char menu_msg[40] = "";
static int demo_wp = 0;      /* esquina alvo do piloto demo */
static float go_flash = 0.0f;
static float cp_flash = 0.0f;
static float crash_cooldown = 0.0f;
static float ped_hit_cooldown = 0.0f;
static void audio_crash(float strength);
static long vu0_ops = 0;
static mge_quality_governor quality_gov; /* freak: governador */
static int quality_level = 0;
/* VU0 em macromode (COP2 do EE): produto escalar 3D usado nas
 * distancias do demo/cones. Provado pelo contador VU0 no overlay
 * e pelo comportamento (demo completa voltas usando o resultado). */
static float vu0_dot3(float ax, float ay, float az,
                      float bx, float by, float bz)
{
    static float va[4] __attribute__((aligned(16)));
    static float vb[4] __attribute__((aligned(16)));
    float out;
    va[0] = ax; va[1] = ay; va[2] = az; va[3] = 0.0f;
    vb[0] = bx; vb[1] = by; vb[2] = bz; vb[3] = 0.0f;
    __asm__ volatile(
        "lqc2 $vf1, 0(%1)\n"
        "lqc2 $vf2, 0(%2)\n"
        "vmul.xyzw $vf3, $vf1, $vf2\n"
        "vaddy.x $vf3, $vf3, $vf3y\n"
        "vaddz.x $vf3, $vf3, $vf3z\n"
        "qmfc2 %0, $vf3\n"
        : "=r"(out) : "r"(va), "r"(vb) : "memory");
    vu0_ops++;
    return out;
}
/* VU0 dinamico (conceito freak, codigo proprio): transforma
 * os 3 vertices do triangulo p/ clip no COP2, tirando a
 * guarda de near/borda do EE escalar. Colunas da VP em
 * vf4..vf7, posicao em vf8 (w=1). */
static void vu0_clip3(const float *m, const mge_vec3 p[3],
                      float cx[3], float cy[3], float cz[3],
                      float cw[3])
{
    static float cols[16] __attribute__((aligned(16)));
    static float pos[12] __attribute__((aligned(16)));
    static float outv[12] __attribute__((aligned(16)));
    int i, k;
    for (k = 0; k < 16; k++) cols[k] = m[k];
    for (i = 0; i < 3; i++) {
        pos[i*4+0]=p[i].x; pos[i*4+1]=p[i].y;
        pos[i*4+2]=p[i].z; pos[i*4+3]=1.0f;
    }
    /* graphics_5 planosVU: as colunas da VP entram no VU0 UMA
     * vez por triangulo (antes recarregava vf4-vf7 a cada
     * vertice: 12 lqc2 + 3 sqc2 separados por triangulo). */
    __asm__ volatile(
        "lqc2 $vf4, 0(%1)\n" "lqc2 $vf5, 16(%1)\n"
        "lqc2 $vf6, 32(%1)\n" "lqc2 $vf7, 48(%1)\n"
        "lqc2 $vf8, 0(%2)\n"
        "vmulax.xyzw $ACC, $vf4, $vf8x\n"
        "vmadday.xyzw $ACC, $vf5, $vf8y\n"
        "vmaddaz.xyzw $ACC, $vf6, $vf8z\n"
        "vmaddw.xyzw $vf9, $vf7, $vf8w\n"
        "sqc2 $vf9, 0(%0)\n"
        "lqc2 $vf8, 16(%2)\n"
        "vmulax.xyzw $ACC, $vf4, $vf8x\n"
        "vmadday.xyzw $ACC, $vf5, $vf8y\n"
        "vmaddaz.xyzw $ACC, $vf6, $vf8z\n"
        "vmaddw.xyzw $vf9, $vf7, $vf8w\n"
        "sqc2 $vf9, 16(%0)\n"
        "lqc2 $vf8, 32(%2)\n"
        "vmulax.xyzw $ACC, $vf4, $vf8x\n"
        "vmadday.xyzw $ACC, $vf5, $vf8y\n"
        "vmaddaz.xyzw $ACC, $vf6, $vf8z\n"
        "vmaddw.xyzw $vf9, $vf7, $vf8w\n"
        "sqc2 $vf9, 32(%0)\n"
        : : "r"(outv), "r"(cols), "r"(pos) : "memory");
    for (i = 0; i < 3; i++) {
        cx[i]=outv[i*4+0]; cy[i]=outv[i*4+1];
        cz[i]=outv[i*4+2]; cw[i]=outv[i*4+3];
    }
    vu0_ops += 3;
}
static void audio_beep(int hz);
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

/* Cones destrutiveis do circuito: derrubar voa com fisica arcade
 * e renasce depois de alguns segundos. */
#define CONE_COUNT 16
typedef struct {
    float x, y, z;       /* posicao atual */
    float hx, hz;        /* posicao de origem (renascimento) */
    float vx, vy, vz;    /* velocidade quando voando */
    float angle;         /* tombamento visual */
    float timer;         /* tempo caido ate renascer */
    int state;           /* 0 em pe, 1 voando/caido */
} cone_t;
static cone_t cones[CONE_COUNT];
static int cones_hit = 0;

static void cones_init(void)
{
    int i;
    cones_hit = 0;
    for (i = 0; i < CONE_COUNT; i++) {
        int side = i / 4;
        float along = -24.0f + (float)(i % 4) * 16.0f;
        float off = (i % 4 == 2) ? 0.0f : ((i & 1) ? 2.2f : -2.2f);
        float x, z;
        if (side == 0) { x = along; z = -32.0f + off; }
        else if (side == 1) { x = 32.0f + off; z = along; }
        else if (side == 2) { x = -along; z = 32.0f + off; }
        else { x = -32.0f + off; z = -along; }
        cones[i].hx = cones[i].x = x;
        cones[i].hz = cones[i].z = z;
        cones[i].y = 0.0f;
        cones[i].vx = cones[i].vy = cones[i].vz = 0.0f;
        cones[i].angle = 0.0f;
        cones[i].timer = 0.0f;
        cones[i].state = 0;
    }
}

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

static int vram_oom = 0; /* alocacao VRAM falhou: visivel no HUD */
static int vram_alloc_checked(int w, int h, int psm, int align)
{
    int addr = graph_vram_allocate(w, h, psm, align);
    if (addr < 0 || addr >= 4 * 1024 * 1024) {
        vram_oom = 1;
        return 0;
    }
    return addr;
}

static void init_gs(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        frame[i].width = SCREEN_W;
        frame[i].height = SCREEN_H;
        frame[i].mask = 0;
        frame[i].psm = GS_PSM_32;
        frame[i].address = vram_alloc_checked(frame[i].width,
                                               frame[i].height,
                                               frame[i].psm,
                                               GRAPH_ALIGN_PAGE);
    }

    zbuffer.enable = DRAW_ENABLE;
    zbuffer.mask = 0;
    zbuffer.method = ZTEST_METHOD_GREATER_EQUAL;
    zbuffer.zsm = GS_ZBUF_24; /* layout comercial BLACK/GH3 */
    zbuffer.address = vram_alloc_checked(SCREEN_W, SCREEN_H,
                                          zbuffer.zsm, GRAPH_ALIGN_PAGE);

    {
        /* Fachada PSMT4 por ultimo: o transfer dela escreve alem
         * da reserva e sobrescrevia asfalto/grama (rua com janela,
         * prova print ultimate5; PSM_4/8 alocam 0 no allocator). */
        texbuffer_t *texs[4] = {&tex_asphalt, &tex_ground,
                                &tex_env, &texture};
        int t;
        for (t = 0; t < 4; t++) {
            /* Fachada e 4bpp: aloca o tamanho real (economia de
             * VRAM p/ as texturas 128 RGBA32 + envmap). */
            texs[t]->address = vram_alloc_checked(
                TEX_SIZE, TEX_SIZE, GS_PSM_32, /* reserva real p/ todas */
                GRAPH_ALIGN_BLOCK);
            texs[t]->width = TEX_SIZE;
            texs[t]->psm = GS_PSM_32;
            texs[t]->info.width = draw_log2(TEX_SIZE);
            texs[t]->info.height = draw_log2(TEX_SIZE);
            texs[t]->info.components = TEXTURE_COMPONENTS_RGBA;
            texs[t]->info.function = TEXTURE_FUNCTION_MODULATE;
        }
    }

    {
        mipmap_t *mip_ptrs[2] = {&mip_asphalt, &mip_ground};
        mipmap_t *mip2_ptrs[2] = {&mip2_asphalt, &mip2_ground};
        static const int mip_sizes[5] = {64, 32, 16, 8, 4};
        int t, level;
        for (t = 0; t < 2; t++) {
            int *addrs[5] = {&mip_ptrs[t]->address1,
                             &mip_ptrs[t]->address2,
                             &mip_ptrs[t]->address3,
                             &mip2_ptrs[t]->address1,
                             &mip2_ptrs[t]->address2};
            for (level = 0; level < 5; level++) {
                mip_vram[t][level] = vram_alloc_checked(
                    mip_sizes[level], mip_sizes[level],
                    GS_PSM_32, GRAPH_ALIGN_PAGE);
                *addrs[level] = mip_vram[t][level] >> 6; /* TBP */
            }
            mip_ptrs[t]->width1 = 1; /* TBW: unidades de 64 px */
            mip_ptrs[t]->width2 = 1;
            mip_ptrs[t]->width3 = 1;
            mip2_ptrs[t]->width1 = 1;
            mip2_ptrs[t]->width2 = 1;
            mip2_ptrs[t]->width3 = 1;
        }
        {
            int *addrs[5] = {&mip_facade.address1,
                             &mip_facade.address2,
                             &mip_facade.address3,
                             &mip2_facade.address1,
                             &mip2_facade.address2};
            for (level = 0; level < 5; level++) {
                mip_facade_vram[level] = vram_alloc_checked(
                    mip_sizes[level], mip_sizes[level],
                    GS_PSM_32, GRAPH_ALIGN_PAGE); /* idem: reserva real */
                *addrs[level] = mip_facade_vram[level] >> 6;
            }
            mip_facade.width1 = 1;
            mip_facade.width2 = 1;
            mip_facade.width3 = 1;
            mip2_facade.width1 = 1;
            mip2_facade.width2 = 1;
            mip2_facade.width3 = 1;
        }
    }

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
    packet_t *packet = packet_init(8192, PACKET_NORMAL);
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
                int base = 122 + ((cx * 7 + cy * 13) % 3) * 5; /* 0300 parede uniforme, sem xadrez */
                int r = base, g = base, b = base;
                if (ly < 2) {
                    r = g = b = 78; /* banda de andar */
                } else if (lx < 2) {
                    r = g = b = 104; /* junta vertical sutil */
                } else if (lx >= 5 && lx <= 11 && ly >= 4 && ly <= 11) {
                    int lit = (cx * 3 + cy * 5) % 9;
                    if (lit == 0) {
                        r = 196; g = 168; b = 112; /* janela acesa rara */
                    } else if (lit == 4) {
                        r = 88; g = 108; b = 130; /* vidro ceu */
                    } else if (lit == 7) {
                        r = 44; g = 54; b = 76; /* vidro escuro */
                    } else {
                        r = 48; g = 62; b = 82; /* vidro natural */
                    }
                    if (lx == 8) { r = 70; g = 72; b = 78; } /* caixilho */
                    if (ly == 11) { r = 168; g = 164; b = 156; } /* peitoril */
                } else if (ly == 14 && (cx + cy) % 3 == 0) {
                    r = g = b = 104; /* sombra de sacada/AC */
                } else if (lx == 3 && ly >= 5 && ly <= 11 &&
                           (cx * 5 + cy) % 4 == 0) {
                    r = 120; g = 116; b = 110; /* persiana lateral */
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
    /* Asfalto e grama/calcada: procedurais proprios (docs/ASSETS.md),
     * upload RGBA32 direto; fachada segue 4bpp via .mgtx abaixo. */
    {
        int kind;
        for (kind = 0; kind < 2; kind++) {
            int tx, ty;
            packet_t *pk;
            qword_t *qq;
            texbuffer_t *dst = kind == 0 ? &tex_asphalt : &tex_ground;
            for (ty = 0; ty < TEX_SIZE; ty++) {
                for (tx = 0; tx < TEX_SIZE; tx++) {
                    unsigned int h = (unsigned int)tx * 374761393u +
                                     (unsigned int)ty * 668265263u;
                    unsigned int hc = (unsigned int)(tx / 4) * 2246822519u +
                                      (unsigned int)(ty / 4) * 3266489917u;
                    int n, coarse, r, g, b;
                    h = (h ^ (h >> 13)) * 1274126177u;
                    hc = (hc ^ (hc >> 15)) * 2654435761u;
                    n = (int)((h >> 16) & 31) - 16;
                    coarse = (int)((hc >> 16) & 15) - 8;
                    if (kind == 0) {
                        /* Asfalto urbano: cinza neutro mais escuro,
                         * granulado fino e variacao discreta. Evita
                         * pontos creme que pareciam riscos bege no piso. */
                        int v = 126 + n + coarse;
                        int dxo = tx - 42, dyo = (ty - 90) * 2;
                        if (dxo * dxo + dyo * dyo < 520) v -= 14;
                        if (tx >= 74 && tx < 112 && ty >= 14 && ty < 46) {
                            v -= 7;
                            if (tx == 74 || tx == 111 ||
                                ty == 14 || ty == 45) v -= 18;
                        }
                        if (((h >> 24) & 63) == 0) v += 22; /* agregado */
                        if (((h >> 24) & 63) == 32) v -= 18;
                        {
                            int crack_x = 18 + ty / 3 + ((ty / 9) % 5);
                            if (tx == crack_x || tx == crack_x + 1)
                                v -= 16;
                        }
                        if (tx % 64 == 0 || ty % 64 == 0) v -= 12;
                        /* Mancha umida: brilho sutil (reflexo
                         * barato sem passe novo). */
                        {
                            int wx = tx - 96, wy = (ty - 34) * 2;
                            if (wx * wx + wy * wy < 700) v += 10;
                        }
                        if (v < 88) v = 88;
                        if (v > 166) v = 166;
                        r = v - 2; g = v; b = v + 2;
                    } else {
                        /* Calcada/grama 128: placas 32px com bevel
                         * (borda clara/escura), junta, sujeira e
                         * pontinhos de vegetacao. O tint do vertice
                         * decide grama verde x calcada bege. */
                        int v = 130 + n / 4 + coarse; /* 0300 grao fino, contraste baixo */
                        if (((h >> 24) & 15) == 0) v -= 16;
                        if (((h >> 24) & 31) == 16) v += 14;
                        if ((tx + ty * 3) % 47 == 0) v -= 18; /* veio */
                        r = v; g = v; b = v - 4; /* tint do vertice manda: grama/calcada/terra */
                        if (((h >> 20) & 15) == 0) { /* sujeira na junta */
                            r = v - 26; g = v - 22; b = v - 30;
                        }
                        /* Placas 32px: junta escura + bevel claro. */
                        /* 0040: junta quase invisivel (placa
                         * virava xadrez na grama) */
                        if (tx % 32 < 2 || ty % 32 < 2) {
                            r -= 3; g -= 3; b -= 2;
                        } else if (tx % 32 == 2 || ty % 32 == 2) {
                            r += 3; g += 3; b += 2;
                        }
                        if (((h >> 20) & 7) == 1) { /* grao claro */
                            r = v + 16; g = v + 16; b = v + 12;
                        }
                    }
                    if (r < 0) r = 0;
                    if (r > 255) r = 255;
                    if (g < 0) g = 0;
                    if (g > 255) g = 255;
                    if (b < 0) b = 0;
                    if (b > 255) b = 255;
                    tex_pixels[(ty * TEX_SIZE + tx) * 4 + 0] =
                        (unsigned char)r;
                    tex_pixels[(ty * TEX_SIZE + tx) * 4 + 1] =
                        (unsigned char)g;
                    tex_pixels[(ty * TEX_SIZE + tx) * 4 + 2] =
                        (unsigned char)b;
                    tex_pixels[(ty * TEX_SIZE + tx) * 4 + 3] = 255;
                }
            }
            pk = packet_init(8192, PACKET_NORMAL);
            if (pk != NULL) {
                static unsigned char mip_pixels[5][64 * 64 * 4]
                    __attribute__((aligned(64)));
                static unsigned char src_pixels[TEX_SIZE * TEX_SIZE * 4];
                int level, size;
                memcpy(src_pixels, tex_pixels, sizeof(src_pixels));
                qq = pk->data;
                qq = draw_texture_transfer(qq, tex_pixels, TEX_SIZE,
                                           TEX_SIZE, GS_PSM_32,
                                           dst->address, dst->width);
                /* Mipmap profundo MXL5: 64/32/16/8/4 por box
                 * filter (referencia comercial: linear-mip-linear). */
                for (level = 0, size = 64; level < 5;
                     level++, size /= 2) {
                    int mx, my, ch;
                    int addr = mip_vram[kind][level]; /* bytes */
                    for (my = 0; my < size; my++) {
                        for (mx = 0; mx < size; mx++) {
                            for (ch = 0; ch < 4; ch++) {
                                int s0 = src_pixels[((my * 2) * size * 2 +
                                                     mx * 2) * 4 + ch];
                                int s1 = src_pixels[((my * 2) * size * 2 +
                                                     mx * 2 + 1) * 4 + ch];
                                int s2 = src_pixels[(((my * 2 + 1) *
                                                      size * 2) +
                                                     mx * 2) * 4 + ch];
                                int s3 = src_pixels[(((my * 2 + 1) *
                                                      size * 2) +
                                                     mx * 2 + 1) * 4 + ch];
                                mip_pixels[level][(my * size + mx) * 4 + ch] =
                                    (unsigned char)((s0 + s1 + s2 + s3) / 4);
                            }
                        }
                    }
                    qq = draw_texture_transfer(qq, mip_pixels[level], size,
                                               size, GS_PSM_32,
                                               addr, size < 64 ? 64 : size); /* DBW min 64px */
                    memcpy(src_pixels, mip_pixels[level],
                           (size_t)size * size * 4);
                }
                qq = draw_texture_flush(qq);
                dma_channel_send_chain(DMA_CHANNEL_GIF, pk->data,
                                       qq - pk->data, 0, 0);
                dma_wait_fast();
                /* FINISH: tex_pixels/mip serao reutilizados; sem
                 * esperar o GS consumir, a ultima textura escrita
                 * (fachada) vencia em todas (rua com janela). */
                qq = pk->data;
                qq = draw_finish(qq);
                dma_channel_send_normal(DMA_CHANNEL_GIF, pk->data,
                                        qq - pk->data, 0, 0);
                dma_wait_fast();
                draw_wait_finish();
                packet_free(pk);
            }
        }
        /* Envmap compartilhado 128 (carro/vidro): ceu azul ->
         * horizonte pessego com blob do sol -> silhuetas escuras
         * de predios embaixo. Amostrado pela normal do vertice. */
        {
            int tx, ty;
            packet_t *pk = packet_init(8192, PACKET_NORMAL);
            for (ty = 0; ty < TEX_SIZE; ty++) {
                for (tx = 0; tx < TEX_SIZE; tx++) {
                    float t = (float)ty / (float)(TEX_SIZE - 1);
                    int r, g, b;
                    if (t < 0.58f) {
                        float e = t / 0.58f;
                        r = (int)(96 + (246 - 96) * e * e);
                        g = (int)(140 + (196 - 140) * e);
                        b = (int)(196 + (150 - 196) * e);
                    } else {
                        float e = (t - 0.58f) / 0.42f;
                        r = (int)(246 + (52 - 246) * e);
                        g = (int)(196 + (46 - 196) * e);
                        b = (int)(150 + (58 - 150) * e);
                    }
                    {
                        int dxs = tx - 92, dys = (ty - 70) * 2;
                        int d2 = dxs * dxs + dys * dys;
                        if (d2 < 900) {
                            int add = (900 - d2) / 6;
                            r += add; g += add * 3 / 4; b += add / 3;
                        }
                    }
                    {
                        unsigned int hb = (unsigned int)(tx / 14) *
                                          2246822519u;
                        int roof;
                        hb = (hb ^ (hb >> 15)) * 2654435761u;
                        roof = 84 + (int)((hb >> 16) % 26);
                        if (ty > roof) { r = 44; g = 48; b = 62; }
                        if (ty == roof) { r = 210; g = 160; b = 110; }
                    }
                    if (r > 255) r = 255;
                    if (g > 255) g = 255;
                    if (b > 255) b = 255;
                    tex_pixels[(ty * TEX_SIZE + tx) * 4 + 0] =
                        (unsigned char)r;
                    tex_pixels[(ty * TEX_SIZE + tx) * 4 + 1] =
                        (unsigned char)g;
                    tex_pixels[(ty * TEX_SIZE + tx) * 4 + 2] =
                        (unsigned char)b;
                    tex_pixels[(ty * TEX_SIZE + tx) * 4 + 3] = 255;
                }
            }
            if (pk != NULL) {
                qword_t *qq = pk->data;
                qq = draw_texture_transfer(qq, tex_pixels, TEX_SIZE,
                                           TEX_SIZE, GS_PSM_32,
                                           tex_env.address,
                                           tex_env.width);
                qq = draw_texture_flush(qq);
                dma_channel_send_chain(DMA_CHANNEL_GIF, pk->data,
                                       qq - pk->data, 0, 0);
                dma_wait_fast();
                qq = pk->data;
                qq = draw_finish(qq);
                dma_channel_send_normal(DMA_CHANNEL_GIF, pk->data,
                                        qq - pk->data, 0, 0);
                dma_wait_fast();
                draw_wait_finish();
                packet_free(pk);
            }
        }
        /* Fachada 128: celula de 32px = 1 janela com moldura,
         * travessa, persiana, reflexo diagonal, peitoril, sujeira
         * escorrida e ar-condicionado ocasional. Variacao acesa/
         * apagada/reflexo por hash da celula. */
        {
            int tx, ty;
            for (ty = 0; ty < TEX_SIZE; ty++) {
                for (tx = 0; tx < TEX_SIZE; tx++) {
                    int cx = tx / 32, cy = ty / 32;
                    int lx = tx % 32, ly = ty % 32;
                    unsigned int hh = (unsigned int)tx * 374761393u +
                                      (unsigned int)ty * 668265263u;
                    unsigned int cell = (unsigned int)(cx * 5 + cy * 11);
                    int noise, base, r, g, b;
                    hh = (hh ^ (hh >> 13)) * 1274126177u;
                    noise = (int)((hh >> 16) & 15) - 8;
                    base = 140 + ((cx * 7 + cy * 13) % 3) * 5 + noise / 2; /* 0345 parede neutra clara */
                    r = base + 3; g = base; b = base - 3;
                    if (ly < 3) { r -= 34; g -= 32; b -= 28; }
                    if (lx == 0) { r -= 26; g -= 24; b -= 20; }
                    if (lx >= 8 && lx <= 23 && ly >= 6 && ly <= 23) {
                        int lit = (int)(cell % 13);
                        if (lx == 7 || lx == 24 || ly == 6 || ly == 24 ||
                            lx == 15 || lx == 16 || ly == 15) {
                            r = 66; g = 62; b = 60; /* moldura */
                        } else if (lit == 0) {
                            /* Acesa quente com persiana. */
                            int warm = (ly % 4 == 0) ? -52 : 0;
                            r = 218 + warm; g = 176 + warm;
                            b = 102 + warm / 2;
                            if (lx > 16 && lit == 4) {
                                r = 120; g = 96; b = 70;
                            }
                        } else if (lit == 2) {
                            /* Reflexo do ceu/sol diagonal. */
                            int streak = (lx + ly > 34 && lx + ly < 42)
                                             ? 62 : 0;
                            r = 112 + streak; g = 142 + streak;
                            b = 178 + streak / 2;
                        } else {
                            int streak = (lx - ly > 2 && lx - ly < 7)
                                             ? 34 : 0;
                            r = 42 + streak + noise;
                            g = 56 + streak + noise;
                            b = 76 + streak + noise;
                        }
                        if (ly == 7) { r += 30; g += 30; b += 30; }
                    } else if (ly == 25 && lx >= 6 && lx <= 25) {
                        r = 176; g = 170; b = 156; /* peitoril */
                    } else if (ly > 25 && lx >= 10 && lx <= 21) {
                        r -= 30; g -= 28; b -= 22; /* sujeira */
                    }
                    if (cell % 4 == 1 && lx >= 18 && lx <= 27 &&
                        ly >= 26 && ly <= 30) {
                        /* Ar-condicionado sob a janela. */
                        r = 168; g = 170; b = 172;
                        if (ly % 2 == 0) { r -= 44; g -= 44; b -= 42; }
                        if (lx == 18 || lx == 27) { r -= 30; g -= 30; b -= 28; }
                    }
                    if (r < 0) r = 0;
                    if (r > 255) r = 255;
                    if (g < 0) g = 0;
                    if (g > 255) g = 255;
                    if (b < 0) b = 0;
                    if (b > 255) b = 255;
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
                {
                    /* Mipmap da fachada 4bpp: box filter do RGBA
                     * procedural + indice mais proximo da mesma
                     * paleta, empacotado nibble baixo primeiro. */
                    static unsigned char fsrc[TEX_SIZE * TEX_SIZE * 4];
                    static unsigned char fdst[64 * 64 * 4];
                    static unsigned char fpack[64 * 64 / 2]
                        __attribute__((aligned(64)));
                    int level, size;
                    memcpy(fsrc, tex_pixels, sizeof(fsrc));
                    for (level = 0, size = 64; level < 5;
                         level++, size /= 2) {
                        int mx, my, ch;
                        for (my = 0; my < size; my++) {
                            for (mx = 0; mx < size; mx++) {
                                int best = 0, bestd = 1 << 30, pi;
                                for (ch = 0; ch < 4; ch++) {
                                    int s0 = fsrc[((my*2)*size*2+mx*2)*4+ch];
                                    int s1 = fsrc[((my*2)*size*2+mx*2+1)*4+ch];
                                    int s2 = fsrc[(((my*2+1)*size*2)+mx*2)*4+ch];
                                    int s3 = fsrc[(((my*2+1)*size*2)+mx*2+1)*4+ch];
                                    fdst[(my*size+mx)*4+ch] =
                                        (unsigned char)((s0+s1+s2+s3)/4);
                                }
                                for (pi = 0; pi < 16; pi++) {
                                    int dr = (int)fdst[(my*size+mx)*4] -
                                             (int)(palette[pi] >> 24);
                                    int dg = (int)fdst[(my*size+mx)*4+1] -
                                             (int)((palette[pi] >> 16) & 255);
                                    int db = (int)fdst[(my*size+mx)*4+2] -
                                             (int)((palette[pi] >> 8) & 255);
                                    int d = dr*dr + dg*dg + db*db;
                                    if (d < bestd) { bestd = d; best = pi; }
                                }
                                if ((mx & 1) == 0) {
                                    fpack[my*(size/2)+mx/2] =
                                        (unsigned char)best;
                                } else {
                                    fpack[my*(size/2)+mx/2] |=
                                        (unsigned char)(best << 4);
                                }
                            }
                        }
                        q = draw_texture_transfer(
                            q, fpack, size, size, GS_PSM_4,
                            mip_facade_vram[level], size < 64 ? 64 : size);
                        memcpy(fsrc, fdst, (size_t)size * size * 4);
                    }
                }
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

/* Memory Card: inicializacao unica e I/O sincrono verificado.
 * O bloco v1 permanece para compatibilidade; world.bin guarda tambem
 * a orientacao e o estado de mundo que o formato MGEW ja suporta. */
static int memory_card_ready;

static int memory_card_init_once(void)
{
    int ret;
    if (memory_card_ready) return 1;
    SifLoadModule("rom0:MCMAN", 0, NULL);
    SifLoadModule("rom0:MCSERV", 0, NULL);
    if (mcInit(MC_TYPE_MC) < 0) return 0;
    mcMkDir(0, 0, "MGEPS2");
    mcSync(0, NULL, &ret);
    memory_card_ready = 1;
    return 1;
}

static int memory_card_write_blob(const char *path,
                                  const unsigned char *bytes, int size)
{
    int ret, fd;
    mcOpen(0, 0, path, O_CREAT | O_WRONLY | O_TRUNC);
    mcSync(0, NULL, &fd);
    if (fd < 0) return 0;
    mcWrite(fd, (void *)bytes, size);
    mcSync(0, NULL, &ret);
    mcClose(fd);
    mcSync(0, NULL, &fd);
    return ret == size;
}

static int memory_card_read_blob(const char *path,
                                 unsigned char *bytes, int size)
{
    int ret, fd;
    mcOpen(0, 0, path, O_RDONLY);
    mcSync(0, NULL, &fd);
    if (fd < 0) return 0;
    mcRead(fd, bytes, size);
    mcSync(0, NULL, &ret);
    mcClose(fd);
    mcSync(0, NULL, &fd);
    return ret == size;
}

/* Carrega a posicao do jogador a pe. Saves v1 antigos continuam
 * aceitos; MGEW restaura tambem heading e estado persistente. */
static int finite_range(float v, float lim) { return v > -lim && v < lim; }
static void load_from_memory_card(mge_vec3 *player_position,
                                  float *player_heading)
{
    unsigned char bytes[MGE_WORLD_SAVE_SIZE];
    mge_world_state world;
    mge_save_data legacy;

    if (player_position == NULL || player_heading == NULL) return;
    if (!memory_card_init_once()) {
        save_status = "LOAD MC ERR";
        return;
    }
    if ((memory_card_read_blob("MGEPS2/world.bin", bytes,
                              MGE_WORLD_SAVE_SIZE) ||
         memory_card_read_blob("MGEPS2/world_bak.bin", bytes,
                              MGE_WORLD_SAVE_SIZE)) &&
        mge_world_deserialize(bytes, MGE_WORLD_SAVE_SIZE, &world) ==
            MGE_SAVE_OK && world.slot == 0 &&
        finite_range(world.player_position.x, 200.0f) &&
        finite_range(world.player_position.z, 200.0f) &&
        world.player_position.y > 0.0f &&
        world.player_position.y < 60.0f &&
        finite_range(world.player_heading, 1.0e4f)) {
        *player_position = world.player_position;
        *player_heading = world.player_heading;
        vehicle_driving = 0;
        vehicle_ever_driven = 1;
        demo_active = 0;
        save_status = "LOAD OK";
        return;
    }

    /* Compatibilidade com saves antigos que so tinham save.bin. */
    if (memory_card_read_blob("MGEPS2/save.bin", bytes, MGE_SAVE_SIZE) &&
        mge_save_deserialize(bytes, MGE_SAVE_SIZE, &legacy) ==
            MGE_SAVE_OK && legacy.slot == 0 &&
        finite_range(legacy.position.x, 200.0f) &&
        finite_range(legacy.position.z, 200.0f)) {
        *player_position = legacy.position;
        vehicle_driving = 0;
        vehicle_ever_driven = 1;
        demo_active = 0;
        save_status = "LOAD OLD";
    } else {
        save_status = "LOAD -";
    }
}

/* X grava a posicao/orientacao do jogador quando esta a pe. */
static void save_to_memory_card(mge_vec3 player_position,
                                float player_heading)
{
    mge_save_data data;
    mge_world_state world;
    unsigned char legacy_bytes[MGE_SAVE_SIZE];
    unsigned char world_bytes[MGE_WORLD_SAVE_SIZE];
    int legacy_size, world_size;
    int legacy_ok, world_ok;

    if (!memory_card_init_once()) {
        save_status = "SAV MC ERR";
        return;
    }

    mge_save_init(&data, 0);
    data.position = player_position;
    data.health = 100;
    legacy_size = mge_save_serialize(&data, legacy_bytes, MGE_SAVE_SIZE);
    if (legacy_size != MGE_SAVE_SIZE) {
        save_status = "SAV ERR";
        return;
    }

    mge_world_state_init(&world, 0);
    world.player_position = player_position;
    world.player_heading = player_heading;
    world.vehicle_id = MGE_WORLD_NO_VEHICLE;
    world.vehicle_position = player_position;
    world.vehicle_heading = player_heading;
    world_size = mge_world_serialize(&world, world_bytes,
                                     MGE_WORLD_SAVE_SIZE);
    if (world_size != MGE_WORLD_SAVE_SIZE) {
        save_status = "SAV ERR";
        return;
    }

    /* O v1 e mantido para retrocompatibilidade. world.bin e a fonte
     * primaria do load novo; status so e OK se ambos foram gravados
     * e relidos com checksum valido. */
    /* Dual-bank: grava+verifica world_bak.bin ANTES de tocar no
     * primario; queda de energia no meio nao perde o save. */
    if (memory_card_write_blob("MGEPS2/world_bak.bin",
                               world_bytes, world_size)) {
        unsigned char verify[MGE_WORLD_SAVE_SIZE];
        mge_world_state decoded;
        if (!(memory_card_read_blob("MGEPS2/world_bak.bin", verify,
                                    MGE_WORLD_SAVE_SIZE) &&
              mge_world_deserialize(verify, MGE_WORLD_SAVE_SIZE,
                                    &decoded) == MGE_SAVE_OK)) {
            save_status = "SAV ERR";
            return;
        }
    }
    world_ok = memory_card_write_blob("MGEPS2/world.bin",
                                      world_bytes, world_size);
    if (world_ok) {
        unsigned char verify[MGE_WORLD_SAVE_SIZE];
        mge_world_state decoded;
        world_ok = memory_card_read_blob("MGEPS2/world.bin", verify,
                                         MGE_WORLD_SAVE_SIZE) &&
                   mge_world_deserialize(verify, MGE_WORLD_SAVE_SIZE,
                                         &decoded) == MGE_SAVE_OK &&
                   decoded.slot == 0 &&
                   decoded.player_position.x == player_position.x &&
                   decoded.player_position.y == player_position.y &&
                   decoded.player_position.z == player_position.z &&
                   decoded.player_heading == player_heading;
    }
    legacy_ok = world_ok ? memory_card_write_blob(
        "MGEPS2/save.bin", legacy_bytes, legacy_size) : 0;
    (void)legacy_ok; /* legacy best-effort, world e primario */
    save_status = world_ok ? "SAV OK" : "SAV ERR";
}

/* ---- Streaming continuo do disco (cdrom0:/OPL, sem SMB) ---- */
static unsigned char disc_buffer[65536];
static mge_disc_stream disc_stream;
static int disc_stream_on;
static FILE *disc_file;
static int disc_request_center_valid;
static int disc_request_center_x;
static int disc_request_center_z;

static int32_t disc_read(void *user, const mge_disc_read_info *info,
                         uint32_t offset, uint32_t max_bytes)
{
    char path[48];
    FILE *f;
    size_t got;
    (void)user;
    if (offset > sizeof(disc_buffer) || max_bytes > sizeof(disc_buffer) - offset) {
        return -1;
    }
    {
        int idx = (info->cz + 4) * 8 + (info->cx + 4);
        if (idx < 0 || idx >= 64) return -1;
        snprintf(path, sizeof(path), "cdrom0:\\CITY.BIN;1");
        (void)info->name;
        /* Manter o descritor CDVD aberto evita abrir/fechar o arquivo
         * em cada fatia do mesmo chunk. O seek continua explicito:
         * o streamer pode intercalar chunks entre frames. */
        if (disc_file == NULL) {
            disc_file = fopen(path, "rb");
            if (disc_file == NULL) return -1;
        }
        f = disc_file;
        if (fseek(f, (long)idx * 4096L + (long)offset, SEEK_SET) != 0) {
            fclose(disc_file);
            disc_file = NULL;
            return -1;
        }
    }
    got = fread(disc_buffer + offset, 1, max_bytes, f);
    if (got == 0 && ferror(f)) {
        clearerr(f);
        fclose(disc_file);
        disc_file = NULL;
        return -1;
    }
    return (int32_t)got;
}

/* Chunks residentes do disco: geometria+colisores guardados,
 * desenhados e colidindo (25 slots, frente editor/ULTIMATE). */
#define RES_MAX 25
/* O decoder aceita ate 512/1024/128; manter o mesmo teto aqui evita
 * descartar silenciosamente chunks validos apos a desserializacao. */
#define RES_VERTS 512
#define RES_IDXS 1024
#define RES_COLS 128
typedef struct {
    int cx, cz, used;
    uint32_t nv, ni, nc;
    mge_chunk_vertex verts[RES_VERTS];
    uint32_t idxs[RES_IDXS];
    mge_aabb cols[RES_COLS];
} resident_chunk;
static resident_chunk resident[RES_MAX];
static int resident_count, resident_ring;
static void resident_store(int cx, int cz, const mge_chunk_target *t)
{
    int i, slot = -1;
    if (t->vertex_count > RES_VERTS || t->index_count > RES_IDXS)
        return;
    for (i = 0; i < RES_MAX; i++)
        if (resident[i].used && resident[i].cx == cx &&
            resident[i].cz == cz) slot = i;
    if (slot < 0) {
        for (i = 0; i < RES_MAX; i++)
            if (!resident[i].used) { slot = i; break; }
    }
    if (slot < 0) {
        slot = resident_ring;
        resident_ring = (resident_ring + 1) % RES_MAX;
    }
    if (!resident[slot].used) resident_count++;
    resident[slot].used = 1;
    resident[slot].cx = cx; resident[slot].cz = cz;
    resident[slot].nv = t->vertex_count;
    resident[slot].ni = t->index_count;
    resident[slot].nc = t->collider_count > RES_COLS ?
                        RES_COLS : t->collider_count;
    memcpy(resident[slot].verts, t->vertices,
           t->vertex_count * sizeof(mge_chunk_vertex));
    memcpy(resident[slot].idxs, t->indices,
           t->index_count * sizeof(uint32_t));
    memcpy(resident[slot].cols, t->colliders,
           resident[slot].nc * sizeof(mge_aabb));
}
static int resident_has(int cx, int cz)
{ int i; for (i=0;i<RES_MAX;i++)
    if (resident[i].used && resident[i].cx==cx && resident[i].cz==cz)
        return 1;
  return 0; }
static void disc_on_ready(void *user, const mge_disc_read_info *info,
                          uint32_t bytes_loaded)
{
    static mge_chunk_vertex verts[512];
    static uint32_t idxs[1024];
    static mge_aabb cols[128];
    static mge_chunk_target target;
    target.vertices = verts; target.vertex_capacity = 512;
    target.indices = idxs; target.index_capacity = 1024;
    target.colliders = cols; target.collider_capacity = 128;
    (void)user;
    disc_ready_count++;
    if (bytes_loaded >= 32) {
        uint32_t total = (uint32_t)disc_buffer[28] |
            ((uint32_t)disc_buffer[29] << 8) |
            ((uint32_t)disc_buffer[30] << 16) |
            ((uint32_t)disc_buffer[31] << 24);
        if (total <= bytes_loaded &&
            mge_chunk_deserialize(disc_buffer, (int)total,
                                  &target) == MGE_CHUNK_OK) {
            disc_valid_count++;
            resident_store(info->cx, info->cz, &target);
        }
    }
}

static void disc_stream_init_once(void)
{
    mge_disc_stream_config cfg;
    if (disc_stream_on) return;
    mge_disc_stream_config_default(&cfg, disc_read);
    cfg.on_ready = disc_on_ready;
    cfg.chunk_size = 16.0f;
    /* 16 KiB/frame e fatias de 4 KiB: um chunk completo por
     * callback, ate quatro leituras por pump sem monopolizar o EE. */
    cfg.frame_budget_bytes = 4u * 1024u;
    cfg.max_slice_bytes = 4096;
    cfg.max_read_calls_per_frame = 1;
    cfg.grid_origin_x = -4;
    cfg.grid_origin_z = -4;
    cfg.grid_width = 8;
    cfg.grid_height = 8;
    disc_stream_on = mge_disc_stream_init(&disc_stream, &cfg);
}

static void disc_stream_update(mge_vec3 cam_pos, mge_vec3 velocity,
                               int frame_count)
{
    int cx, cz, dx, dz;
    (void)frame_count;
    if (!disc_stream_on) return;
    cx = (int)floorf(cam_pos.x / 16.0f);
    cz = (int)floorf(cam_pos.z / 16.0f);
    /* Atualiza a vizinhanca quando a camera cruza para outro chunk,
     * nao a cada 120 frames: isso remove janelas de 2-8 s sem pedidos
     * e deixa o prefetch acompanhar a velocidade do veiculo. */
    if (!disc_request_center_valid ||
        cx != disc_request_center_x || cz != disc_request_center_z) {
        for (dz = -1; dz <= 1; dz++) {
            for (dx = -1; dx <= 1; dx++) {
                mge_disc_stream_request(&disc_stream, cx + dx,
                                        cz + dz, MGE_LOD_DETAIL, 4096);
            }
        }
        /* Prefetch direcional: anel a frente na direcao da
         * velocidade (chunk que vai entrar, antes de cruzar). */
        if (velocity.x * velocity.x + velocity.z * velocity.z > 36.0f) {
            int px = velocity.x > 3.0f ? 2 : velocity.x < -3.0f ? -2 : 0;
            int pz = velocity.z > 3.0f ? 2 : velocity.z < -3.0f ? -2 : 0;
            int k;
            for (k = -1; k <= 1; k++) {
                mge_disc_stream_request(&disc_stream, cx + px + (pz ? k : 0),
                                        cz + pz + (px ? k : 0),
                                        MGE_LOD_DETAIL, 4096);
            }
        }
        disc_request_center_x = cx;
        disc_request_center_z = cz;
        disc_request_center_valid = 1;
    }
    mge_disc_stream_pump(&disc_stream, cam_pos, velocity);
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
typedef struct emit_vertex emit_vertex;
typedef struct {
    unsigned long long *slots; /* registradores GS de 64 bits (CPU) */
    int count;
    int limit;    /* teto de slots sem estourar o pacote */
    int textured; /* 1: ST+RGBAQ+XYZ2, 0: RGBAQ+XYZ2 */
    emit_vertex *vu_verts; /* coletor VU1 (NULL = so CPU/alpha) */
    int vu_count;
    int vu_limit;
    /* Regiao triangle-strip no fim do coletor (boneco): vertices
     * a partir de strip_start sao strips com restart ADC (a=0),
     * segmentos de strip_segs[] vertices (multiplos de 3, <=165);
     * vu1_draw_batch empacota segmentos inteiros por lote VU1 e
     * troca o PRIM do GIFtag p/ tristrip. -1 = so lista. */
    int strip_start;
    const unsigned short *strip_segs;
    int strip_seg_count;
    /* Registro dinamico de segmentos strip do mundo (terreno/
     * rua/fachada): buffer do chamador, gravado por
     * batch_strip_add. NULL = so segmentos pre-assados (boneco). */
    unsigned short *strip_seg_buf;
    int strip_seg_cap;
    /* Matriz modelo (colunas, 16 floats) aplicada no VU1 antes
     * do VP (skinning/transform do boneco); NULL = identidade.
     * So vale p/ a regiao strip do batch. */
    const float *vu_model;
    int vu_alpha; /* 1 = passe alpha/sombra no VU1 (flags.w=2) */
} batch_t;

/* Buffers de slots por material (grama/asfalto/fachada/flat):
 * emit_world preenche os quatro numa travessia so; o pacote GIF
 * copia cada um na sua secao com a textura certa. */
static unsigned long long ground_slots[GROUND_CPU_SLOTS] __attribute__((aligned(64)));
static unsigned long long road_slots[ROAD_CPU_SLOTS] __attribute__((aligned(64)));
static unsigned long long build_slots[BUILD_CPU_SLOTS] __attribute__((aligned(64)));
static unsigned long long flat_slots[FLAT_CPU_SLOTS] __attribute__((aligned(64)));
static unsigned long long env_slots[ENV_CPU_SLOTS] __attribute__((aligned(64)));
static unsigned long long alpha_slots[ALPHA_CPU_SLOTS] __attribute__((aligned(64)));
static unsigned long long shadow_slots[SHADOW_CPU_SLOTS] __attribute__((aligned(64))); /* nucleo sombra DATE */
static unsigned long long glow_slots[GLOW_CPU_SLOTS] __attribute__((aligned(64)));

struct emit_vertex {
    mge_vec3 pos;
    float u, v;
    mge_vec3 normal; /* Gouraud no VU1 (zero = sem shade) */
    unsigned char r, g, b, a; /* a: 128 opaco; >128 shade+AO */
};
/* Coletores VU1 por material (geometria opaca de verdade:
 * predios, ruas, chao, flat/carro/props e envmap). Alpha fica
 * no CPU (passes ordenados), clipping near/far tambem. */
static emit_vertex ground_vu[24576]; /* 0275 folhagem+terreno */ /* 0210 terreno fino aneis LOD */ /* terreno/praca/rua mapa real texturizado */
static emit_vertex road_vu[1800];
static emit_vertex build_vu[6600];
static emit_vertex flat_vu[57344]; /* floresta inteira flat + boneco: 0444 estourava 36864 e sumia geometria */
static emit_vertex env_vu[900];
static emit_vertex alpha_vu[6144]; /* penumbra/alpha VU1 */
static emit_vertex shadow_vu[4096]; /* nucleo sombra VU1 (DATE) */
static batch_t *shadow_core_batch; /* graphics_4: nucleo anti-empilha */
static emit_vertex glow_vu[3072];
static unsigned short ground_strip_segs[1024];
static unsigned short road_strip_segs[512];
static unsigned short build_strip_segs[2048];

/* ---- Luz Gouraud por vertice (CPU, caminho principal) ----
 * Ambiente hemisferico + direcional quente (sol baixo +x/+z,
 * com wrap suave p/ nao serrar a aresta) + secundaria fria do
 * ceu (-x/-z). Normal por vertice: caixas usam normal chanfrada
 * (face + eixos da aresta), predio inclina a normal p/ cima no
 * topo e p/ baixo na base (AO assado). O GS interpola RGBAQ
 * (PRIM_SHADE_GOURAUD ja ligado): volume sem custo de fragmento.
 * Custo CPU: ~20 flops/vertice emitido, medido no overlay E. */
static __attribute__((always_inline)) inline void shade_rgb(unsigned char r, unsigned char g,
                      unsigned char b, float nx, float ny, float nz,
                      float ao, unsigned char *out_r,
                      unsigned char *out_g, unsigned char *out_b)
{
    float dot, wrap, diff, fill, hemi, lr, lg, lb;
    /* Sem sqrt/divisao no caminho quente: as normais emitidas
     * tem comprimento 1,0-1,25 e os coeficientes absorvem isso. */
    dot = nx * SUN_DIR_X + ny * SUN_DIR_Y + nz * SUN_DIR_Z;
    wrap = (dot + 0.38f) * 0.7246f;
    if (wrap < 0.0f) wrap = 0.0f;
    if (wrap > 1.0f) wrap = 1.0f;
    diff = wrap * wrap;
    fill = -(nx * 0.62f + nz * 0.52f) + ny * 0.30f; /* ceu frio */
    if (fill < 0.0f) fill = 0.0f;
    hemi = 0.5f + 0.42f * ny;
    lr = 0.28f + 0.20f * hemi + 0.74f * diff;
    lg = 0.31f + 0.20f * hemi + 0.58f * diff + 0.05f * fill;
    lb = 0.34f + 0.22f * hemi + 0.44f * diff + 0.26f * fill;
    lr *= 1.10f; lg *= 1.0f; lb *= 0.92f;
    if (lr > 1.22f) lr = 1.22f;
    if (lg > 1.15f) lg = 1.15f;
    if (lb > 1.12f) lb = 1.12f;
    /* Igual ao VU1: AO entra antes do clamp final de 8 bits. */
    {
        float cr = r * lr * ao;
        float cg = g * lg * ao;
        float cb = b * lb * ao;
        *out_r = (unsigned char)(cr > 255.0f ? 255 : cr);
        *out_g = (unsigned char)(cg > 255.0f ? 255 : cg);
        *out_b = (unsigned char)(cb > 255.0f ? 255 : cb);
    }
}

static void batch_vertex(batch_t *batch, mge_vec3 cam_pos,
                         const emit_vertex *v,
                         float sx, float sy, float depth, float invw,
                         int pre_shaded)
{
    color_t color;
    xyz_t xyz;
    unsigned char r = v->r, g = v->g, b = v->b;
    unsigned char alpha = v->a;
    if (alpha >= 128) {
        /* Paridade CPU/VU1: alpha 128 significa AO cheio (1.0);
         * 129..255 codifica AO 0..1. Sem sombrear o caso 128,
         * triangulos recortados/fallback ficavam mais claros que
         * o restante da mesma malha processada pelo VU1. */
        float ao = alpha == 128 ? 1.0f :
                   (alpha - 128.0f) / 127.0f;
        if (!pre_shaded) {
            shade_rgb(r, g, b, v->normal.x, v->normal.y, v->normal.z,
                      ao, &r, &g, &b);
        }
        alpha = 128;
    }
    /* Fog por distancia ao quadrado com smoothstep: sem sqrtf por
     * vertice (caminho quente; fog consistente entre 70-145 m). */
    float dx = v->pos.x - cam_pos.x;
    float dy = v->pos.y - cam_pos.y;
    float dz = v->pos.z - cam_pos.z;
    float dist_sq = dx * dx + dy * dy + dz * dz;
    float ft = (dist_sq - 225.0f) / 4675.0f; /* fog 15-70m: escala da floresta (94m), fundo dissolve */
    float fog = ft <= 0.0f ? 0.0f : ft >= 1.0f ? 1.0f :
                ft * ft * (3.0f - 2.0f * ft);
    /* STQ com correcao de perspectiva: q = 1/w do clip, s = u*q.
     * O reciproco vem do chamador (1 divisao por vertice no total,
     * nao 4: sx, sy, depth e q reusam o mesmo invw). */
    float q = batch->textured ? invw : 1.0f;
    if (fog > 0.0f) {
        r = (unsigned char)(r + (FOG_R - r) * fog);
        g = (unsigned char)(g + (FOG_G - g) * fog);
        b = (unsigned char)(b + (FOG_B - b) * fog);
    }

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
    color.a = alpha;
    color.q = q;
    if (sx < -96.0f) sx = -96.0f;
    if (sx > SCREEN_W + 96.0f) sx = SCREEN_W + 96.0f;
    if (sy < -96.0f) sy = -96.0f;
    if (sy > SCREEN_H + 96.0f) sy = SCREEN_H + 96.0f;
    xyz.x = (unsigned short)((GS_OX + sx) * 16.0f);
    xyz.y = (unsigned short)((GS_OY + sy) * 16.0f);
    xyz.z = (unsigned int)((1.0f - depth) * 16777215.0f);
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = xyz.xyz;
}


/* Emissor com clipping de frustum completo (6 planos): caminho
 * rapido se o triangulo esta entre near/far e na tela; senao o
 * nucleo recorta em espaco de mundo e emitimos o poligono em
 * leque. Sem isso, vertice atras/fora da tela estourava o cast
 * GS e virava triangulo longo atravessando a tela. */
/* 0039 EE: objeto inteiro dentro do frustum (esfera) dispensa
 * a pre-transformacao de guarda por triangulo -- VU/GS estao
 * folgados, o peso era o EE. Quem emite marca o objeto; a
 * guarda completa continua p/ objeto cortado pela tela. */
static int batch_skip_guard = 0;
/* Forca clipping CPU num triangulo (strip cruzando a guarda):
 * sem isto batch_triangle tentaria VU1 de novo e o triangulo
 * cruzando near/borda viraria spike no PS2 real. */
static int batch_force_cpu = 0;
/* Geometria assada (floresta): vertices short*0,01/normal
 * char/127, finitos por construcao -- validacao 24 floats/tri
 * nunca rejeita; pular e exato. SO floresta liga isto. */
static int batch_trusted = 0;
static int sphere_fully_inside(float cx, float cy, float cz, float r)
{
    int i;
    if (!mge_batch_float_valid(cx) || !mge_batch_float_valid(cy) ||
        !mge_batch_float_valid(cz) || !mge_batch_float_valid(r) || r < 0.0f)
        return 0;
    for (i = 0; i < 6; i++) {
        float d = frustum_planes[i].normal.x * cx +
                  frustum_planes[i].normal.y * cy +
                  frustum_planes[i].normal.z * cz +
                  frustum_planes[i].d;
        /* near (plano 4): margem 0,06 p/ guarda cw>0,35 -- sem
         * isto faixa de 5cm ia crua e ADC matava o tri. */
        if (!mge_batch_float_valid(d) ||
            d <= r + (i == 4 ? 0.06f : 0.0f)) return 0;
    }
    return 1;
}

/* graphics_5 (loteTela/caixaCel): objeto cuja esfera esta
 * INTEIRA no frustum e aquem do far da guarda (cw<=115) nao
 * precisa da pre-transformacao VU0 por triangulo -- todo
 * vertice ja esta entre near/far e dentro da tela, entao o
 * VU1 recebe cru e o ADC dele continua como rede. O atalho
 * existia desde o 0039 mas ninguem ligava (auditoria
 * graphics_5): cada triangulo pagava 3 transformacoes COP2
 * no EE so para decidir ir ao VU1, com o EE sendo o gargalo
 * medido nas fotos do Maicon (52-57%). Retorna o estado
 * anterior p/ restaurar (emissores aninhados). */
static int skip_guard_begin(float cx, float cy, float cz, float r,
                            mge_vec3 cam)
{
    int prev = batch_skip_guard;
    float dx = cx - cam.x, dy = cy - cam.y, dz = cz - cam.z;
    float lim = 110.0f - r;
    if (lim > 0.0f && dx * dx + dy * dy + dz * dz < lim * lim &&
        sphere_fully_inside(cx, cy, cz, r))
        batch_skip_guard = 1;
    else
        batch_skip_guard = 0; /* esfera cortada: nunca herda skip */
    return prev;
}
static void skip_guard_end(int prev) { batch_skip_guard = prev; }

/* Lote2 fase2: skip-guard por AABB exata da subcelula estatica.
 * Testa a caixa contra os planos da GUARDA EE (o predicado de
 * batch_triangle), nao contra o frustum: se os 8 planos passam
 * no pior canto, todo vertice da celula satisfaz cw>0,35 (com
 * margem near 0,06 -> W>=0,36), cw<=115, -cw<=cz<=cw e
 * |cx|,|cy|<=1,15cw -- subconjunto estrito do que a guarda por
 * triangulo ja aceita cru ao VU1. Mesmos vertices/ordem/coletor;
 * celula que falha paga guarda por triangulo como antes.
 * VP column-major: linha X=(m0,m4,m8,m12) etc. */
static int aabb_skip_guard_begin(const short aabb[6],
                                 const mge_mat4 *vp)
{
    int prev = batch_skip_guard;
    float c[3], h[3];
    float row[4][4];
    int i, a;
    /* planos: (coef de X,Y,Z,W, limiar) f>=limiar no pior canto */
    static const float pl[8][5] = {
        { 1.15f, 0.0f, 0.0f, 1.0f, 0.001f},   /* 1,15W+X */
        {-1.15f, 0.0f, 0.0f, 1.0f, 0.001f},   /* 1,15W-X */
        { 0.0f, 1.15f, 0.0f, 1.0f, 0.001f},   /* 1,15W+Y */
        { 0.0f,-1.15f, 0.0f, 1.0f, 0.001f},   /* 1,15W-Y */
        { 0.0f, 0.0f, 0.0f, 1.0f, 0.36f},     /* W>=near+0,06 */
        { 0.0f, 0.0f, 0.0f,-1.0f,-114.999f},  /* W<=115 */
        { 0.0f, 0.0f, 1.0f, 1.0f, 0.001f},    /* Z+W>=0 */
        { 0.0f, 0.0f,-1.0f, 1.0f, 0.001f},    /* W-Z>=0 */
    };
    for (a = 0; a < 3; a++) {
        c[a] = (aabb[a] + aabb[a + 3]) * 0.005f;
        h[a] = (aabb[a + 3] - aabb[a]) * 0.005f;
    }
    for (i = 0; i < 4; i++)
        for (a = 0; a < 4; a++)
            row[i][a] = vp->m[a * 4 + i];
    batch_skip_guard = 1;
    for (i = 0; i < 8; i++) {
        float coef[3] = {0.0f, 0.0f, 0.0f};
        float b = 0.0f, worst;
        int k;
        for (k = 0; k < 4; k++) {
            coef[0] += pl[i][k] * row[k][0];
            coef[1] += pl[i][k] * row[k][1];
            coef[2] += pl[i][k] * row[k][2];
            b       += pl[i][k] * row[k][3];
        }
        worst = coef[0] * c[0] + coef[1] * c[1] + coef[2] * c[2] + b
              - (fabsf(coef[0]) * h[0] + fabsf(coef[1]) * h[1] +
                 fabsf(coef[2]) * h[2]);
        if (!mge_batch_float_valid(worst) || worst < pl[i][4]) {
            batch_skip_guard = 0; /* cortada: nunca herda skip */
            break;
        }
    }
    return prev;
}

static int batch_can_append_vertices(const batch_t *batch, int vertices)
{
    int slots_per_vertex;
    if (batch == NULL || batch->slots == NULL) return 0;
    slots_per_vertex = batch->textured ? 3 : 2;
    return mge_batch_capacity_fits(batch->count, batch->limit,
                                   slots_per_vertex, vertices);
}

static void batch_triangle(batch_t *batch, const mge_mat4 *vp,
                           mge_vec3 cam_pos, const emit_vertex tri[3])
{
    int i;
    float pcx[3], pcy[3], pcz[3], pcw[3];
    int have_clip = 0;
    if (batch == NULL || vp == NULL || tri == NULL ||
        batch->slots == NULL || batch->count < 0 ||
        batch->count > batch->limit) {
        batch_drop_tris++;
        return;
    }
    for (i = 0; !batch_trusted && i < 3; i++) {
        if (!mge_batch_float_valid(tri[i].pos.x) ||
            !mge_batch_float_valid(tri[i].pos.y) ||
            !mge_batch_float_valid(tri[i].pos.z) ||
            !mge_batch_float_valid(tri[i].u) ||
            !mge_batch_float_valid(tri[i].v) ||
            !mge_batch_float_valid(tri[i].normal.x) ||
            !mge_batch_float_valid(tri[i].normal.y) ||
            !mge_batch_float_valid(tri[i].normal.z)) {
            batch_drop_tris++;
            return;
        }
    }
    /* Lista depois da regiao strip: vu1_draw_batch trataria
     * estes vertices como strip (segmentos nao registrados)
     * = triangulos pretos/conectados mexendo. Vai CPU. */
    int force_cpu_local = batch_force_cpu || batch->strip_start >= 0;
    if (batch_skip_guard && !force_cpu_local && vu_world_enabled &&
        batch->vu_verts != NULL) {
        if (mge_batch_capacity_fits(batch->vu_count, batch->vu_limit, 1, 3)) {
            batch->vu_verts[batch->vu_count++] = tri[0];
            batch->vu_verts[batch->vu_count++] = tri[1];
            batch->vu_verts[batch->vu_count++] = tri[2];
            fase2_skip_tris++;
            return;
        }
        /* Coletor VU1 cheio: continua no caminho CPU abaixo.
         * Nunca descarta a geometria so porque o lote acelerado lotou. */
    }
    /* VU1 de verdade: triangulo opaco entre near/far vai cru
     * (pos/normal/cor/uv) para o microprograma, que transforma,
     * clipa na guarda (ADC), sombreia Gouraud, aplica fog e
     * STQ. O EE so pre-checa z/w; cruzando near/far, cai no
     * clipping CPU abaixo (sem buraco na tela). */
    if (!force_cpu_local && vu_world_enabled &&
        batch->vu_verts != NULL) {
        int ok = 1;
        fase2_guard_tris++;
        { mge_vec3 pp[3] = {tri[0].pos, tri[1].pos, tri[2].pos};
          vu0_clip3(vp->m, pp, pcx, pcy, pcz, pcw); }
        for (i = 0; i < 3; i++) {
            float cx = pcx[i], cy = pcy[i], cw = pcw[i];
            /* Guarda com cz: sem ele, tri alem do far (cz>cw)
             * ia cru ao VU1 e o ADC matava o tri INTEIRO
             * (montanha/terreno cruzando o far sumia so com
             * VU); a CPU clipa e desenha a parte visivel.
             * Cruzando near/far/borda: clipping CPU. */
            if (!mge_batch_float_valid(cx) ||
                !mge_batch_float_valid(cy) ||
                !mge_batch_float_valid(pcz[i]) ||
                !mge_batch_float_valid(cw) ||
                !(cw > 0.35f) || cw > 115.0f ||
                pcz[i] < -cw || pcz[i] > cw ||
                cx < -1.15f * cw || cx > 1.15f * cw ||
                cy < -1.15f * cw || cy > 1.15f * cw) {
                ok = 0;
                break; /* early-out: nao transforma o resto */
            }
        }
        have_clip = 1; /* vu0_clip3 ja calculou cx/cy/cz/cw */
        if (!ok) {
            /* Rejeicao barata com o clip ja calculado: triangulo
             * INTEIRO fora (atras, alem do far ou alem da guarda
             * lateral) nao precisa retransformar escalar nem do
             * Sutherland de 6 planos -- era o caminho EE mais
             * caro p/ a fracao grande de tris estaticos fora do
             * frustum (culling de celula e grosseiro). So rejeita
             * com certeza geometrica: lateral exige cw>0 nos 3. */
            if ((pcw[0] <= 0.0f && pcw[1] <= 0.0f && pcw[2] <= 0.0f) ||
                (pcw[0] > 115.0f && pcw[1] > 115.0f &&
                 pcw[2] > 115.0f &&
                 pcz[0] > pcw[0] && pcz[1] > pcw[1] &&
                 pcz[2] > pcw[2]))
                return;
            if (pcw[0] > 0.35f && pcw[1] > 0.35f && pcw[2] > 0.35f &&
                ((pcx[0] < -1.15f * pcw[0] && pcx[1] < -1.15f * pcw[1] &&
                  pcx[2] < -1.15f * pcw[2]) ||
                 (pcx[0] > 1.15f * pcw[0] && pcx[1] > 1.15f * pcw[1] &&
                  pcx[2] > 1.15f * pcw[2]) ||
                 (pcy[0] < -1.15f * pcw[0] && pcy[1] < -1.15f * pcw[1] &&
                  pcy[2] < -1.15f * pcw[2]) ||
                 (pcy[0] > 1.15f * pcw[0] && pcy[1] > 1.15f * pcw[1] &&
                  pcy[2] > 1.15f * pcw[2])))
                return;
        }
        if (ok && mge_batch_capacity_fits(batch->vu_count, batch->vu_limit, 1, 3)) {
            batch->vu_verts[batch->vu_count++] = tri[0];
            batch->vu_verts[batch->vu_count++] = tri[1];
            batch->vu_verts[batch->vu_count++] = tri[2];
            return;
        }
        if (!ok) {
            vu_cpu_clip_tris++;
        }
    }
    fase2_cpu_tris++;
    /* Caminho rapido: triangulo todo entre near/far projeta
     * direto, sem o clipping generico do nucleo. */
    {
        float cx[3], cy[3], cz[3], cw[3];
        int inside = 1;
        for (i = 0; i < 3; i++) {
            const float *m = vp->m;
            mge_vec3 p = tri[i].pos;
            if (have_clip) {
                cx[i] = pcx[i]; cy[i] = pcy[i];
                cz[i] = pcz[i]; cw[i] = pcw[i];
            } else {
                cx[i] = m[0]*p.x + m[4]*p.y + m[8]*p.z + m[12];
                cy[i] = m[1]*p.x + m[5]*p.y + m[9]*p.z + m[13];
                cz[i] = m[2]*p.x + m[6]*p.y + m[10]*p.z + m[14];
                cw[i] = m[3]*p.x + m[7]*p.y + m[11]*p.z + m[15];
            }
            if (!mge_batch_float_valid(cx[i]) ||
                !mge_batch_float_valid(cy[i]) ||
                !mge_batch_float_valid(cz[i]) ||
                !mge_batch_float_valid(cw[i]) ||
                !(cw[i] > 0.05f) || cz[i] < -cw[i] ||
                cz[i] > cw[i]) {
                inside = 0;
            }
        }
        if (inside) {
            float sx[3], sy[3], invw[3];
            int on_screen = 1;
            for (i = 0; i < 3; i++) {
                invw[i] = 1.0f / cw[i];
                sx[i] = (cx[i] * invw[i] * 0.5f + 0.5f) * SCREEN_W;
                sy[i] = (0.5f - cy[i] * invw[i] * 0.5f) * SCREEN_H;
                if (sx[i] < -72.0f || sx[i] > SCREEN_W + 72.0f ||
                    sy[i] < -72.0f || sy[i] > SCREEN_H + 72.0f) {
                    on_screen = 0;
                }
            }
            if ((sx[0] < -72.0f && sx[1] < -72.0f && sx[2] < -72.0f) ||
                (sx[0] > SCREEN_W + 72.0f && sx[1] > SCREEN_W + 72.0f &&
                 sx[2] > SCREEN_W + 72.0f) ||
                (sy[0] < -72.0f && sy[1] < -72.0f && sy[2] < -72.0f) ||
                (sy[0] > SCREEN_H + 72.0f && sy[1] > SCREEN_H + 72.0f &&
                 sy[2] > SCREEN_H + 72.0f)) {
                return; /* fora inteiro: sem clipping caro */
            }
            if (on_screen) {
                if (!batch_can_append_vertices(batch, 3)) {
                    batch_drop_tris++;
                    return;
                }
                for (i = 0; i < 3; i++) {
                    batch_vertex(batch, cam_pos, &tri[i], sx[i], sy[i],
                                 cz[i] * invw[i] * 0.5f + 0.5f, invw[i], 0);
                }
                return;
            }
            /* Fora da tela (mas entre near/far): cai para o
             * clipping de frustum abaixo. Sem isso, coordenada
             * GS negativa estoura o cast e vira triangulo longo
             * atravessando a tela (foto ARMSX2 2026-12-30). */
        }
    }
    /* Clipping contra os 6 planos do frustum em espaco de mundo
     * (nucleo Sutherland-Hodgman), depois projeta o poligono. */
    {
        mge_gclip_vertex gin[3];
        mge_gclip_vertex gout[MGE_GCLIP_MAX_OUTPUT];
        int gn, gi;
        for (i = 0; i < 3; i++) {
            gin[i].position = tri[i].pos;
            gin[i].normal = tri[i].normal;
            gin[i].u = tri[i].u;
            gin[i].v = tri[i].v;
            gin[i].r = tri[i].r;
            gin[i].g = tri[i].g;
            gin[i].b = tri[i].b;
            gin[i].a = (float)tri[i].a;
            gin[i].fog = 0.0f;
        }
        gn = mge_gclip_triangle(frustum_planes, 6, gin, gout, NULL);
        if (gn < 3) {
            return;
        }
        if (gn > MGE_GCLIP_MAX_OUTPUT ||
            !batch_can_append_vertices(batch, 3 * (gn - 2))) {
            batch_drop_tris += gn - 2;
            return;
        }
        /* Fan atomico: valida w de TODOS antes de emitir o 1o
         * vertice; retorno no meio deslocava RGBAQ/XYZ2 seguintes. */
        for (gi = 0; gi < gn; gi++) {
            const mge_gclip_vertex *gv = &gout[gi];
            const float *m = vp->m;
            float cx = m[0]*gv->position.x + m[4]*gv->position.y +
                       m[8]*gv->position.z + m[12];
            float cy = m[1]*gv->position.x + m[5]*gv->position.y +
                       m[9]*gv->position.z + m[13];
            float cz = m[2]*gv->position.x + m[6]*gv->position.y +
                       m[10]*gv->position.z + m[14];
            float cw = m[3]*gv->position.x + m[7]*gv->position.y +
                       m[11]*gv->position.z + m[15];
            if (!mge_batch_float_valid(gv->position.x) ||
                !mge_batch_float_valid(gv->position.y) ||
                !mge_batch_float_valid(gv->position.z) ||
                !mge_batch_float_valid(gv->normal.x) ||
                !mge_batch_float_valid(gv->normal.y) ||
                !mge_batch_float_valid(gv->normal.z) ||
                !mge_batch_float_valid(gv->u) ||
                !mge_batch_float_valid(gv->v) ||
                !mge_batch_float_valid(gv->r) ||
                !mge_batch_float_valid(gv->g) ||
                !mge_batch_float_valid(gv->b) ||
                !mge_batch_float_valid(gv->a) ||
                !mge_batch_float_valid(gv->fog) ||
                !mge_batch_float_valid(cx) ||
                !mge_batch_float_valid(cy) ||
                !mge_batch_float_valid(cz) ||
                !(cw > 0.001f) || !mge_batch_float_valid(cw)) {
                batch_drop_tris += gn - 2;
                return;
            }
        }
        for (gi = 1; gi + 1 < gn; gi++) {
            int idx[3];
            int k;
            idx[0] = 0; idx[1] = gi; idx[2] = gi + 1;
            for (k = 0; k < 3; k++) {
                const mge_gclip_vertex *gv = &gout[idx[k]];
                const float *m = vp->m;
                float cx = m[0]*gv->position.x + m[4]*gv->position.y +
                           m[8]*gv->position.z + m[12];
                float cy = m[1]*gv->position.x + m[5]*gv->position.y +
                           m[9]*gv->position.z + m[13];
                float cz = m[2]*gv->position.x + m[6]*gv->position.y +
                           m[10]*gv->position.z + m[14];
                float cw = m[3]*gv->position.x + m[7]*gv->position.y +
                           m[11]*gv->position.z + m[15];
                emit_vertex v;
                if (!(cw > 0.001f) || !mge_batch_float_valid(cw)) {
                    batch_drop_tris += gn - 2;
                    return;
                }
                v.pos = gv->position;
                v.u = gv->u;
                v.v = gv->v;
                v.normal = gv->normal;
                v.r = (unsigned char)(gv->r < 0.0f ? 0.0f :
                                      gv->r > 255.0f ? 255.0f : gv->r);
                v.g = (unsigned char)(gv->g < 0.0f ? 0.0f :
                                      gv->g > 255.0f ? 255.0f : gv->g);
                v.b = (unsigned char)(gv->b < 0.0f ? 0.0f :
                                      gv->b > 255.0f ? 255.0f : gv->b);
                v.a = (unsigned char)(gv->a < 0.0f ? 0.0f :
                                      gv->a > 255.0f ? 255.0f : gv->a);
                {
                    float invw = 1.0f / cw;
                    batch_vertex(batch, cam_pos, &v,
                                 (cx * invw * 0.5f + 0.5f) * SCREEN_W,
                                 (0.5f - cy * invw * 0.5f) * SCREEN_H,
                                 cz * invw * 0.5f + 0.5f, invw, 0);
                }
            }
        }
        return;
    }
}

/* Strip do mundo direto no coletor VU1 (terreno/rua/fachada):
 * n vertices, 1o vira restart ADC (a=0), segmento registrado
 * no buffer do batch. Retorna 1 se entrou. REGRA: regiao strip
 * e o fim do coletor -- depois do 1o strip, nenhum triangulo
 * lista pode entrar neste batch neste frame. Segmento maior
 * que o lote VU1 (163) e recusado (chamador divide). */
static int batch_strip_add(batch_t *batch, const emit_vertex *verts, int n)
{
    int i, seg_count;
    if (!vu_world_enabled || batch == NULL || verts == NULL ||
        batch->vu_verts == NULL || n < 3 ||
        n > VU_WORLD_MAX_VERTS || batch->strip_seg_buf == NULL)
        return 0;
    seg_count = batch->strip_start < 0 ? 0 : batch->strip_seg_count;
    if (seg_count < 0 || seg_count >= batch->strip_seg_cap ||
        !mge_batch_capacity_fits(batch->vu_count, batch->vu_limit, 1, n))
        return 0;
    /* Validate the whole strip before changing either strip metadata
     * or vu_count: a bad vertex must leave the collector untouched. */
    for (i = 0; i < n; i++) {
        const emit_vertex *v = &verts[i];
        if (!mge_batch_float_valid(v->pos.x) ||
            !mge_batch_float_valid(v->pos.y) ||
            !mge_batch_float_valid(v->pos.z) ||
            !mge_batch_float_valid(v->u) ||
            !mge_batch_float_valid(v->v) ||
            !mge_batch_float_valid(v->normal.x) ||
            !mge_batch_float_valid(v->normal.y) ||
            !mge_batch_float_valid(v->normal.z))
            return 0;
    }
    if (batch->strip_start < 0) {
        batch->strip_start = batch->vu_count;
        batch->strip_segs = batch->strip_seg_buf;
        batch->strip_seg_count = 0;
    }
    for (i = 0; i < n; i++) {
        { emit_vertex v = verts[i];
          if (i < 2) v.a = 0;
          batch->vu_verts[batch->vu_count++] = v; }
    }
    batch->strip_seg_buf[batch->strip_seg_count++] =
        (unsigned short)n;
    return 1;
}

/* Strip do mundo COM guarda EE (triangulo gigante PS2 real):
 * antes o strip entrava cru no VU1 e triangulo cruzando
 * near/borda dependia so do ADC kill do microprograma --
 * no hardware real isso virava spike atravessando a tela
 * (foto build 56/118; emulador mascara). Agora cada
 * triangulo do strip e classificado no EE com a MESMA
 * guarda da lista (cw>0,35, |cx|,|cy|<=1,15cw): run de
 * triangulos dentro vai strip VU1 (restart ADC por run);
 * triangulo cruzando vai p/ clipping CPU completo
 * (Sutherland, slots do mesmo material, depth resolve a
 * ordem) -- sem spike e sem buraco. O ADC/fcand do VU1
 * continua como rede de seguranca (boneco/modelo).
 * mode: -1 indeciso, 0 lista (VU1 off), 1 strip. */
static void batch_strip_tri_cpu(batch_t *batch, const mge_mat4 *vp,
                                mge_vec3 cam,
                                const emit_vertex *verts, int i)
{
    emit_vertex tri[3];
    if (i & 1) {
        tri[0] = verts[i + 1]; tri[1] = verts[i];
        tri[2] = verts[i + 2];
    } else {
        tri[0] = verts[i]; tri[1] = verts[i + 1];
        tri[2] = verts[i + 2];
    }
    batch_force_cpu = 1;
    batch_triangle(batch, vp, cam, tri);
    batch_force_cpu = 0;
}

static void batch_strip_add_guarded(batch_t *batch,
                                    const mge_mat4 *vp,
                                    mge_vec3 cam,
                                    const emit_vertex *verts, int n,
                                    int *mode)
{
    float cx[256], cy[256], cw[256];
    int i, run_start;
    if (n < 3) return;
    if (!vu_world_enabled || batch->vu_verts == NULL ||
        batch->strip_seg_buf == NULL || n > 256) {
        if (*mode < 0) *mode = 0;
        /* Slots CPU e coletor VU1 sao independentes: pode misturar
         * strips acelerados com triângulos CPU sem corromper o lote. */
        for (i = 0; i + 2 < n; i++)
            batch_strip_tri_cpu(batch, vp, cam, verts, i);
        return;
    }
    *mode = 1;
    for (i = 0; i < n; i++) {
        const float *m = vp->m;
        mge_vec3 p = verts[i].pos;
        cx[i] = m[0]*p.x + m[4]*p.y + m[8]*p.z + m[12];
        cy[i] = m[1]*p.x + m[5]*p.y + m[9]*p.z + m[13];
        cw[i] = m[3]*p.x + m[7]*p.y + m[11]*p.z + m[15];
    }
    run_start = -1;
    for (i = 0; i + 2 < n; i++) {
        int ok = 1, k;
        for (k = 0; k < 3; k++) {
            int j = i + k;
            if (!mge_batch_float_valid(cx[j]) ||
                !mge_batch_float_valid(cy[j]) ||
                !mge_batch_float_valid(cw[j]) ||
                !(cw[j] > 0.35f) || cw[j] > 115.0f ||
                cx[j] < -1.15f * cw[j] || cx[j] > 1.15f * cw[j] ||
                cy[j] < -1.15f * cw[j] || cy[j] > 1.15f * cw[j]) {
                ok = 0;
                break;
            }
        }
        if (ok) {
            if (run_start < 0) run_start = i;
        } else {
            if (run_start >= 0) {
                /* run [run_start, i): vertices run_start..i+1 */
                if (!batch_strip_add(batch, verts + run_start,
                                     i - run_start + 2)) {
                    int j;
                    /* Sem espaco no lote VU1/segmentos: renderiza
                     * este run pela CPU, preservando todos os tris. */
                    for (j = run_start; j < i; j++)
                        batch_strip_tri_cpu(batch, vp, cam, verts, j);
                }
                run_start = -1;
            }
            batch_strip_tri_cpu(batch, vp, cam, verts, i);
        }
    }
    if (run_start >= 0) {
        if (!batch_strip_add(batch, verts + run_start,
                             n - run_start)) {
            int j;
            for (j = run_start; j + 2 < n; j++)
                batch_strip_tri_cpu(batch, vp, cam, verts, j);
        }
    }
}

static __attribute__((always_inline)) inline emit_vertex ev(float x, float y, float z, float u, float v,
                      unsigned char r, unsigned char g, unsigned char b)
{
    emit_vertex out;
    out.pos = mge_vec3_make(x, y, z);
    out.u = u;
    out.v = v;
    out.normal = mge_vec3_make(0.0f, 1.0f, 0.0f); /* ev: sem normal zero (VU escurecia 55%) */
    out.r = r;
    out.g = g;
    out.b = b;
    out.a = 128;
    return out;
}

/* Vertice com normal p/ Gouraud no VU1; ao 0..1 codificado. */
static __attribute__((always_inline)) inline emit_vertex evn(
                      float x, float y, float z, float u, float v,
                      unsigned char r, unsigned char g, unsigned char b,
                      float nx, float ny, float nz, float ao)
{
    emit_vertex out = ev(x, y, z, u, v, r, g, b);
    if (ao < 0.0f) ao = 0.0f;
    if (ao > 1.0f) ao = 1.0f;
    out.normal = mge_vec3_make(nx, ny, nz);
    out.a = (unsigned char)(129.0f + ao * 126.0f);
    return out;
}

static emit_vertex eva(float x, float y, float z,
                       unsigned char r, unsigned char g,
                       unsigned char b, unsigned char a)
{
    emit_vertex out = ev(x, y, z, 0.0f, 0.0f, r, g, b);
    out.a = a;
    return out;
}

/* Sombra de contato em duas camadas: nucleo sob o objeto
 * (ancora no chao) + cauda projetada na direcao oposta ao sol
 * (penumbra). Longe (>28 m) cai para uma camada so; o alpha
 * some suave no LOD em vez de piscar no limite. Cor azulada de
 * ceu ambiente, nao preto: sombra real ainda recebe luz do ceu.
 * `height_fn` (opcional) amostra o receptor por vertice p/ a
 * sombra acompanhar relevo; sem ele, cy e o Y do receptor e com
 * ele cy e o bias acima do receptor. */
typedef float (*shadow_height_fn)(float x, float z, void *ctx);

static void emit_contact_shadow_layer(batch_t *batch,
                                      const mge_mat4 *vp, mge_vec3 cam,
                                      float cx, float cy, float cz,
                                      mge_vec3 axis_u, mge_vec3 axis_v,
                                      float ru, float rv,
                                      unsigned char alpha,
                                      shadow_height_fn height_fn,
                                      void *height_ctx)
{
    /* graphics_4 (sombraMancha+abreSombra) adaptado ao VU1:
     * nucleo plano (raio 0,62, alpha constante) vai ao batch
     * DATE -- cada pixel escurece uma vez so, sobreposicao nao
     * empilha ate preto; penumbra (0,62->1,0, alpha->0) vai ao
     * batch alpha comum, sem DATE, p/ nao cortar a borda suave
     * da sombra vizinha. Transform/clip/alpha: loop VU1 w=2. */
    static const float ring[12][2] = {
        {1,0},{0.87f,0.5f},{0.5f,0.87f},{0,1},
        {-0.5f,0.87f},{-0.87f,0.5f},{-1,0},{-0.87f,-0.5f},
        {-0.5f,-0.87f},{0,-1},{0.5f,-0.87f},{0.87f,-0.5f}
    };
    float center_y;
    batch_t *core;
    /* Sombras de contato sao opcionais. Desligadas nao geram
     * geometria alpha nem custo de clipping/GS; quando ligadas,
     * seguem pelo caminho CPU deterministico (veja os batches). */
    if (!cfg_shadows) return;
    center_y = height_fn ? height_fn(cx, cz, height_ctx) + cy : cy;
    core = shadow_core_batch ? shadow_core_batch : batch;
    unsigned char pen_alpha = alpha; /* continuidade nucleo->penumbra, sem degrau */
    int i;
    if (alpha == 0) return;
    for (i = 0; i < 12; i++) {
        int j = (i + 1) % 12;
        float ix1 = cx + (axis_u.x * ring[i][0] * ru +
                   axis_v.x * ring[i][1] * rv) * 0.62f;
        float iz1 = cz + (axis_u.z * ring[i][0] * ru +
                   axis_v.z * ring[i][1] * rv) * 0.62f;
        float ix2 = cx + (axis_u.x * ring[j][0] * ru +
                   axis_v.x * ring[j][1] * rv) * 0.62f;
        float iz2 = cz + (axis_u.z * ring[j][0] * ru +
                   axis_v.z * ring[j][1] * rv) * 0.62f;
        float ox1 = cx + axis_u.x * ring[i][0] * ru +
                   axis_v.x * ring[i][1] * rv;
        float oz1 = cz + axis_u.z * ring[i][0] * ru +
                   axis_v.z * ring[i][1] * rv;
        float ox2 = cx + axis_u.x * ring[j][0] * ru +
                   axis_v.x * ring[j][1] * rv;
        float oz2 = cz + axis_u.z * ring[j][0] * ru +
                   axis_v.z * ring[j][1] * rv;
        float iy1 = height_fn ? height_fn(ix1, iz1, height_ctx) + cy : cy;
        float iy2 = height_fn ? height_fn(ix2, iz2, height_ctx) + cy : cy;
        float oy1 = height_fn ? height_fn(ox1, oz1, height_ctx) + cy : cy;
        float oy2 = height_fn ? height_fn(ox2, oz2, height_ctx) + cy : cy;
        emit_vertex tri[3];
        tri[0] = eva(cx, center_y, cz, 54, 60, 70, alpha);
        tri[1] = eva(ix1, iy1, iz1, 54, 60, 70, alpha);
        tri[2] = eva(ix2, iy2, iz2, 54, 60, 70, alpha);
        batch_triangle(core, vp, cam, tri);
        if (pen_alpha == 0) continue;
        tri[0] = eva(ix1, iy1, iz1, 54, 60, 70, pen_alpha);
        tri[1] = eva(ox1, oy1, oz1, 54, 60, 70, 0);
        tri[2] = eva(ox2, oy2, oz2, 54, 60, 70, 0);
        batch_triangle(batch, vp, cam, tri);
        tri[0] = eva(ix1, iy1, iz1, 54, 60, 70, pen_alpha);
        tri[1] = eva(ox2, oy2, oz2, 54, 60, 70, 0);
        tri[2] = eva(ix2, iy2, iz2, 54, 60, 70, pen_alpha);
        batch_triangle(batch, vp, cam, tri);
    }
}

static void emit_contact_shadow_ex(batch_t *batch, const mge_mat4 *vp,
                                   mge_vec3 cam, float cx, float cy,
                                   float cz, mge_vec3 axis_u,
                                   mge_vec3 axis_v, float ru, float rv,
                                   unsigned char alpha, float height,
                                   float fade_start, float fade_end,
                                   shadow_height_fn height_fn,
                                   void *height_ctx)
{
    float dx = cx - cam.x, dz = cz - cam.z;
    float dist2 = dx * dx + dz * dz;
    float fade = mge_fx_shadow_distance_fade(dist2, fade_start, fade_end);
    mge_fx_shadow_projection proj;
    unsigned char core_alpha;
    float max_offset;
    float tail_x, tail_z;

    if (fade <= 0.0f || alpha == 0) return;
    if (!(height > 0.0f)) height = (ru + rv) * 0.45f;
    proj = mge_fx_shadow_project(
        height, mge_vec3_make(SUN_DIR_X, SUN_DIR_Y, SUN_DIR_Z),
        height * 1.6f);
    /* Camada UNICA: nucleo+cauda somavam alpha no centro e
     * objetos vizinhos empilhavam ate mancha preta. Teto duro
     * 30/128 no centro, borda 0: ancora sem virar buraco. */
    core_alpha = mge_fx_shadow_alpha(
        (unsigned char)(alpha * 0.38f), fade, proj.alpha_scale);
    if (core_alpha > 30) core_alpha = 30;
    if (core_alpha == 0) return;

    /* A cauda nao descola do objeto: deslocamento limitado ao
     * raio da pegada (sombra longa de verdade e a do predio). */
    max_offset = (ru > rv ? ru : rv) * 0.85f;
    tail_x = proj.offset_x * 0.55f;
    tail_z = proj.offset_z * 0.55f;
    if (tail_x * tail_x + tail_z * tail_z > max_offset * max_offset) {
        float len = sqrtf(tail_x * tail_x + tail_z * tail_z);
        if (len > 0.0f) {
            tail_x *= max_offset / len;
            tail_z *= max_offset / len;
        }
    }
    (void)dist2;
    emit_contact_shadow_layer(
        batch, vp, cam, cx + tail_x * 0.35f, cy, cz + tail_z * 0.35f,
        axis_u, axis_v, ru, rv, core_alpha, height_fn, height_ctx);
}

static void emit_contact_shadow(batch_t *batch, const mge_mat4 *vp,
                                mge_vec3 cam, float cx, float cy, float cz,
                                mge_vec3 axis_u, mge_vec3 axis_v,
                                float ru, float rv, unsigned char alpha)
{
    emit_contact_shadow_ex(batch, vp, cam, cx, cy, cz, axis_u, axis_v,
                           ru, rv, alpha, 0.0f, 34.0f, 48.0f,
                           NULL, NULL);
}

/* Bloom dosado: halo billboard alpha (centro quente, borda 0). */
static void emit_glow(batch_t *batch, const mge_mat4 *vp,
                      mge_vec3 cam, mge_vec3 center, float radius,
                      unsigned char r, unsigned char g,
                      unsigned char b, unsigned char alpha)
{
    mge_vec3 to_cam = mge_vec3_make(cam.x - center.x,
                                    cam.y - center.y,
                                    cam.z - center.z);
    float len = sqrtf(to_cam.x * to_cam.x + to_cam.y * to_cam.y +
                      to_cam.z * to_cam.z) + 0.001f;
    mge_vec3 fwd = mge_vec3_scale(to_cam, 1.0f / len);
    mge_vec3 right = mge_vec3_cross(mge_vec3_make(0, 1, 0), fwd);
    mge_vec3 up = mge_vec3_cross(fwd, right);
    static const float ring[8][2] = {
        {1,0},{0.71f,0.71f},{0,1},{-0.71f,0.71f},
        {-1,0},{-0.71f,-0.71f},{0,-1},{0.71f,-0.71f}
    };
    int i;
    if (!cfg_effects) return; /* compat: glow desligado */
    if (len > 38.0f) {
        return;
    }
    for (i = 0; i < 8; i++) {
        int j = (i + 1) % 8;
        emit_vertex tri[3];
        mge_vec3 p1, p2;
        p1 = mge_vec3_add(center,
            mge_vec3_add(mge_vec3_scale(right, ring[i][0] * radius),
                         mge_vec3_scale(up, ring[i][1] * radius)));
        p2 = mge_vec3_add(center,
            mge_vec3_add(mge_vec3_scale(right, ring[j][0] * radius),
                         mge_vec3_scale(up, ring[j][1] * radius)));
        tri[0] = eva(center.x, center.y, center.z, r, g, b, alpha);
        tri[1] = eva(p1.x, p1.y, p1.z, r, g, b, 0);
        tri[2] = eva(p2.x, p2.y, p2.z, r, g, b, 0);
        batch_triangle(batch, vp, cam, tri);
    }
}


/* Backdrop 3D real: anel de montanhas + skyline distante em
 * geometria do mundo ao redor da camera (parallax natural,
 * fog pre-mistura). Custo: ~112 tri flat, sem textura/VRAM. */
static float hash01(int cx, int cz, int i);
static void emit_backdrop(batch_t *batch, const mge_mat4 *vp,
                          mge_vec3 cam, int skyline)
{
    int i;
    /* Recorrencia de rotacao: sem sinf/cosf por segmento
     * (antes ~84/frame). passo=2pi/28, meio passo p/ o pico. */
    float s0 = 0.0f, c0 = 1.0f;
    const float cs = 0.97492791f, sn = 0.22252093f;
    const float ch = 0.99371221f, sh = 0.11196448f;
    for (i = 0; i < 28; i++) {
        float s1 = s0 * cs + c0 * sn, c1 = c0 * cs - s0 * sn;
        float sm = s0 * ch + c0 * sh, cm = c0 * ch - s0 * sh;
        /* crista continua (Chapada): altura varia suave por
         * segmento, sem pico-espinho de triangulo unico */
        float h0 = (skyline ? 28.0f : 11.0f) +
                   hash01(i, 3, 7) * (skyline ? 26.0f : 6.0f);
        float h1 = (skyline ? 28.0f : 11.0f) +
                   hash01((i + 1) % 28, 3, 7) * (skyline ? 26.0f : 6.0f);
        float r = skyline ? 78.0f : 110.0f;
        float by = skyline ? -2.0f : -8.0f;
        emit_vertex tri[3];
        tri[0] = ev(cam.x + s0 * r, by, cam.z - c0 * r, 0, 0, 138, 172, 166);
        tri[1] = ev(cam.x + s0 * r, h0, cam.z - c0 * r, 0, 0, 164, 196, 190);
        tri[2] = ev(cam.x + s1 * r, h1, cam.z - c1 * r, 0, 0, 164, 196, 190);
        batch_triangle(batch, vp, cam, tri);
        tri[0] = ev(cam.x + s0 * r, by, cam.z - c0 * r, 0, 0, 138, 172, 166);
        tri[1] = ev(cam.x + s1 * r, h1, cam.z - c1 * r, 0, 0, 164, 196, 190);
        tri[2] = ev(cam.x + s1 * r, by, cam.z - c1 * r, 0, 0, 128, 164, 160);
        batch_triangle(batch, vp, cam, tri);
        if (!skyline) {
            float nr = 86.0f;
            float nh0 = 3.0f + hash01(i, 9, 3) * 3.5f;
            float nh1 = 3.0f + hash01((i + 1) % 28, 9, 3) * 3.5f;
            emit_vertex q[3];
            q[0] = ev(cam.x + s0 * nr, -6.0f, cam.z - c0 * nr, 0, 0, 112, 150, 128);
            q[1] = ev(cam.x + s0 * nr, nh0, cam.z - c0 * nr, 0, 0, 136, 174, 150);
            q[2] = ev(cam.x + s1 * nr, nh1, cam.z - c1 * nr, 0, 0, 136, 174, 150);
            batch_triangle(batch, vp, cam, q);
            q[0] = ev(cam.x + s0 * nr, -6.0f, cam.z - c0 * nr, 0, 0, 112, 150, 128);
            q[1] = ev(cam.x + s1 * nr, nh1, cam.z - c1 * nr, 0, 0, 136, 174, 150);
            q[2] = ev(cam.x + s1 * nr, -6.0f, cam.z - c1 * nr, 0, 0, 106, 144, 124);
            batch_triangle(batch, vp, cam, q);
        }
        if (skyline && (i % 2) == 0) {
            float bh = 10.0f + (float)((i * 53) % 9) * 2.0f;
            float br = 70.0f;
            emit_vertex q[3];
            q[0] = ev(cam.x + s0 * br, 0.0f,
                      cam.z - c0 * br, 0, 0, 78, 86, 118);
            q[1] = ev(cam.x + s0 * br, bh,
                      cam.z - c0 * br, 0, 0, 104, 110, 138);
            q[2] = ev(cam.x + sm * br, bh,
                      cam.z - cm * br, 0, 0, 98, 104, 132);
            batch_triangle(batch, vp, cam, q);
            q[0] = ev(cam.x + s0 * br, 0.0f,
                      cam.z - c0 * br, 0, 0, 78, 86, 118);
            q[1] = ev(cam.x + sm * br, bh,
                      cam.z - cm * br, 0, 0, 98, 104, 132);
            q[2] = ev(cam.x + sm * br, 0.0f,
                      cam.z - cm * br, 0, 0, 72, 80, 112);
            batch_triangle(batch, vp, cam, q);
        }
        s0 = s1; c0 = c1;
    }
}

/* Caixa procedural (predio): topo + 4 lados, sombreamento por face. */
static float facade_u_off = 0.0f, facade_v_off = 0.0f;
static float facade_density = 1.0f;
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
    float urep = (2.0f * half) / 5.1f * facade_density;
    float vrep = height / 5.1f;
    int sg = skip_guard_begin(cx, y_base + height * 0.5f, cz,
        sqrtf(2.0f * half * half + height * height * 0.25f), cam);
    if (urep < 0.7f) urep = 0.7f;
    if (vrep < 0.7f) vrep = 0.7f;
    for (f = 0; f < 5; f++) {
        /* Backface: face virada para longe da camera nao desenha
         * (caixa convexa fechada; metade dos triangulos some). */
        if (f == 0 && cam.y < y1) continue;
        if (f == 1 && cam.z < z1) continue;
        if (f == 2 && cam.z > z0) continue;
        if (f == 3 && cam.x < x1) continue;
        if (f == 4 && cam.x > x0) continue;
        emit_vertex corner[4];
        emit_vertex tri[3];
        static const float fnorm[5][3] = {
            {0, 1, 0}, {0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}
        };
        unsigned char br = r, bg = g, bb = b;
        if (f == 0) { /* telhado puxa para cinza quente */
            br = (unsigned char)((r + 118) / 2);
            bg = (unsigned char)((g + 112) / 2);
            bb = (unsigned char)((b + 116) / 2);
        }
        for (i = 0; i < 4; i++) {
            float fx = faces[f][i * 3 + 0];
            float fy = faces[f][i * 3 + 1];
            float fz = faces[f][i * 3 + 2];
            float px = fx ? x1 : x0;
            float py = fy ? y1 : y0;
            float pz = fz ? z1 : z0;
            float u, v, nx, ny, nz, ao;
            if (f == 0) {
                u = fx * urep;
                v = fz * urep;
                /* Normal do telhado inclina p/ o canto: gradiente. */
                nx = (fx - 0.5f) * 0.55f;
                ny = 1.0f;
                nz = (fz - 0.5f) * 0.55f;
                ao = 1.0f;
            } else {
                if (f == 1 || f == 2) {
                    u = fx * urep;
                } else {
                    u = fz * urep;
                }
                v = (1.0f - fy) * vrep;
                /* Topo pega ceu/sol, base afunda (AO): a normal
                 * gira e o brilho cai na base = volume Gouraud. */
                nx = fnorm[f][0];
                ny = fy ? 0.38f : -0.18f;
                nz = fnorm[f][2];
                ao = fy ? 1.0f : 0.70f;
            }
            if (f != 0) {
                u += facade_u_off;
                v += facade_v_off;
            }
            corner[i] = evn(px, py, pz, u, v, br, bg, bb,
                            nx, ny, nz, ao);
        }
        tri[0] = corner[0]; tri[1] = corner[1]; tri[2] = corner[2];
        batch_triangle(batch, vp, cam, tri);
        tri[0] = corner[0]; tri[1] = corner[2]; tri[2] = corner[3];
        batch_triangle(batch, vp, cam, tri);
    }
    skip_guard_end(sg);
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
    static const float combo[4][2] = {{-1, -1}, {1, -1},
                                      {1, 1}, {-1, 1}};
    mge_vec3 axis[3];
    float half[3];
    int f, k;
    axis[0] = bx; axis[1] = by; axis[2] = bz;
    half[0] = hx; half[1] = hy; half[2] = hz;
    {
        int sg = skip_guard_begin(center.x, center.y, center.z,
            sqrtf(hx * hx + hy * hy + hz * hz), cam);
        float tcx = cam.x - center.x;
        float tcy = cam.y - center.y;
        float tcz = cam.z - center.z;
    for (f = 0; f < 6; f++) {
        int a = f / 2;
        float sign = (f & 1) ? -1.0f : 1.0f;
        int u = (a + 1) % 3, v = (a + 2) % 3;
        emit_vertex corner[4];
        emit_vertex tri[3];
        if (sign * (axis[a].x * tcx + axis[a].y * tcy +
                    axis[a].z * tcz) <= 0.0f) {
            continue; /* backface */
        }
        {
            float bevel = (hx > 0.32f || hy > 0.32f ||
                           hz > 0.32f) ? 0.42f : 0.0f;
            for (k = 0; k < 4; k++) {
                float c[3];
                float px, py, pz, nx, ny, nz;
                c[a] = sign * half[a];
                c[u] = combo[k][0] * half[u];
                c[v] = combo[k][1] * half[v];
                px = center.x + axis[0].x * c[0] + axis[1].x * c[1] +
                     axis[2].x * c[2];
                py = center.y + axis[0].y * c[0] + axis[1].y * c[1] +
                     axis[2].y * c[2];
                pz = center.z + axis[0].z * c[0] + axis[1].z * c[1] +
                     axis[2].z * c[2];
                nx = axis[a].x * sign + axis[u].x * combo[k][0] * bevel +
                     axis[v].x * combo[k][1] * bevel;
                ny = axis[a].y * sign + axis[u].y * combo[k][0] * bevel +
                     axis[v].y * combo[k][1] * bevel;
                nz = axis[a].z * sign + axis[u].z * combo[k][0] * bevel +
                     axis[v].z * combo[k][1] * bevel;
                corner[k] = evn(px, py, pz, 0.0f, 0.0f, r, g, b,
                                nx, ny, nz, 1.0f);
            }
        }
        tri[0] = corner[0]; tri[1] = corner[1]; tri[2] = corner[2];
        batch_triangle(batch, vp, cam, tri);
        tri[0] = corner[0]; tri[1] = corner[2]; tri[2] = corner[3];
        batch_triangle(batch, vp, cam, tri);
    }
    skip_guard_end(sg);
    }
}

/* Caixa orientada com envmap dependente da vista: o vetor
 * refletido (camera -> superficie -> ambiente) escolhe o UV da
 * textura compartilhada 128, Fresnel reforca o reflexo no
 * angulo rasante e o especular marca o sol. Vidro usa strength
 * alto/roughness baixo; pintura, reflexo mais contido. */
static void emit_oriented_box_env_ex(batch_t *batch, const mge_mat4 *vp,
                                     mge_vec3 cam, mge_vec3 center,
                                     mge_vec3 bx, mge_vec3 by,
                                     mge_vec3 bz,
                                     float hx, float hy, float hz,
                                     unsigned char r, unsigned char g,
                                     unsigned char b,
                                     float strength, float roughness)
{
    static const float combo[4][2] = {{-1, -1}, {1, -1},
                                      {1, 1}, {-1, 1}};
    mge_vec3 axis[3];
    float half[3];
    int f, k;
    axis[0] = bx; axis[1] = by; axis[2] = bz;
    half[0] = hx; half[1] = hy; half[2] = hz;
    {
        int sg = skip_guard_begin(center.x, center.y, center.z,
            sqrtf(hx * hx + hy * hy + hz * hz), cam);
        float tcx = cam.x - center.x;
        float tcy = cam.y - center.y;
        float tcz = cam.z - center.z;
    for (f = 0; f < 6; f++) {
        int a = f / 2;
        float sign = (f & 1) ? -1.0f : 1.0f;
        int u = (a + 1) % 3, v = (a + 2) % 3;
        emit_vertex corner[4];
        emit_vertex tri[3];
        if (sign * (axis[a].x * tcx + axis[a].y * tcy +
                    axis[a].z * tcz) <= 0.0f) {
            continue;
        }
        for (k = 0; k < 4; k++) {
            float c[3];
            float px, py, pz, nx, ny, nz, eu, evv, boost;
            unsigned char vr, vg, vb;
            c[a] = sign * half[a];
            c[u] = combo[k][0] * half[u];
            c[v] = combo[k][1] * half[v];
            px = center.x + axis[0].x * c[0] + axis[1].x * c[1] +
                 axis[2].x * c[2];
            py = center.y + axis[0].y * c[0] + axis[1].y * c[1] +
                 axis[2].y * c[2];
            pz = center.z + axis[0].z * c[0] + axis[1].z * c[1] +
                 axis[2].z * c[2];
            nx = (axis[a].x * sign + axis[u].x * combo[k][0] * 0.55f +
                  axis[v].x * combo[k][1] * 0.55f) * 0.82f;
            ny = (axis[a].y * sign + axis[u].y * combo[k][0] * 0.55f +
                  axis[v].y * combo[k][1] * 0.55f) * 0.82f;
            nz = (axis[a].z * sign + axis[u].z * combo[k][0] * 0.55f +
                  axis[v].z * combo[k][1] * 0.55f) * 0.82f;
            {
                mge_fx_reflection refl = mge_fx_reflection_sample(
                    mge_vec3_make(nx, ny, nz),
                    mge_vec3_make(cam.x - px, cam.y - py, cam.z - pz),
                    mge_vec3_make(SUN_DIR_X, SUN_DIR_Y, SUN_DIR_Z),
                    roughness, strength);
                float du = refl.u - 0.599f;
                float spec_add;
                if (du > 0.5f) du -= 1.0f;
                if (du < -0.5f) du += 1.0f;
                /* Ancora no blob do sol pintado no envmap
                 * (92/128, 70/128) p/ o brilho cair no lugar. */
                eu = 0.719f + du;
                evv = 0.547f + (refl.v - 0.295f);
                if (eu < 0.035f) eu = 0.035f;
                if (eu > 0.965f) eu = 0.965f;
                if (evv < 0.035f) evv = 0.035f;
                if (evv > 0.965f) evv = 0.965f;
                boost = 0.68f + 0.38f * refl.energy +
                        0.18f * (ny * 0.5f + 0.5f);
                spec_add = refl.specular * 96.0f;
                vr = (unsigned char)(r * boost + spec_add > 255 ?
                                     255 : r * boost + spec_add);
                vg = (unsigned char)(g * boost + spec_add * 0.92f > 255 ?
                                     255 : g * boost + spec_add * 0.92f);
                vb = (unsigned char)(b * boost + spec_add * 0.78f > 255 ?
                                     255 : b * boost + spec_add * 0.78f);
            }
            corner[k] = evn(px, py, pz, eu, evv, vr, vg, vb,
                            nx, ny, nz, 1.0f);
        }
        tri[0] = corner[0]; tri[1] = corner[1]; tri[2] = corner[2];
        batch_triangle(batch, vp, cam, tri);
        tri[0] = corner[0]; tri[1] = corner[2]; tri[2] = corner[3];
        batch_triangle(batch, vp, cam, tri);
    }
    skip_guard_end(sg);
    }
}

static unsigned int chunk_hash(int cx, int cz, int i)
{
    unsigned int h = (unsigned int)cx * 374761393u +
                     (unsigned int)cz * 668265263u +
                     (unsigned int)i * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static float hash01(int cx, int cz, int i)
{
    return (float)(chunk_hash(cx, cz, i) & 0xFFFFu) / 65535.0f;
}

/* Mapa de verdade lowpoly: zoneamento deterministico por chunk.
 * Centro denso, bairro de casas a oeste, fazenda a leste,
 * mato/parque ao sul, terreno vazio ao norte (rio+ponte).
 * Desenho e colisao leem a MESMA zona (building_params). */
enum {
    ZONE_CENTRO = 0, ZONE_BAIRRO, ZONE_FAZENDA,
    ZONE_MATO, ZONE_VAZIO
};
/* Mapa grande PLANEJADO 240x240 m (chunks -8..7): distritos
 * desenhados a mao sobre a grade, nao repeticao infinita.
 * Centro denso | bairro casas oeste | fazenda leste |
 * mato/parque sul | planicie+rio norte | suburbio de transicao. */
static int map_zone(int cx, int cz)
{
    if (cx >= -1 && cx <= 1 && cz >= -1 && cz <= 1)
        return ZONE_CENTRO;
    if (cx <= -2 && cz >= -3 && cz <= 2) return ZONE_BAIRRO;
    if (cx >= 3 && cz >= -3 && cz <= 2) return ZONE_FAZENDA;
    if (cz >= 3) return ZONE_MATO;
    if (cz <= -3) return ZONE_VAZIO;
    return ZONE_BAIRRO; /* suburbio: casas baixas de transicao */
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
    static int tick = 0;
    int ccx, ccz, dx, dz, n;
    /* 81 pedidos/frame era desperdicio: a camera nao muda de
     * chunk em 6 frames; carrega 12 por chamada p/ compensar. */
    if ((tick++ % 6) != 0) {
        return;
    }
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
    for (n = 0; n < 12; n++) {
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
    int zone = map_zone(cx, cz);
    if (detail) {
        if (zone == ZONE_MATO || zone == ZONE_VAZIO) {
            return 0; /* mato/terreno vazio: sem predio nem colisao */
        }
        if (zone == ZONE_FAZENDA && i >= 2) return 0;
        if (zone == ZONE_BAIRRO && i >= 3) return 0;
        *bx = ox + 5.5f + (i & 1) * 5.0f +
              (hash01(cx, cz, i) - 0.5f) * 1.2f;
        *bz = oz + 5.5f + (i >> 1) * 5.0f +
              (hash01(cx, cz, i + 10) - 0.5f) * 1.2f;
        *half = 1.4f + hash01(cx, cz, i + 20) * 1.1f;
        {
            float h01 = hash01(cx, cz, i + 30);
            *height = h01 < 0.25f ? 3.2f + h01 * 12.0f :
                      h01 < 0.8f ? 6.0f + h01 * 9.0f :
                                   13.0f + h01 * 7.0f;
        }
        if (zone == ZONE_BAIRRO) { /* casa baixa com telhado */
            *half = 1.7f + hash01(cx, cz, i + 20) * 0.6f;
            *height = 3.0f + hash01(cx, cz, i + 30) * 1.6f;
        } else if (zone == ZONE_FAZENDA && i == 0) { /* celeiro */
            *bx = ox + 8.0f; *bz = oz + 6.0f;
            *half = 2.6f; *height = 4.4f;
        } else if (zone == ZONE_FAZENDA && i == 1) { /* silo */
            *bx = ox + 12.2f; *bz = oz + 5.0f;
            *half = 1.05f; *height = 7.2f;
        }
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
    return collide_xz(grid, cam_pos, 0.6f, 1, NULL);
}

/* Ponto dentro de predio/caixa/chunk (com margem)? So olha o
 * chunk do ponto e vizinhos se estiver perto da borda. */
static int point_blocked(const mge_world_grid *grid,
                         float x, float y, float z, float margin)
{
    int ccx, ccz, dx, dz, i;
    float lx, lz;
    mge_chunk_coords(grid, x, z, &ccx, &ccz);
    lx = x - ccx * CHUNK_SIZE;
    lz = z - ccz * CHUNK_SIZE;
    for (dz = -1; dz <= 1; dz++) {
        if (dz < 0 && lz > 2.5f) continue;
        if (dz > 0 && lz < CHUNK_SIZE - 2.5f) continue;
        for (dx = -1; dx <= 1; dx++) {
            int cx, cz;
            if (dx < 0 && lx > 2.5f) continue;
            if (dx > 0 && lx < CHUNK_SIZE - 2.5f) continue;
            cx = ccx + dx;
            cz = ccz + dz;
            for (i = 0; i < 4; i++) {
                float bx, bz, half, height;
                if (!building_params(cx, cz, i, 1, &bx, &bz, &half,
                                     &height)) {
                    continue;
                }
                if (y < height + margin &&
                    x > bx - half - margin && x < bx + half + margin &&
                    z > bz - half - margin && z < bz + half + margin) {
                    return 1;
                }
            }
        }
    }
    for (i = 0; i < 5; i++) {
        if (y < 2.2f + margin &&
            x > crate_pos[i][0] - 1.1f - margin &&
            x < crate_pos[i][0] + 1.1f + margin &&
            z > crate_pos[i][1] - 1.1f - margin &&
            z < crate_pos[i][1] + 1.1f + margin) {
            return 1;
        }
    }
    if (chunk_loaded) {
        float ox = chunk_target.coord_x * CHUNK_SIZE;
        float oz = chunk_target.coord_z * CHUNK_SIZE;
        u32 c;
        for (c = 0; c < chunk_target.collider_count; c++) {
            const mge_aabb *col = &chunk_colliders[c];
            if (y < col->max.y + margin &&
                x > col->min.x + ox - margin &&
                x < col->max.x + ox + margin &&
                z > col->min.z + oz - margin &&
                z < col->max.z + oz + margin) {
                return 1;
            }
        }
    }
    return 0;
}

/* Camera chase sem raspar/atravessar predio: marcha do carro ate
 * a posicao desejada e puxa a camera para antes do primeiro
 * bloqueio, levantando um pouco para nao perder o carro de vista. */
static void camera_avoid_buildings(const mge_world_grid *grid,
                                   mge_vec3 car_pos, mge_vec3 *cam_pos)
{
    mge_vec3 origin = mge_vec3_make(car_pos.x, car_pos.y + 1.6f,
                                    car_pos.z);
    int i;
    for (i = 1; i <= 24; i++) {
        float t = (float)i / 24.0f;
        mge_vec3 p = mge_vec3_add(
            origin, mge_vec3_scale(mge_vec3_sub(*cam_pos, origin), t));
        if (point_blocked(grid, p.x, p.y, p.z, 0.45f)) {
            float safe = (float)(i - 1) / 24.0f;
            if (safe < 0.22f) safe = 0.22f;
            *cam_pos = mge_vec3_add(
                origin,
                mge_vec3_scale(mge_vec3_sub(*cam_pos, origin), safe));
            cam_pos->y += (1.0f - safe) * 2.5f;
            return;
        }
    }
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
        if (ped_hit_cooldown <= 0.0f &&
            mge_vehicle_speed(&vehicle) > 4.0f) {
            ped_hit_cooldown = 1.0f;
            vehicle.velocity = mge_vec3_scale(vehicle.velocity, 0.72f);
            audio_crash(0.5f);
        }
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
        if ((ped->x - cam_pos.x) * (ped->x - cam_pos.x) +
                (ped->z - cam_pos.z) * (ped->z - cam_pos.z) >
                42.0f * 42.0f ||
            !box_visible(ped->x, 0.9f, ped->z, 1.0f, 1.0f, 1.0f)) {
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

/* Definido em forest_demo.h (incluido adiante). */
static float rm_shadow_receiver_y(float x, float z, void *ctx);

static void emit_vehicle(batch_t *batch, batch_t *batch_env,
                         batch_t *batch_alpha, batch_t *batch_glow,
                         const mge_mat4 *vp, mge_vec3 cam_pos,
                         shadow_height_fn shadow_height)
{
    mge_vec3 fwd = mge_vehicle_forward(&vehicle);
    mge_vec3 right = mge_vehicle_right(&vehicle);
    mge_vec3 back = mge_vec3_scale(fwd, -1.0f);
    mge_vec3 up = mge_vec3_make(0.0f, 1.0f, 0.0f);
    mge_vec3 base = vehicle.position;
    int sx, sz;
    /* Suspensao/rolagem/arfagem: carroceria inclina na curva,
     * mergulha ao frear e levanta ao acelerar. So visual,
     * derivado do estado fisico; rodas ficam no chao. */
    {
        static float body_roll = 0.0f, body_pitch = 0.0f;
        static float prev_speed = 0.0f;
        float spd = mge_vehicle_forward_speed(&vehicle);
        float accel = spd - prev_speed;
        prev_speed = spd;
        body_roll += ((-last_steer * spd * 0.006f) - body_roll) * 0.18f;
        body_pitch += ((accel * 0.010f) - body_pitch) * 0.18f;
        if (body_roll > 0.09f) body_roll = 0.09f;
        if (body_roll < -0.09f) body_roll = -0.09f;
        if (body_pitch > 0.07f) body_pitch = 0.07f;
        if (body_pitch < -0.07f) body_pitch = -0.07f;
        up = mge_vec3_add(up, mge_vec3_scale(right, body_roll));
        up = mge_vec3_add(up, mge_vec3_scale(fwd, body_pitch));
        right = mge_vec3_cross(up, back);
    }
    if (!box_visible(base.x, base.y + 0.7f, base.z, 2.8f, 1.2f, 2.8f)) {
        return;
    }
    /* Sombra de contato sob o carro, no receptor real quando
     * ha relevo (bias 0,035) ou no plano procedural. */
    emit_contact_shadow_ex(batch_alpha, vp, cam_pos, base.x,
                           shadow_height ? 0.035f : base.y + 0.052f,
                           base.z, right, fwd, 1.45f, 2.75f, 34,
                           1.35f, 42.0f, 58.0f,
                           shadow_height, NULL);
    /* Carroceria, nariz, cabine de vidro, teto e aerofolio. */
    emit_oriented_box_env_ex(batch_env, vp, cam_pos,
                      mge_vec3_make(base.x, base.y + 0.52f, base.z),
                      right, up, back, 0.95f, 0.34f, 2.0f,
                      176, 52, 44, 0.48f, 0.36f);
    emit_oriented_box_env_ex(batch_env, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, base.y + 0.42f, base.z),
                     mge_vec3_scale(fwd, 1.85f)),
        right, up, back, 0.88f, 0.24f, 0.45f, 190, 42, 36,
        0.48f, 0.36f);
    emit_oriented_box_env_ex(batch_env, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, base.y + 1.08f, base.z),
                     mge_vec3_scale(back, 0.25f)),
        right, up, back, 0.80f, 0.34f, 0.95f, 96, 140, 190,
        0.95f, 0.08f); /* vidro */
    emit_oriented_box_env_ex(batch_env, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, base.y + 1.44f, base.z),
                     mge_vec3_scale(back, 0.25f)),
        right, up, back, 0.84f, 0.07f, 1.0f, 196, 70, 58,
        0.58f, 0.30f); /* pintura */
    emit_oriented_box(batch, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, base.y + 1.02f, base.z),
                     mge_vec3_scale(back, 1.95f)),
        right, up, back, 0.95f, 0.06f, 0.30f, 40, 40, 48);
    {
        /* Silhueta com curvas por segmentos: para-brisa e
         * vidro traseiro inclinados, capo inclinado, saias,
         * retrovisores e suportes do aerofolio. */
        float ca = 0.8192f, sa = 0.5736f; /* ~35 graus */
        mge_vec3 up_f = mge_vec3_add(mge_vec3_scale(up, ca),
                                     mge_vec3_scale(fwd, sa));
        mge_vec3 back_f = mge_vec3_cross(right, up_f);
        mge_vec3 up_b = mge_vec3_add(mge_vec3_scale(up, ca),
                                     mge_vec3_scale(back, sa));
        mge_vec3 back_b = mge_vec3_cross(right, up_b);
        emit_oriented_box_env_ex(batch_env, vp, cam_pos,
            mge_vec3_add(mge_vec3_make(base.x, base.y + 1.05f, base.z),
                         mge_vec3_scale(fwd, 0.72f)),
            right, up_f, back_f, 0.78f, 0.42f, 0.05f, 110, 155, 205,
            0.95f, 0.08f);
        emit_oriented_box_env_ex(batch_env, vp, cam_pos,
            mge_vec3_add(mge_vec3_make(base.x, base.y + 1.05f, base.z),
                         mge_vec3_scale(back, 1.18f)),
            right, up_b, back_b, 0.78f, 0.40f, 0.05f, 92, 132, 182,
            0.95f, 0.08f);
        emit_oriented_box_env_ex(batch_env, vp, cam_pos,
            mge_vec3_add(mge_vec3_make(base.x, base.y + 0.78f, base.z),
                         mge_vec3_scale(fwd, 1.55f)),
            right, up_f, back_f, 0.86f, 0.05f, 0.55f, 188, 62, 52,
            0.58f, 0.30f);
        for (sx = -1; sx <= 1; sx += 2) {
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_add(mge_vec3_make(base.x, base.y + 0.24f, base.z),
                             mge_vec3_scale(right, sx * 0.97f)),
                right, up, back, 0.04f, 0.14f, 1.7f, 40, 40, 48);
            emit_oriented_box_env_ex(batch_env, vp, cam_pos,
                mge_vec3_add(
                    mge_vec3_add(mge_vec3_make(base.x, base.y + 1.08f, base.z),
                                 mge_vec3_scale(right, sx * 0.98f)),
                    mge_vec3_scale(fwd, 0.62f)),
                right, up, back, 0.10f, 0.09f, 0.16f, 190, 46, 40,
                0.72f, 0.18f);
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_add(
                    mge_vec3_add(mge_vec3_make(base.x, base.y + 0.88f, base.z),
                                 mge_vec3_scale(right, sx * 0.72f)),
                    mge_vec3_scale(back, 1.95f)),
                right, up, back, 0.05f, 0.16f, 0.08f, 40, 40, 48);
        }
    }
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
            wheel.y = base.y + 0.36f;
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
            emit_oriented_box_env_ex(batch_env, vp, cam_pos,
                mge_vec3_add(wheel,
                             mge_vec3_scale(wright, sx * 0.21f)),
                wright, wup, wback, 0.03f, 0.18f, 0.18f,
                200, 205, 215, 0.88f, 0.16f);
        }
    }
    /* Piscina de luz do farol no asfalto a frente. */
    if (cfg_effects)
    {
        mge_vec3 c[4];
        emit_vertex tri[3];
        int k;
        const float combo[4][2] = {{-1.5f,2.3f},{1.5f,2.3f},
                                   {2.3f,8.5f},{-2.3f,8.5f}};
        for (k = 0; k < 4; k++) {
            c[k] = mge_vec3_add(base,
                mge_vec3_add(mge_vec3_scale(right, combo[k][0]),
                             mge_vec3_scale(fwd, combo[k][1])));
            c[k].y = base.y + 0.055f;
        }
        tri[0]=eva(c[0].x,c[0].y,c[0].z,255,226,160,46);
        tri[1]=eva(c[1].x,c[1].y,c[1].z,255,226,160,46);
        tri[2]=eva(c[2].x,c[2].y,c[2].z,255,226,160,0);
        batch_triangle(batch_alpha, vp, cam_pos, tri);
        tri[0]=eva(c[0].x,c[0].y,c[0].z,255,226,160,46);
        tri[1]=eva(c[2].x,c[2].y,c[2].z,255,226,160,0);
        tri[2]=eva(c[3].x,c[3].y,c[3].z,255,226,160,0);
        batch_triangle(batch_alpha, vp, cam_pos, tri);
    }
    /* Traseira detalhada: para-choque escuro, difusor com
     * aletas, escapamentos duplos cromados, barra de lanterna
     * ligando os farois traseiros e placa com moldura. */
    emit_oriented_box(batch, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, base.y + 0.34f, base.z),
                     mge_vec3_scale(back, 2.0f)),
        right, up, back, 0.96f, 0.20f, 0.10f, 34, 34, 40);
    for (sx = -1; sx <= 1; sx += 2) {
        emit_oriented_box_env_ex(batch_env, vp, cam_pos,
            mge_vec3_add(
                mge_vec3_add(mge_vec3_make(base.x, base.y + 0.22f, base.z),
                             mge_vec3_scale(right, sx * 0.55f)),
                mge_vec3_scale(back, 2.12f)),
            right, up, back, 0.11f, 0.09f, 0.16f, 196, 200, 208,
            0.90f, 0.14f);
        emit_oriented_box(batch, vp, cam_pos,
            mge_vec3_add(
                mge_vec3_add(mge_vec3_make(base.x, base.y + 0.22f, base.z),
                             mge_vec3_scale(right, sx * 0.55f)),
                mge_vec3_scale(back, 2.20f)),
            right, up, back, 0.08f, 0.06f, 0.05f, 18, 18, 20);
        emit_oriented_box(batch, vp, cam_pos,
            mge_vec3_add(
                mge_vec3_add(mge_vec3_make(base.x, base.y + 1.02f, base.z),
                             mge_vec3_scale(right, sx * 0.97f)),
                mge_vec3_scale(back, 1.95f)),
            right, up, back, 0.03f, 0.14f, 0.34f, 226, 58, 48);
    }
    emit_oriented_box(batch, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, base.y + 0.66f, base.z),
                     mge_vec3_scale(back, 2.03f)),
        right, up, back, 0.62f, 0.07f, 0.03f, 200, 36, 36);
    emit_oriented_box(batch, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, base.y + 0.52f, base.z),
                     mge_vec3_scale(back, 2.06f)),
        right, up, back, 0.38f, 0.16f, 0.03f, 44, 48, 58);
    emit_oriented_box(batch, vp, cam_pos,
        mge_vec3_add(mge_vec3_make(base.x, base.y + 0.52f, base.z),
                     mge_vec3_scale(back, 2.08f)),
        right, up, back, 0.34f, 0.13f, 0.03f, 238, 238, 232);
    /* Farois e lanternas. */
    for (sx = -1; sx <= 1; sx += 2) {
        mge_vec3 lamp = mge_vec3_add(
            mge_vec3_add(base, mge_vec3_scale(right, sx * 0.6f)),
            mge_vec3_scale(fwd, 2.28f));
        lamp.y = base.y + 0.58f;
        emit_oriented_box(batch, vp, cam_pos, lamp,
                          right, up, back, 0.22f, 0.12f, 0.05f,
                          255, 240, 170);
        emit_glow(batch_glow, vp, cam_pos, lamp, 0.55f,
                  255, 226, 150, 24);
        lamp = mge_vec3_add(
            mge_vec3_add(base, mge_vec3_scale(right, sx * 0.6f)),
            mge_vec3_scale(back, 2.02f));
        lamp.y = base.y + 0.62f;
        emit_oriented_box(batch, vp, cam_pos, lamp,
                          right, up, back, 0.22f, 0.12f, 0.05f,
                          255, 40, 40);
        emit_glow(batch_glow, vp, cam_pos, lamp, 0.42f,
                  255, 60, 50, 40);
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
                  0.28f, 0.11f, 232, 190, 160);
    }
}

#include "rogue_baked.h"
/* Jogador detalhado: asset CC0 KayKit Rogue assado e decimado
 * no pipeline (tools/glb_bake.py: 4263 -> ~1,9k tri, strips
 * ADC), clips Idle/Walk/Run/Jump/Punch, transformado p/
 * posicao/heading e emitido no coletor VU1 (hardware). */
static void emit_player(batch_t *batch, const mge_mat4 *vp,
                        mge_vec3 cam_pos, float t)
{
    int clip = 0, frame, i;
    float speed = sqrtf(player.velocity.x * player.velocity.x +
                        player.velocity.z * player.velocity.z);
    float sy, cy;
    const rogue_clip_t *rc;
    if (vehicle_driving) return;
    if (player_punch > 0.0f) clip = 4;
    else if (!player.on_ground) clip = 3;
    else if (speed > 4.2f) clip = 2;
    else if (speed > 0.4f) clip = 1;
    rc = &rogue_clips[clip];
    if (clip == 4)
        frame = (int)((1.0f - player_punch / 0.55f) * rc->frames);
    else if (clip == 3)
        frame = (int)(t * 10.0f) % rc->frames;
    else
        frame = (int)(player_phase * rc->frames) % rc->frames;
    if (frame < 0) frame = 0;
    if (frame >= rc->frames) frame = rc->frames - 1;
    sy = sinf(player_heading); cy = cosf(player_heading);
    /* Skinning/transform no VU1: EE manda vertice LOCAL cru
     * (pose assada do clip) + matriz modelo; o microprograma
     * aplica modelo->mundo->clip. EE nao rotaciona mais os
     * 1.025 vertices unicos por frame. Fallback CPU rotaciona. */
    {
        static emit_vertex rogue_world[ROGUE_VERTS];
        static float rogue_model[16];
        const short *pos = rc->pos + frame * ROGUE_VERTS * 3;
        const unsigned char *col = rc->col + frame * ROGUE_VERTS * 3;
        int vi, vu_path = vu_world_enabled && batch->vu_verts != NULL &&
            mge_batch_capacity_fits(batch->vu_count, batch->vu_limit, 1,
                                   ROGUE_STRIP_VERTS) &&
            mge_batch_float_valid(player_heading) &&
            /* esfera inteira no frustum: strip cru no VU1;
             * cortando near/borda, CPU clipa (sem spike) */
            sphere_fully_inside(player.position.x,
                                player.position.y + 0.9f,
                                player.position.z, 1.25f);
        /* modelo olha +Z local; frente do mundo = (sin,-cos) */
        /* 0348 proporcao adulta: KayKit e chibi (cabeca gigante
         * no print); escala XZ 0,78 + Y 0,97 afina sem esticar. */
        rogue_model[0] = -cy * 0.78f; rogue_model[1] = 0.0f;
        rogue_model[2] = -sy * 0.78f; rogue_model[3] = 0.0f;
        rogue_model[4] = 0.0f; rogue_model[5] = 0.97f;
        rogue_model[6] = 0.0f; rogue_model[7] = 0.0f;
        rogue_model[8] = sy * 0.78f; rogue_model[9] = 0.0f;
        rogue_model[10] = -cy * 0.78f; rogue_model[11] = 0.0f;
        rogue_model[12] = player.position.x;
        rogue_model[13] = player.position.y;
        rogue_model[14] = player.position.z;
        rogue_model[15] = 1.0f;
        for (vi = 0; vi < ROGUE_VERTS; vi++) {
            float lx = pos[vi * 3] * 0.001f;
            float ly = pos[vi * 3 + 1] * 0.001f;
            float lz = pos[vi * 3 + 2] * 0.001f;
            if (vu_path) {
                rogue_world[vi] = ev(lx, ly, lz, 0, 0,
                    col[vi * 3], col[vi * 3 + 1], col[vi * 3 + 2]);
            } else {
                rogue_world[vi] = ev(
                    player.position.x + (-lx * cy + lz * sy) * 0.78f,
                    player.position.y + ly * 0.97f,
                    player.position.z + (-lx * sy - lz * cy) * 0.78f, 0, 0,
                    col[vi * 3], col[vi * 3 + 1], col[vi * 3 + 2]);
            }
        }
        /* Strip decimado direto no coletor VU1: ~1,9k tri em
         * ~3,0k vertices strip (antes 4.263 tri / 12.789 verts
         * em lista = 78 lotes VU1; agora ~19). Restart ADC
         * codificado em a=0 (code -1 no VU1). Fallback CPU
         * (VU1 desligado) desenha a lista de triangulos. */
        if (vu_path) {
            batch->vu_model = rogue_model;
            batch->strip_start = batch->vu_count;
            batch->strip_segs = rogue_strip_segs;
            batch->strip_seg_count = ROGUE_STRIP_SEGS;
            for (i = 0; i < ROGUE_STRIP_VERTS; i++) {
                emit_vertex v = rogue_world[rogue_strip_idx[i]];
                if (rogue_strip_adc[i]) v.a = 0;
                batch->vu_verts[batch->vu_count++] = v;
            }
        } else {
            for (i = 0; i < ROGUE_TRIS; i++) {
                emit_vertex tri[3];
                tri[0] = rogue_world[rogue_tris[i][0]];
                tri[1] = rogue_world[rogue_tris[i][1]];
                tri[2] = rogue_world[rogue_tris[i][2]];
                batch_triangle(batch, vp, cam_pos, tri);
            }
        }
    }
}

static void emit_quad(batch_t *batch, const mge_mat4 *vp,
                      mge_vec3 cam, float x0, float z0, float x1,
                      float z1, float y, unsigned char r,
                      unsigned char g, unsigned char b)
{
    emit_vertex tri[3];
    /* UV ancorado no mundo: chunks vizinhos compartilham a mesma
     * fase da textura. Reiniciar em 0 por quad criava emendas
     * visiveis no asfalto e nas calcadas a cada limite de chunk. */
    float u0 = x0 / 4.0f, u1 = x1 / 4.0f;
    float v0 = z0 / 4.0f, v1 = z1 / 4.0f;
    /* Contrato code128: quad de piso usa normal+y e AO1 para
     * manter a mesma iluminacao no caminho CPU e VU1. */
    tri[0] = evn(x0, y, z0, u0, v0, r, g, b, 0.0f, 1.0f, 0.0f, 1.0f);
    tri[1] = evn(x1, y, z0, u1, v0, r, g, b, 0.0f, 1.0f, 0.0f, 1.0f);
    tri[2] = evn(x1, y, z1, u1, v1, r, g, b, 0.0f, 1.0f, 0.0f, 1.0f);
    batch_triangle(batch, vp, cam, tri);
    tri[0] = evn(x0, y, z0, u0, v0, r, g, b, 0.0f, 1.0f, 0.0f, 1.0f);
    tri[1] = evn(x1, y, z1, u1, v1, r, g, b, 0.0f, 1.0f, 0.0f, 1.0f);
    tri[2] = evn(x0, y, z1, u0, v1, r, g, b, 0.0f, 1.0f, 0.0f, 1.0f);
    batch_triangle(batch, vp, cam, tri);
}

/* Quad de piso distante (>64m, anel anti-pop): mesma saida do
 * emit_quad, mas transforma 4 cantos 1x (nao 6) e sombreia 1x
 * (normal+y/AO1 iguais nos 4). Sem downgrade: mesma geometria,
 * textura, fog por vertice e winding. Fora da guarda/tela ou
 * sem slots, cai no emit_quad normal (clipping completo). */
static void emit_quad_distant(batch_t *batch, const mge_mat4 *vp,
                              mge_vec3 cam, float x0, float z0,
                              float x1, float z1, float y,
                              unsigned char r, unsigned char g,
                              unsigned char b)
{
    static const int idx[6] = {0, 1, 2, 0, 2, 3};
    float px[4], pz[4], sx[4], sy[4], dep[4], invw[4];
    emit_vertex corner[4];
    unsigned char sr, sg, sb;
    int i;
    if (!batch_can_append_vertices(batch, 6)) {
        emit_quad(batch, vp, cam, x0, z0, x1, z1, y, r, g, b);
        return;
    }
    px[0] = x0; pz[0] = z0; px[1] = x1; pz[1] = z0;
    px[2] = x1; pz[2] = z1; px[3] = x0; pz[3] = z1;
    for (i = 0; i < 4; i++) {
        const float *m = vp->m;
        float cx = m[0]*px[i] + m[4]*y + m[8]*pz[i] + m[12];
        float cy = m[1]*px[i] + m[5]*y + m[9]*pz[i] + m[13];
        float cz = m[2]*px[i] + m[6]*y + m[10]*pz[i] + m[14];
        float cw = m[3]*px[i] + m[7]*y + m[11]*pz[i] + m[15];
        if (!mge_batch_float_valid(cx) ||
            !mge_batch_float_valid(cy) ||
            !mge_batch_float_valid(cz) ||
            !mge_batch_float_valid(cw) ||
            !(cw > 0.05f) || cz < -cw || cz > cw) {
            emit_quad(batch, vp, cam, x0, z0, x1, z1, y, r, g, b);
            return;
        }
        invw[i] = 1.0f / cw;
        sx[i] = (cx * invw[i] * 0.5f + 0.5f) * SCREEN_W;
        sy[i] = (0.5f - cy * invw[i] * 0.5f) * SCREEN_H;
        dep[i] = cz * invw[i] * 0.5f + 0.5f;
        if (sx[i] < -72.0f || sx[i] > SCREEN_W + 72.0f ||
            sy[i] < -72.0f || sy[i] > SCREEN_H + 72.0f) {
            emit_quad(batch, vp, cam, x0, z0, x1, z1, y, r, g, b);
            return;
        }
    }
    shade_rgb(r, g, b, 0.0f, 1.0f, 0.0f, 1.0f, &sr, &sg, &sb);
    for (i = 0; i < 4; i++) {
        corner[i] = evn(px[i], y, pz[i], px[i] / 4.0f, pz[i] / 4.0f,
                        sr, sg, sb, 0.0f, 1.0f, 0.0f, 1.0f);
        corner[i].a = 128; /* ja sombreado: batch_vertex nao repete */
    }
    for (i = 0; i < 6; i++) {
        int k = idx[i];
        batch_vertex(batch, cam, &corner[k], sx[k], sy[k],
                     dep[k], invw[k], 1);
    }
}

static void emit_quad_alpha(batch_t *batch, const mge_mat4 *vp,
                            mge_vec3 cam, float x0, float z0,
                            float x1, float z1, float y,
                            unsigned char r, unsigned char g,
                            unsigned char b, unsigned char a)
{
    emit_vertex tri[3];
    tri[0] = eva(x0, y, z0, r, g, b, a);
    tri[1] = eva(x1, y, z0, r, g, b, a);
    tri[2] = eva(x1, y, z1, r, g, b, a);
    batch_triangle(batch, vp, cam, tri);
    tri[0] = eva(x0, y, z0, r, g, b, a);
    tri[1] = eva(x1, y, z1, r, g, b, a);
    tri[2] = eva(x0, y, z1, r, g, b, a);
    batch_triangle(batch, vp, cam, tri);
}

/* Features do mapa: rio+ponte ao norte, avenida curva ao sul
 * (bezier segmentada), faixa central das avenidas +-32.
 * Tudo lowpoly flat, cull por distancia/frustum, custo baixo. */
static void emit_map_features(batch_t *batch_flat,
                              const mge_mat4 *vp, mge_vec3 cam_pos)
{
    mge_vec3 up = mge_vec3_make(0, 1, 0);
    mge_vec3 ax = mge_vec3_make(1, 0, 0);
    mge_vec3 az = mge_vec3_make(0, 0, 1);
    int i, side;
    /* Rio leste-oeste em z=-44 (terreno vazio) + margens. */
    for (i = -8; i < 8; i++) {
        float x0 = i * 16.0f;
        if (!box_visible(x0 + 8.0f, 0.0f, -44.0f, 8.5f, 1.0f, 4.5f))
            continue;
        emit_quad(batch_flat, vp, cam_pos, x0, -48.0f,
                  x0 + 16.0f, -47.0f, 0.05f, 188, 168, 124);
        emit_quad(batch_flat, vp, cam_pos, x0, -47.0f,
                  x0 + 16.0f, -41.0f, 0.06f, 74, 138, 178);
        emit_quad(batch_flat, vp, cam_pos, x0, -41.0f,
                  x0 + 16.0f, -40.0f, 0.05f, 188, 168, 124);
    }
    /* Ponte sobre o rio na rua x=0: tabuleiro, guardas, pilares. */
    if (box_visible(0.0f, 1.0f, -44.0f, 5.0f, 2.0f, 7.0f)) {
        emit_oriented_box(batch_flat, vp, cam_pos,
            mge_vec3_make(0.0f, 0.34f, -44.0f), ax, up, az,
            3.2f, 0.18f, 5.6f, 128, 112, 96);
        for (side = -1; side <= 1; side += 2) {
            emit_oriented_box(batch_flat, vp, cam_pos,
                mge_vec3_make(side * 3.0f, 0.95f, -44.0f),
                ax, up, az, 0.12f, 0.45f, 5.6f, 196, 188, 172);
            emit_oriented_box(batch_flat, vp, cam_pos,
                mge_vec3_make(side * 3.0f, 0.55f, -48.6f),
                ax, up, az, 0.22f, 0.55f, 0.22f, 150, 140, 124);
            emit_oriented_box(batch_flat, vp, cam_pos,
                mge_vec3_make(side * 3.0f, 0.55f, -39.4f),
                ax, up, az, 0.22f, 0.55f, 0.22f, 150, 140, 124);
        }
        emit_oriented_box(batch_flat, vp, cam_pos,
            mge_vec3_make(0.0f, 0.16f, -46.6f), ax, up, az,
            2.7f, 0.16f, 0.5f, 110, 102, 92);
        emit_oriented_box(batch_flat, vp, cam_pos,
            mge_vec3_make(0.0f, 0.16f, -41.4f), ax, up, az,
            2.7f, 0.16f, 0.5f, 110, 102, 92);
    }
    /* Relevo natural: colinas no mato/fazenda e montanhas na
     * borda norte, escala realista (colina 6-14 m, montanha
     * 22-38 m), piramide lowpoly de 4 faces com neve no pico
     * alto. Deterministico por chunk, cull por frustum. */
    {
        int ccx = (int)floorf(cam_pos.x / 16.0f);
        int ccz = (int)floorf(cam_pos.z / 16.0f);
        int dx, dz, k;
        for (dz = -6; dz <= 6; dz++) for (dx = -6; dx <= 6; dx++) {
            int cx = ccx + dx, cz = ccz + dz;
            int zone;
            if (cx < -8 || cx > 7 || cz < -8 || cz > 7) continue;
            zone = map_zone(cx, cz);
            float hx, hz, rad, hh;
            unsigned char cr, cg, cb;
            if (zone != ZONE_MATO && zone != ZONE_VAZIO &&
                zone != ZONE_FAZENDA) continue;
            if (hash01(cx, cz, 71) < 0.45f) continue;
            hx = cx * 16.0f + 8.0f + (hash01(cx, cz, 72) - 0.5f) * 4.0f;
            hz = cz * 16.0f + 8.0f + (hash01(cx, cz, 73) - 0.5f) * 4.0f;
            if (hz > -52.0f && hz < -36.0f) continue; /* rio livre */
            if (cz <= -6) { /* montanha da borda norte */
                rad = 15.0f + hash01(cx, cz, 74) * 7.0f;
                hh = 22.0f + hash01(cx, cz, 75) * 16.0f;
                cr = 96; cg = 104; cb = 118;
            } else if (zone == ZONE_FAZENDA) { /* colina suave */
                rad = 9.0f + hash01(cx, cz, 74) * 5.0f;
                hh = 4.0f + hash01(cx, cz, 75) * 4.0f;
                cr = 116; cg = 158; cb = 84;
            } else { /* colina de mato/planicie */
                rad = 10.0f + hash01(cx, cz, 74) * 6.0f;
                hh = 6.0f + hash01(cx, cz, 75) * 8.0f;
                cr = 84; cg = 128; cb = 72;
            }
            if (!box_visible(hx, hh * 0.5f, hz, rad, hh * 0.5f, rad))
                continue;
            for (k = 0; k < 4; k++) {
                static const float corner[5][2] = {
                    {-1,-1},{1,-1},{1,1},{-1,1},{-1,-1}};
                emit_vertex tri[3];
                int shade = 88 + k * 10;
                tri[0] = ev(hx + corner[k][0] * rad, -0.2f,
                            hz + corner[k][1] * rad, 0, 0,
                            cr * shade / 128, cg * shade / 128,
                            cb * shade / 128);
                tri[1] = ev(hx, hh, hz, 0, 0,
                            hh > 26.0f ? 226 : cr + 36,
                            hh > 26.0f ? 232 : cg + 36,
                            hh > 26.0f ? 240 : cb + 30);
                tri[2] = ev(hx + corner[k+1][0] * rad, -0.2f,
                            hz + corner[k+1][1] * rad, 0, 0,
                            cr * shade / 128, cg * shade / 128,
                            cb * shade / 128);
                batch_triangle(batch_flat, vp, cam_pos, tri);
            }
        }
    }
    /* Segunda ponte a leste (x=64, estrada da fazenda). */
    if (box_visible(64.0f, 1.0f, -44.0f, 5.0f, 2.0f, 7.0f)) {
        emit_oriented_box(batch_flat, vp, cam_pos,
            mge_vec3_make(64.0f, 0.34f, -44.0f), ax, up, az,
            3.2f, 0.18f, 5.6f, 140, 120, 100);
        for (side = -1; side <= 1; side += 2)
            emit_oriented_box(batch_flat, vp, cam_pos,
                mge_vec3_make(64.0f + side * 3.0f, 0.95f, -44.0f),
                ax, up, az, 0.12f, 0.45f, 5.6f, 200, 192, 176);
    }
    /* Avenida curva ao sul (mato): bezier (-40,36)-(0,58)-(40,36),
     * 14 segmentos orientados; nao e reta nem grade. */
    {
        float px = -72.0f, pz = 44.0f;
        int seg;
        for (seg = 1; seg <= 22; seg++) {
            float t = (float)seg / 22.0f, u = 1.0f - t;
            float qx = u * u * -72.0f + 2.0f * u * t * 0.0f +
                       t * t * 72.0f;
            float qz = u * u * 44.0f + 2.0f * u * t * 84.0f +
                       t * t * 44.0f;
            float mx = (px + qx) * 0.5f, mz = (pz + qz) * 0.5f;
            float dx = qx - px, dz = qz - pz;
            float len = sqrtf(dx * dx + dz * dz);
            if (len > 0.01f &&
                (mx - cam_pos.x) * (mx - cam_pos.x) +
                (mz - cam_pos.z) * (mz - cam_pos.z) < 72.0f * 72.0f &&
                box_visible(mx, 0.0f, mz, 5.0f, 1.0f, 5.0f)) {
                mge_vec3 dir = mge_vec3_make(dx / len, 0, dz / len);
                mge_vec3 perp = mge_vec3_make(dir.z, 0, -dir.x);
                emit_oriented_box(batch_flat, vp, cam_pos,
                    mge_vec3_make(mx, 0.09f, mz), dir, up, perp,
                    len * 0.5f + 0.35f, 0.045f, 2.7f, 92, 94, 100);
                emit_oriented_box(batch_flat, vp, cam_pos,
                    mge_vec3_make(mx, 0.145f, mz), dir, up, perp,
                    len * 0.22f, 0.02f, 0.16f, 236, 224, 180);
            }
            px = qx; pz = qz;
        }
    }
    /* Faixa central tracejada das avenidas x/z = +-32. */
    for (side = 0; side < 8; side++) {
        float fixed = ((side & 3) - 1.5f) * 32.0f; /* -48..48 */
        for (i = -14; i <= 14; i++) {
            float along = i * 8.0f;
            float x = side < 4 ? fixed : along;
            float z = side < 4 ? along : fixed;
            if ((x - cam_pos.x) * (x - cam_pos.x) +
                (z - cam_pos.z) * (z - cam_pos.z) > 52.0f * 52.0f)
                continue;
            if (side < 4)
                emit_quad(batch_flat, vp, cam_pos, x - 0.18f,
                          z - 1.4f, x + 0.18f, z + 1.4f, 0.095f,
                          238, 228, 190);
            else
                emit_quad(batch_flat, vp, cam_pos, x - 1.4f,
                          z - 0.18f, x + 1.4f, z + 0.18f, 0.095f,
                          238, 228, 190);
        }
    }
}

static void emit_world(batch_t *batch_ground, batch_t *batch_road,
                       batch_t *batch, batch_t *batch_flat,
                       batch_t *batch_alpha,
                       const mge_mat4 *vp,
                       const mge_world_grid *grid, mge_vec3 cam_pos)
{
    /* Paleta urbana dessaturada (nota visual: menos brinquedo). */
    static const unsigned char palette[16][3] = {
        {206, 164, 120}, {150, 160, 182}, {212, 140, 104},
        {154, 172, 134}, {218, 190, 142}, {176, 152, 184},
        {196, 176, 150}, {138, 168, 176}, {188, 120, 96},
        {126, 150, 170}, {202, 182, 130}, {146, 164, 150},
        {214, 154, 128}, {162, 142, 172}, {184, 190, 178},
        {150, 176, 188}
    };
    int ccx, ccz, dx, dz;
    mge_chunk_coords(grid, cam_pos.x, cam_pos.z, &ccx, &ccz);
    for (dz = -5; dz <= 5; dz++) {
        for (dx = -5; dx <= 5; dx++) {
            int cx = ccx + dx, cz = ccz + dz;
            float ox, oz;
            mge_lod lod;
            if (cx < -8 || cx > 7 || cz < -8 || cz > 7)
                continue; /* mapa planejado 240x240: fora nao gera suburbio infinito */
            ox = cx * CHUNK_SIZE; oz = cz * CHUNK_SIZE;
            lod = mge_chunk_lod(grid, cx, cz, cam_pos);
            unsigned char gr, gg, gb;
            int i, buildings;
            int zone = map_zone(cx, cz);
            float cdx = ox + 8.0f - cam_pos.x;
            float cdz = oz + 8.0f - cam_pos.z;
            float chunk_dist_sq = cdx * cdx + cdz * cdz;
            int distant = chunk_dist_sq > 64.0f * 64.0f;

            if (lod == MGE_LOD_HIDDEN) {
                continue;
            }
            if (!box_visible(ox + 8.0f, 7.0f, oz + 8.0f,
                             11.5f, 8.0f, 11.5f)) {
                continue; /* chunk inteiro fora do frustum */
            }
            if (box_visible(ox + 8.0f, 1.0f, oz + 8.0f,
                            11.5f, 2.0f, 11.5f)) {
                if (cx == 0 && cz == 0) {
                    gr = 150; gg = 146; gb = 138; /* praca */
                } else if (zone == ZONE_FAZENDA) {
                    if ((cx + cz) & 1) { gr = 172; gg = 152; gb = 86; }
                    else { gr = 112; gg = 160; gb = 82; }
                } else if (zone == ZONE_MATO) {
                    gr = 82; gg = 128; gb = 66;
                } else if (zone == ZONE_VAZIO) {
                    gr = 178; gg = 158; gb = 118;
                } else if (zone == ZONE_BAIRRO) {
                    gr = 124; gg = 166; gb = 92;
                } else {
                    static const unsigned char greens[4][3] = {
                        {118,162,84},{106,150,78},
                        {126,168,90},{98,142,76}};
                    const unsigned char *gc =
                        greens[chunk_hash(cx, cz, 99) & 3];
                    gr = gc[0]; gg = gc[1]; gb = gc[2];
                }
                if (distant) {
                    emit_quad_distant(batch_ground, vp, cam_pos,
                                      ox, oz, ox + CHUNK_SIZE,
                                      oz + CHUNK_SIZE, 0.0f,
                                      gr, gg, gb);
                } else {
                    emit_quad(batch_ground, vp, cam_pos, ox, oz,
                              ox + CHUNK_SIZE, oz + CHUNK_SIZE, 0.0f,
                              gr, gg, gb);
                }
                /* Calcada do quarteirao (so detalhe; longe o
                 * miolo some no fog e custava um quad/chunk). */
                if (lod == MGE_LOD_DETAIL &&
                    (zone == ZONE_CENTRO || zone == ZONE_BAIRRO)) {
                    emit_quad(batch_ground, vp, cam_pos, ox + 3.0f,
                              oz + 3.0f, ox + CHUNK_SIZE - 3.0f,
                              oz + CHUNK_SIZE - 3.0f, 0.04f,
                              176, 164, 146);
                }
                /* Ruas de 6 m centradas nas bordas do chunk.
                 * As duas faixas usam cor neutra; as
                 * calcadas ficam no material ground, fora da pista.
                 * Nao desenhar tiras bege nem tracejado amarelo aqui:
                 * eram a origem das linhas sobre o asfalto. */
                {
                    /* Rua de terra fora do centro/bairro; mato e
                     * terreno vazio so tem trilha num sentido. */
                    unsigned char rr = 150, rg = 150, rb = 152;
                    int road_v = zone != ZONE_VAZIO;
                    int road_h = zone != ZONE_MATO;
                    if (zone == ZONE_FAZENDA) {
                        rr = 160; rg = 130; rb = 94;
                    } else if (zone == ZONE_MATO ||
                               zone == ZONE_VAZIO) {
                        rr = 168; rg = 142; rb = 106;
                    }
                    if (distant) {
                        if (road_v)
                            emit_quad_distant(batch_road, vp, cam_pos,
                                          ox - 3.0f, oz, ox + 3.0f,
                                          oz + CHUNK_SIZE, 0.08f,
                                          rr, rg, rb);
                        if (road_h)
                            emit_quad_distant(batch_road, vp, cam_pos,
                                          ox + 3.0f, oz - 3.0f,
                                          ox + CHUNK_SIZE - 3.0f,
                                          oz + 3.0f, 0.08f, rr, rg, rb);
                    } else {
                        if (road_v)
                            emit_quad(batch_road, vp, cam_pos,
                                      ox - 3.0f, oz, ox + 3.0f,
                                      oz + CHUNK_SIZE, 0.08f, rr, rg, rb);
                        if (road_h)
                            emit_quad(batch_road, vp, cam_pos,
                                      ox + 3.0f, oz - 3.0f,
                                      ox + CHUNK_SIZE - 3.0f, oz + 3.0f,
                                      0.08f, rr, rg, rb);
                    }
                }
            }
            /* Silhuetas determinísticas permanecem visíveis antes
             * do streaming e em todos os níveis de LOD. Assim o prédio
             * não nasce quando o chunk termina de carregar nem some/
             * reaparece na fronteira entre LOD simples e detalhado.
             * Os adornos continuam limitados ao LOD de detalhe. */
            /* Anel distante (64-88m): so 2 silhuetas/chunk ja
             * fogadas; resto nasce com fog, sem pop inteiro. */
            /* LOD real: simples emite 2 predios (antes 4 em
             * todo LOD, LOD nao reduzia tri). Residente do
             * disco substitui o procedural do chunk (sem
             * duplicar bege): desenho em emit_resident_chunks. */
            buildings = resident_has(cx, cz) ? 0 :
                        (lod == MGE_LOD_DETAIL ? 4 : 2);
            for (i = 0; i < buildings; i++) {
                float bx, bz, half, height;
                if (i >= 2 && chunk_dist_sq > 60.0f * 60.0f &&
                    (chunk_dist_sq > 76.0f * 76.0f ||
                     hash01(cx, cz, i + 91) >
                         (76.0f - sqrtf(chunk_dist_sq)) / 16.0f)) {
                    continue;
                }
                const unsigned char *col =
                    palette[chunk_hash(cx, cz, i + 40) % 16];
                if (!building_params(cx, cz, i, 1, /* distante: 2 predios reais distintos, nao 2 caixas identicas no centro */
                                     &bx, &bz, &half, &height)) {
                    continue; /* praca livre para o cubo */
                }
                if (!box_visible(bx, height * 0.5f, bz,
                                 half, height * 0.5f, half)) {
                    frustum_cull_count++;
                    continue; /* fora do frustum: nem desenha */
                }
                frustum_draw_count++;
                /* Sem poligono de sombra dinamico: alpha sobreposto
                 * acumulava e escurecia ate preto. Base do predio
                 * ja tem AO assado na fachada (emit_box). */
                if (zone == ZONE_FAZENDA && i == 0) {
                    static const unsigned char barn[3] = {154, 62, 50};
                    col = barn;
                } else if (zone == ZONE_FAZENDA && i == 1) {
                    static const unsigned char silo[3] = {196, 198, 200};
                    col = silo;
                }
                facade_u_off = (float)(chunk_hash(cx, cz, i + 80) % 4) * 0.25f;
                facade_v_off = (float)(chunk_hash(cx, cz, i + 81) % 4) * 0.25f;
                facade_density = 0.85f +
                    (float)(chunk_hash(cx, cz, i + 82) % 4) * 0.12f;
                emit_box(batch, vp, cam_pos, bx, 0.0f, bz, half, height,
                         col[0], col[1], col[2]);
                if (zone == ZONE_BAIRRO ||
                    (zone == ZONE_FAZENDA && i < 2)) {
                    /* Telhado lowpoly: caixa girada 45 graus. */
                    mge_vec3 rax = mge_vec3_make(1, 0, 0);
                    mge_vec3 ray = mge_vec3_make(0, 0.7071f, 0.7071f);
                    mge_vec3 raz = mge_vec3_make(0, -0.7071f, 0.7071f);
                    int silo = zone == ZONE_FAZENDA && i == 1;
                    emit_oriented_box(batch_flat, vp, cam_pos,
                        mge_vec3_make(bx, height + half * 0.30f, bz),
                        rax, ray, raz, half + 0.35f,
                        half * (silo ? 0.45f : 0.62f),
                        half * (silo ? 0.45f : 0.62f),
                        silo ? 150 : 172, silo ? 152 : 84,
                        silo ? 156 : 58);
                }
                facade_u_off = 0.0f; facade_v_off = 0.0f;
                facade_density = 1.0f;
                if (zone == ZONE_CENTRO && lod == MGE_LOD_DETAIL &&
                    (bx - cam_pos.x) * (bx - cam_pos.x) +
                    (bz - cam_pos.z) * (bz - cam_pos.z) < 29.0f * 29.0f &&
                    ((bx - cam_pos.x) * (bx - cam_pos.x) +
                     (bz - cam_pos.z) * (bz - cam_pos.z) < 23.0f * 23.0f ||
                     hash01(cx, cz, i + 90) < 0.5f)) {
                    static const unsigned char sign_col[5][3] = {
                        {206, 84, 64}, {52, 150, 158}, {228, 172, 64},
                        {96, 170, 96}, {150, 110, 196}
                    };
                    const unsigned char *sc =
                        sign_col[chunk_hash(cx, cz, i + 60) % 5];
                    float d2 = (bx - cam_pos.x) * (bx - cam_pos.x) +
                               (bz - cam_pos.z) * (bz - cam_pos.z);
                    emit_box(batch, vp, cam_pos, bx, 0.0f, bz,
                             half + 0.06f, 2.3f, 104, 138, 168);
                    /* Densidade perto (alvo 600-1200 draws):
                     * parapeito, montantes, AC, cano, placa,
                     * floreira. Caixa orientada = retangular. */
                    {
                        mge_vec3 ax = mge_vec3_make(1, 0, 0);
                        mge_vec3 ay = mge_vec3_make(0, 1, 0);
                        mge_vec3 az = mge_vec3_make(0, 0, 1);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx, height + 0.14f, bz),
                            ax, ay, az, half + 0.12f, 0.14f,
                            half + 0.12f, 92, 88, 92);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx - half * 0.55f, 1.15f,
                                          bz + half + 0.10f),
                            ax, ay, az, 0.07f, 1.15f, 0.07f, 54, 58, 66);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx + half * 0.55f, 1.15f,
                                          bz + half + 0.10f),
                            ax, ay, az, 0.07f, 1.15f, 0.07f, 54, 58, 66);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx + half * 0.45f, 3.27f,
                                          bz + half + 0.16f),
                            ax, ay, az, 0.42f, 0.17f, 0.16f,
                            176, 178, 180);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx - half - 0.10f,
                                          height * 0.41f,
                                          bz - half * 0.4f),
                            ax, ay, az, 0.07f, height * 0.41f, 0.07f,
                            104, 100, 96);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx + half + 0.42f, 3.01f, bz),
                            ax, ay, az, 0.42f, 0.26f, 0.06f,
                            sc[0], sc[1], sc[2]);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx - half * 0.5f, 0.21f,
                                          bz + half + 0.55f),
                            ax, ay, az, 0.62f, 0.21f, 0.30f,
                            150, 96, 70);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx - half * 0.5f, 0.57f,
                                          bz + half + 0.55f),
                            ax, ay, az, 0.56f, 0.15f, 0.26f,
                            72, 132, 66);
                    }
                    {
                        mge_vec3 ax = mge_vec3_make(1, 0, 0);
                        mge_vec3 ay = mge_vec3_make(0, 1, 0);
                        mge_vec3 az = mge_vec3_make(0, 0, 1);
                    /* Interior da loja (<20m): vitrine quente,
                     * prateleiras e balcao atras do vidro. */
                    if (d2 < 20.0f * 20.0f) {
                        float fz = bz + half + 0.13f;
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx, 1.05f, fz),
                            ax, ay, az, half * 0.72f, 0.95f, 0.05f,
                            238, 196, 132);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx - half * 0.36f, 1.25f,
                                          fz + 0.05f),
                            ax, ay, az, half * 0.30f, 0.08f, 0.04f,
                            120, 84, 58);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx + half * 0.36f, 0.85f,
                                          fz + 0.05f),
                            ax, ay, az, half * 0.30f, 0.08f, 0.04f,
                            104, 74, 52);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(bx, 0.42f, fz + 0.08f),
                            ax, ay, az, half * 0.55f, 0.42f, 0.06f,
                            84, 62, 48);
                        /* Reflexo: pocsa + streak da placa. */
                        emit_quad_alpha(batch_alpha, vp, cam_pos,
                            bx - half * 0.8f, bz + half + 0.7f,
                            bx + half * 0.8f, bz + half + 2.1f,
                            0.115f, 170, 196, 220, 34);
                        emit_quad_alpha(batch_alpha, vp, cam_pos,
                            bx + half * 0.28f, bz + half + 0.7f,
                            bx + half * 0.52f, bz + half + 2.6f,
                            0.12f, sc[0], sc[1], sc[2], 30);
                    }
                    /* Vegetacao na base: arbustos + tufos. */
                    emit_oriented_box(batch_flat, vp, cam_pos,
                        mge_vec3_make(bx + half + 0.45f, 0.34f,
                                      bz + half * 0.4f),
                        ax, ay, az, 0.42f, 0.34f, 0.42f, 62, 126, 58);
                    emit_oriented_box(batch_flat, vp, cam_pos,
                        mge_vec3_make(bx - half - 0.40f, 0.26f,
                                      bz - half * 0.3f),
                        ax, ay, az, 0.34f, 0.26f, 0.34f, 78, 142, 66);
                    emit_oriented_box(batch_flat, vp, cam_pos,
                        mge_vec3_make(bx + half * 0.2f, 0.16f,
                                      bz + half + 0.85f),
                        ax, ay, az, 0.55f, 0.16f, 0.28f, 92, 156, 74);
                    }
                    /* Toldo+placa fundidos: faixa saliente colorida. */
                    emit_box(batch_flat, vp, cam_pos, bx, 2.30f, bz,
                             half + 0.34f, 0.58f, sc[0], sc[1], sc[2]);
                    if (d2 < 20.0f * 20.0f) {
                        if (chunk_hash(cx, cz, i + 70) % 3 == 0) {
                            /* Caixa d'agua. */
                            emit_box(batch_flat, vp, cam_pos,
                                     bx - half * 0.4f, height + 0.3f,
                                     bz - half * 0.4f, 0.55f, 1.0f,
                                     120, 128, 140);
                        } else if (chunk_hash(cx, cz, i + 70) % 3 == 1) {
                            /* Antena. */
                            emit_box(batch_flat, vp, cam_pos,
                                     bx + half * 0.5f, height + 0.3f,
                                     bz + half * 0.5f, 0.05f, 2.6f,
                                     60, 62, 70);
                            emit_box(batch_flat, vp, cam_pos,
                                     bx + half * 0.5f, height + 2.5f,
                                     bz + half * 0.5f, 0.42f, 0.06f,
                                     60, 62, 70);
                        } else {
                            /* Ar-condicionado de telhado. */
                            emit_box(batch_flat, vp, cam_pos,
                                     bx, height + 0.3f, bz,
                                     0.7f, 0.55f, 172, 174, 176);
                        }
                    }
                }
            }
            /* Extras por zona (perto, lowpoly, cull por chunk):
             * mato=arvores/arbustos, fazenda=fileiras/feno,
             * vazio=pedras/mato seco, bairro=cercas vivas. */
            if (lod == MGE_LOD_DETAIL && zone != ZONE_CENTRO &&
                chunk_dist_sq < 46.0f * 46.0f) {
                mge_vec3 up = mge_vec3_make(0, 1, 0);
                mge_vec3 ax = mge_vec3_make(1, 0, 0);
                mge_vec3 az = mge_vec3_make(0, 0, 1);
                mge_vec3 d1 = mge_vec3_make(0.7071f, 0, 0.7071f);
                mge_vec3 d2 = mge_vec3_make(-0.7071f, 0, 0.7071f);
                int k;
                if (zone == ZONE_MATO) {
                    for (k = 0; k < 5; k++) {
                        float px = ox + 3.0f +
                            hash01(cx, cz, 200 + k) * 10.0f;
                        float pz = oz + 3.0f +
                            hash01(cx, cz, 220 + k) * 10.0f;
                        float sc = 0.5f + hash01(cx, cz, 240 + k) * 0.5f;
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(px, sc * 0.55f, pz),
                            d1, up, d2, sc, sc * 0.55f, sc,
                            58, 122, 54);
                    }
                    for (k = 0; k < 2; k++) {
                        float px = ox + 4.5f + k * 7.0f +
                            hash01(cx, cz, 260 + k) * 2.0f;
                        float pz = oz + 5.0f +
                            hash01(cx, cz, 280 + k) * 6.0f;
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(px, 1.15f, pz),
                            d1, up, d2, 0.18f, 1.15f, 0.18f,
                            96, 70, 48);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(px, 3.15f, pz),
                            d1, up, d2, 1.25f, 1.05f, 1.25f,
                            64, 134, 60);
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(px + 0.5f, 4.25f, pz - 0.3f),
                            ax, up, az, 0.8f, 0.7f, 0.8f,
                            92, 156, 72);
                    }
                } else if (zone == ZONE_FAZENDA) {
                    for (k = 0; k < 4; k++) {
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(ox + 8.0f, 0.24f,
                                          oz + 9.5f + k * 1.7f),
                            ax, up, az, 6.8f, 0.24f, 0.34f,
                            (k & 1) ? 196 : 104, (k & 1) ? 170 : 150,
                            (k & 1) ? 92 : 66);
                    }
                    emit_oriented_box(batch_flat, vp, cam_pos,
                        mge_vec3_make(ox + 4.0f +
                            hash01(cx, cz, 300) * 8.0f, 0.55f,
                            oz + 12.5f),
                        d1, up, d2, 0.75f, 0.55f, 0.75f,
                        214, 182, 104);
                    for (k = 0; k < 4; k++) {
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(ox + 3.2f + k * 3.2f, 0.5f,
                                          oz + 8.6f),
                            ax, up, az, 0.09f, 0.5f, 0.09f,
                            128, 96, 64);
                    }
                    emit_oriented_box(batch_flat, vp, cam_pos,
                        mge_vec3_make(ox + 8.0f, 0.82f, oz + 8.6f),
                        ax, up, az, 5.2f, 0.07f, 0.07f,
                        140, 106, 70);
                } else if (zone == ZONE_VAZIO) {
                    for (k = 0; k < 3; k++) {
                        float px = ox + 3.5f +
                            hash01(cx, cz, 320 + k) * 9.0f;
                        float pz = oz + 3.5f +
                            hash01(cx, cz, 340 + k) * 9.0f;
                        float sc = 0.4f + hash01(cx, cz, 360 + k) * 0.55f;
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(px, sc * 0.5f, pz),
                            d1, up, d2, sc, sc * 0.5f, sc * 0.8f,
                            146, 140, 132);
                    }
                    for (k = 0; k < 2; k++) {
                        float px = ox + 5.0f +
                            hash01(cx, cz, 380 + k) * 7.0f;
                        float pz = oz + 6.0f +
                            hash01(cx, cz, 400 + k) * 6.0f;
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(px, 0.3f, pz),
                            d1, up, d2, 0.55f, 0.3f, 0.55f,
                            128, 138, 78);
                    }
                } else if (zone == ZONE_BAIRRO) {
                    for (k = 0; k < 3; k++) {
                        emit_oriented_box(batch_flat, vp, cam_pos,
                            mge_vec3_make(ox + 4.2f + k * 4.0f, 0.38f,
                                          oz + 13.6f),
                            ax, up, az, 1.15f, 0.38f, 0.3f,
                            70, 138, 66);
                    }
                }
            }
        }
    }
    emit_map_features(batch_flat, vp, cam_pos);
}

/* Cones: fisica arcade de derrubar e desenho empilhado. */
static void cones_update(float dt)
{
    int i;
    for (i = 0; i < CONE_COUNT; i++) {
        cone_t *cone = &cones[i];
        if (cone->state == 0) {
            continue;
        }
        cone->timer += dt;
        cone->x += cone->vx * dt;
        cone->z += cone->vz * dt;
        cone->y += cone->vy * dt;
        cone->vy -= 18.0f * dt;
        cone->angle += dt * 7.0f;
        if (cone->y < 0.0f) {
            cone->y = 0.0f;
            cone->vy = cone->vy < -1.5f ? -cone->vy * 0.35f : 0.0f;
            cone->vx *= 0.65f;
            cone->vz *= 0.65f;
        }
        if (cone->timer > 8.0f) {
            cone->x = cone->hx;
            cone->z = cone->hz;
            cone->y = 0.0f;
            cone->vx = cone->vy = cone->vz = 0.0f;
            cone->angle = 0.0f;
            cone->timer = 0.0f;
            cone->state = 0;
        }
    }
}

static void emit_cones(batch_t *batch, const mge_mat4 *vp,
                       mge_vec3 cam_pos)
{
    int i, layer;
    mge_vec3 up = mge_vec3_make(0, 1, 0);
    mge_vec3 ax = mge_vec3_make(1, 0, 0);
    mge_vec3 az = mge_vec3_make(0, 0, 1);
    for (i = 0; i < CONE_COUNT; i++) {
        const cone_t *cone = &cones[i];
        float tilt = cone->state ? 1.35f : 0.0f;
        mge_vec3 cup = mge_vec3_make(sinf(tilt) * 0.7f, cosf(tilt),
                                     sinf(tilt) * 0.7f);
        if (!box_visible(cone->x, cone->y + 0.5f, cone->z,
                         1.0f, 0.9f, 1.0f)) {
            continue;
        }
        emit_oriented_box(batch, vp, cam_pos,
            mge_vec3_make(cone->x, cone->y + 0.05f, cone->z),
            ax, up, az, 0.34f, 0.05f, 0.34f, 210, 90, 30);
        for (layer = 0; layer < 2; layer++) {
            float half = 0.30f - layer * 0.13f;
            mge_vec3 c = mge_vec3_add(
                mge_vec3_make(cone->x, cone->y + 0.12f, cone->z),
                mge_vec3_scale(cup, 0.20f + layer * 0.34f));
            if (layer == 1) {
                emit_oriented_box(batch, vp, cam_pos, c, ax, cup, az,
                                  half, 0.13f, half, 245, 245, 245);
            } else {
                emit_oriented_box(batch, vp, cam_pos, c, ax, cup, az,
                                  half, 0.13f, half, 240, 110, 25);
            }
        }
    }
}

/* Portal do proximo checkpoint: dois postes + trave pulsante,
 * orientado pela direcao de chegada, com quadrado no chao. */
static void emit_checkpoint_gate(batch_t *batch, const mge_mat4 *vp,
                                 mge_vec3 cam_pos, float elapsed)
{
    int next = race.next_checkpoint;
    int prev = (next + MGE_RACE_CHECKPOINTS - 1) %
               MGE_RACE_CHECKPOINTS;
    float cx = mge_race_checkpoint_xz[next][0];
    float cz = mge_race_checkpoint_xz[next][1];
    float dx = cx - mge_race_checkpoint_xz[prev][0];
    float dz = cz - mge_race_checkpoint_xz[prev][1];
    float len = sqrtf(dx * dx + dz * dz);
    mge_vec3 dir, right, up;
    float pulse = 0.5f + 0.5f * sinf(elapsed * 3.0f);
    /* Teal suave pulsante: integrado a cena golden hour,
     * sem o amarelo-verde gritante anterior. */
    unsigned char r = (unsigned char)(52 + 30 * pulse);
    unsigned char g = (unsigned char)(188 + 40 * pulse);
    int side;
    if (len < 0.001f) {
        return;
    }
    dir = mge_vec3_make(dx / len, 0.0f, dz / len);
    right = mge_vec3_make(dir.z, 0.0f, -dir.x);
    up = mge_vec3_make(0, 1, 0);
    if (!box_visible(cx, 2.5f, cz, 7.0f, 3.5f, 7.0f)) {
        return;
    }
    for (side = -1; side <= 1; side += 2) {
        mge_vec3 post = mge_vec3_make(cx + right.x * side * 4.5f,
                                      2.5f,
                                      cz + right.z * side * 4.5f);
        emit_oriented_box(batch, vp, cam_pos, post, right, up, dir,
                          0.16f, 2.5f, 0.16f, 238, 240, 242);
    }
    /* Trave segmentada teal/branco (banner de largada). */
    {
        int seg;
        for (seg = -4; seg <= 4; seg++) {
            mge_vec3 c = mge_vec3_make(
                cx + right.x * (float)seg * 1.05f, 5.15f,
                cz + right.z * (float)seg * 1.05f);
            if (seg & 1) {
                emit_oriented_box(batch, vp, cam_pos, c, right, up,
                                  dir, 0.52f, 0.30f, 0.10f,
                                  238, 240, 242);
            } else {
                emit_oriented_box(batch, vp, cam_pos, c, right, up,
                                  dir, 0.52f, 0.30f, 0.10f,
                                  r, g, 196);
            }
        }
    }
    /* Quadrado marcador no chao (raio do checkpoint). */
    for (side = -1; side <= 1; side += 2) {
        emit_oriented_box(batch, vp, cam_pos,
            mge_vec3_make(cx + dir.x * side * 6.0f, 0.07f,
                          cz + dir.z * side * 6.0f),
            right, up, dir, 6.0f, 0.05f, 0.16f, r, g, 196);
        emit_oriented_box(batch, vp, cam_pos,
            mge_vec3_make(cx + right.x * side * 6.0f, 0.07f,
                          cz + right.z * side * 6.0f),
            right, up, dir, 0.16f, 0.05f, 6.0f, r, g, 196);
    }
}

/* Postes de luz e arvores nas calcadas do circuito (flat).
 * Posicoes deterministicas fora da pista; sem colisao (visual). */
/* Particulas de fumaca do drift (pool fixo, flat). */
#define SMOKE_COUNT 48
typedef struct {
    float x, y, z, vx, vy, vz, life, size;
    int hot;
} smoke_t;
static smoke_t smoke[SMOKE_COUNT];
static int smoke_next = 0;
static float smoke_acc = 0.0f;

static void smoke_update(float dt, int drifting)
{
    int i;
    if (drifting) {
        smoke_acc += dt * 26.0f;
        while (smoke_acc >= 1.0f) {
            smoke_t *p = &smoke[smoke_next];
            mge_vec3 fwd = mge_vehicle_forward(&vehicle);
            mge_vec3 right = mge_vehicle_right(&vehicle);
            float side = (smoke_next & 1) ? 0.85f : -0.85f;
            smoke_acc -= 1.0f;
            smoke_next = (smoke_next + 1) % SMOKE_COUNT;
            p->x = vehicle.position.x + right.x * side - fwd.x * 1.5f;
            p->z = vehicle.position.z + right.z * side - fwd.z * 1.5f;
            p->y = 0.35f;
            p->vx = -vehicle.velocity.x * 0.22f;
            p->vz = -vehicle.velocity.z * 0.22f;
            p->vy = 1.1f;
            p->life = 0.85f;
            p->size = 0.32f;
            p->hot = 0;
        }
    }
    for (i = 0; i < SMOKE_COUNT; i++) {
        if (smoke[i].life <= 0.0f) continue;
        smoke[i].life -= dt;
        smoke[i].x += smoke[i].vx * dt;
        smoke[i].z += smoke[i].vz * dt;
        smoke[i].y += smoke[i].vy * dt;
        if (smoke[i].hot) {
            smoke[i].vy -= 9.0f * dt;
        } else {
            smoke[i].size += dt * 0.85f;
        }
    }
}

static void sparks_spawn(float x, float y, float z, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        smoke_t *p = &smoke[smoke_next];
        float a = (float)((smoke_next * 37) % 628) / 100.0f;
        smoke_next = (smoke_next + 1) % SMOKE_COUNT;
        p->x = x; p->y = y; p->z = z;
        p->vx = cosf(a) * 2.6f;
        p->vz = sinf(a) * 2.6f;
        p->vy = 2.2f + (float)(i % 3);
        p->life = 0.45f;
        p->size = 0.09f;
        p->hot = 1;
    }
}

static void emit_smoke(batch_t *batch, const mge_mat4 *vp,
                       mge_vec3 cam_pos)
{
    mge_vec3 up = mge_vec3_make(0, 1, 0);
    mge_vec3 ax = mge_vec3_make(1, 0, 0);
    mge_vec3 az = mge_vec3_make(0, 0, 1);
    int i;
    for (i = 0; i < SMOKE_COUNT; i++) {
        const smoke_t *p = &smoke[i];
        unsigned char g;
        if (p->life <= 0.0f) continue;
        if (!box_visible(p->x, p->y, p->z, 1.2f, 1.2f, 1.2f)) continue;
        if (p->hot) {
            emit_oriented_box(batch, vp, cam_pos,
                              mge_vec3_make(p->x, p->y, p->z),
                              ax, up, az, p->size, p->size,
                              p->size, 255, 170, 60);
            continue;
        }
        g = (unsigned char)(150 + (int)(p->life * 70.0f));
        emit_oriented_box(batch, vp, cam_pos,
                          mge_vec3_make(p->x, p->y, p->z),
                          ax, up, az, p->size, p->size * 0.7f,
                          p->size, g, g, g + 6);
    }
}

/* Multidao instanciada barata (licao GH3): mesmo strip de caixa
 * p/ todos, variacao por cor de vertice + fase; 36 pessoas perto. */
static void emit_crowd(batch_t *batch, const mge_mat4 *vp,
                       mge_vec3 cam_pos, float elapsed)
{
    static const unsigned char shirts[8][3] = {
        {220,80,80},{80,160,220},{240,200,80},{120,220,140},
        {220,140,220},{240,240,240},{90,200,200},{240,140,70}
    };
    mge_vec3 up = mge_vec3_make(0, 1, 0);
    int i;
    for (i = 0; i < 128; i++) {
        float side = (i & 1) ? 4.9f : -4.9f;
        float along = -84.0f + (float)(i / 2) * 2.65f;
        float x = (i % 4 < 2) ? along : side + ((i % 4 == 2) ? 32.0f : -32.0f);
        float z = (i % 4 < 2) ? side + ((i % 4 == 0) ? -32.0f : 32.0f) : along;
        float bob;
        const unsigned char *col = shirts[i % 8];
        mge_vec3 ax = mge_vec3_make(1, 0, 0);
        mge_vec3 az = mge_vec3_make(0, 0, 1);
        if ((x - cam_pos.x) * (x - cam_pos.x) +
                (z - cam_pos.z) * (z - cam_pos.z) > 44.0f * 44.0f ||
            !box_visible(x, 0.9f, z, 0.7f, 1.0f, 0.7f)) {
            continue;
        }
        /* sway/bob so p/ quem passou no cull (antes 256 sinf) */
        along += sinf(elapsed * 0.7f + (float)i) * 0.8f;
        if (i % 4 < 2) x = along; else z = along;
        bob = fabsf(sinf(elapsed * 5.0f + (float)i * 1.7f)) * 0.07f;
        emit_oriented_box(batch, vp, cam_pos,
                          mge_vec3_make(x, 0.82f + bob, z),
                          ax, up, az, 0.26f, 0.52f, 0.17f,
                          col[0], col[1], col[2]);
        emit_oriented_box(batch, vp, cam_pos,
                          mge_vec3_make(x, 1.52f + bob, z),
                          ax, up, az, 0.16f, 0.17f, 0.16f,
                          232, 190, 160);
        emit_oriented_box(batch, vp, cam_pos,
                          mge_vec3_make(x, 0.24f, z),
                          ax, up, az, 0.22f, 0.24f, 0.15f,
                          52, 56, 78);
    }
}

/* Trafego 12: carros simples em faixas, LOD por distancia. */
static void emit_traffic(batch_t *batch, const mge_mat4 *vp,
                         mge_vec3 cam_pos, float elapsed)
{
    static const unsigned char cols[6][3] = {
        {200,60,60},{60,90,200},{230,200,70},
        {240,240,240},{70,180,120},{240,140,60}
    };
    mge_vec3 up = mge_vec3_make(0, 1, 0);
    int i;
    for (i = 0; i < 12; i++) {
        float lane = (i & 1) ? 1.8f : -1.8f;
        float dir = (i & 1) ? 1.0f : -1.0f;
        float along = fmodf(elapsed * (6.0f + (float)(i % 3)) * dir +
                            (float)i * 23.0f + 200.0f, 160.0f) - 80.0f;
        float x, z;
        mge_vec3 ax, az;
        const unsigned char *col = cols[i % 6];
        if (i % 4 < 2) {
            x = along; z = -32.0f + lane;
            ax = mge_vec3_make(dir, 0, 0); az = mge_vec3_make(0, 0, 1);
        } else {
            x = 32.0f + lane; z = along;
            ax = mge_vec3_make(0, 0, dir); az = mge_vec3_make(1, 0, 0);
        }
        if ((x - cam_pos.x) * (x - cam_pos.x) +
                (z - cam_pos.z) * (z - cam_pos.z) > 75.0f * 75.0f ||
            !box_visible(x, 0.7f, z, 2.4f, 0.9f, 2.4f)) continue;
        emit_oriented_box(batch, vp, cam_pos,
                          mge_vec3_make(x, 0.55f, z), ax, up, az,
                          2.1f, 0.42f, 0.92f, col[0], col[1], col[2]);
        emit_oriented_box(batch, vp, cam_pos,
                          mge_vec3_make(x, 1.12f, z), ax, up, az,
                          1.05f, 0.34f, 0.82f, 40, 55, 75);
        if ((x - cam_pos.x) * (x - cam_pos.x) +
                (z - cam_pos.z) * (z - cam_pos.z) < 38.0f * 38.0f) {
            int w;
            for (w = 0; w < 4; w++) {
                float fo = (w & 1) ? 1.35f : -1.35f;
                float so = (w & 2) ? 0.92f : -0.92f;
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x + ax.x * fo + az.x * so, 0.32f,
                                  z + ax.z * fo + az.z * so),
                    ax, up, az, 0.32f, 0.32f, 0.14f, 28, 28, 32);
            }
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_make(x + ax.x * 2.12f, 0.62f,
                              z + ax.z * 2.12f),
                ax, up, az, 0.06f, 0.16f, 0.70f, 255, 240, 190);
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_make(x - ax.x * 2.12f, 0.62f,
                              z - ax.z * 2.12f),
                ax, up, az, 0.06f, 0.14f, 0.66f, 210, 50, 50);
        }
    }
}

/* Luz pontual falsa (GH3): halo aditivo + piscina no chao. */
static void emit_point_lights(batch_t *batch_alpha,
                              const mge_mat4 *vp, mge_vec3 cam_pos)
{
    static const unsigned char lamp_col[4][3] = {
        {255,214,140},{255,150,90},{150,220,255},{255,120,160}
    };
    int i;
    for (i = 0; i < 16; i++) {
        float along = -40.0f + (float)i * 5.4f;
        float x = along, z = (i & 1) ? -27.1f : -36.9f;
        const unsigned char *col = lamp_col[i % 4];
        if ((x - cam_pos.x) * (x - cam_pos.x) +
                (z - cam_pos.z) * (z - cam_pos.z) > 42.0f * 42.0f ||
            !box_visible(x, 2.25f, z, 2.4f, 2.25f, 2.4f)) {
            continue;
        }
        emit_glow(batch_alpha, vp, cam_pos,
                  mge_vec3_make(x, 3.1f, z), 1.35f,
                  col[0], col[1], col[2], 20);
        emit_quad_alpha(batch_alpha, vp, cam_pos,
                        x - 2.2f, z - 2.2f, x + 2.2f, z + 2.2f,
                        0.09f, col[0], col[1], col[2], 10);
    }
}

static void emit_props(batch_t *batch, batch_t *batch_alpha,
                       batch_t *batch_glow,
                       const mge_mat4 *vp,
                       mge_vec3 cam_pos)
{
    mge_vec3 up = mge_vec3_make(0, 1, 0);
    mge_vec3 ax = mge_vec3_make(1, 0, 0);
    mge_vec3 az = mge_vec3_make(0, 0, 1);
    int i, side;
    for (side = 0; side < 4; side++) {
        for (i = 0; i < 8; i += 2) {
            int k = i / 2;
            float along = -28.0f + (float)i * 8.0f;
            float off = (k & 1) ? 4.6f : -4.6f;
            float x, z;
            if (side == 0) { x = along; z = -32.0f + off; }
            else if (side == 1) { x = 32.0f + off; z = along; }
            else if (side == 2) { x = -along; z = 32.0f + off; }
            else { x = -32.0f + off; z = -along; }
            if ((x - cam_pos.x) * (x - cam_pos.x) +
                (z - cam_pos.z) * (z - cam_pos.z) > 36.0f * 36.0f ||
                !box_visible(x, 2.5f, z, 1.6f, 3.0f, 1.6f)) {
                continue;
            }
            if ((k + side) % 2 == 0) {
                /* Poste: haste + braco + luminaria acesa. */
                float dirx = side == 1 ? -1.0f : side == 3 ? 1.0f : 0.0f;
                float dirz = side == 0 ? (off > 0 ? -1.0f : 1.0f) :
                             side == 2 ? (off > 0 ? -1.0f : 1.0f) : 0.0f;
                if (side == 1 || side == 3) {
                    dirx = off > 0 ? -1.0f : 1.0f;
                    dirz = 0.0f;
                }
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x, 2.6f, z), ax, up, az,
                    0.09f, 2.6f, 0.09f, 70, 74, 82);
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x + dirx * 0.8f, 5.15f,
                                  z + dirz * 0.8f),
                    ax, up, az,
                    dirx != 0.0f ? 0.85f : 0.09f, 0.07f,
                    dirz != 0.0f ? 0.85f : 0.09f, 70, 74, 82);
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x + dirx * 1.55f, 5.05f,
                                  z + dirz * 1.55f),
                    ax, up, az, 0.30f, 0.10f, 0.30f, 255, 226, 150);
                emit_glow(batch_glow, vp, cam_pos,
                          mge_vec3_make(x + dirx * 1.55f, 5.05f,
                                        z + dirz * 1.55f),
                          1.15f, 255, 214, 140, 44);
                emit_contact_shadow(batch_alpha, vp, cam_pos, x, 0.052f, z,
                                    ax, az, 0.55f, 0.55f, 62);
                /* Placa colorida no poste. */
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x, 3.6f, z), ax, up, az,
                    0.55f, 0.42f, 0.05f,
                    (i + side) % 4 == 0 ? 220 : 60,
                    (i + side) % 4 == 0 ? 90 : 140,
                    (i + side) % 4 == 0 ? 60 : 200);
                /* Piscina de luz do poste (alpha, sem borda dura). */
                emit_quad_alpha(batch_alpha, vp, cam_pos,
                          x + dirx * 1.55f - 1.9f,
                          z + dirz * 1.55f - 1.9f,
                          x + dirx * 1.55f + 1.9f,
                          z + dirz * 1.55f + 1.9f,
                          0.048f, 255, 214, 140, 30);
            } else {
                /* Arvore: tronco inclinado + copa em 4 cachos
                 * rotacionados (nao cubo chapado), tons variados
                 * com o topo pegando o sol. */
                mge_vec3 diag1 = mge_vec3_make(0.7071f, 0, 0.7071f);
                mge_vec3 diag2 = mge_vec3_make(-0.7071f, 0, 0.7071f);
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x, 1.1f, z), diag1, up, diag2,
                    0.17f, 1.1f, 0.17f, 96, 70, 48);
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x - 0.5f, 3.0f, z + 0.25f),
                    diag1, up, diag2, 0.98f, 0.9f, 0.98f,
                    56, 120, 56);
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x + 0.55f, 3.5f, z - 0.3f),
                    diag2, up, diag1, 0.88f, 0.88f, 0.88f,
                    72, 140, 64);
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x, 4.5f, z),
                    ax, up, az, 0.58f, 0.52f, 0.58f, 110, 168, 80);
                /* Cachos menores deslocados: silhueta irregular
                 * (alpha-test procedural por geometria), galhos
                 * ligando tronco a copa. */
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x - 1.15f, 3.6f, z - 0.4f),
                    diag2, up, diag1, 0.52f, 0.46f, 0.52f,
                    64, 132, 60);
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x + 1.05f, 4.15f, z + 0.45f),
                    diag1, up, diag2, 0.46f, 0.42f, 0.46f,
                    88, 152, 72);
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x - 0.35f, 2.2f, z + 0.15f),
                    diag1, up, diag2, 0.09f, 0.75f, 0.09f,
                    88, 64, 44);
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x + 0.35f, 2.35f, z - 0.15f),
                    diag2, up, diag1, 0.09f, 0.8f, 0.09f,
                    88, 64, 44);
                /* Tufos de grama na base da arvore. */
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x + 0.75f, 0.18f, z + 0.4f),
                    diag1, up, diag2, 0.42f, 0.18f, 0.42f,
                    84, 148, 70);
                emit_oriented_box(batch, vp, cam_pos,
                    mge_vec3_make(x - 0.7f, 0.14f, z - 0.45f),
                    diag2, up, diag1, 0.34f, 0.14f, 0.34f,
                    68, 132, 60);
                /* Sombra suave da copa no chao. */
                emit_contact_shadow(batch_alpha, vp, cam_pos, x, 0.052f, z,
                                    ax, az, 1.85f, 1.85f, 78);
            }
        }
    }
}

/* Cena LOW POLY FOREST: terreno anterior apagado, mapa do
 * Maicon assado (tools/forest_bake.py). Modulo separado. */
#include "forest_demo.h"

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
    for (i = -15; i < 15; i++) {
        float c = i * 8.0f + 4.0f;
        unsigned char r = (i & 1) ? 230 : 210;
        unsigned char g = (i & 1) ? 230 : 50;
        unsigned char b = (i & 1) ? 230 : 50;
        mge_vec3 up = mge_vec3_make(0, 1, 0);
        mge_vec3 ax = mge_vec3_make(1, 0, 0);
        mge_vec3 az = mge_vec3_make(0, 0, 1);
        if (box_visible(c, 0.5f, -120.0f, 4.2f, 0.7f, 0.6f))
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_make(c, 0.5f, -120.0f), ax, up, az,
                4.0f, 0.5f, 0.4f, r, g, b);
        if (box_visible(c, 0.5f, 120.0f, 4.2f, 0.7f, 0.6f))
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_make(c, 0.5f, 120.0f), ax, up, az,
                4.0f, 0.5f, 0.4f, r, g, b);
        if (box_visible(-120.0f, 0.5f, c, 0.6f, 0.7f, 4.2f))
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_make(-120.0f, 0.5f, c), az, up, ax,
                4.0f, 0.5f, 0.4f, r, g, b);
        if (box_visible(120.0f, 0.5f, c, 0.6f, 0.7f, 4.2f))
            emit_oriented_box(batch, vp, cam_pos,
                mge_vec3_make(120.0f, 0.5f, c), az, up, ax,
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
    if (chunk_target.collider_count > 0) {
        const mge_aabb *col = &chunk_colliders[0];
        float cx = (col->min.x + col->max.x) * 0.5f + ox;
        float cy = (col->min.y + col->max.y) * 0.5f;
        float cz = (col->min.z + col->max.z) * 0.5f + oz;
        if (!box_visible(cx, cy, cz,
                         (col->max.x - col->min.x) * 0.5f + 0.5f,
                         (col->max.y - col->min.y) * 0.5f + 0.5f,
                         (col->max.z - col->min.z) * 0.5f + 0.5f)) {
            return;
        }
    }
    for (i = 0; i + 2 < chunk_target.index_count; i += 3) {
        emit_vertex tri[3];
        int k;
        for (k = 0; k < 3; k++) {
            const mge_chunk_vertex *v =
                &chunk_verts[chunk_indices[i + k]];
            /* Cor por direcao da normal: o chunk lido do disco
             * se distingue do mundo procedural na captura. */
            unsigned char br, bg, bb;
            if (v->normal.y > 0.5f) {
                br = 245; bg = 240; bb = 220;
            } else if (v->normal.x > 0.5f || v->normal.x < -0.5f) {
                br = 240; bg = 150; bb = 60;
            } else {
                br = 70; bg = 200; bb = 210;
            }
            tri[k] = evn(v->position.x + ox, v->position.y,
                         v->position.z + oz, v->u, v->v, br, bg, bb,
                         v->normal.x, v->normal.y, v->normal.z, 1.0f);
        }
        batch_triangle(batch, vp, cam_pos, tri);
    }
}

/* Chunks residentes vindos do disco: desenhados de verdade. */
static void emit_resident_chunks(batch_t *batch, const mge_mat4 *vp,
                                 mge_vec3 cam_pos)
{
    int s;
    for (s = 0; s < RES_MAX; s++) {
        resident_chunk *rc = &resident[s];
        float ox, oz;
        uint32_t i;
        if (!rc->used) continue;
        ox = rc->cx * CHUNK_SIZE; oz = rc->cz * CHUNK_SIZE;
        if (!box_visible(ox + 8.0f, 8.0f, oz + 8.0f,
                         11.5f, 9.0f, 11.5f)) continue;
        for (i = 0; i + 2 < rc->ni; i += 3) {
            emit_vertex tri[3];
            int k;
            /* Plano de chao do chunk (y~0, normal +y) nao desenha
             * aqui: batch de fachada pintaria janela na rua; o
             * chao procedural ja cobre. Predio residente sim. */
            if (rc->verts[rc->idxs[i]].normal.y > 0.5f &&
                rc->verts[rc->idxs[i]].position.y < 0.1f &&
                rc->verts[rc->idxs[i + 1]].position.y < 0.1f &&
                rc->verts[rc->idxs[i + 2]].position.y < 0.1f)
                continue;
            for (k = 0; k < 3; k++) {
                const mge_chunk_vertex *v = &rc->verts[rc->idxs[i + k]];
                unsigned char br, bg, bb;
                if (v->normal.y > 0.5f) { br = 238; bg = 228; bb = 205; }
                else if (v->normal.x > 0.5f || v->normal.x < -0.5f) {
                    br = 222; bg = 168; bb = 118;
                } else { br = 168; bg = 196; bb = 208; }
                tri[k] = evn(v->position.x + ox, v->position.y,
                             v->position.z + oz, v->u, v->v, br, bg, bb,
                             v->normal.x, v->normal.y, v->normal.z, 1.0f);
            }
            batch_triangle(batch, vp, cam_pos, tri);
        }
    }
}

/* ---- VU1: geometria do mundo (upload + batches por material) ---- */
static void vu1_upload_program(void)
{
    packet2_t *packet;
    u32 size;
    if (&mge_vu1_world_end <= &mge_vu1_world_start) {
        vu_ready = 0;
        return;
    }
    size = packet2_utils_get_packet_size_for_program(
               &mge_vu1_world_start, &mge_vu1_world_end) + 2;
    packet = packet2_create((u16)size, P2_TYPE_NORMAL, P2_MODE_CHAIN, 1);
    if (packet == NULL) {
        vu_ready = 0;
        return;
    }
    packet2_vif_add_micro_program(packet, 0, &mge_vu1_world_start,
                                  &mge_vu1_world_end);
    packet2_utils_vu_add_end_tag(packet);
    dma_channel_send_packet2(packet, DMA_CHANNEL_VIF1, 1);
    dma_channel_wait(DMA_CHANNEL_VIF1, 0);
    packet2_free(packet);

    vu_packet[0] = packet2_create(16, P2_TYPE_NORMAL, P2_MODE_CHAIN, 1);
    vu_packet[1] = packet2_create(16, P2_TYPE_NORMAL, P2_MODE_CHAIN, 1);
    vu_ready = (vu_packet[0] != NULL && vu_packet[1] != NULL);
}

static void vu1_flush(void)
{
    packet2_t *pkt = vu_packet[vu_stage];
    if (vu_inflight) {
        dma_channel_wait(DMA_CHANNEL_VIF1, 0);
        vu_inflight = 0;
    }
    packet2_reset(pkt, 0);
    packet2_chain_open_cnt(pkt, 0, 0, 0);
    /* Ordenacao PATH1 x PATH3: FLUSH espera microprograma e
     * PATH1/PATH2; MSKPATH3(0) so depois disso libera o estado
     * PATH3 do proximo material. FINISH PATH3 sozinho podia
     * processar antes do XGKICK (GIF ocioso com VU1 computando)
     * e o estado seguinte alcancava a cauda do material. */
    /* Alinhamento TTE: tag avanca 8 B, cada VIF code 4 B;
     * FLUSH+MSKPATH3 fecham o qword exato. NOP extra aqui
     * desalinhava o close_tag (assert -> aborta p/ o browser,
     * provado na captura equiv0484: saiu na fase VU1). */
    packet2_vif_flush(pkt, 0);
    packet2_vif_mskpath3(pkt, 0, 0);
    packet2_chain_close_tag(pkt);
    packet2_utils_vu_add_end_tag(pkt);
    SyncDCache(pkt->base, pkt->next); /* sem FlushCache total */
    dma_channel_send_packet2(pkt, DMA_CHANNEL_VIF1, 0);
    /* REBIRTH: espera o FLUSH+MSKPATH3(0) executar antes de
     * liberar o proximo passe PATH3. Sem isso o pacote de
     * estado da sombra (DATE/ZMSK/blend) podia ser mascarado
     * e descartado enquanto os slots desenhavam com o TEST
     * do passe opaco: nucleo empilhava sem DATE so na fase
     * VU1 (blobs escuros mundo aberto, MAE ate 9,8; CPU com
     * DATE aplicado ficava quase sem sombra). */
    dma_channel_wait(DMA_CHANNEL_VIF1, 0);
    vu_inflight = 0;
    return;
}

static vu_qword *vu_input_stage(void) { return vu_input[vu_stage]; }

/* OPT30: qwords constantes do cabecalho VU1 (viewport, guarda,
 * fog, luz) escritos 1x por stage; por lote so VP/cam/count/
 * GIFtag/modelo mudam. Antes ~36 stores float por lote de 163
 * vertices, ~24 lotes/frame na cena real. */
static int vu_const_ready[2];
static int vu_model_identity[2]; /* stage ja tem identidade em 17..20 */
static void vu1_init_consts(int stage)
{
    vu_qword *q = vu_input[stage];
    if (vu_const_ready[stage]) return;
    vu_const_ready[stage] = 1;
    q[4].f[0] = SCREEN_W / 2.0f;
    q[4].f[1] = -SCREEN_H / 2.0f;
    q[4].f[2] = -8388608.0f;
    q[5].f[0] = 2048.0f;
    q[5].f[1] = 2048.0f;
    q[5].f[2] = 8388608.0f;
    q[5].u[3] = 32768u; /* bit ADC do XYZ2 */
    q[6].f[3] = 225.0f;
    q[7].f[0] = FOG_R;
    q[7].f[1] = FOG_G;
    q[7].f[2] = FOG_B;
    q[7].f[3] = 1.0f / 4675.0f;
    q[8].f[0] = 0.65f; q[8].f[1] = 0.60f;
    q[8].f[2] = 0.47f; q[8].f[3] = 0.38f;
    q[9].f[0] = 1536.0f; q[9].f[1] = 1536.0f;
    q[9].f[2] = 0.0f; q[9].f[3] = 0.0f;
    q[10].f[0] = 3200.0f; q[10].f[1] = 3072.0f;
    q[10].f[2] = 16777215.0f; q[10].f[3] = 0.0f;
    q[11].f[0] = 0.28f; q[11].f[1] = 0.31f;
    q[11].f[2] = 0.34f; q[11].f[3] = 0.5f;
    q[12].f[0] = 0.20f; q[12].f[1] = 0.20f;
    q[12].f[2] = 0.22f; q[12].f[3] = 0.42f;
    q[13].f[0] = 0.74f; q[13].f[1] = 0.58f;
    q[13].f[2] = 0.44f; q[13].f[3] = 0.7246f;
    q[14].f[0] = 0.0f; q[14].f[1] = 0.05f;
    q[14].f[2] = 0.26f; q[14].f[3] = 1.0f;
    q[15].f[0] = 1.10f; q[15].f[1] = 1.0f;
    q[15].f[2] = 0.92f; q[15].f[3] = 128.0f;
    q[16].d[1] = 0x02ULL | (0x01ULL << 4) | (0x05ULL << 8);
    q[21].f[0] = 1.22f; q[21].f[1] = 1.15f; q[21].f[2] = 1.12f;
}

/* Desenha os vertices coletados de um material pelo VU1 em
 * lotes de 165 (48B/vert, double-buffer EE): transformacao, clipping de guarda/ADC, Gouraud,
 * fog e STQ no microprograma; XGKICK direto ao GS. O estado de
 * textura/primitiva ja foi enviado e confirmado (finish) pelo
 * chamador. Retorna vertices enviados. */
static int vu1_draw_batch(batch_t *batch, const mge_mat4 *vp,
                          mge_vec3 cam_pos)
{
    int offset, sent = 0, sent_tris = 0;
    int strip_start = batch->strip_start;
    int seg_pos = 0; /* proximo segmento strip a empacotar */
    vu_qword *vu_input;
    packet2_t *pkt;
    if (!vu_ready || batch->vu_count <= 0) {
        return 0;
    }
    if (strip_start < 0 || strip_start > batch->vu_count)
        strip_start = batch->vu_count; /* sem regiao strip */
    for (offset = 0; offset < batch->vu_count; ) {
        int count, i, c, strip_mode = 0, segs_used = 0;
        if (offset < strip_start) {
            count = strip_start - offset;
            if (count > VU_WORLD_MAX_VERTS) count = VU_WORLD_MAX_VERTS;
            count -= count % 3;
            if (count <= 0) break;
        } else {
            /* Strip: empacota segmentos inteiros (restart ADC)
             * ate caber no lote VU1 de 165 vertices. */
            strip_mode = 1;
            count = 0;
            while (seg_pos + segs_used < batch->strip_seg_count &&
                   count + batch->strip_segs[seg_pos + segs_used] <=
                       VU_WORLD_MAX_VERTS) {
                count += batch->strip_segs[seg_pos + segs_used];
                segs_used++;
            }
            if (count <= 0) break; /* segmento maior que o lote */
            seg_pos += segs_used;
        }
        vu_input = vu_input_stage(); pkt = vu_packet[vu_stage];
        vu1_init_consts(vu_stage); /* constantes 1x/stage (OPT30) */
        for (c = 0; c < 4; c++) {
            vu_input[c].f[0] = vp->m[c * 4 + 0];
            vu_input[c].f[1] = vp->m[c * 4 + 1];
            vu_input[c].f[2] = vp->m[c * 4 + 2];
            vu_input[c].f[3] = vp->m[c * 4 + 3];
        }
        vu_input[4].u[3] = (u32)count; /* loop VU1 por vertice */
        vu_input[6].f[0] = cam_pos.x;
        vu_input[6].f[1] = cam_pos.y;
        vu_input[6].f[2] = cam_pos.z;
        /* GIFtag packed PRE: Gouraud, texturizado ou flat,
         * SEM AA1/blend/fog de hardware. PRIM: lista=3,
         * tristrip=4 (+IIP 8, +TME 16 se texturizado). */
        /* PRIM no GIFtag PRE manda no XGKICK: sem ABE (64) o
         * passe alpha/sombra VU1 desenhava opaco (disco escuro
         * chapado) mesmo com ALPHA configurado no EE. */
        vu_input[16].d[0] = (u64)count | (1ULL << 15) |
            (1ULL << 46) |
            ((u64)((strip_mode ? 12 : 11) +
                   (batch->textured ? 16 : 0) +
                   (batch->vu_alpha ? 64 : 0)) << 47) | (3ULL << 60);
        /* Matriz modelo (skinning/transform no VU1): qwords
         * 17..20 colunas, 21 flags (x=1 aplica). So na regiao
         * strip com vu_model; resto identidade. */
        {
            const float *mm = (strip_mode && batch->vu_model)
                ? batch->vu_model : NULL;
            /* OPT30: identidade so reescrita se o stage tinha
             * modelo (boneco); mundo estatico pula 16 stores/lote. */
            if (mm || !vu_model_identity[vu_stage]) {
                for (c = 0; c < 4; c++) {
                    vu_input[17 + c].f[0] = mm ? mm[c * 4 + 0] : (c == 0);
                    vu_input[17 + c].f[1] = mm ? mm[c * 4 + 1] : (c == 1);
                    vu_input[17 + c].f[2] = mm ? mm[c * 4 + 2] : (c == 2);
                    vu_input[17 + c].f[3] = mm ? mm[c * 4 + 3] : (c == 3);
                }
                vu_model_identity[vu_stage] = (mm == NULL);
            }
        }
        /* flag inteira no W: mtir le so w e VI e 16 bits
         * (float 1.0 truncava p/ zero e o boneco sumia) */
        vu_input[21].u[3] = batch->vu_alpha ? 2u :
            (strip_mode && batch->vu_model) ? 1u : 0u;
        for (i = 0; i < count; i++) {
            const emit_vertex *v = &batch->vu_verts[offset + i];
            vu_qword *q0 = &vu_input[22 + i * 3];
            q0[0].f[0] = v->pos.x; q0[0].f[1] = v->pos.y;
            q0[0].f[2] = v->pos.z; q0[0].f[3] = v->u;
            q0[1].f[0] = v->normal.x; q0[1].f[1] = v->normal.y;
            q0[1].f[2] = v->normal.z; q0[1].f[3] = v->v;
            q0[2].f[0] = v->r; q0[2].f[1] = v->g;
            q0[2].f[2] = v->b;
            q0[2].f[3] = batch->vu_alpha ? v->a * (1.0f / 128.0f) :
                (strip_mode && v->a == 0) ? -1.0f :
                (v->a <= 128) ? 1.0f :
                (v->a - 128) * (1.0f / 127.0f);
        }
        if (vu_inflight) { /* nao reseta pacote em DMA (overlap) */
            dma_channel_wait(DMA_CHANNEL_VIF1, 0);
            vu_inflight = 0;
        }
        packet2_reset(pkt, 0);
        /* RACE UNPACK x VU1 (triangulo gigante PS2 real): o
         * FLUSH do start_program protege o MSCAL, nao o UNPACK.
         * Sem isto, o UNPACK deste lote sobrescreve DMEM
         * enquanto o VU1 ainda le o lote anterior / XGKICK
         * drena a saida. FLUSH dentro de CNT (flush+nop p/
         * alinhar o qword) faz o VIF esperar o VU1 terminar
         * antes de unpackar; EE continua empacotando em
         * paralelo (stall e no VIF, nao no EE). */
        packet2_chain_open_cnt(pkt, 0, 0, 0);
        if (sent == 0) {
            /* Mascara PATH3 antes do 1o lote do material: o
             * estado deste material ja foi confirmado por
             * FINISH; nenhum PATH3 novo pode passar na frente
             * do XGKICK ate vu1_flush desmascarar apos FLUSH. */
            packet2_vif_mskpath3(pkt, 1, 0);
            /* sem NOP: MSKPATH3+FLUSHA fecham o qword TTE */
        }
        /* 0206 RACE XGKICK: FLUSH so espera o programa VU1
         * terminar; o XGKICK continua lendo a saida (DMEM 512)
         * no GIF enquanto o proximo MSCAL ja escreve por cima
         * = triangulos pretos/mexendo no PS2 real. FLUSHA
         * espera VU1 E GIF drenarem antes do UNPACK/MSCAL. */
        packet2_vif_flusha(pkt, 0);
        /* NOP so sem MSKPATH3: qword TTE = tag(8) + 2 codes.
         * Com MSKPATH3+FLUSHA+NOP o close_tag desalinhava
         * (assert -> browser, captura equiv0484). */
        if (sent != 0)
            packet2_vif_nop(pkt, 0);
        packet2_chain_close_tag(pkt);
        packet2_utils_vu_add_unpack_data(pkt, 0, vu_input, 22, 0);
        {
            int seg;
            for (seg = 0; seg < count; seg += 80) {
                int seg_count = count - seg;
                if (seg_count > 80) seg_count = 80;
                packet2_utils_vu_add_unpack_data(
                    pkt, 22 + seg * 3,
                    &vu_input[22 + seg * 3],
                    seg_count * 3, 0);
            }
        }
        packet2_utils_vu_add_start_program(pkt, 0);
        packet2_utils_vu_add_end_tag(pkt);
        /* Double-buffer EE: empacotou este lote enquanto o
         * anterior rodava; espera so antes de sobrescrever DMEM. */
        if (vu_inflight) dma_channel_wait(DMA_CHANNEL_VIF1, 0);
        /* Cache: send_packet2 com flush_cache=1 chamava
         * FlushCache(0) TOTAL a cada lote (~100x/frame: writeback
         * da DCache inteira + EE recomecando frio no lote
         * seguinte -- custo EE puro, o gargalo medido). O UNPACK
         * e REF (DMA le vu_input e as tags do pacote direto da
         * RAM), entao basta SyncDCache dos ranges usados:
         * vu_input (cabecalho 22q + vertices) e tags do pacote. */
        SyncDCache(vu_input, vu_input + 22 + count * 3);
        SyncDCache(pkt->base, pkt->next);
        dma_channel_send_packet2(pkt, DMA_CHANNEL_VIF1, 0);
        vu_inflight = 1;
        vu_stage ^= 1;
        sent += count;
        fase2_vu_batches++;
        sent_tris += strip_mode ? (count - 2 * segs_used)
                                : count / 3;
        offset += count;
    }
    vu1_flush(); /* flush por material (inline congelou PCSX2) */
    vu_world_verts += sent;
    vu_world_tris += sent_tris;
    return sent;
}


/* Cubo pelo caminho CPU (fallback e comparacao com Quadrado). */
static void cpu_draw_mesh(batch_t *batch, const mge_mesh *cube,
                          const mge_mat4 *vp, const mge_mat4 *model,
                          mge_vec3 cam_pos)
{
    int i;
    for (i = 0; i + 2 < cube->index_count; i += 3) {
        emit_vertex tri[3];
        mge_vec3 world[3];
        mge_vec3 n;
        int k;
        for (k = 0; k < 3; k++) {
            mge_vertex v = cube->vertices[cube->indices[i + k]];
            if (!mge_mat4_transform_point(model, v.position,
                                          &world[k])) {
                world[k] = v.position;
            }
        }
        n = mge_vec3_cross(
            mge_vec3_make(world[1].x - world[0].x,
                          world[1].y - world[0].y,
                          world[1].z - world[0].z),
            mge_vec3_make(world[2].x - world[0].x,
                          world[2].y - world[0].y,
                          world[2].z - world[0].z));
        {
            float len = sqrtf(n.x*n.x + n.y*n.y + n.z*n.z);
            if (len > 0.0001f) {
                n = mge_vec3_scale(n, 1.0f / len);
            } else {
                n = mge_vec3_make(0.0f, 1.0f, 0.0f);
            }
        }
        for (k = 0; k < 3; k++) {
            mge_vertex v = cube->vertices[cube->indices[i + k]];
            tri[k] = evn(world[k].x, world[k].y, world[k].z, v.u, v.v,
                         v.r, v.g, v.b, n.x, n.y, n.z, 1.0f);
        }
        batch_triangle(batch, vp, cam_pos, tri);
    }
}

/* ---- Chunk real .mgck: melhor esforco, sem travar ---- */
static void try_load_chunk_file(void)
{
    static const char *paths[] = {
        "cdrom0:\\CHUNK0.MGC;1", /* na ISO (streaming real) */
        "host:chunk0.mgck",  /* ps2client / PCSX2 */
        "mass:chunk0.mgck",  /* USB, se o loader subiu o driver */
        "mass:/chunk0.mgck",
        "chunk0.mgck"        /* relativo ao ELF, se houver device */
    };
    static const char *labels[] = {"CD", "HOST", "MASS", "MASS", "REL"};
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
static int audio_kind = 0; /* 0 nada, 1 beep, 2 motor, 3 batida */
static int crash_pending = 0;
#define BEEP_FRAMES 2646 /* 0,12 s a 22050 Hz */
#define ENGINE_FRAMES 1470 /* 0,067 s: pedaco do motor */

/* LUT seno 256: motor/beep sem sinf por amostra no EE
 * (antes ate 2940 sinf/frame so do motor). */
static float sin_lut[256];
static int sin_lut_ready = 0;
static void sin_lut_init(void)
{
    int i;
    if (sin_lut_ready) return;
    /* OPT30/correcao: divisor era 2120 (LUT nao fechava o ciclo
     * e a amplitude maxima era ~0,69); 256 fecha o periodo. */
    for (i = 0; i < 256; i++)
        sin_lut[i] = sinf((float)i * 6.2831853f / 256.0f);
    sin_lut_ready = 1;
}
static float sin_lut_at(float phase)
{
    sin_lut_init();
    return sin_lut[(int)(phase * 40.743665f) & 255];
}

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
    if (beep_offset >= beep_bytes) {
        audio_kind = 0;
        if (crash_pending) {
            crash_pending = 0;
            audio_crash(1.0f);
        } else if (beep_pending_hz) {
            int hz = beep_pending_hz;
            beep_pending_hz = 0;
            audio_beep(hz);
        }
    }
}

static void audio_beep(int hz)
{
    mge_audio_mixer mixer;
    int i;
    if (!audio_ready) {
        return;
    }
    if (beep_offset < beep_bytes && audio_kind == 2) {
        beep_offset = beep_bytes; /* beep interrompe o motor */
    }
    if (beep_offset < beep_bytes) {
        beep_pending_hz = hz;
        return;
    }
    for (i = 0; i < BEEP_FRAMES; i++) {
        float t = (float)i / (float)TONE_RATE;
        float env = 1.0f - 0.5f * (float)i / (float)BEEP_FRAMES;
        tone_source[i] = (short)(sin_lut_at(6.2831853f * (float)hz * t) *
                                 env * 16000.0f);
    }
    mge_audio_mixer_init(&mixer);
    mge_audio_play(&mixer, tone_source, BEEP_FRAMES, 1.0f, 0.0f, 0);
    mge_audio_mix(&mixer, tone_stereo, BEEP_FRAMES);
    beep_bytes = BEEP_FRAMES * 2 * (int)sizeof(short);
    beep_offset = 0;
    audio_kind = 1;
    audio_pump();
}

/* Batida: ruido com decaimento, forca 0..1. Interrompe o motor;
 * se um beep estiver tocando, entra logo depois. */
static void audio_crash(float strength)
{
    static unsigned int noise_state = 22222u;
    int i;
    if (!audio_ready) {
        return;
    }
    if (strength > 1.0f) strength = 1.0f;
    if (strength < 0.15f) strength = 0.15f;
    if (beep_offset < beep_bytes && audio_kind == 2) {
        beep_offset = beep_bytes;
    }
    if (beep_offset < beep_bytes) {
        crash_pending = 1;
        return;
    }
    for (i = 0; i < BEEP_FRAMES; i++) {
        float env = 1.0f - (float)i / (float)BEEP_FRAMES;
        noise_state = noise_state * 1664525u + 1013904223u;
        tone_source[i] = (short)(((int)(noise_state >> 16) - 32768) *
                                 env * env * strength * 0.55f);
    }
    {
        mge_audio_mixer mixer;
        mge_audio_mixer_init(&mixer);
        mge_audio_play(&mixer, tone_source, BEEP_FRAMES, 1.0f, 0.0f, 0);
        mge_audio_mix(&mixer, tone_stereo, BEEP_FRAMES);
    }
    beep_bytes = BEEP_FRAMES * 2 * (int)sizeof(short);
    beep_offset = 0;
    audio_kind = 3;
    audio_pump();
}

/* Motor continuo: pedacos curtos gerados quando a fila esvazia,
 * frequencia sobe com a velocidade e o acelerador (RPM), fase
 * continua entre pedacos para nao clicar. Volume baixo para nao
 * estourar nem cobrir beeps/batidas. */
static void audio_engine_update(float speed_ratio, float throttle)
{
    /* OPT30: fase em ponto fixo 32 bits (idx = acc>>24). Antes:
     * divisao float + wrap + 2 chamadas sin_lut_at (com teste de
     * init) POR AMOSTRA, 1470 amostras por pedaco de motor. */
    static unsigned int phase_acc = 0;
    float hz, amp;
    unsigned int step;
    int i;
    if (!audio_ready || beep_offset < beep_bytes ||
        beep_pending_hz || crash_pending) {
        return;
    }
    if (speed_ratio < 0.0f) speed_ratio = 0.0f;
    if (speed_ratio > 1.0f) speed_ratio = 1.0f;
    if (throttle < 0.0f) throttle = 0.0f;
    hz = 52.0f + speed_ratio * 150.0f + throttle * 34.0f;
    amp = 2600.0f + throttle * 2200.0f;
    sin_lut_init();
    step = (unsigned int)(hz * (4294967296.0f / (float)TONE_RATE));
    for (i = 0; i < ENGINE_FRAMES; i++) {
        float v;
        phase_acc += step;
        v = sin_lut[phase_acc >> 24] * 0.72f +
            sin_lut[(phase_acc << 1) >> 24] * 0.28f;
        tone_source[i] = (short)(v * amp);
    }
    {
        mge_audio_mixer mixer;
        mge_audio_mixer_init(&mixer);
        mge_audio_play(&mixer, tone_source, ENGINE_FRAMES, 1.0f,
                       0.0f, 0);
        mge_audio_mix(&mixer, tone_stereo, ENGINE_FRAMES);
    }
    beep_bytes = ENGINE_FRAMES * 2 * (int)sizeof(short);
    beep_offset = 0;
    audio_kind = 2;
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

/* A+D cru correto (graphics_5 REG): GIFtag PACKED (FLG=0),
 * NREG=1, REGS=0x0E, depois {valor, registrador}. O passe de
 * sombra anterior montava FLG=2 (IMAGE) com REGS=0 -- o GS
 * nao aplicava o TEST e o DATE anti-empilhamento nunca
 * ligava de verdade; a sombra escura restante era isso. */
static qword_t *gs_ad(qword_t *q, unsigned long long reg,
                      unsigned long long val)
{
    unsigned long long *ad = (unsigned long long *)q;
    ad[0] = 1ULL | (1ULL << 15) | (1ULL << 60);
    ad[1] = 0x0EULL;
    ad[2] = val;
    ad[3] = reg;
    return q + 2;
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

/* Vertice de gradiente do ceu (Gouraud, z=0): o GS interpola a
 * cor entre linhas, sem os degraus das 32 faixas flat (banding
 * visivel no topo da tela, print iq-baseline_t26). */
static void sky_grad_vert(sprite_batch *batch, float x, float y,
                          unsigned char r, unsigned char g,
                          unsigned char b)
{
    color_t color;
    xyz_t a;
    if (batch->count + 2 > batch->limit) {
        return;
    }
    color.r = r; color.g = g; color.b = b;
    /* REBIRTH contrato alpha-FB: ceu alpha 127 (MSB=0, blend
     * 127/128 ~ identico) p/ o DATE da sombra so passar onde
     * ha receptor opaco (alpha 128). Legacy escrevia 0x80 e a
     * sombra pintava cinza sobre o fundo onde o VU1 perdia
     * cobertura do terreno. Alpha 0 apagava o ceu (blend As). */
    color.a = 127;
    color.q = 1.0f;
    a.x = (unsigned short)((GS_OX + x) * 16.0f);
    a.y = (unsigned short)((GS_OY + y) * 16.0f);
    a.z = 0;
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = a.xyz;
}

static void sky_rect_a(sprite_batch *batch, float x, float y,
                       float w, float h,
                       unsigned char r, unsigned char g,
                       unsigned char b, unsigned char alpha)
{
    color_t color;
    xyz_t a, c;
    if (batch->count + 4 > batch->limit) {
        return;
    }
    color.r = r; color.g = g; color.b = b;
    color.a = alpha; color.q = 1.0f;
    a.x = (unsigned short)((GS_OX + x) * 16.0f);
    a.y = (unsigned short)((GS_OY + y) * 16.0f);
    a.z = 0;
    c.x = (unsigned short)((GS_OX + x + w) * 16.0f);
    c.y = (unsigned short)((GS_OY + y + h) * 16.0f);
    c.z = 0;
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = a.xyz;
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = c.xyz;
}

static void sky_rect(sprite_batch *batch, float x, float y,
                     float w, float h,
                     unsigned char r, unsigned char g,
                     unsigned char b)
{
    sky_rect_a(batch, x, y, w, h, r, g, b, 0x80);
}

/* 0345 ceu realista barato (Preetham/Mie simplificado p/ GS):
 * halo do sol e nuvem como leque Gouraud com alpha radial --
 * centro forte, borda zero. Sprite retangular em faixas dava
 * degrau pixelado (print 0340); fan interpola no GS, sem
 * textura/VRAM nova e com menos slots que 24 faixas. */
static void sky_fan_vert(sprite_batch *batch, float x, float y,
                         unsigned char r, unsigned char g,
                         unsigned char b, unsigned char a)
{
    color_t color; xyz_t v;
    if (batch->count + 2 > batch->limit) return;
    color.r = r; color.g = g; color.b = b; color.a = a; color.q = 1.0f;
    v.x = (unsigned short)((GS_OX + x) * 16.0f);
    v.y = (unsigned short)((GS_OY + y) * 16.0f);
    v.z = 0;
    batch->slots[batch->count++] = color.rgbaq;
    batch->slots[batch->count++] = v.xyz;
}
static void sky_ellipse(sprite_batch *batch, float cx, float cy,
                        float rx, float ry, unsigned char cr,
                        unsigned char cg, unsigned char cb,
                        unsigned char alpha)
{
    /* anel interno a 55% (alpha cheio) + anel externo zero:
     * perfil suave tipo nuvem/halo, sem borda dura. */
    int i;
    for (i = 0; i < 18; i++) {
        float a0 = i * 0.34907f, a1 = (i + 1) * 0.34907f;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        sky_fan_vert(batch, cx, cy, cr, cg, cb, alpha);
        sky_fan_vert(batch, cx + c0 * rx * 0.55f,
                     cy + s0 * ry * 0.55f, cr, cg, cb, alpha);
        sky_fan_vert(batch, cx + c1 * rx * 0.55f,
                     cy + s1 * ry * 0.55f, cr, cg, cb, alpha);
        sky_fan_vert(batch, cx + c0 * rx * 0.55f,
                     cy + s0 * ry * 0.55f, cr, cg, cb, alpha);
        sky_fan_vert(batch, cx + c0 * rx, cy + s0 * ry,
                     cr, cg, cb, 0);
        sky_fan_vert(batch, cx + c1 * rx, cy + s1 * ry,
                     cr, cg, cb, 0);
        sky_fan_vert(batch, cx + c0 * rx * 0.55f,
                     cy + s0 * ry * 0.55f, cr, cg, cb, alpha);
        sky_fan_vert(batch, cx + c1 * rx, cy + s1 * ry,
                     cr, cg, cb, 0);
        sky_fan_vert(batch, cx + c1 * rx * 0.55f,
                     cy + s1 * ry * 0.55f, cr, cg, cb, alpha);
    }
}
static void sky_disc(sprite_batch *batch, float cx, float cy, float r,
                     unsigned char cr, unsigned char cg,
                     unsigned char cb, unsigned char alpha)
{
    sky_ellipse(batch, cx, cy, r, r * 0.92f, cr, cg, cb, alpha);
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


/* Menu inicial TESTE/JOGAR: tela propria antes do loop (e no
 * retorno via Select+Triangulo). Setas escolhem, X/Start
 * confirma. Padrao JOGAR p/ o Maicon; agente sobe p/ TESTE. */
static int boot_menu_select(void)
{
    static packet_t *menu_packet = NULL;
    prim_t prim_sprite;
    color_t prim_color;
    int sel = 1; /* 0 TESTE, 1 JOGAR */
    unsigned short prev = 0xFFFF;
    if (menu_packet == NULL) {
        menu_packet = packet_init(4096, PACKET_NORMAL);
        if (menu_packet == NULL) return 2;
    }
    prim_sprite.type = PRIM_SPRITE;
    prim_sprite.shading = PRIM_SHADE_FLAT;
    prim_sprite.mapping = DRAW_DISABLE;
    prim_sprite.fogging = DRAW_DISABLE;
    prim_sprite.blending = DRAW_DISABLE;
    prim_sprite.antialiasing = DRAW_DISABLE;
    prim_sprite.mapping_type = PRIM_MAP_ST;
    prim_sprite.colorfix = PRIM_UNFIXED;
    prim_color.r = 0x80; prim_color.g = 0x80;
    prim_color.b = 0x80; prim_color.a = 0x80;
    prim_color.q = 1.0f;
    for (;;) {
        sprite_batch sprites;
        qword_t *q = menu_packet->data;
        q = draw_framebuffer(q, 0, &frame[0]);
        q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
        q = draw_disable_tests(q, 0, &zbuffer);
        q = draw_clear(q, 0, GS_OX, GS_OY, SCREEN_W, SCREEN_H,
                       18, 34, 24);
        q = draw_prim_start(q, 0, &prim_sprite, &prim_color);
        sprites.slots = (unsigned long long *)q;
        sprites.count = 0;
        sprites.limit = 7600;
        draw_text(&sprites, 176, 96, 6, 255, 240, 210, "MGEPS2");
        draw_text(&sprites, 140, 170, 3, 170, 220, 180,
                  "REBIRTH ENGINE");
        sprite_rect(&sprites, 196, 226, 248, 44,
                    sel == 0 ? 46 : 24, sel == 0 ? 110 : 44,
                    sel == 0 ? 60 : 34);
        sprite_rect(&sprites, 196, 286, 248, 44,
                    sel == 1 ? 46 : 24, sel == 1 ? 110 : 44,
                    sel == 1 ? 60 : 34);
        draw_text(&sprites, 252, 238, 4, 255, 255, 255, "TESTE");
        draw_text(&sprites, 252, 298, 4, 255, 255, 255, "JOGAR");
        draw_text(&sprites, 92, 372, 2, 190, 210, 195,
                  "SETAS ESCOLHE  X CONFIRMA");
        q += (sprites.count + 1) / 2;
        q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);
        q = draw_enable_tests(q, 0, &zbuffer);
        q = draw_finish(q);
        dma_wait_fast();
        dma_channel_send_normal(DMA_CHANNEL_GIF, menu_packet->data,
                                q - menu_packet->data, 0, 0);
        draw_wait_finish();
        graph_wait_vsync();
        graph_set_framebuffer_filtered(frame[0].address, SCREEN_W,
                                       GS_PSM_32, 0, 0);
        if (pad_ready && padGetState(0, 0) == PAD_STATE_STABLE) {
            struct padButtonStatus buttons;
            if (padRead(0, 0, &buttons) != 0) {
                unsigned short pressed =
                    (unsigned short)(~buttons.btns);
                unsigned short edge =
                    (unsigned short)(pressed & prev);
                if (edge & (PAD_UP | PAD_DOWN)) sel ^= 1;
                if (edge & (PAD_CROSS | PAD_START))
                    return sel == 0 ? 1 : 2;
                prev = buttons.btns;
            }
        }
    }
}

static float ticks_to_ms(u32 delta)
{
    return (float)delta / 147456.0f;
}
/* 0295 medidor refeito do zero: relogio de sistema 64-bit do
 * EE (GetTimerSystemTime, ciclos de barramento), janela de 1s,
 * FPS = flips/janela real. Sem divisor herdado nem contagem
 * no inicio do loop: conta no flip, como o emulador apresenta. */
static float ticks64_to_ms(u64 delta)
{
    return (float)((double)delta / 147456.0);
}

int main(void)
{
    static mge_mesh cube;
    static mge_mesh tower;
    packet_t *packet;
    prim_t prim_tex, prim_flat, prim_sprite, prim_alpha, prim_sprite_a, prim_sky_tri;
    color_t prim_color;
    mge_world_grid grid;
    mge_hud_layout hud;
    mge_vec3 cam_pos = mge_vec3_make(-9.6f, 2.9f, -32.0f);
    float yaw = 0.0f, pitch = -0.035f; /* floresta: casa ao norte */
    float angle_y = 0.0f, angle_x = 0.4f, speed = 0.02f;
    int current = 0;
    int overlay_on = 0; /* 0206 monitor FPS OFF: overlay fazia finish+wait/frame; Select religa */
    unsigned short prev_btns = 0xFFFF;
    u32 last_ticks; u64 fps_ticks = 0, last_flip_ticks = 0;
    int fps_frames = 0;
    float fps = 0.0f, work_ms = 0.0f, elapsed = 0.0f;
    float frame_period_ms = 0.0f; /* periodo real flip->flip */
    float drive_throttle = 0.0f, drive_steer = 0.0f;
    int drive_handbrake = 0;
    float drive_acc = 0.0f;      /* acumulador do passo fixo */
    float chase_height = 4.2f;   /* altura da camera chase */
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
    mge_character_init(&player, mge_vec3_make(RM_DEMO_SPAWN_X,
        rm_height(RM_DEMO_SPAWN_X, RM_DEMO_SPAWN_Z), RM_DEMO_SPAWN_Z));
    player_ready = 1;
    player_heading = 0.0f; /* olhando p/ norte (casa) */
    vehicle.position = mge_vec3_make(RM_DEMO_SPAWN_X + 6.0f,
        rm_height(RM_DEMO_SPAWN_X + 6.0f, RM_DEMO_SPAWN_Z + 3.0f),
        RM_DEMO_SPAWN_Z + 3.0f);
    vehicle_ever_driven = 1; /* estacionado, sem circuito procedural */
    cam_pos = mge_vec3_make(RM_DEMO_SPAWN_X,
        rm_height(RM_DEMO_SPAWN_X, RM_DEMO_SPAWN_Z) + 2.65f, RM_DEMO_SPAWN_Z + 6.4f);
    mge_race_init(&race);
    cones_init();
    peds_init();
    mge_hud_layout_compute(SCREEN_W, SCREEN_H, &hud);

    mge_quality_governor_init(&quality_gov);
    grid.chunk_size = CHUNK_SIZE;
    grid.detail_radius = 27.0f; /* trade-off nota8/perf: detalhe perto, simples+fog longe */
    grid.simple_radius = 88.0f; /* anel anti-pop */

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
    prim_flat.blending = DRAW_DISABLE;
    prim_alpha = prim_flat;
    prim_alpha.blending = DRAW_ENABLE; /* so sombra/bloom */

    prim_sprite.type = PRIM_SPRITE;
    prim_sprite.shading = PRIM_SHADE_FLAT;
    prim_sprite.mapping = DRAW_DISABLE;
    prim_sprite.fogging = DRAW_DISABLE;
    prim_sprite.blending = DRAW_DISABLE;
    prim_sprite.antialiasing = DRAW_DISABLE;
    prim_sprite.mapping_type = PRIM_MAP_ST;
    prim_sprite.colorfix = PRIM_UNFIXED;
    prim_sprite_a = prim_sprite; /* depois de todos os campos */
    prim_sprite_a.blending = DRAW_ENABLE;
    prim_sky_tri = prim_flat; /* Gouraud + blending, sem textura */
    prim_sky_tri.blending = DRAW_ENABLE;

    prim_color.r = 0x80;
    prim_color.g = 0x80;
    prim_color.b = 0x80;
    prim_color.a = 0x80;
    prim_color.q = 1.0f;

    packet = packet_init(PACKET_QWORDS, PACKET_NORMAL);
#if MGE_EQUIV_CAPTURE
    app_mode = 1; /* build lab antiga: direto no teste */
#else
    app_mode = boot_menu_select();
#endif
    teste_frame = 0;
    last_ticks = cpu_ticks();

    for (;;) {
        u32 frame_start;
        if (frame_count == 1 && !deferred_done) {
            /* Cena ja apresentou 1 frame: agora sim os passos
             * arriscados fora do caminho critico, com estagio
             * visivel antes de cada um. */
            boot_stage("CHUNK", 6);
            audio_beep(990);
            load_from_memory_card(&cam_pos, &yaw);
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
        mge_mat4 vp, model, translate;
        mge_vec3 forward, right, velocity;
        clutbuffer_t clut;
        u32 t0;

        last_ticks = frame_start;
        if (!(dt > 0.0f)) {
            dt = 0.016f; /* NaN/zero nao envenena fisica */
        } else if (dt > 0.05f) {
            dt = 0.05f; /* clamp continuo 50ms: sem salto 33->50ms
                           (antes dt=34ms virava 50ms = jogo acelerava,
                           dt=66ms virava 50ms = camera lenta) */
        }
        /* FPS nao conta aqui: conta na apresentacao (flip), abaixo.
         * Contar no inicio do loop + P95 so de trabalho escondia o
         * tempo de vsync e o numero nao batia com a fluidez. */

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
                    player_move_x = forward.x * -ly + right.x * lx;
                    player_move_z = forward.z * -ly + right.z * lx;
                    if (pressed & PAD_UP) { player_move_x = forward.x; player_move_z = forward.z; }
                    if (pressed & PAD_DOWN) { player_move_x = -forward.x; player_move_z = -forward.z; }
                    if (pressed & PAD_LEFT) { player_move_x = -right.x; player_move_z = -right.z; }
                    if (pressed & PAD_RIGHT) { player_move_x = right.x; player_move_z = right.z; }
                    player_run = (pressed & PAD_R1) != 0;
                    if (edge & PAD_CROSS) player_jump = 1;
                    if ((edge & PAD_SQUARE) && player_punch <= 0.0f)
                        player_punch = 0.55f;
                }

                if (edge & PAD_TRIANGLE) {
                    float vdx = player.position.x - vehicle.position.x;
                    float vdz = player.position.z - vehicle.position.z;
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
                        player.position = mge_vec3_make(
                            vehicle.position.x + vright.x * 2.2f, 0.0f,
                            vehicle.position.z + vright.z * 2.2f);
                        player.velocity = mge_vec3_make(0,0,0);
                        player_heading = vehicle.heading;
                        cam_pos = mge_vec3_make(
                            player.position.x - sinf(yaw) * 5.5f, 2.8f,
                            player.position.z + cosf(yaw) * 5.5f);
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
                if ((edge & PAD_CROSS) && (pressed & PAD_SELECT)) {
                    save_to_memory_card(player.position, yaw);
                }
                if (edge & PAD_CIRCLE) {
                    audio_play_tone();
                }
                if ((edge & PAD_SQUARE) &&
                    (buttons.btns & PAD_SELECT)) {
                    vu_enabled = !vu_enabled;
                }
                if ((edge & PAD_TRIANGLE) &&
                    (pressed & PAD_SELECT)) {
                    app_mode = 0; /* volta ao menu TESTE/JOGAR */
                    menu_open = 0;
                } else if (edge & PAD_START) {
                    menu_open = !menu_open;
                    menu_msg[0] = 0;
                }
                if (menu_open) {
                    /* Navegacao: cima/baixo item, esq/dir categoria,
                     * X confirma/alterna, Circulo/Start fecha. */
                    static const int cat_items[4] = {4, 4, 3, 1};
                    if (edge & PAD_LEFT) { menu_cat = (menu_cat + 3) % 4; menu_item = 0; }
                    if (edge & PAD_RIGHT) { menu_cat = (menu_cat + 1) % 4; menu_item = 0; }
                    if (edge & PAD_UP) menu_item = (menu_item + cat_items[menu_cat] - 1) % cat_items[menu_cat];
                    if (edge & PAD_DOWN) menu_item = (menu_item + 1) % cat_items[menu_cat];
                    if (edge & PAD_CIRCLE) menu_open = 0;
                    if (edge & PAD_CROSS) {
                        if (menu_cat == 0 && menu_item == 0) menu_open = 0;
                        else if (menu_cat == 0 && menu_item == 1) {
                            save_to_memory_card(player.position, yaw);
                            snprintf(menu_msg, sizeof(menu_msg), "SALVO NO MEMORY CARD");
                        } else if (menu_cat == 0 && menu_item == 2) {
                            load_from_memory_card(&player.position, &yaw);
                            player_heading = yaw;
                            snprintf(menu_msg, sizeof(menu_msg), "CARREGADO");
                        } else if (menu_cat == 0 && menu_item == 3) {
                            vehicle_init_state(); mge_race_init(&race);
                            cones_init(); go_flash = 0; cp_flash = 0;
                            vehicle_driving = 0; demo_active = 0;
                            mge_character_init(&player,
                                mge_vec3_make(-4.0f, 0.0f, -32.0f));
                            yaw = 1.5707963f; pitch = -0.18f;
                            menu_open = 0;
                        } else if (menu_cat == 1 && menu_item == 0)
                            cfg_effects = !cfg_effects;
                        else if (menu_cat == 1 && menu_item == 1)
                            cfg_shadows = !cfg_shadows;
                        else if (menu_cat == 1 && menu_item == 2)
                            overlay_on = overlay_on == 1 ? 2 : overlay_on == 2 ? 0 : 1;
                        else if (menu_cat == 1 && menu_item == 3) {
                            cfg_real_map = 1; /* floresta e o unico mapa */
                            {
                                mge_character_init(&player,
                                    mge_vec3_make(RM_DEMO_SPAWN_X,
                                        rm_height(RM_DEMO_SPAWN_X, RM_DEMO_SPAWN_Z),
                                        RM_DEMO_SPAWN_Z));
                                vehicle.position = mge_vec3_make(
                                    RM_DEMO_SPAWN_X + 6.0f,
                                    rm_height(RM_DEMO_SPAWN_X + 6.0f,
                                              RM_DEMO_SPAWN_Z + 3.0f),
                                    RM_DEMO_SPAWN_Z + 3.0f);
                                vehicle_ever_driven = 1;
                                vehicle_driving = 0;
                                yaw = 0.0f;
                                player_heading = 0.0f;
                            }
                            snprintf(menu_msg, sizeof(menu_msg),
                                     "LOW POLY FOREST");
                        }
                        else if (menu_cat == 2 && menu_item == 0)
                            cfg_fps_cap = cfg_fps_cap == 30 ? 60 : 30;
                        else if (menu_cat == 2 && menu_item == 1)
                            vu_enabled = !vu_enabled;
                        else if (menu_cat == 2 && menu_item == 2)
                            overlay_on = overlay_on == 2 ? 1 : 2;
                    }
                }
                if ((edge & PAD_SELECT) &&
                    !(buttons.btns & PAD_SQUARE)) {
                    overlay_on = overlay_on == 1 ? 2 : overlay_on == 2 ? 0 : 1;
                }
                prev_btns = buttons.btns;
            }
        }
        if (menu_open) dt = 0.0f; /* menu pausa o jogo */
        if (app_mode == 0) {
            app_mode = boot_menu_select();
            teste_frame = 0;
            vu_enabled = 1;
            last_ticks = cpu_ticks();
            dt = 0.016f;
        }
        if (app_mode == 1) {
        /* Captura de equivalencia CPU x VU1 (so build EQUIV=1):
         * cena congelada e VU alternando por frames -- CPU nos
         * frames 0..119, VU1 em 120..239, CPU em 240..359...
         * Sombras ligadas p/ exercitar alpha CPU; qualidade fixa
         * p/ o governador nao mudar a cena entre fases. Marcador
         * 16x16 no canto (vermelho=CPU, verde=VU1) identifica a
         * fase no print; metricas recortam x>=16. */
        dt = 0.0f;
        elapsed = 2.0f;
        menu_open = 0;
        overlay_on = 0;
        cfg_effects = 0;
        cfg_shadows = 0;
        cfg_fps_cap = 60;
        quality_level = 0;
#if MGE_EQUIV_CAPTURE == 3
        /* LAB CARRO (bug Maicon 12:15): camera orbitando o
         * carro estacionado, 12 angulos, 30 CPU + 30 VU1 na
         * mesma pose. Quadrados de textura/triangulo esticado
         * dependentes de angulo so no VU1. */
        {
            long scene = (teste_frame / 60) % 12;
            float ang = (float)scene * 0.5235988f;
            float vx = vehicle.position.x;
            float vz = vehicle.position.z;
            player.position.x = RM_DEMO_SPAWN_X;
            player.position.z = RM_DEMO_SPAWN_Z;
            player.position.y = rm_height(RM_DEMO_SPAWN_X,
                                          RM_DEMO_SPAWN_Z);
            yaw = ang;
            pitch = -0.18f;
            cam_pos = mge_vec3_make(
                vx - sinf(yaw) * 6.5f,
                vehicle.position.y + 2.2f,
                vz + cosf(yaw) * 6.5f);
            elapsed = 2.0f + (float)scene;
            vu_enabled = ((teste_frame / 30) % 2) != 0;
        }
#elif MGE_EQUIV_CAPTURE != 1
        /* LAB MUNDO ABERTO (feedback Maicon 2026-12-31): a cena
         * congelada nao representa o mundo aberto. 12 cenas do
         * mapa real em movimento deterministico: cada cena dura
         * 60 frames (30 CPU + 30 VU1, MESMA posicao/camera),
         * boneco andando pela floresta, yaw girando, sombras
         * ligadas. Marcador vermelho=CPU verde=VU1. */
        {
            long scene = (teste_frame / 60) % 12;
            float ang = (float)scene * 0.5235988f; /* 30 graus */
            float px = RM_DEMO_SPAWN_X + sinf(ang) * 18.0f;
            float pz = RM_DEMO_SPAWN_Z - cosf(ang) * 18.0f;
            player.position.x = px;
            player.position.z = pz;
            player.position.y = rm_height(px, pz);
            player_heading = ang;
            player_phase = (float)scene * 0.7f;
            yaw = ang + 0.6f;
            pitch = -0.12f;
            cam_pos = mge_vec3_make(
                px - sinf(yaw) * 7.6f,
                player.position.y + 3.4f,
                pz + cosf(yaw) * 7.6f);
            elapsed = 2.0f + (float)scene;
            vu_enabled = ((teste_frame / 30) % 2) != 0;
        }
#else
        vu_enabled = ((teste_frame / 120) % 2) != 0;
#endif
            teste_frame++;
        } else {
            elapsed += dt; if (elapsed > 3600.0f) elapsed -= 3600.0f;
        }
        if (vehicle_driving) {
            /* Passo fixo de 1/60 do nucleo, quantos couberem no
             * dt do frame (teto de 4 para nao espiralar). */
            mge_vehicle_input vin;
            mge_vec3 push, fwd, desired;
            float k;
            int guard = 0;
            if (demo_active) {
                /* Demo dirige esquina a esquina (waypoints
                 * proprios, troca a 4,5 m: trocar no raio de
                 * 8 m do checkpoint cortava a curva por dentro
                 * e prendia o carro no predio da esquina). */
                static const float wp[4][2] = {
                    {32.0f,-32.0f},{32.0f,32.0f},
                    {-32.0f,32.0f},{-32.0f,-32.0f}
                };
                float dx = wp[demo_wp][0] - vehicle.position.x;
                float dz = wp[demo_wp][1] - vehicle.position.z;
                float dist = sqrtf(vu0_dot3(dx, 0.0f, dz, dx, 0.0f, dz));
                float want, err, spd, target;
                if (dist < 4.5f) {
                    demo_wp = (demo_wp + 1) & 3;
                    dx = wp[demo_wp][0] - vehicle.position.x;
                    dz = wp[demo_wp][1] - vehicle.position.z;
                    dist = sqrtf(vu0_dot3(dx, 0.0f, dz, dx, 0.0f, dz));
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
                } else if (race.phase == MGE_RACE_RUNNING &&
                           spd < 0.6f && spd > -0.6f) {
                    demo_stuck += dt;
                    if (demo_stuck > 1.2f) {
                        demo_reverse = 1.0f;
                        demo_stuck = 0.0f;
                    }
                } else {
                    demo_stuck = 0.0f;
                }
            }
            if (deferred_done) {
                mge_race_event rev = mge_race_step(
                    &race, dt, vehicle.position.x, vehicle.position.z);
                if (rev == MGE_RACE_EVENT_GO) {
                    go_flash = 1.2f;
                    audio_beep(1568);
                } else if (rev == MGE_RACE_EVENT_CHECKPOINT) {
                    cp_flash = 1.2f;
                    audio_beep(1175);
                } else if (rev == MGE_RACE_EVENT_LAP) {
                    cp_flash = 1.6f;
                    audio_beep(1568);
                }
            }
            if (race.phase == MGE_RACE_COUNTDOWN) {
                drive_throttle = 0.0f;
                drive_steer = 0.0f;
                drive_handbrake = 1;
            }
            if (go_flash > 0.0f) go_flash -= dt;
            if (cp_flash > 0.0f) cp_flash -= dt;
            if (crash_cooldown > 0.0f) crash_cooldown -= dt;
            if (ped_hit_cooldown > 0.0f) ped_hit_cooldown -= dt;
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
            if (vehicle.position.x > 118.0f) {
                vehicle.position.x = 118.0f;
                if (vehicle.velocity.x > 0) vehicle.velocity.x = 0;
            }
            if (vehicle.position.x < -118.0f) {
                vehicle.position.x = -118.0f;
                if (vehicle.velocity.x < 0) vehicle.velocity.x = 0;
            }
            if (vehicle.position.z > 118.0f) {
                vehicle.position.z = 118.0f;
                if (vehicle.velocity.z > 0) vehicle.velocity.z = 0;
            }
            if (vehicle.position.z < -118.0f) {
                vehicle.position.z = -118.0f;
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
                                if (vn < -3.0f &&
                                    crash_cooldown <= 0.0f) {
                                    crash_cooldown = 0.35f;
                                    audio_crash(-vn / 14.0f);
                                }
                                vehicle.velocity.x -= nx * vn;
                                vehicle.velocity.z -= nz * vn;
                            }
                        }
                    }
                }
            }
            /* Predios: mesma fonte deterministica, sem atravessar;
             * a componente da velocidade contra a parede morre. */
            if (cfg_real_map) {
                rm_collide(&vehicle.position, 1.15f);
                vehicle.position.y = rm_height(vehicle.position.x,
                                               vehicle.position.z);
            }
            if (!cfg_real_map &&
                collide_xz(&grid, &vehicle.position, 1.15f, 0, &push)) {
                float plen = sqrtf(push.x * push.x + push.z * push.z);
                if (plen > 0.001f) {
                    float nx = push.x / plen, nz = push.z / plen;
                    float vn = vehicle.velocity.x * nx +
                               vehicle.velocity.z * nz;
                    if (vn < 0.0f) {
                        if (vn < -3.0f && crash_cooldown <= 0.0f) {
                            crash_cooldown = 0.35f;
                            audio_crash(-vn / 14.0f);
                        }
                        vehicle.velocity.x -= nx * vn;
                        vehicle.velocity.z -= nz * vn;
                    }
                }
            }
            /* Colisor do chunk real lido do disco. */
            if (chunk_loaded) {
                float ox = chunk_target.coord_x * CHUNK_SIZE;
                float oz = chunk_target.coord_z * CHUNK_SIZE;
                u32 cidx;
                for (cidx = 0; cidx < chunk_target.collider_count;
                     cidx++) {
                    mge_aabb solid = chunk_colliders[cidx];
                    mge_aabb moving;
                    int hit = 0;
                    mge_vec3 cpush;
                    solid.min.x += ox; solid.max.x += ox;
                    solid.min.z += oz; solid.max.z += oz;
                    moving.min = mge_vec3_make(
                        vehicle.position.x - 1.15f, 0,
                        vehicle.position.z - 1.15f);
                    moving.max = mge_vec3_make(
                        vehicle.position.x + 1.15f, 1.8f,
                        vehicle.position.z + 1.15f);
                    cpush = mge_aabb_resolve_xz(moving, &solid, &hit);
                    if (hit) {
                        vehicle.position.x += cpush.x;
                        vehicle.position.z += cpush.z;
                        if (crash_cooldown <= 0.0f &&
                            mge_vehicle_speed(&vehicle) > 3.0f) {
                            crash_cooldown = 0.35f;
                            audio_crash(0.7f);
                        }
                        vehicle.velocity =
                            mge_vec3_scale(vehicle.velocity, 0.55f);
                    }
                }
            }
            /* Colisores residentes: desenho residente ligado
             * (substitui procedural), colisao junto. */
            if (resident_count > 0) {
                int rs;
                for (rs = 0; rs < RES_MAX; rs++) {
                    resident_chunk *rc = &resident[rs];
                    uint32_t ci;
                    if (!rc->used) continue;
                    for (ci = 0; ci < rc->nc; ci++) {
                        mge_aabb solid = rc->cols[ci];
                        mge_aabb moving;
                        int hit = 0;
                        mge_vec3 cpush;
                        solid.min.x += rc->cx * CHUNK_SIZE;
                        solid.max.x += rc->cx * CHUNK_SIZE;
                        solid.min.z += rc->cz * CHUNK_SIZE;
                        solid.max.z += rc->cz * CHUNK_SIZE;
                        moving.min = mge_vec3_make(
                            vehicle.position.x - 1.15f, 0,
                            vehicle.position.z - 1.15f);
                        moving.max = mge_vec3_make(
                            vehicle.position.x + 1.15f, 1.8f,
                            vehicle.position.z + 1.15f);
                        cpush = mge_aabb_resolve_xz(moving, &solid, &hit);
                        if (hit) {
                            vehicle.position.x += cpush.x;
                            vehicle.position.z += cpush.z;
                            vehicle.velocity =
                                mge_vec3_scale(vehicle.velocity, 0.55f);
                        }
                    }
                }
            }
            /* Cones: encostar derruba (voa e renasce). */
            {
                int cidx;
                for (cidx = 0; cidx < CONE_COUNT; cidx++) {
                    cone_t *cone = &cones[cidx];
                    float dx, dz;
                    if (cone->state != 0) {
                        continue;
                    }
                    dx = cone->x - vehicle.position.x;
                    dz = cone->z - vehicle.position.z;
                    if (vu0_dot3(dx, 0.0f, dz, dx, 0.0f, dz) < 1.55f * 1.55f &&
                        mge_vehicle_speed(&vehicle) > 1.5f) {
                        cone->state = 1;
                        cone->timer = 0.0f;
                        cone->vx = vehicle.velocity.x * 0.85f + dx * 1.5f;
                        cone->vz = vehicle.velocity.z * 0.85f + dz * 1.5f;
                        cone->vy = 4.5f;
                        cones_hit++;
                        vehicle.velocity =
                            mge_vec3_scale(vehicle.velocity, 0.94f);
                        if (crash_cooldown <= 0.0f) {
                            crash_cooldown = 0.25f;
                            audio_crash(0.35f);
                            sparks_spawn(cone->x, 0.6f, cone->z, 8);
                        }
                    }
                }
            }
            cones_update(dt);
            /* Camera chase suave atras do veiculo. */
            fwd = mge_vehicle_forward(&vehicle);
            {
                /* Camera cinematografica da engine: distancia/
                 * altura adaptativas com a velocidade. */
                float spd = mge_vehicle_speed(&vehicle);
                float dist = 9.5f + spd * 0.12f;
                if (dist > 12.5f) dist = 12.5f;
                desired = mge_vec3_make(
                    vehicle.position.x - fwd.x * dist,
                    (cfg_real_map ? rm_height(vehicle.position.x,
                                      vehicle.position.z) : 0.0f) +
                    chase_height + spd * 0.03f,
                    vehicle.position.z - fwd.z * dist);
            }
            k = dt * 3.2f; /* lag leve da chase */
            if (k > 1.0f) k = 1.0f;
            cam_pos = mge_vec3_add(
                cam_pos,
                mge_vec3_scale(mge_vec3_sub(desired, cam_pos), k));
            if (!cfg_real_map) { camera_avoid_buildings(&grid, vehicle.position, &cam_pos);
            collide_camera(&grid, &cam_pos); } /* nao entra no predio */
            yaw = vehicle.heading + look_offset;
            look_offset *= 1.0f - (dt * 0.8f > 1.0f ? 1.0f : dt * 0.8f);
            velocity = vehicle.velocity;
        } else {
            mge_character_input cin;
            float ml = sqrtf(player_move_x * player_move_x +
                             player_move_z * player_move_z);
            float water_y = (player.position.z > -47.0f &&
                             player.position.z < -41.0f) ? 0.06f : -10.0f;
            vehicle_update_circuit(dt);
            cin.move_x = player_move_x; cin.move_z = player_move_z;
            cin.run = player_run; cin.jump = player_jump;
            player_jump = 0;
            if (dt > 0.0f)
                mge_character_step(&player, cin, dt,
                    cfg_real_map ? rm_height(player.position.x,
                                             player.position.z)
                                 : 0.0f,
                    cfg_real_map ? -10.0f : water_y, NULL, 0);
            if (cfg_real_map) rm_collide(&player.position, 0.35f);
            else collide_xz(&grid, &player.position, 0.35f, 0, NULL);
            if (player.position.x > 146.0f) player.position.x = 146.0f;
            if (player.position.x < -146.0f) player.position.x = -146.0f;
            if (player.position.z > 146.0f) player.position.z = 146.0f;
            if (player.position.z < -146.0f) player.position.z = -146.0f;
            if (ml > 0.25f) {
                float want = atan2f(player_move_x, -player_move_z);
                float err = want - player_heading;
                while (err > 3.14159265f) err -= 6.2831853f;
                while (err < -3.14159265f) err += 6.2831853f;
                player_heading += err * (dt * 10.0f > 1.0f ? 1.0f : dt * 10.0f);
                player_phase += dt * (player_run ? 1.6f : 1.05f);
            } else {
                player_phase += dt * 0.9f; /* idle */
            }
            if (player_punch > 0.0f) player_punch -= dt;
            player_move_x = 0.0f; player_move_z = 0.0f;
            /* Camera 3a pessoa atras do boneco. */
            {
                mge_vec3 desired = mge_vec3_make(
                    player.position.x - sinf(yaw) * 7.6f,
                    player.position.y + 3.05f - pitch * 2.0f,
                    player.position.z + cosf(yaw) * 7.6f);
                float k = dt * 6.0f;
                if (k > 1.0f) k = 1.0f;
                if (frame_count < 3) k = 1.0f;
                cam_pos = mge_vec3_add(cam_pos,
                    mge_vec3_scale(mge_vec3_sub(desired, cam_pos), k));
                if (cam_pos.y < 0.6f) cam_pos.y = 0.6f;
                if (!cfg_real_map) { camera_avoid_buildings(&grid, player.position, &cam_pos);
                collide_camera(&grid, &cam_pos); }
            }
            velocity = player.velocity;
        }
        /* 0039 EE: SIM procedural nao roda no mapa real (nada
         * disso desenha la; volta ao alternar no menu). */
        if (!cfg_real_map) {
            streaming_update(&grid, cam_pos, velocity);
            disc_stream_init_once();
            if ((frame_count & 3) == 0)
                disc_stream_update(cam_pos, velocity, frame_count);
            { static float ped_acc = 0.0f; ped_acc += dt;
              if ((frame_count & 1) == 0) {
                  update_pedestrians(&grid, ped_acc); ped_acc = 0.0f;
              } }
            smoke_update(dt, vehicle_driving &&
                         (drive_handbrake ||
                          fabsf(mge_vehicle_lateral_speed(&vehicle)) > 2.4f) &&
                         mge_vehicle_speed(&vehicle) > 5.0f);
        }
        if (vehicle_driving) {
            audio_engine_update(
                mge_vehicle_speed(&vehicle) / 34.0f, drive_throttle);
        }

        cam.position = cam_pos;
        cam.target = mge_vec3_make(
            cam_pos.x + sinf(yaw) * cosf(pitch) * 10.0f,
            cam_pos.y + sinf(pitch) * 10.0f,
            cam_pos.z - cosf(yaw) * cosf(pitch) * 10.0f);
        if (!vehicle_driving) {
            cam.target = mge_vec3_make(
                player.position.x + sinf(yaw) * 2.4f,
                player.position.y + 1.30f + sinf(pitch) * 1.5f,
                player.position.z - cosf(yaw) * 2.4f);
        }
        if (vehicle_driving) {
            cam.target.x += vehicle.velocity.x * 0.22f;
            cam.target.z += vehicle.velocity.z * 0.22f;
        }
        cam.fov_y_deg = 54.0f; /* 0345 composicao GTA: menos bege, boneco menor */ /* 0320 menos chao vazio */ /* 0230 composicao ampla */
        cam.aspect = (float)SCREEN_W / (float)SCREEN_H;
        cam.near_z = 0.3f;
        cam.far_z = 120.0f;
        if (vehicle_driving) {
            mge_mat4 proj = mge_mat4_perspective(
                cam.fov_y_deg, cam.aspect, cam.near_z, cam.far_z);
            mge_vec3 right = mge_vehicle_right(&vehicle);
            float roll = -last_steer * 0.045f;
            mge_vec3 up = mge_vec3_add(
                mge_vec3_make(0.0f, 1.0f, 0.0f),
                mge_vec3_scale(right, roll));
            mge_mat4 view = mge_mat4_look_at(cam.position,
                                             cam.target, up);
            vp = mge_mat4_multiply(&proj, &view);
        } else {
            mge_camera_view_projection(&cam, &vp);
        }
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

        clut = clut_cfg;

        /* Emissao por material: geometria opaca vai crua para
         * os coletores VU1 (transform/Gouraud/fog/clipping no
         * microprograma); alpha e clipping near/far ficam CPU. */
        grid.detail_radius = 27.0f *
            mge_quality_detail_scale(quality_level);
        prim_tex.antialiasing = DRAW_DISABLE; /* 0396 AA1 GS desenhava linhas diagonais entre postes (0392); AA fica no DIMX/grade */
        prim_flat.antialiasing = prim_tex.antialiasing;
        /* Sem gate de frames: o antigo frame_count > 60 rodava
         * ~5 s em CPU (top) e ligava o VU1 de uma vez -- era a
         * transicao que o Maicon via como "buga depois de 5 s".
         * VU1 vale desde o 1o frame (microprograma ja subiu e
         * foi esperado em vu1_init); se o caminho VU1 estiver
         * certo, nao ha transicao visivel nenhuma. */
        vu_world_enabled = (vu_ready && vu_enabled);
        vu_world_verts = 0;
        vu_world_tris = 0;
        vu_cpu_clip_tris = 0;
        batch_drop_tris = 0;
        fase2_skip_tris = 0;
        fase2_guard_tris = 0;
        fase2_cpu_tris = 0;
        fase2_vu_batches = 0;
        /* SIM = tudo antes da emissao (fisica/colisao/audio/disco):
         * antes invisivel ao profiler. */
        mge_profiler_record(&profiler, "sim",
                            ticks_to_ms(cpu_ticks() - frame_start));
        t0 = cpu_ticks();
        {
        batch_t b_ground, b_road, b_build, b_flat, b_env, b_shadow, b_alpha, b_glow;
        clutbuffer_t no_clut;
        int sec; pending_gs = 0;
        b_ground.slots = ground_slots; b_ground.count = 0;
        b_ground.limit = GROUND_CPU_SLOTS; b_ground.textured = 1;
        b_ground.vu_verts = ground_vu; /* auge: chao no VU1 */ b_ground.vu_count = 0;
        b_ground.vu_limit = 24576; b_ground.strip_start = -1;
        b_ground.strip_seg_buf = ground_strip_segs; b_ground.strip_seg_cap = 1024; b_ground.vu_model = NULL; b_ground.vu_alpha = 0;
        b_road.slots = road_slots; b_road.count = 0;
        b_road.limit = ROAD_CPU_SLOTS; b_road.textured = 1;
        b_road.vu_verts = road_vu; /* auge: rua no VU1 */ b_road.vu_count = 0;
        b_road.vu_limit = 1800; b_road.strip_start = -1;
        b_road.strip_seg_buf = road_strip_segs; b_road.strip_seg_cap = 512; b_road.vu_model = NULL; b_road.vu_alpha = 0;
        b_build.slots = build_slots; b_build.count = 0;
        b_build.limit = BUILD_CPU_SLOTS; b_build.textured = 1;
        b_build.vu_verts = build_vu; b_build.vu_count = 0;
        b_build.vu_limit = 6600; b_build.strip_start = -1;
        b_build.strip_seg_buf = build_strip_segs; b_build.strip_seg_cap = 2048; b_build.vu_model = NULL; b_build.vu_alpha = 0;
        b_flat.slots = flat_slots; b_flat.count = 0;
        b_flat.limit = FLAT_CPU_SLOTS; b_flat.textured = 0;
        b_flat.vu_verts = flat_vu; b_flat.vu_count = 0;
        b_flat.vu_limit = 57344; b_flat.strip_start = -1;
        b_flat.strip_seg_buf = NULL; b_flat.strip_seg_cap = 0; b_flat.vu_model = NULL; b_flat.vu_alpha = 0;
        b_env.slots = env_slots; b_env.count = 0;
        b_env.limit = ENV_CPU_SLOTS; b_env.textured = 1;
        b_env.vu_verts = NULL; /* compat: env/modelo textura CPU ate equivaler */
        b_env.vu_count = 0;
        b_env.vu_limit = 900; b_env.strip_start = -1;
        b_env.strip_seg_buf = NULL; b_env.strip_seg_cap = 0; b_env.vu_model = NULL; b_env.vu_alpha = 0;
        b_shadow.slots = shadow_slots; b_shadow.count = 0;
        b_shadow.limit = SHADOW_CPU_SLOTS; b_shadow.textured = 0;
        /* Alpha/sombra fica no EE: o loop alpha VU1 ainda nao
         * aplica fog e seu ADC pode descartar o disco inteiro na
         * borda. A geometria opaca continua acelerada pela VU1. */
        b_shadow.vu_verts = NULL; b_shadow.vu_count = 0;
        b_shadow.vu_limit = 0; b_shadow.strip_start = -1;
        b_shadow.strip_seg_buf = NULL; b_shadow.strip_seg_cap = 0;
        b_shadow.vu_model = NULL; b_shadow.vu_alpha = 0;
        shadow_core_batch = &b_shadow;
        b_alpha.slots = alpha_slots; b_alpha.count = 0;
        b_alpha.limit = ALPHA_CPU_SLOTS; b_alpha.textured = 0;
        b_alpha.vu_verts = NULL; b_alpha.vu_count = 0;
        b_alpha.vu_limit = 0; b_alpha.strip_start = -1;
        b_alpha.strip_seg_buf = NULL; b_alpha.strip_seg_cap = 0; b_alpha.vu_model = NULL;
        b_alpha.vu_alpha = 0; /* CPU/EE: fog e clipping completos */
        b_glow.slots = glow_slots; b_glow.count = 0;
        b_glow.limit = GLOW_CPU_SLOTS; b_glow.textured = 0;
        b_glow.vu_verts = NULL; b_glow.vu_count = 0;
        b_glow.vu_limit = 0; b_glow.strip_start = -1;
        b_glow.strip_seg_buf = NULL; b_glow.strip_seg_cap = 0; b_glow.vu_model = NULL;
        b_glow.vu_alpha = 0; /* CPU/EE junto dos demais efeitos alpha */
        emit_vehicle(&b_flat, &b_env, &b_alpha, &b_glow, &vp, cam_pos,
                     cfg_real_map ? rm_shadow_receiver_y : NULL);
        /* sem backdrop: horizonte e o proprio mapa (montanhas
         * da floresta + fog), nada do terreno antigo. */
        if (cfg_real_map) {
            /* Floresta ANTES do jogador, com o strip dele
             * reservado no coletor: jogador primeiro marcava
             * strip_start no b_flat e force_cpu_local jogava a
             * floresta INTEIRA p/ CPU mesmo com VU ligado
             * (auditoria arvores-vu: VU nao acelerava o mapa,
             * so o boneco). Reserva = prioridade do boneco
             * sem bloquear a lista VU da floresta. */
            b_flat.vu_limit = 57344 - 2976; /* ROGUE_STRIP_VERTS */
            emit_real_map(&b_ground, &b_road, &b_build, &b_flat,
                          &b_alpha, &vp, cam_pos, elapsed);
            b_flat.vu_limit = 57344;
            emit_player(&b_flat, &vp, cam_pos, elapsed);
            if (cfg_shadows && !vehicle_driving)
                emit_contact_shadow_ex(&b_alpha, &vp, cam_pos,
                    player.position.x - 0.28f, 0.035f, player.position.z - 0.20f,
                    mge_vec3_make(-0.81f, 0, -0.59f), mge_vec3_make(0.59f, 0, -0.81f),
                    0.72f, 0.34f, 40, 0.85f, 42.0f, 58.0f,
                    rm_shadow_receiver_y, NULL);
        } else {
        emit_world(&b_ground, &b_road, &b_build, &b_flat,
                   &b_alpha, &vp, &grid, cam_pos);
        emit_resident_chunks(&b_build, &vp, cam_pos);
        emit_obstacles(&b_flat, &vp, cam_pos);
        emit_checkpoint_gate(&b_flat, &vp, cam_pos, elapsed);
        emit_cones(&b_flat, &vp, cam_pos);
        emit_props(&b_flat, &b_alpha, &b_glow, &vp, cam_pos);
        {
            /* Faixas de pedestre nos 4 cruzamentos do
             * distrito de teste (flat, so perto). */
            static const float corners[4][2] = {
                {32,-32},{32,32},{-32,32},{-32,-32}
            };
            int ci, st;
            for (ci = 0; ci < 4; ci++) {
                float cx = corners[ci][0], cz = corners[ci][1];
                if ((cx - cam_pos.x) * (cx - cam_pos.x) +
                    (cz - cam_pos.z) * (cz - cam_pos.z) >
                    55.0f * 55.0f ||
                    !box_visible(cx, 0.0f, cz, 6.0f, 1.0f, 6.0f))
                    continue;
                for (st = 0; st < 5; st++) {
                    float o = -2.4f + st * 1.2f;
                    emit_quad(&b_flat, &vp, cam_pos,
                              cx + o - 0.35f, cz - 5.2f,
                              cx + o + 0.35f, cz - 3.6f,
                              0.045f, 232, 228, 218);
                    emit_quad(&b_flat, &vp, cam_pos,
                              cx + o - 0.35f, cz + 3.6f,
                              cx + o + 0.35f, cz + 5.2f,
                              0.045f, 232, 228, 218);
                    emit_quad(&b_flat, &vp, cam_pos,
                              cx - 5.2f, cz + o - 0.35f,
                              cx - 3.6f, cz + o + 0.35f,
                              0.045f, 232, 228, 218);
                    emit_quad(&b_flat, &vp, cam_pos,
                              cx + 3.6f, cz + o - 0.35f,
                              cx + 5.2f, cz + o + 0.35f,
                              0.045f, 232, 228, 218);
                }
            }
        }
        if (cfg_effects) emit_smoke(&b_flat, &vp, cam_pos);
        emit_pedestrians(&b_flat, &vp, cam_pos);
        emit_player(&b_flat, &vp, cam_pos, elapsed);
        emit_crowd(&b_flat, &vp, cam_pos, elapsed);
        emit_traffic(&b_flat, &vp, cam_pos, elapsed);
        if (cfg_effects) emit_point_lights(&b_glow, &vp, cam_pos);

        emit_chunk_file(&b_build, &vp, cam_pos);
        } /* fim baseline procedural */
        /* residente desenhado no ramo procedural (acima) */
        /* cubo de teste fora da cena */
        vu_used = vu_world_enabled;
        if (vu_world_enabled) vu_frames++; else cpu_frames++;
        mge_profiler_record(&profiler, "emit",
                            ticks_to_ms(cpu_ticks() - t0));
        t0 = cpu_ticks();
        q = packet->data;
        q = draw_framebuffer(q, 0, &frame[current]);
        q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
        q = draw_texturebuffer(q, 0, &texture, &clut);
        q = draw_zbuffer(q, 0, &zbuffer); /* ZMSK=0 explicito:
         * alpha do frame anterior nao vaza para o ceu/mundo */
        q = draw_disable_tests(q, 0, &zbuffer);
        /* graphics_5 quadro(): bloco de estado GS explicito
         * TODO frame -- nenhum passe herda estado vazado do
         * anterior (TEST/ALPHA/ZMSK do alpha, dither, fog).
         * DIMX Bayer 4x4 correto do zip (a tabela repetida
         * risca a tela na vertical), DTHE ligado, COLCLAMP,
         * FOGCOL = horizonte, SCISSOR cheio, PRMODECONT=1
         * (PRIM vem do GIFtag), CLAMP repeat. */
        q = gs_ad(q, 0x44, 0x6071243571603524ULL); /* DIMX */
        q = gs_ad(q, 0x45, 1);                     /* DTHE */
        q = gs_ad(q, 0x46, 1);                     /* COLCLAMP */
        q = gs_ad(q, 0x3D, (unsigned long long)FOG_R |
                  ((unsigned long long)FOG_G << 8) |
                  ((unsigned long long)FOG_B << 16)); /* FOGCOL */
        q = gs_ad(q, 0x40, ((unsigned long long)(SCREEN_W - 1) << 16) |
                  ((unsigned long long)(SCREEN_H - 1) << 48)); /* SCISSOR_1 */
        q = gs_ad(q, 0x1A, 1);                     /* PRMODECONT */
        q = gs_ad(q, 0x08, 0);                     /* CLAMP_1 repeat */
        q = gs_ad(q, 0x4A, 0);                     /* FBA_1=0: DATE marca alpha */
        /* Clear bem visivel (azul medio) enquanto a apresentacao
         * nao esta provada no alvo: se a cena falhar, o fundo
         * azul separa "apresenta mas nao desenha" de tela preta. */
        /* Clear na cor do horizonte (fog); ceu gradiente por cima. */
        q = draw_clear(q, 0, GS_OX, GS_OY, SCREEN_W, SCREEN_H,
                       FOG_R, FOG_G, FOG_B);
        /* Testes desligados durante o ceu: sprites z=0 limpam
         * o Z (far) de toda a tela. Antes o Z do frame anterior
         * bloqueava ceu/geometria = buracos bege temporais. */
        {
            texwrap_t wrap;
            lod_t lod;
            wrap.horizontal = WRAP_REPEAT;
            wrap.vertical = WRAP_REPEAT;
            wrap.minu = wrap.maxu = wrap.minv = wrap.maxv = 0;
            q = draw_texture_wrapping(q, 0, &wrap);
            lod.calculation = LOD_FORMULAIC;
            lod.max_level = 0;
            lod.mag_filter = LOD_MAG_LINEAR;
            lod.min_filter = LOD_MIN_LINEAR;
            lod.mipmap_select = LOD_MIPMAP_REGISTER;
            lod.l = 0;
            lod.k = 0.0f;
            q = draw_texture_sampling(q, 0, &lod);
        }
        /* Ceu/atmosfera (modulo sky): paleta de UMA fonte de
         * timecycle (golden 16h), horizonte == cor do fog (sem
         * emenda), gradiente de 3 paradas, sol com azimute de
         * mundo e nuvens em 2 camadas com parallax proprio. */
        /* IQ: gradiente Gouraud interpolado pelo GS (12 linhas)
         * em vez de 32 faixas flat: sem banding, menos primitivas. */
        q = draw_prim_start(q, 0, &prim_flat, &prim_color);
        {
            sprite_batch sky;
            int band;
            mge_sky_palette pal =
                mge_sky_palette_at(16.0f, FOG_R, FOG_G, FOG_B);
            mge_sky_sun_pos sun = mge_sky_sun_screen(
                yaw, pitch, SCREEN_W, SCREEN_H, 380.0f);
            sky.slots = (unsigned long long *)q;
            sky.count = 0;
            sky.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
            for (band = 0; band < 12; band++) {
                float y0 = band * (SCREEN_H / 12.0f);
                float y1 = (band + 1) * (SCREEN_H / 12.0f) + 1.0f;
                mge_sky_rgb c0 = mge_sky_gradient(
                    &pal, (float)band / 12.0f);
                mge_sky_rgb c1 = mge_sky_gradient(
                    &pal, (float)(band + 1) / 12.0f);
                sky_grad_vert(&sky, 0, y0, c0.r, c0.g, c0.b);
                sky_grad_vert(&sky, SCREEN_W, y0, c0.r, c0.g, c0.b);
                sky_grad_vert(&sky, 0, y1, c1.r, c1.g, c1.b);
                sky_grad_vert(&sky, SCREEN_W, y0, c0.r, c0.g, c0.b);
                sky_grad_vert(&sky, SCREEN_W, y1, c1.r, c1.g, c1.b);
                sky_grad_vert(&sky, 0, y1, c1.r, c1.g, c1.b);
            }
            q += (sky.count + 1) / 2;
            q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);
            { blend_t bl; bl.color1 = BLEND_COLOR_SOURCE;
              bl.color2 = BLEND_COLOR_DEST;
              bl.alpha = BLEND_ALPHA_SOURCE;
              bl.color3 = BLEND_COLOR_DEST; bl.fixed_alpha = 0;
              q = draw_alpha_blending(q, 0, &bl); }
            q = draw_prim_start(q, 0, &prim_sky_tri, &prim_color);
            sky.slots = (unsigned long long *)q;
            sky.count = 0;
            sky.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
            /* Sol/nuvens: leques Gouraud z=0, profundidade
             * desligada nesta secao; o mundo desenha depois. */
            if (sun.visible) {
                /* Brilho do horizonte sob o sol (atmosfera
                 * SkyGFX-like): halo largo e fraco atras da
                 * skyline, some junto com o sol ao virar. */
                float horizon_y = SCREEN_H * 0.5f +
                                  tanf(pitch) * 380.0f;
                sky_disc(&sky, sun.x, horizon_y, 96,
                         pal.glow.r, pal.glow.g, pal.glow.b,
                         (unsigned char)(5.0f * sun.fade));
                sky_disc(&sky, sun.x, horizon_y, 56,
                         pal.glow.r, pal.glow.g, pal.glow.b,
                         (unsigned char)(7.0f * sun.fade));
                /* Sol baixo + bloom falso em camadas, alpha
                 * escalado pelo fade das bordas do frustum. */
                sky_disc(&sky, sun.x, sun.y, 96,
                         pal.glow.r, pal.glow.g, pal.glow.b,
                         (unsigned char)(10.0f * sun.fade));
                sky_disc(&sky, sun.x, sun.y, 64,
                         pal.glow.r, pal.glow.g, pal.glow.b,
                         (unsigned char)(16.0f * sun.fade));
                sky_disc(&sky, sun.x, sun.y, 40,
                         pal.sun.r, pal.sun.g, pal.sun.b,
                         (unsigned char)(28.0f * sun.fade));
                sky_disc(&sky, sun.x, sun.y, 22,
                         pal.sun.r, pal.sun.g, pal.sun.b,
                         (unsigned char)(64.0f * sun.fade));
                sky_disc(&sky, sun.x, sun.y, 13, 255, 252, 238,
                         (unsigned char)(128.0f * sun.fade));
            }
            {
                /* Nuvens 2 camadas (longe/perto): faixas
                 * estreitas escaladas, base na cor de sombra e
                 * topo na cor iluminada da paleta. */
                mge_sky_cloud clouds[MGE_SKY_MAX_CLOUDS];
                int n = mge_sky_clouds(elapsed, yaw, pitch,
                                       SCREEN_W, SCREEN_H, clouds,
                                       MGE_SKY_MAX_CLOUDS);
                int c;
                for (c = 0; c < n; c++) {
                    float cx = clouds[c].x, cy = clouds[c].y;
                    float w = clouds[c].w, h = clouds[c].h;
                    unsigned char a = (unsigned char)(clouds[c].alpha * 3 / 5); /* 0348 nuvem visivel suave */
                    sky_ellipse(&sky, cx + w * 0.5f, cy + h * 0.55f,
                                w * 0.48f, h * 0.42f,
                                pal.cloud_shadow.r, pal.cloud_shadow.g,
                                pal.cloud_shadow.b, a);
                    sky_ellipse(&sky, cx + w * 0.42f, cy + h * 0.30f,
                                w * 0.40f, h * 0.48f,
                                pal.cloud_lit.r, pal.cloud_lit.g,
                                pal.cloud_lit.b, (unsigned char)(a + a / 4));
                    sky_ellipse(&sky, cx + w * 0.66f, cy + h * 0.18f,
                                w * 0.30f, h * 0.34f, 255, 248, 242, a);
                    sky_ellipse(&sky, cx + w * 0.24f, cy + h * 0.42f,
                                w * 0.26f, h * 0.30f,
                                pal.cloud_lit.r, pal.cloud_lit.g,
                                pal.cloud_lit.b, (unsigned char)(a / 2));
                }
            }
            q += (sky.count + 1) / 2;
        }
        q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);
        q = draw_enable_tests(q, 0, &zbuffer);
        /* Auge overlap: sem FINISH/espera do ceu. GIF e FIFO no
         * mesmo canal; o FINISH do 1o passe VU1 ordena PATH1
         * depois de ceu+material. EE monta passes enquanto GS
         * desenha o ceu. */
        dma_wait_fast();
        dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                q - packet->data, 0, 0);
        pending_gs = 1;

        /* Materiais em passes: estado GIF confirmado (finish)
         * -> slots CPU de clipping -> lotes VU1 XGKICK. Alpha
         * por ultimo (sombra/bloom ordenados). */
        no_clut.address = 0;
        no_clut.psm = 0;
        no_clut.storage_mode = CLUT_STORAGE_MODE1;
        no_clut.start = 0;
        no_clut.load_method = CLUT_NO_LOAD;
        { int first_sec = 1;
        for (sec = 0; sec < 8; sec++) {
            batch_t *src = sec == 0 ? &b_ground :
                           sec == 1 ? &b_road :
                           sec == 2 ? &b_build :
                           sec == 3 ? &b_env :
                           sec == 4 ? &b_flat :
                           sec == 5 ? &b_shadow :
                           sec == 6 ? &b_alpha : &b_glow;
            if (src->count == 0 && src->vu_count == 0) continue;
            dma_wait_fast(); /* DMA anterior ja leu packet->data */
            /* graphics_5 malhaEm: cadeia DMA por REFERENCIA --
             * o DMA le os slots direto do coletor, sem o EE
             * copiar dezenas de KB por passe p/ packet->data
             * (memcpy era custo EE puro, o gargalo medido).
             * [CNT estado+GIFtag][REF slots][END finish?] */
            q = packet->data + 1; /* 1o qword = tag CNT */
            /* Dedup A+D: FRAME/XYOFFSET iguais nos passes,
             * so o primeiro emitido emite (estado GS persiste). */
            if (first_sec) { first_sec = 0;
                q = draw_framebuffer(q, 0, &frame[current]);
                q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
            }
            if (sec < 4) {
                texbuffer_t *tex = sec == 0 ? &tex_ground :
                                   sec == 1 ? &tex_asphalt :
                                   sec == 2 ? &texture : &tex_env;
                lod_t lod;
                lod.calculation = LOD_FORMULAIC;
                lod.mag_filter = LOD_MAG_LINEAR;
                lod.mipmap_select = LOD_MIPMAP_REGISTER;
                lod.l = 0;
                lod.k = sec == 2 ? -2.75f : sec == 3 ? 0.0f : sec == 0 ? -1.75f : -1.0f;
                if (sec == 3 || (sec == 2 && !tex_4bpp)) {
                    lod.max_level = 0;
                    lod.min_filter = LOD_MIN_LINEAR;
                } else {
                    lod.max_level = 4;
                    lod.min_filter = LOD_MIN_LINE_MIPMAP_LINE;
                    q = draw_mipmap1(q, 0,
                        sec == 0 ? &mip_ground :
                        sec == 1 ? &mip_asphalt : &mip_facade);
                    q = draw_mipmap2(q, 0,
                        sec == 0 ? &mip2_ground :
                        sec == 1 ? &mip2_asphalt : &mip2_facade);
                }
                q = draw_texture_sampling(q, 0, &lod);
                q = draw_texturebuffer(q, 0, tex,
                                       sec == 2 ? &clut : &no_clut);
            }
            /* Estado por passe explicito (graphics_5 fechaSombra/
             * malhaEm): ZMSK, ALPHA e TEST reescritos em TODO
             * passe, nada vaza de um p/ outro. Opaco: alpha-test
             * GREATER 0 (cutout de texel transparente, sem furo
             * em semi-transparente) + Z GEQUAL. Sombra nucleo:
             * DATE|DATM (so onde alpha FB tem MSB=1; marca e
             * nao empilha). Alpha/glow: so Z. */
            {
                blend_t blend;
                zbuffer_t zb = zbuffer;
                zb.mask = sec >= 5 ? 1 : 0;
                q = draw_zbuffer(q, 0, &zb);
                blend.color1 = BLEND_COLOR_SOURCE;
                blend.color2 = sec == 7 ? BLEND_COLOR_ZERO :
                                          BLEND_COLOR_DEST;
                blend.alpha = BLEND_ALPHA_SOURCE;
                blend.color3 = BLEND_COLOR_DEST;
                blend.fixed_alpha = 0;
                q = draw_alpha_blending(q, 0, &blend);
                /* REBIRTH sombra: DATE tambem na penumbra (sec6).
                 * No mundo aberto a penumbra empilhava so na
                 * fase VU1 (blobs escuros, MAE ate 9,8) e a CPU
                 * ficava quase sem sombra; sem sombras MAE 0,06.
                 * Anti-empilhamento completo: cada pixel de
                 * receptor escurece uma vez, nos dois caminhos. */
                q = gs_ad(q, 0x47, (sec == 5 || sec == 6) ?
                    ((1ULL << 14) | (1ULL << 15) |
                     (1ULL << 16) | (2ULL << 17)) :
                    sec >= 7 ?
                    ((1ULL << 16) | (2ULL << 17)) :
                    (1ULL | (6ULL << 1) |
                     (1ULL << 16) | (2ULL << 17)));
            }
            {   /* GIFtag REGLIST proprio (graphics_5 fecha):
                 * PRE com PRIM completo -- ABE no alpha (sem ele
                 * sombra/glow desenham opacos no XGKICK/CPU),
                 * AA1 do nivel de qualidade no opaco. */
                int regs = src->textured ? 3 : 2;
                int verts;
                int need_finish = (vu_world_enabled &&
                                   src->vu_count > 0);
                qword_t *end_tag;
                /* DMA REF QWC is 16-bit; REGLIST data must end
                 * on a complete vertex. Validate before tag creation. */
                if (src->count < 0 || src->count > src->limit ||
                    (src->count % regs) != 0 ||
                    ((src->count + 1) / 2) > 0xFFFF) {
                    batch_drop_tris++;
                    continue;
                }
                verts = src->count / regs;
                if (verts > 0) {
                    unsigned long long *gt =
                        (unsigned long long *)q;
                    unsigned long long prim = 3ULL | (1ULL << 3) |
                        (src->textured ? (1ULL << 4) : 0) |
                        (sec >= 5 ? (1ULL << 6) : 0) |
                        (sec < 5 && prim_tex.antialiasing ?
                         (1ULL << 7) : 0);
                    gt[0] = (unsigned long long)verts |
                        (1ULL << 15) | (1ULL << 46) |
                        (prim << 47) | (1ULL << 58) |
                        ((unsigned long long)regs << 60);
                    gt[1] = src->textured ? 0x512ULL : 0x51ULL;
                    q += 1;
                }
                /* fecha CNT do estado */
                ((unsigned long long *)packet->data)[0] =
                    (unsigned long long)(q - (packet->data + 1)) |
                    (1ULL << 28);
                ((unsigned long long *)packet->data)[1] = 0;
                if (verts > 0) {
                    unsigned long long *rt =
                        (unsigned long long *)q;
                    /* DMAtag e' UM u64: QWC|ID<<28|ADDR<<32;
                     * dw[1] do qword e' area GIF, nao endereco.
                     * Endereco em rt[1] fazia REF ler da RAM 0
                     * (triangulos gigantes 0388/0390). */
                    rt[0] = (unsigned long long)
                        ((src->count + 1) / 2) | (3ULL << 28) |
                        ((unsigned long long)(unsigned int)
                         (unsigned long)src->slots << 32);
                    rt[1] = 0;
                    q += 1;
                }
                end_tag = q; q += 1;
                if (need_finish) q = draw_finish(q);
                ((unsigned long long *)end_tag)[0] =
                    (unsigned long long)(q - (end_tag + 1)) |
                    (7ULL << 28);
                ((unsigned long long *)end_tag)[1] = 0;
                if (vu_inflight) {
                    dma_channel_wait(DMA_CHANNEL_VIF1, 0);
                    vu_inflight = 0;
                }
                /* REF le RAM direto: send_chain so sincroniza o
                 * packet da cadeia, nao os slots referenciados.
                 * Sem SyncDCache aqui o DMA lia lixo velho da
                 * RAM (triangulos gigantes, print 0388). */
                if (verts > 0)
                    SyncDCache(src->slots,
                               src->slots + src->count);
                dma_channel_send_chain(DMA_CHANNEL_GIF,
                                       packet->data,
                                       q - packet->data, 0, 0);
                if (need_finish) {
                    draw_wait_finish();
                    vu1_draw_batch(src, &vp, cam_pos);
                    /* Ordenacao PATH1 x PATH3: sem drenar, o
                     * estado PATH3 do proximo material (DATE/
                     * ZMSK/blend da sombra, grade fullscreen)
                     * alcancava a cauda XGKICK deste material
                     * ainda no GIF = pedaco some/translucido
                     * so com VU (timing GS do emulador expoe).
                     * FINISH+espera fecha o passe de verdade. */
                    dma_wait_fast();
                    q = packet->data;
                    q = draw_finish(q);
                    dma_channel_send_normal(DMA_CHANNEL_GIF,
                        packet->data, q - packet->data, 0, 0);
                    draw_wait_finish();
                    pending_gs = 0;
                } else {
                    pending_gs = 1;
                }
            }
        }
        }
        }
        mge_profiler_record(&profiler, "draw",
                            ticks_to_ms(cpu_ticks() - t0));

        /* graphics_5 posTela (efeitoLuz/corDia 16h): grade de
         * cor por feedback do framebuffer, antes do HUD --
         * subtrai o veu, contraste x140/128, soma morno do
         * sol baixo e tira azul (sombra fica morna, nao preta
         * azulada). 4 sprites fullscreen, custo so de fill GS.
         * TEST/Z desligados e ZMSK=1: nao toca profundidade;
         * alpha do FB ja cumpriu o DATE neste frame. */
        if (cfg_effects) {
            static const struct {
                unsigned char r, g, b, a;
                char c1, c2, al, c3; unsigned char fix;
            } grade[4] = {
                {10, 10, 10, 128, BLEND_COLOR_ZERO,
                 BLEND_COLOR_SOURCE, BLEND_ALPHA_FIXED,
                 BLEND_COLOR_DEST, 128},
                {0, 0, 0, 128, BLEND_COLOR_DEST,
                 BLEND_COLOR_ZERO, BLEND_ALPHA_FIXED,
                 BLEND_COLOR_ZERO, 140},
                {16, 8, 0, 64, BLEND_COLOR_SOURCE,
                 BLEND_COLOR_ZERO, BLEND_ALPHA_SOURCE,
                 BLEND_COLOR_DEST, 0},
                {0, 0, 6, 128, BLEND_COLOR_ZERO,
                 BLEND_COLOR_SOURCE, BLEND_ALPHA_FIXED,
                 BLEND_COLOR_DEST, 128}
            };
            int gi;
            dma_wait_fast();
            q = packet->data;
            q = draw_framebuffer(q, 0, &frame[current]);
            q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
            {
                zbuffer_t zb = zbuffer;
                zb.mask = 1;
                q = draw_zbuffer(q, 0, &zb);
            }
            q = gs_ad(q, 0x47, 0); /* TEST todo desligado */
            for (gi = 0; gi < 4; gi++) {
                blend_t bl;
                sprite_batch sb;
                bl.color1 = grade[gi].c1;
                bl.color2 = grade[gi].c2;
                bl.alpha = grade[gi].al;
                bl.color3 = grade[gi].c3;
                bl.fixed_alpha = grade[gi].fix;
                q = draw_alpha_blending(q, 0, &bl);
                q = draw_prim_start(q, 0, &prim_sprite_a,
                                    &prim_color);
                sb.slots = (unsigned long long *)q;
                sb.count = 0;
                sb.limit = 64;
                sky_rect_a(&sb, 0, 0, SCREEN_W, SCREEN_H,
                           grade[gi].r, grade[gi].g,
                           grade[gi].b, grade[gi].a);
                q += (sb.count + 1) / 2;
                q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);
            }
            /* restaura estado p/ overlay/proximo frame */
            q = draw_zbuffer(q, 0, &zbuffer);
            q = gs_ad(q, 0x47, (1ULL << 16) | (2ULL << 17));
            dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                    q - packet->data, 0, 0);
            pending_gs = 1;
        }

        /* Pacote B (GIF): profiler/radar por cima de tudo. */
        t0 = cpu_ticks();
        if (app_mode == 1) {
            sprite_batch sprites;
            dma_wait_fast(); q = packet->data;
            q = draw_framebuffer(q, 0, &frame[current]);
            q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
            q = draw_disable_tests(q, 0, &zbuffer);
            q = draw_prim_start(q, 0, &prim_sprite, &prim_color);
            sprites.slots = (unsigned long long *)q;
            sprites.count = 0;
            sprites.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
            sprite_rect(&sprites, 0, 0, 16, 16,
                        vu_enabled ? 0 : 255, vu_enabled ? 255 : 0, 0);
            q += (sprites.count + 1) / 2;
            q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);
            q = draw_enable_tests(q, 0, &zbuffer);
            q = draw_finish(q); dma_wait_fast();
            dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                    q - packet->data, 0, 0);
            draw_wait_finish();
        }
        else if (menu_open) {
            sprite_batch sprites; char line[64]; int i;
            static const char *cats[4] = {"JOGO","GRAFICOS","FPS","CONTROLES"};
            const char *items[4][4] = {
                {"CONTINUAR","SALVAR","CARREGAR","REINICIAR"},
                {"EFEITOS","SOMBRAS","HUD","LOW POLY FOREST"},
                {"LIMITE FPS","VU1 HARDWARE","PROFILER",""},
                {"ESQ ANDA DIR CAMERA X PULA QUAD BATE TRI CARRO R1 CORRE","","",""}};
            dma_wait_fast(); q = packet->data;
            q = draw_framebuffer(q, 0, &frame[current]);
            q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
            q = draw_disable_tests(q, 0, &zbuffer);
            q = draw_prim_start(q, 0, &prim_sprite, &prim_color);
            sprites.slots = (unsigned long long *)q; sprites.count = 0;
            sprites.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
            if (sprites.limit > BATCH_MAX_SLOTS) sprites.limit = BATCH_MAX_SLOTS;
            sprite_rect(&sprites, 120, 60, 400, 320, 8, 10, 20);
            sprite_rect(&sprites, 120, 60, 400, 44, 30, 60, 110);
            draw_text(&sprites, 150, 72, 3, 255, 240, 210, "MGEPS2 MENU");
            for (i = 0; i < 4; i++) {
                if (i == menu_cat)
                    sprite_rect(&sprites, 136 + i * 96, 116, 90, 24, 60, 110, 180);
                draw_text(&sprites, 142 + i * 96, 122, 1,
                          i == menu_cat ? 255 : 160, 230, 200, cats[i]);
            }
            for (i = 0; i < 4; i++) {
                if (!items[menu_cat][i][0]) continue;
                if (i == menu_item)
                    sprite_rect(&sprites, 150, 156 + i * 36, 340, 30, 50, 90, 60);
                snprintf(line, sizeof(line), "%s %s",
                    i == menu_item ? ">" : " ", items[menu_cat][i]);
                draw_text(&sprites, 162, 164 + i * 36, 2, 255, 255, 255, line);
                if (menu_cat == 1 && i == 0)
                    draw_text(&sprites, 430, 164, 2, 160, 255, 160, cfg_effects ? "ON" : "OFF");
                if (menu_cat == 1 && i == 1)
                    draw_text(&sprites, 430, 200, 2, 160, 255, 160, cfg_shadows ? "ON" : "OFF");
                if (menu_cat == 1 && i == 3)
                    draw_text(&sprites, 430, 272, 2, 160, 255, 160, cfg_real_map ? "ON" : "OFF");
                if (menu_cat == 2 && i == 0) {
                    snprintf(line, sizeof(line), "%d", cfg_fps_cap);
                    draw_text(&sprites, 430, 164, 2, 160, 255, 160, line);
                }
                if (menu_cat == 2 && i == 1)
                    draw_text(&sprites, 430, 200, 2, 160, 255, 160, vu_enabled ? "ON" : "OFF");
            }
            snprintf(line, sizeof(line), "FPS %d FT %.1f MS %.1f P95 %.1f VU %d",
                     (int)(fps + 0.5f), frame_period_ms, work_ms,
                     frame_ms_p95, vu_world_tris);
            draw_text(&sprites, 150, 316, 1, 150, 200, 160, line);
            if (menu_msg[0])
                draw_text(&sprites, 150, 332, 2, 160, 255, 160, menu_msg);
            draw_text(&sprites, 150, 356, 1, 200, 200, 200,
                      "SETAS NAVEGA X CONFIRMA O VOLTA START FECHA");
            q += (sprites.count + 1) / 2;
            q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);
            q = draw_enable_tests(q, 0, &zbuffer);
            q = draw_finish(q); dma_wait_fast();
            dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                    q - packet->data, 0, 0);
            draw_wait_finish();
        } else if (overlay_on == 2) {
            /* HUD minimo (modo foto): so velocidade + volta. */
            sprite_batch sprites;
            char line[64];
            dma_wait_fast();
            q = packet->data;
            q = draw_framebuffer(q, 0, &frame[current]);
            q = draw_primitive_xyoffset(q, 0, GS_OX, GS_OY);
            q = draw_disable_tests(q, 0, &zbuffer);
            q = draw_prim_start(q, 0, &prim_sprite, &prim_color);
            sprites.slots = (unsigned long long *)q;
            sprites.count = 0;
            sprites.limit = (int)(packet->data + PACKET_QWORDS - q) * 2 - 256;
            if (sprites.limit > BATCH_MAX_SLOTS) sprites.limit = BATCH_MAX_SLOTS;
            /* 0039: HUD minimo menor, sem caixa gigante na cena */
            sprite_rect(&sprites, 448, 380, 180, 52, 10, 12, 20);
            snprintf(line, sizeof(line), "%d KM/H",
                     (int)((vehicle_driving ?
                         mge_vehicle_speed(&vehicle) :
                         sqrtf(player.velocity.x * player.velocity.x +
                               player.velocity.z * player.velocity.z))
                         * 3.6f + 0.5f));
            draw_text(&sprites, 486, 384, 2, 255, 240, 210, line);
            snprintf(line, sizeof(line), "VOLTA %d  CP %d/5",
                     race.lap, race.next_checkpoint + 1);
            draw_text(&sprites, 486, 402, 1, 220, 220, 220, line);
            snprintf(line, sizeof(line), "FPS%d FT%.0f MS%.0f P95%.0f VU%d",
                     (int)(fps + 0.5f), frame_period_ms, work_ms,
                     frame_ms_p95, vu_world_tris);
            draw_text(&sprites, 454, 416, 1, 150, 200, 160, line);
            q += (sprites.count + 1) / 2;
            q = draw_prim_end(q, 2, DRAW_RGBAQ_REGLIST);
            q = draw_enable_tests(q, 0, &zbuffer);
            q = draw_finish(q);
            dma_wait_fast();
            dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                    q - packet->data, 0, 0);
            draw_wait_finish();
        } else if (overlay_on == 1) {
            sprite_batch sprites;
            char line[64];
            mge_hud_rect bar_bg, bar_fill, bar_area;
            float radar_cx, radar_cy, radar_r;
            int i;

            dma_wait_fast(); /* nao sobrescreve packet em DMA */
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
            snprintf(line, sizeof(line), "FPS %d MS %.1f S%.0f E%.0f W%.0f",
                     (int)(fps + 0.5f), work_ms,
                     profiler.sections[0].average_ms,
                     profiler.sections[1].average_ms,
                     profiler.sections[2].average_ms);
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
            snprintf(line, sizeof(line), "DSK %d/%d F%d C%d ON%d %s",
                     disc_valid_count, disc_ready_count,
                     (int)disc_stream.failed,
                     (int)disc_stream.completed, disc_stream_on,
                     save_status);
            draw_text(&sprites, 12, 90, 2, 160, 255, 200, line);
            snprintf(line, sizeof(line), "VUT %d SKP %d GRD %d CPU %d LOT %d",
                     vu_world_tris, fase2_skip_tris, fase2_guard_tris,
                     fase2_cpu_tris, fase2_vu_batches);
            draw_text(&sprites, 12, 74, 2, 255, 255, 160, line);
            snprintf(line, sizeof(line), "S%.1f E%.1f W%.1f O%.1f",
                     profiler.sections[0].average_ms,
                     profiler.sections[1].average_ms,
                     profiler.sections[2].average_ms,
                     profiler.sections[3].average_ms);
            draw_text(&sprites, 12, 90, 2, 255, 180, 180, line);
            snprintf(line, sizeof(line), "VU0 %ld RES %d VRAM%s F%d Z%d T%d",
                     vu0_ops, resident_count, vram_oom ? " OOM!" : "",
                     frame[0].address / 8192, zbuffer.address / 8192,
                     tex_asphalt.address / 8192);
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
            for (i = 0; i < loaded_count; i += 2) {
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
            {
                float px, py;
                mge_hud_radar_point(radar_cx, radar_cy, radar_r,
                                    cam_pos, yaw,
                                    mge_vec3_make(
                                        mge_race_checkpoint_xz[race.next_checkpoint][0],
                                        0,
                                        mge_race_checkpoint_xz[race.next_checkpoint][1]),
                                    80.0f, &px, &py);
                if (((int)(elapsed * 3.0f) & 1) == 0) {
                    sprite_rect(&sprites, px - 4, py - 4, 8, 8,
                                255, 230, 60);
                }
            }
            sprite_rect(&sprites, radar_cx - 2, radar_cy - 2, 4, 4,
                        255, 255, 255);
            /* Painel da corrida: volta, tempo, melhor, checkpoint. */
            sprite_rect(&sprites, 452, 6, 182, 98, 8, 10, 18);
            snprintf(line, sizeof(line), "VOLTA %d", race.lap);
            draw_text(&sprites, 458, 10, 2, 255, 230, 120, line);
            {
                int tm = (int)(race.lap_time / 60.0f);
                int ts = (int)race.lap_time % 60;
                int tt = (int)(race.lap_time * 10.0f) % 10;
                snprintf(line, sizeof(line), "TEMPO %d:%02d.%d",
                         tm, ts, tt);
            }
            draw_text(&sprites, 458, 26, 2, 160, 255, 180, line);
            if (race.best_lap > 0.0f) {
                int bm = (int)(race.best_lap / 60.0f);
                int bs = (int)race.best_lap % 60;
                int bt = (int)(race.best_lap * 10.0f) % 10;
                snprintf(line, sizeof(line), "MELHOR %d:%02d.%d",
                         bm, bs, bt);
            } else {
                snprintf(line, sizeof(line), "MELHOR --:--.-");
            }
            draw_text(&sprites, 458, 42, 2, 160, 200, 255, line);
            snprintf(line, sizeof(line), "CP %d/5 %dM",
                     race.next_checkpoint + 1,
                     (int)(mge_race_distance_to_next(
                               &race, vehicle.position.x,
                               vehicle.position.z) + 0.5f));
            draw_text(&sprites, 458, 58, 2, 255, 230, 60, line);
            snprintf(line, sizeof(line), "CONES %d", cones_hit);
            draw_text(&sprites, 458, 74, 2, 255, 170, 90, line);
            /* Seta pro checkpoint: direcao relativa ao carro,
             * desenhada com retangulos em 8 direcoes. */
            {
                float dx = mge_race_checkpoint_xz[race.next_checkpoint][0] -
                           vehicle.position.x;
                float dz = mge_race_checkpoint_xz[race.next_checkpoint][1] -
                           vehicle.position.z;
                float want = atan2f(dx, -dz);
                float rel = want - vehicle.heading;
                int dir8, ax = 606, ay = 34;
                while (rel > 3.14159265f) rel -= 6.2831853f;
                while (rel < -3.14159265f) rel += 6.2831853f;
                dir8 = (int)floorf(rel / 0.7853982f + 0.5f);
                if (dir8 < 0) dir8 += 8;
                /* cabeca da seta */
                {
                    static const int off[8][2] = {
                        {0,-14},{10,-10},{14,0},{10,10},
                        {0,14},{-10,10},{-14,0},{-10,-10}
                    };
                    sprite_rect(&sprites, ax + off[dir8][0] - 5,
                                ay + off[dir8][1] - 5, 10, 10,
                                255, 230, 60);
                    sprite_rect(&sprites, ax + off[dir8][0] / 2 - 3,
                                ay + off[dir8][1] / 2 - 3, 6, 6,
                                255, 200, 60);
                    sprite_rect(&sprites, ax - 3, ay - 3, 6, 6,
                                240, 240, 240);
                }
            }
            /* Contagem de largada / GO / checkpoint no centro. */
            if (race.phase == MGE_RACE_COUNTDOWN && deferred_done) {
                snprintf(line, sizeof(line), "%d",
                         mge_race_countdown_number(&race));
                sprite_rect(&sprites, 282, 168, 76, 104, 8, 10, 18);
                draw_text(&sprites, 298, 182, 12, 255, 90, 60, line);
            } else if (go_flash > 0.0f) {
                sprite_rect(&sprites, 262, 168, 116, 104, 8, 10, 18);
                draw_text(&sprites, 274, 196, 10, 90, 255, 120, "GO");
            } else if (cp_flash > 0.0f) {
                sprite_rect(&sprites, 212, 110, 216, 34, 8, 10, 18);
                draw_text(&sprites, 224, 118, 3, 255, 230, 60,
                          race.next_checkpoint == 0 ?
                          "VOLTA FECHADA" : "CHECKPOINT");
            }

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
        /* P95 entra no flip com o periodo real (inclui vsync). */

        if (pending_gs && overlay_on == 0) {
            dma_wait_fast();
            q = packet->data;
            q = draw_finish(q);
            dma_channel_send_normal(DMA_CHANNEL_GIF, packet->data,
                                    q - packet->data, 0, 0);
            draw_wait_finish();
            pending_gs = 0;
        }
        graph_wait_vsync();
        /* Limite 30 por deadline, nao 2 vsyncs cegos: o codigo antigo
         * esperava o 2o vsync SEMPRE, entao trabalho de 20ms virava
         * periodo 50ms (20fps), 40ms virava 66ms (15fps) e 70ms
         * virava 100ms (10fps) -- por isso trocar p/ 60 aumentava
         * p/ 15fps e ficava mais fluido. Agora so espera o 2o vsync
         * se ainda nao passaram ~2 periodos desde o ultimo flip:
         * frame rapido trava em 33,3ms, frame lento nao e punido. */
        if (cfg_fps_cap == 30 && last_flip_ticks != 0 &&
            ticks64_to_ms(GetTimerSystemTime() - last_flip_ticks) < 28.0f) {
            graph_wait_vsync();
        }
        graph_set_framebuffer_filtered(frame[current].address, SCREEN_W,
                                       GS_PSM_32, 0, 0);
        current ^= 1;
        frame_count++;
        {
            u64 now = GetTimerSystemTime();
            if (last_flip_ticks != 0) {
                frame_period_ms = ticks64_to_ms(now - last_flip_ticks);
                if (frame_period_ms < 250.0f) {
                    if (overlay_on != 0 || menu_open)
                        frame_ms_push(frame_period_ms); /* P95 so c/ monitor */
                    quality_level = mge_quality_governor_update(
                        &quality_gov, frame_period_ms,
                        cfg_fps_cap == 60 ? 16.67f : 33.33f);
                }
                else
                    fps_ticks = now; /* boot/menu longo nao polui */
            }
            last_flip_ticks = now;
            if (fps_ticks == 0) fps_ticks = now;
            fps_frames++;
            if (ticks64_to_ms(now - fps_ticks) >= 1000.0f) {
                fps = fps_frames * 1000.0f /
                      ticks64_to_ms(now - fps_ticks);
                fps_frames = 0;
                fps_ticks = now;
            }
        }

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
