#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "mgeps2/sky.h"

/* Testes do ceu/atmosfera: paleta do timecycle, gradiente, sol
 * com azimute de mundo e nuvens em 2 camadas. */

#define PI 3.14159265f

static int close_to(float a, float b, float tol)
{
    return fabsf(a - b) <= tol;
}

static void test_palette_horizon_is_fog(void)
{
    mge_sky_palette p = mge_sky_palette_at(16.0f, 188, 206, 222);
    /* Horizonte == fog exato: sem emenda ceu x geometria. */
    assert(p.horizon.r == 188 && p.horizon.g == 206 &&
           p.horizon.b == 222);
    /* Zenite golden perto da direcao de arte anterior (82,111,160). */
    assert(p.zenith.r >= 70 && p.zenith.r <= 95);
    assert(p.zenith.g >= 98 && p.zenith.g <= 125);
    assert(p.zenith.b >= 145 && p.zenith.b <= 175);
    /* Zenite mais escuro/frio que o horizonte. */
    assert(p.zenith.r < p.horizon.r && p.zenith.b < p.horizon.b);
    assert(p.sun_intensity > 0.5f && p.sun_intensity < 0.9f);
    printf("paleta horizonte=fog ok\n");
}

static void test_palette_night_darker(void)
{
    mge_sky_palette day = mge_sky_palette_at(13.0f, 188, 206, 222);
    mge_sky_palette night = mge_sky_palette_at(0.0f, 20, 24, 40);
    assert(night.zenith.b < day.zenith.b);
    assert(night.sun_intensity == 0.0f);
    assert(day.sun_intensity > 0.9f);
    /* Wrap de hora: 24h == 0h, -1h == 23h (sem travar). */
    {
        mge_sky_palette a = mge_sky_palette_at(24.0f, 1, 2, 3);
        mge_sky_palette b = mge_sky_palette_at(0.0f, 1, 2, 3);
        assert(a.zenith.r == b.zenith.r && a.zenith.b == b.zenith.b);
    }
    printf("paleta noite/wrap ok\n");
}

static void test_gradient_endpoints_monotonic(void)
{
    mge_sky_palette p = mge_sky_palette_at(16.0f, 188, 206, 222);
    mge_sky_rgb top = mge_sky_gradient(&p, 0.0f);
    mge_sky_rgb base = mge_sky_gradient(&p, 1.0f);
    mge_sky_rgb mid = mge_sky_gradient(&p, 0.45f);
    int i;
    int prev_r = -1;
    assert(top.r == p.zenith.r && top.g == p.zenith.g &&
           top.b == p.zenith.b);
    assert(base.r == p.horizon.r && base.g == p.horizon.g &&
           base.b == p.horizon.b);
    assert(mid.r == p.mid.r && mid.g == p.mid.g && mid.b == p.mid.b);
    /* Vermelho sobe monotonicamente do zenite ao horizonte. */
    for (i = 0; i <= 32; i++) {
        mge_sky_rgb c = mge_sky_gradient(&p, (float)i / 32.0f);
        assert((int)c.r >= prev_r);
        prev_r = c.r;
    }
    /* t fora da faixa satura, nao estoura. */
    assert(mge_sky_gradient(&p, -1.0f).r == p.zenith.r);
    assert(mge_sky_gradient(&p, 2.0f).r == p.horizon.r);
    printf("gradiente 3 paradas ok\n");
}

static void test_sun_spawn_position(void)
{
    /* Spawn da demo: yaw=pi, pitch=-0.10 -> sol ~(534,84). */
    mge_sky_sun_pos s = mge_sky_sun_screen(PI, -0.10f, 640, 448, 380);
    assert(s.visible && s.fade > 0.9f);
    assert(close_to(s.x, 534.0f, 6.0f));
    assert(close_to(s.y, 84.0f, 6.0f));
    printf("sol no spawn (%.0f,%.0f) ok\n", s.x, s.y);
}

static void test_sun_moves_with_world(void)
{
    mge_sky_sun_pos a = mge_sky_sun_screen(PI, -0.10f, 640, 448, 380);
    /* Girar p/ direita (yaw cresce): sol anda p/ esquerda. */
    mge_sky_sun_pos b =
        mge_sky_sun_screen(PI + 0.3f, -0.10f, 640, 448, 380);
    assert(b.visible && b.x < a.x - 60.0f);
    /* De costas pro sol: invisivel, nem desenhar. */
    {
        mge_sky_sun_pos back =
            mge_sky_sun_screen(0.0f, -0.10f, 640, 448, 380);
        assert(!back.visible && back.fade == 0.0f);
    }
    /* Olhar p/ cima desce o sol na tela; p/ baixo sobe. */
    {
        mge_sky_sun_pos up = mge_sky_sun_screen(PI, 0.3f, 640, 448, 380);
        mge_sky_sun_pos down =
            mge_sky_sun_screen(PI, -0.5f, 640, 448, 380);
        assert(up.y > a.y && down.y < a.y);
    }
    printf("sol parallax/ocultacao ok\n");
}

static void test_clouds_layers_deterministic(void)
{
    mge_sky_cloud a[MGE_SKY_MAX_CLOUDS];
    mge_sky_cloud b[MGE_SKY_MAX_CLOUDS];
    int na = mge_sky_clouds(10.0f, PI, -0.10f, 640, 448, a,
                            MGE_SKY_MAX_CLOUDS);
    int nb = mge_sky_clouds(10.0f, PI, -0.10f, 640, 448, b,
                            MGE_SKY_MAX_CLOUDS);
    int i;
    int far_count = 0, near_count = 0;
    assert(na == 9 && nb == na);
    for (i = 0; i < na; i++) {
        /* Deterministico e dentro do wrap. */
        assert(a[i].x == b[i].x && a[i].y == b[i].y);
        assert(a[i].x >= -130.0f && a[i].x <= 640.0f + 130.0f);
        assert(a[i].w > 40.0f && a[i].h > 10.0f);
        assert(a[i].alpha > 0 && a[i].alpha <= 32);
        if (a[i].layer == 0) {
            far_count++;
        } else {
            near_count++;
        }
    }
    assert(far_count == 5 && near_count == 4);
    /* Variedade real: nuvens nao nascem todas do mesmo tamanho
     * nem na mesma altura (hash fraco ja fez isso). */
    {
        int varied_w = 0, varied_y = 0;
        for (i = 1; i < na; i++) {
            if (fabsf(a[i].w - a[0].w) > 4.0f) {
                varied_w++;
            }
            if (fabsf(a[i].y - a[0].y) > 4.0f) {
                varied_y++;
            }
        }
        assert(varied_w >= 4 && varied_y >= 4);
    }
    /* Tempo avanca: nuvens derivam (posicao muda). */
    {
        mge_sky_cloud c[MGE_SKY_MAX_CLOUDS];
        int moved = 0;
        mge_sky_clouds(40.0f, PI, -0.10f, 640, 448, c,
                       MGE_SKY_MAX_CLOUDS);
        for (i = 0; i < na; i++) {
            if (fabsf(c[i].x - a[i].x) > 1.0f) {
                moved++;
            }
        }
        assert(moved >= 7);
    }
    /* Parallax: camada perto desloca mais que a longe ao girar. */
    {
        mge_sky_cloud c[MGE_SKY_MAX_CLOUDS];
        float far_dx = 0.0f, near_dx = 0.0f;
        mge_sky_clouds(10.0f, PI + 0.5f, -0.10f, 640, 448, c,
                       MGE_SKY_MAX_CLOUDS);
        for (i = 0; i < na; i++) {
            float dx = fabsf(c[i].x - a[i].x);
            if (dx > 450.0f) {
                continue; /* wrap: ignora o salto */
            }
            if (a[i].layer == 0 && dx > far_dx) {
                far_dx = dx;
            }
            if (a[i].layer == 1 && dx > near_dx) {
                near_dx = dx;
            }
        }
        assert(near_dx > far_dx + 10.0f);
    }
    /* Entradas invalidas nao quebram. */
    assert(mge_sky_clouds(0, 0, 0, 640, 448, NULL, 4) == 0);
    assert(mge_sky_clouds(0, 0, 0, 640, 448, a, 0) == 0);
    printf("nuvens 2 camadas ok\n");
}

int main(void)
{
    test_palette_horizon_is_fog();
    test_palette_night_darker();
    test_gradient_endpoints_monotonic();
    test_sun_spawn_position();
    test_sun_moves_with_world();
    test_clouds_layers_deterministic();
    printf("test_sky: todos ok\n");
    return 0;
}
