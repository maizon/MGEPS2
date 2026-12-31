/*
 * MGEPS2 - ceu/atmosfera (paleta do timecycle, gradiente, sol
 * com azimute de mundo, nuvens em 2 camadas). Logica original,
 * sem alocacao dinamica; desenho e da plataforma (GS).
 */

#include <math.h>
#include <stddef.h>

#include "mgeps2/fx.h"
#include "mgeps2/sky.h"

#define SKY_PI 3.14159265f

static uint8_t sky_clamp_u8(float v)
{
    if (v < 0.0f) {
        return 0;
    }
    if (v > 255.0f) {
        return 255;
    }
    return (uint8_t)(v + 0.5f);
}

static mge_sky_rgb sky_rgb(float r, float g, float b)
{
    mge_sky_rgb c;
    c.r = sky_clamp_u8(r);
    c.g = sky_clamp_u8(g);
    c.b = sky_clamp_u8(b);
    return c;
}

static mge_sky_rgb sky_mix(mge_sky_rgb a, mge_sky_rgb b, float t)
{
    if (t < 0.0f) {
        t = 0.0f;
    }
    if (t > 1.0f) {
        t = 1.0f;
    }
    return sky_rgb((float)a.r + ((float)b.r - (float)a.r) * t,
                   (float)a.g + ((float)b.g - (float)a.g) * t,
                   (float)a.b + ((float)b.b - (float)a.b) * t);
}

mge_sky_palette mge_sky_palette_at(float hour, uint8_t fog_r,
                                   uint8_t fog_g, uint8_t fog_b)
{
    /* Uma fonte so: o timecycle. Zenite = cor do dia escurecida
     * e puxada pro azul (o alto do ceu e sempre mais frio que o
     * horizonte); meio = transicao; horizonte = fog exato. */
    mge_fx_daylight dl = mge_fx_daylight_at(hour);
    mge_sky_palette p;
    float warm = dl.sun_intensity;

    p.horizon = sky_rgb((float)fog_r, (float)fog_g, (float)fog_b);
    p.zenith = sky_rgb((float)dl.sky_r * 0.40f,
                       (float)dl.sky_g * 0.64f,
                       (float)dl.sky_b * 1.13f);
    /* Meio: entre zenite e horizonte, levemente mais saturado
     * que a media (a faixa onde o azul "acende"). */
    p.mid = sky_mix(p.zenith, p.horizon, 0.52f);
    p.mid = sky_rgb((float)p.mid.r * 0.94f, (float)p.mid.g * 1.02f,
                    (float)p.mid.b * 1.08f);
    /* Sol/halo quentes proporcionais a intensidade do timecycle:
     * de noite o nucleo apaga junto (fade cuida do resto). */
    p.sun = sky_rgb(255.0f, 226.0f + 22.0f * warm,
                    178.0f + 44.0f * warm);
    p.glow = sky_rgb(246.0f, 186.0f + 30.0f * warm,
                     118.0f + 40.0f * warm);
    /* Nuvem: topo claro quente, base fria puxando pro fog. */
    p.cloud_lit = sky_mix(p.horizon, sky_rgb(255.0f, 246.0f, 232.0f),
                          0.72f);
    p.cloud_shadow = sky_mix(p.horizon, p.zenith, 0.30f);
    p.sun_intensity = dl.sun_intensity;
    p.ambient = dl.ambient;
    return p;
}

mge_sky_rgb mge_sky_gradient(const mge_sky_palette *palette, float t)
{
    float e;
    if (palette == NULL) {
        return sky_rgb(0.0f, 0.0f, 0.0f);
    }
    if (t < 0.0f) {
        t = 0.0f;
    }
    if (t > 1.0f) {
        t = 1.0f;
    }
    if (t < 0.45f) {
        e = t / 0.45f;
        e = e * e * (3.0f - 2.0f * e);
        return sky_mix(palette->zenith, palette->mid, e);
    }
    e = (t - 0.45f) / 0.55f;
    e = e * e * (3.0f - 2.0f * e);
    return sky_mix(palette->mid, palette->horizon, e);
}

static float sky_wrap_angle(float a)
{
    while (a > SKY_PI) {
        a -= 2.0f * SKY_PI;
    }
    while (a < -SKY_PI) {
        a += 2.0f * SKY_PI;
    }
    return a;
}

mge_sky_sun_pos mge_sky_sun_screen(float yaw, float pitch,
                                   float screen_w, float screen_h,
                                   float focal_px)
{
    mge_sky_sun_pos pos;
    /* Azimute da vista = pi + yaw (convencao da demo); rel > 0
     * = sol a direita do centro. Girar a camera p/ direita
     * (yaw cresce) move o sol p/ esquerda, como o mundo. */
    float rel = sky_wrap_angle(MGE_SKY_SUN_AZIMUTH - (SKY_PI + yaw));
    float up = MGE_SKY_SUN_ELEVATION - pitch;

    pos.x = screen_w * 0.5f;
    pos.y = screen_h * 0.5f;
    pos.fade = 0.0f;
    pos.visible = 0;
    if (focal_px <= 0.0f || rel < -1.25f || rel > 1.25f ||
        up < -0.85f || up > 1.10f) {
        return pos;
    }
    pos.x = screen_w * 0.5f + tanf(rel) * focal_px;
    pos.y = screen_h * 0.5f - tanf(up) * focal_px;
    if (pos.x < -120.0f || pos.x > screen_w + 120.0f ||
        pos.y < -120.0f || pos.y > screen_h + 60.0f) {
        return pos;
    }
    /* Fade nas bordas: sem pop ao entrar/sair do frustum. */
    {
        float fx = 1.0f - (fabsf(rel) - 0.85f) / 0.40f;
        float fy = 1.0f - (fabsf(up - 0.10f) - 0.75f) / 0.35f;
        float f = fx < fy ? fx : fy;
        if (f < 0.0f) {
            f = 0.0f;
        }
        if (f > 1.0f) {
            f = 1.0f;
        }
        pos.fade = f;
    }
    pos.visible = pos.fade > 0.01f;
    return pos;
}

/* Hash deterministico 0..1 por indice/camada (sem rand global).
 * splitmix32: indices vizinhos geram valores bem espalhados
 * (hash multiplicativo simples repetia tamanho/altura). */
static float sky_hash01(int i, int layer)
{
    uint32_t h = (uint32_t)i * 0x9E3779B1u ^
                 (uint32_t)(layer + 1) * 0x85EBCA6Bu;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return (float)(h >> 8) / 16777215.0f;
}

int mge_sky_clouds(float elapsed, float yaw, float pitch,
                   float screen_w, float screen_h,
                   mge_sky_cloud *out, int max)
{
    /* 2 camadas: longe = menor, alpha baixo, parallax/deriva
     * lentos; perto = maior, parallax/deriva rapidos. A
     * diferenca de parallax entre camadas e o que da
     * profundidade ao ceu ao girar a camera. */
    static const struct {
        int count;
        float parallax; /* px por rad de yaw */
        float drift;    /* px/s */
        float base_y;   /* fracao da altura */
        float base_w;   /* px */
        uint8_t alpha;
    } layers[2] = {
        { 5, 62.0f, 1.6f, 0.10f, 74.0f, 15 },
        { 4, 132.0f, 3.4f, 0.20f, 104.0f, 24 }
    };
    int written = 0;
    int layer;

    if (out == NULL || max <= 0 || screen_w <= 0.0f ||
        screen_h <= 0.0f) {
        return 0;
    }
    for (layer = 0; layer < 2; layer++) {
        float span = screen_w + 260.0f;
        int i;
        for (i = 0; i < layers[layer].count && written < max; i++) {
            mge_sky_cloud *c = &out[written];
            float seed = sky_hash01(i, layer);
            float seed2 = sky_hash01(i + 17, layer);
            /* Base repartida por faixa (cobertura garantida da
             * tela) + jitter do hash: nuvem nao agrupa toda
             * fora do enquadramento. */
            float x = ((float)i + seed * 0.7f) /
                          (float)layers[layer].count * span +
                      elapsed * layers[layer].drift -
                      yaw * layers[layer].parallax;
            x = fmodf(x, span);
            if (x < 0.0f) {
                x += span;
            }
            c->w = layers[layer].base_w * (0.75f + seed2 * 0.7f);
            c->h = c->w * 0.30f;
            c->x = x - 130.0f;
            /* pitch desloca as camadas junto (olhar p/ cima
             * desce o ceu na tela), perto mais que longe. */
            c->y = screen_h * layers[layer].base_y +
                   seed2 * screen_h * 0.16f +
                   pitch * (layer == 0 ? 90.0f : 150.0f);
            c->alpha = layers[layer].alpha;
            c->layer = layer;
            written++;
        }
    }
    return written;
}
