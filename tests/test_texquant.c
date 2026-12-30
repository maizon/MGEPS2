#include <stdio.h>
#include <string.h>

#include "mgeps2/texquant.h"

/* Testes do quantizador de textura: contador de falhas, saida clara,
 * exit != 0 se algo falhar. */

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failures++;                                                 \
            printf("FALHA %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
        }                                                               \
    } while (0)

static uint32_t rgba(int r, int g, int b, int a)
{
    return ((uint32_t)r << 24) | ((uint32_t)g << 16) |
           ((uint32_t)b << 8) | (uint32_t)a;
}

/* Buffers grandes fora da pilha. */
static uint32_t image[128 * 128];
static uint32_t scratch[128 * 128];
static uint32_t palette[MGE_TEXQUANT_PALETTE_8BPP];
static uint32_t palette2[MGE_TEXQUANT_PALETTE_8BPP];
static uint8_t packed[128 * 128];
static uint8_t packed2[128 * 128];

/* Erro medio absoluto por canal RGB medido desempacotando, independente
 * das estatisticas internas do modulo. */
static double measured_mean_error(const uint32_t *src, int width,
                                  int height, int format,
                                  const uint32_t *pal,
                                  const uint8_t *data, int *out_max)
{
    double sum = 0.0;
    int max_err = 0;
    int x;
    int y;
    int channel;
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            int index = mge_texquant_unpack_index(data, format, width,
                                                  height, x, y);
            uint32_t original = src[y * width + x];
            uint32_t rebuilt = pal[index];
            for (channel = 0; channel < 3; channel++) {
                int shift = 24 - 8 * channel;
                int diff = (int)((original >> shift) & 0xFFu) -
                           (int)((rebuilt >> shift) & 0xFFu);
                if (diff < 0) {
                    diff = -diff;
                }
                sum += (double)diff;
                if (diff > max_err) {
                    max_err = diff;
                }
            }
        }
    }
    *out_max = max_err;
    return sum / ((double)width * (double)height * 3.0);
}

/* <= 16 cores distintas em 4bpp: reconstrucao exata, erro zero.
 * Inclui transparente vs preto opaco (mesmo RGB, alfa diferente). */
static void test_exact_4bpp(void)
{
    static const uint32_t colors[16] = {
        0x00000000u, 0x000000FFu, 0xFF0000FFu, 0x00FF00FFu,
        0x0000FFFFu, 0xFFFF00FFu, 0xFF00FFFFu, 0x00FFFFFFu,
        0x804020FFu, 0x10203040u, 0xF0E0D0FFu, 0x12345678u,
        0xABCDEFFFu, 0x555555FFu, 0xAAAAAAFFu, 0x7F7F7FFFu
    };
    mge_texquant_stats stats;
    int i;
    int exact = 1;

    for (i = 0; i < 16 * 16; i++) {
        image[i] = colors[(i * 7 + i / 16) % 16];
    }
    CHECK(mge_texquant_quantize(image, 16, 16, MGE_TEXQUANT_4BPP,
                                palette, MGE_TEXQUANT_PALETTE_4BPP,
                                packed, (int)sizeof(packed),
                                scratch, 16 * 16, &stats) ==
          MGE_TEXQUANT_OK);
    CHECK(stats.palette_used == 16);
    CHECK(stats.mean_abs_error == 0.0);
    CHECK(stats.max_abs_error == 0);
    for (i = 0; i < 16 * 16; i++) {
        int index = mge_texquant_unpack_index(packed, MGE_TEXQUANT_4BPP,
                                              16, 16, i % 16, i / 16);
        if (index < 0 || palette[index] != image[i]) {
            exact = 0;
        }
    }
    CHECK(exact);
    printf("exato 4bpp: 16 cores, erro medio %.3f, max %d\n",
           stats.mean_abs_error, stats.max_abs_error);
}

/* Empacotamento nibble: nibble baixo = pixel par, alto = pixel impar,
 * conferido byte a byte contra o desempacotamento manual. */
static void test_nibble_packing(void)
{
    int x;
    int y;
    int ok = 1;

    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            /* 4 cores em xadrez assimetrico para indices variados. */
            image[y * 8 + x] = rgba((x % 4) * 80, (y % 4) * 80, 200, 255);
        }
    }
    CHECK(mge_texquant_quantize(image, 8, 8, MGE_TEXQUANT_4BPP,
                                palette, MGE_TEXQUANT_PALETTE_4BPP,
                                packed, (int)sizeof(packed),
                                scratch, 8 * 8, NULL) == MGE_TEXQUANT_OK);
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 4; x++) {
            uint8_t byte = packed[y * 4 + x];
            int low = byte & 0x0F;
            int high = byte >> 4;
            if (low != mge_texquant_unpack_index(packed, MGE_TEXQUANT_4BPP,
                                                 8, 8, x * 2, y) ||
                high != mge_texquant_unpack_index(packed, MGE_TEXQUANT_4BPP,
                                                  8, 8, x * 2 + 1, y) ||
                palette[low] != image[y * 8 + x * 2] ||
                palette[high] != image[y * 8 + x * 2 + 1]) {
                ok = 0;
            }
        }
    }
    CHECK(ok);
    CHECK(mge_texquant_packed_size(MGE_TEXQUANT_4BPP, 8, 8) == 32);
    printf("nibble 4bpp: baixo=par alto=impar conferido em 8x8\n");
}

/* 256 cores distintas em 8bpp: exato, 1 byte por pixel. */
static void test_exact_8bpp(void)
{
    mge_texquant_stats stats;
    int i;
    int exact = 1;

    for (i = 0; i < 16 * 16; i++) {
        image[i] = rgba(i, 255 - i, (i * 37) % 256, 255);
    }
    CHECK(mge_texquant_quantize(image, 16, 16, MGE_TEXQUANT_8BPP,
                                palette, MGE_TEXQUANT_PALETTE_8BPP,
                                packed, (int)sizeof(packed),
                                scratch, 16 * 16, &stats) ==
          MGE_TEXQUANT_OK);
    CHECK(stats.palette_used == 256);
    CHECK(stats.mean_abs_error == 0.0);
    for (i = 0; i < 16 * 16; i++) {
        if (palette[packed[i]] != image[i]) {
            exact = 0;
        }
    }
    CHECK(exact);
    CHECK(mge_texquant_packed_size(MGE_TEXQUANT_8BPP, 16, 16) == 256);
    printf("exato 8bpp: 256 cores, erro medio %.3f\n",
           stats.mean_abs_error);
}

/* Gradiente suave 128x128 nos dois formatos: erro medio limitado e
 * 8bpp claramente melhor que 4bpp. */
static void test_gradient(void)
{
    mge_texquant_stats stats4;
    mge_texquant_stats stats8;
    int x;
    int y;
    int max4 = 0;
    int max8 = 0;
    double mean4;
    double mean8;

    for (y = 0; y < 128; y++) {
        for (x = 0; x < 128; x++) {
            image[y * 128 + x] =
                rgba(x * 2, y * 2, (x + y) * 255 / 254, 255);
        }
    }
    CHECK(mge_texquant_quantize(image, 128, 128, MGE_TEXQUANT_4BPP,
                                palette, MGE_TEXQUANT_PALETTE_4BPP,
                                packed, (int)sizeof(packed),
                                scratch, 128 * 128, &stats4) ==
          MGE_TEXQUANT_OK);
    mean4 = measured_mean_error(image, 128, 128, MGE_TEXQUANT_4BPP,
                                palette, packed, &max4);
    CHECK(mge_texquant_quantize(image, 128, 128, MGE_TEXQUANT_8BPP,
                                palette, MGE_TEXQUANT_PALETTE_8BPP,
                                packed, (int)sizeof(packed),
                                scratch, 128 * 128, &stats8) ==
          MGE_TEXQUANT_OK);
    mean8 = measured_mean_error(image, 128, 128, MGE_TEXQUANT_8BPP,
                                palette, packed, &max8);

    printf("gradiente 128x128 4bpp: erro medio %.3f max %d "
           "(stats %.3f/%d, paleta %d)\n",
           mean4, max4, stats4.mean_abs_error, stats4.max_abs_error,
           stats4.palette_used);
    printf("gradiente 128x128 8bpp: erro medio %.3f max %d "
           "(stats %.3f/%d, paleta %d)\n",
           mean8, max8, stats8.mean_abs_error, stats8.max_abs_error,
           stats8.palette_used);

    CHECK(stats4.palette_used == 16);
    CHECK(stats8.palette_used == 256);
    /* Estatistica interna bate com a medicao independente. */
    CHECK(mean4 - stats4.mean_abs_error < 0.001 &&
          stats4.mean_abs_error - mean4 < 0.001);
    CHECK(mean8 - stats8.mean_abs_error < 0.001 &&
          stats8.mean_abs_error - mean8 < 0.001);
    CHECK(max4 == stats4.max_abs_error);
    CHECK(max8 == stats8.max_abs_error);
    /* Limites com folga sobre o medido (median-cut, sem dithering). */
    CHECK(mean8 < 8.0);
    CHECK(mean4 < 24.0);
    CHECK(mean8 < mean4);
}

/* Determinismo: duas chamadas identicas, bytes identicos. */
static void test_determinism(void)
{
    int x;
    int y;

    for (y = 0; y < 64; y++) {
        for (x = 0; x < 64; x++) {
            image[y * 64 + x] = rgba((x * x + y) % 256, (y * 3 + x) % 256,
                                     (x * y) % 256, 255);
        }
    }
    CHECK(mge_texquant_quantize(image, 64, 64, MGE_TEXQUANT_8BPP,
                                palette, MGE_TEXQUANT_PALETTE_8BPP,
                                packed, (int)sizeof(packed),
                                scratch, 64 * 64, NULL) == MGE_TEXQUANT_OK);
    CHECK(mge_texquant_quantize(image, 64, 64, MGE_TEXQUANT_8BPP,
                                palette2, MGE_TEXQUANT_PALETTE_8BPP,
                                packed2, (int)sizeof(packed2),
                                scratch, 64 * 64, NULL) == MGE_TEXQUANT_OK);
    CHECK(memcmp(palette, palette2,
                 MGE_TEXQUANT_PALETTE_8BPP * sizeof(uint32_t)) == 0);
    CHECK(memcmp(packed, packed2, 64 * 64) == 0);
    printf("determinismo: paleta e indices identicos em 2 chamadas\n");
}

/* Argumentos invalidos retornam o codigo certo, sem crash. */
static void test_invalid_args(void)
{
    int i;
    for (i = 0; i < 16 * 16; i++) {
        image[i] = rgba(i % 256, 0, 0, 255);
    }

    CHECK(mge_texquant_quantize(NULL, 16, 16, MGE_TEXQUANT_4BPP,
                                palette, 16, packed, 128, scratch, 256,
                                NULL) == MGE_TEXQUANT_ERR_NULL);
    CHECK(mge_texquant_quantize(image, 16, 16, MGE_TEXQUANT_4BPP,
                                NULL, 16, packed, 128, scratch, 256,
                                NULL) == MGE_TEXQUANT_ERR_NULL);
    CHECK(mge_texquant_quantize(image, 16, 16, MGE_TEXQUANT_4BPP,
                                palette, 16, NULL, 128, scratch, 256,
                                NULL) == MGE_TEXQUANT_ERR_NULL);
    CHECK(mge_texquant_quantize(image, 16, 16, MGE_TEXQUANT_4BPP,
                                palette, 16, packed, 128, NULL, 256,
                                NULL) == MGE_TEXQUANT_ERR_NULL);
    CHECK(mge_texquant_quantize(image, 16, 16, 16,
                                palette, 16, packed, 128, scratch, 256,
                                NULL) == MGE_TEXQUANT_ERR_FORMAT);
    CHECK(mge_texquant_quantize(image, 0, 16, MGE_TEXQUANT_4BPP,
                                palette, 16, packed, 128, scratch, 256,
                                NULL) == MGE_TEXQUANT_ERR_DIM);
    CHECK(mge_texquant_quantize(image, 16, -1, MGE_TEXQUANT_4BPP,
                                palette, 16, packed, 128, scratch, 256,
                                NULL) == MGE_TEXQUANT_ERR_DIM);
    /* Largura impar nao empacota em 4bpp, mas e valida em 8bpp. */
    CHECK(mge_texquant_quantize(image, 15, 16, MGE_TEXQUANT_4BPP,
                                palette, 16, packed, 128, scratch, 256,
                                NULL) == MGE_TEXQUANT_ERR_DIM);
    CHECK(mge_texquant_quantize(image, 15, 16, MGE_TEXQUANT_8BPP,
                                palette, 256, packed, 240, scratch, 240,
                                NULL) == MGE_TEXQUANT_OK);
    /* Capacidades curtas. */
    CHECK(mge_texquant_quantize(image, 16, 16, MGE_TEXQUANT_4BPP,
                                palette, 15, packed, 128, scratch, 256,
                                NULL) == MGE_TEXQUANT_ERR_CAPACITY);
    CHECK(mge_texquant_quantize(image, 16, 16, MGE_TEXQUANT_4BPP,
                                palette, 16, packed, 127, scratch, 256,
                                NULL) == MGE_TEXQUANT_ERR_CAPACITY);
    CHECK(mge_texquant_quantize(image, 16, 16, MGE_TEXQUANT_4BPP,
                                palette, 16, packed, 128, scratch, 255,
                                NULL) == MGE_TEXQUANT_ERR_CAPACITY);
    /* Helpers com argumentos invalidos. */
    CHECK(mge_texquant_palette_size(16) == -1);
    CHECK(mge_texquant_packed_size(MGE_TEXQUANT_4BPP, 15, 16) == -1);
    CHECK(mge_texquant_packed_size(MGE_TEXQUANT_8BPP, 0, 16) == -1);
    CHECK(mge_texquant_vram_bytes(3, 64, 64) == -1);
    CHECK(mge_texquant_unpack_index(NULL, MGE_TEXQUANT_8BPP, 16, 16,
                                    0, 0) == -1);
    CHECK(mge_texquant_unpack_index(packed, MGE_TEXQUANT_8BPP, 16, 16,
                                    16, 0) == -1);
    CHECK(mge_texquant_unpack_index(packed, MGE_TEXQUANT_8BPP, 16, 16,
                                    0, -1) == -1);
    printf("invalidos: NULL/formato/dimensao/capacidade rejeitados\n");
}

/* Estimativa de VRAM: indices + CLUT completa. */
static void test_vram_estimate(void)
{
    /* 64x64 4bpp: 2048 de indices + 16*4 de CLUT. */
    CHECK(mge_texquant_vram_bytes(MGE_TEXQUANT_4BPP, 64, 64) == 2112);
    /* 64x64 8bpp: 4096 + 256*4. */
    CHECK(mge_texquant_vram_bytes(MGE_TEXQUANT_8BPP, 64, 64) == 5120);
    /* 256x256 8bpp: 65536 + 1024, contra 262144 em RGBA32 direto. */
    CHECK(mge_texquant_vram_bytes(MGE_TEXQUANT_8BPP, 256, 256) == 66560);
    CHECK(mge_texquant_palette_size(MGE_TEXQUANT_4BPP) == 16);
    CHECK(mge_texquant_palette_size(MGE_TEXQUANT_8BPP) == 256);
    printf("vram: 64x64 4bpp=%d 8bpp=%d | 256x256 8bpp=%d "
           "(RGBA32 seria %d)\n",
           mge_texquant_vram_bytes(MGE_TEXQUANT_4BPP, 64, 64),
           mge_texquant_vram_bytes(MGE_TEXQUANT_8BPP, 64, 64),
           mge_texquant_vram_bytes(MGE_TEXQUANT_8BPP, 256, 256),
           256 * 256 * 4);
}

int main(void)
{
    test_exact_4bpp();
    test_nibble_packing();
    test_exact_8bpp();
    test_gradient();
    test_determinism();
    test_invalid_args();
    test_vram_estimate();

    if (failures != 0) {
        printf("test_texquant: %d de %d checks FALHARAM\n",
               failures, checks);
        return 1;
    }
    printf("test_texquant: todos os %d checks passaram\n", checks);
    return 0;
}
