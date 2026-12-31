#ifndef MGEPS2_SKY_H
#define MGEPS2_SKY_H

#include <stdint.h>

/*
 * Ceu/atmosfera da MGEPS2: logica pura, testavel no PC, sem
 * alocacao. O desenho (sprites GS z=0) fica na plataforma; aqui
 * ficam as contas que alimentam o desenho:
 *
 * - paleta atmosferica derivada de UMA fonte de timecycle
 *   (mge_fx_daylight_at): zenite, meio, horizonte, sol e nuvens
 *   saem da mesma hora, sem sistemas de cor independentes;
 * - horizonte EXATAMENTE na cor do fog da cena (passada pelo
 *   chamador): o gradiente termina onde o fog comeca, sem emenda
 *   visivel entre ceu e geometria distante;
 * - gradiente de 3 paradas com smoothstep (zenite -> meio ->
 *   horizonte), mais natural que rampa linear de 2 cores;
 * - sol com azimute/elevacao de mundo: a posicao na tela sai do
 *   yaw/pitch da camera com projecao tangente. Virar de costas
 *   tira o sol da tela (antes ele era desenhado sempre, com
 *   parallax em sentido contrario ao das nuvens);
 * - nuvens deterministicas em 2 camadas (longe/perto) com
 *   parallax e deriva proprios: profundidade sem textura nova
 *   nem VRAM, custo de sprites igual ao anterior.
 *
 * Convencao de camera (a mesma da demo): yaw gira a vista no
 * plano XZ; a direcao de vista tem azimute (pi + yaw) medido de
 * -Z em direcao a +X. pitch > 0 olha para cima.
 */

typedef struct {
    uint8_t r, g, b;
} mge_sky_rgb;

typedef struct {
    mge_sky_rgb zenith;  /* topo do ceu */
    mge_sky_rgb mid;     /* faixa intermediaria */
    mge_sky_rgb horizon; /* == cor do fog (sem emenda) */
    mge_sky_rgb sun;     /* nucleo do sol */
    mge_sky_rgb glow;    /* halo/brilho do horizonte sob o sol */
    mge_sky_rgb cloud_lit;    /* topo da nuvem (pega sol) */
    mge_sky_rgb cloud_shadow; /* base da nuvem */
    float sun_intensity;      /* 0..1, do timecycle */
    float ambient;            /* 0..1, do timecycle */
} mge_sky_palette;

/* Paleta da hora (0..24, wrap via timecycle). fog_r/g/b e a cor
 * de fog vigente da cena: o horizonte devolvido e essa cor. */
mge_sky_palette mge_sky_palette_at(float hour, uint8_t fog_r,
                                   uint8_t fog_g, uint8_t fog_b);

/* Cor do gradiente em t (0 = zenite/topo, 1 = horizonte/base).
 * 3 paradas: zenith -> mid (t=0.45) -> horizon, smoothstep. */
mge_sky_rgb mge_sky_gradient(const mge_sky_palette *palette, float t);

/* Azimute/elevacao de mundo do sol da direcao de arte atual
 * (golden hour): no spawn da demo (yaw=pi, pitch=-0.10) o sol
 * cai perto de (534, 84) em 640x448, como antes. */
#define MGE_SKY_SUN_AZIMUTH 0.514f
#define MGE_SKY_SUN_ELEVATION 0.253f

typedef struct {
    float x, y;      /* centro na tela (px) */
    float fade;      /* 0..1: some suave nas bordas do frustum */
    int visible;     /* 0 = fora da vista, nem desenhar */
} mge_sky_sun_pos;

/* Projecao do sol: focal em px (distancia focal da camera).
 * visible=0 quando o sol esta atras/fora da vista. */
mge_sky_sun_pos mge_sky_sun_screen(float yaw, float pitch,
                                   float screen_w, float screen_h,
                                   float focal_px);

#define MGE_SKY_MAX_CLOUDS 10

typedef struct {
    float x, y;     /* canto superior esquerdo na tela (px) */
    float w, h;     /* tamanho (px) */
    uint8_t alpha;  /* alpha GS 0..128 da camada */
    int layer;      /* 0 = longe (menor/lenta), 1 = perto */
} mge_sky_cloud;

/* Nuvens das 2 camadas para o instante `elapsed` (s) e a camera
 * (yaw/pitch). Deterministico: mesmo tempo/camera = mesmas
 * nuvens. Escreve ate `max` em `out`, retorna quantas. As
 * posicoes ja vem com wrap horizontal (x em [-w, screen_w]). */
int mge_sky_clouds(float elapsed, float yaw, float pitch,
                   float screen_w, float screen_h,
                   mge_sky_cloud *out, int max);

#endif
