#ifndef MGEPS2_FX_H
#define MGEPS2_FX_H

#include <stdint.h>

#include "mgeps2/math3d.h"

/*
 * Efeitos do renderer, logica pura testavel no PC:
 * - particulas com pool fixo (fumaca, faisca, poeira, chuva);
 * - ciclo dia/noite (cor do ceu/fog e intensidade do sol por hora);
 * - cache de texturas na VRAM com substituicao LRU por orcamento.
 * Sem alocacao dinamica. Desenhar de verdade e trabalho do GS/VU1
 * no alvo; aqui fica a conta que alimenta o desenho.
 */

/* ---- Particulas ---- */

#define MGE_FX_MAX_PARTICLES 512

typedef struct {
    mge_vec3 position;
    mge_vec3 velocity;
    float life;      /* segundos restantes; <= 0 = morta */
    float life_max;  /* vida inicial, para fade */
    float size;      /* tamanho em metros */
    uint8_t r, g, b;
    uint8_t gravity; /* 1 = sofre gravidade */
} mge_fx_particle;

typedef struct {
    mge_fx_particle particles[MGE_FX_MAX_PARTICLES];
    int alive;
    uint32_t rng; /* xorshift proprio, deterministico por seed */
} mge_fx_particles;

void mge_fx_particles_init(mge_fx_particles *fx, uint32_t seed);

/* Emite ate `count` particulas num cone; retorna quantas nasceram
 * (limitado pelos slots livres). spread = abertura 0..1. */
int mge_fx_emit(mge_fx_particles *fx, mge_vec3 origin, mge_vec3 direction,
                float speed, float spread, float life, float size,
                uint8_t r, uint8_t g, uint8_t b, int gravity, int count);

/* Avanca o tempo: integra velocidade/gravidade, mata vencidas. */
void mge_fx_update(mge_fx_particles *fx, float dt_seconds);

int mge_fx_alive_count(const mge_fx_particles *fx);

/* Alpha 0..255 pelo tempo de vida restante (fade out). */
uint8_t mge_fx_particle_alpha(const mge_fx_particle *particle);

/* ---- Dia/noite ---- */

typedef struct {
    uint8_t sky_r, sky_g, sky_b; /* cor do ceu/fog */
    float sun_intensity;         /* 0..1 para luz assada/dinamica */
    float ambient;               /* 0..1 piso de luz ambiente */
} mge_fx_daylight;

/* hour em 0..24 (wrap). Interpolacao entre marcos: noite, amanhecer,
 * meio-dia, entardecer, noite. */
mge_fx_daylight mge_fx_daylight_at(float hour);

/* ---- Cache de texturas (VRAM) ---- */

#define MGE_FX_TEX_CACHE_SLOTS 64

typedef struct {
    uint32_t id;        /* 0 = slot vazio */
    uint32_t bytes;     /* tamanho na VRAM (paletizada 4/8bpp etc.) */
    uint32_t last_used; /* carimbo LRU */
    int pinned;         /* 1 = nunca despeja (HUD, fonte) */
} mge_fx_tex_entry;

typedef struct {
    mge_fx_tex_entry entries[MGE_FX_TEX_CACHE_SLOTS];
    uint32_t budget_bytes;
    uint32_t used_bytes;
    uint32_t clock;
    unsigned int hits;
    unsigned int misses;
    unsigned int evictions;
} mge_fx_tex_cache;

void mge_fx_tex_cache_init(mge_fx_tex_cache *cache, uint32_t budget_bytes);

/* Procura a textura: 1 = hit (atualiza LRU), 0 = miss. */
int mge_fx_tex_cache_touch(mge_fx_tex_cache *cache, uint32_t id);

/* Insere despejando LRU nao fixadas ate caber. Retorna 1 se entrou,
 * 0 se nao cabe nem despejando tudo que pode (ou id invalido). */
int mge_fx_tex_cache_insert(mge_fx_tex_cache *cache, uint32_t id,
                            uint32_t bytes, int pinned);

void mge_fx_tex_cache_remove(mge_fx_tex_cache *cache, uint32_t id);
uint32_t mge_fx_tex_cache_used(const mge_fx_tex_cache *cache);

#endif
