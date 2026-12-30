#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/mgtx.h"

/*
 * Testes do parser/validador .mgtx (src/mgtx.c): contador de checks,
 * saida clara, exit != 0 se algo falhar (padrao do test_texquant.c).
 * Os arquivos validos sao montados byte a byte aqui no teste, com
 * FNV-1a proprio, sem usar o modulo para gerar o que ele valida.
 *
 * Sem argumento: roda a bateria completa (validos 4bpp/8bpp/rgba32,
 * 1 byte corrompido em cada posicao, truncamentos em todos os
 * tamanhos, dimensoes/formato/paleta invalidos com checksum
 * recalculado para isolar a checagem estrutural, e saida intocada
 * em todo erro).
 *
 * Com um caminho: valida esse arquivo e imprime o resumo, no mesmo
 * padrao da prova cruzada do chunk (test_chunk_io.c com .mgck do
 * chunk_tool.py). E assim que o C prova que fala o mesmo layout do
 * tools/texture_tool.py:
 *
 *   cc -std=c99 -Wall -Wextra -Werror -O2 -Iinclude \
 *       tests/test_mgtx.c src/mgtx.c -o /tmp/test_mgtx
 *   /tmp/test_mgtx
 *   python3 tools/texture_tool.py entrada.ppm /tmp/x.mgtx --format 8bpp
 *   /tmp/test_mgtx /tmp/x.mgtx
 *
 * A prova cruzada automatizada (gera fixtures nos 3 formatos com o
 * texture_tool.py, compila este teste e confere o resumo do C
 * contra o parse do Python) e:
 *
 *   python3 tests/test_mgtx_cross.py
 */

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

/* ------------------------------------------------------- montagem */

/* FNV-1a do teste, independente do modulo (mesma especificacao). */
static uint32_t test_fnv1a(const uint8_t *data, size_t size)
{
    uint32_t hash = 2166136261u;
    size_t i;
    for (i = 0; i < size; i++) {
        hash ^= (uint32_t)data[i];
        hash *= 16777619u;
    }
    return hash;
}

static void put_u16(uint8_t *dst, uint16_t value)
{
    dst[0] = (uint8_t)(value & 0xFFu);
    dst[1] = (uint8_t)((value >> 8) & 0xFFu);
}

static void put_u32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value & 0xFFu);
    dst[1] = (uint8_t)((value >> 8) & 0xFFu);
    dst[2] = (uint8_t)((value >> 16) & 0xFFu);
    dst[3] = (uint8_t)((value >> 24) & 0xFFu);
}

static void fix_checksum(uint8_t *buffer, size_t size)
{
    memset(buffer + 28, 0, 4);
    put_u32(buffer + 28, test_fnv1a(buffer, size));
}

/*
 * Monta um .mgtx valido. palette e palette_count*4 bytes RGBA (NULL
 * no rgba32); indices tem width*height entradas nos formatos
 * indexados; rgba_pixels tem width*height*4 bytes no rgba32.
 * Devolve o total_bytes.
 */
static size_t build_mgtx(uint8_t *buffer, uint32_t width, uint32_t height,
                         uint32_t format, uint32_t palette_count,
                         const uint8_t *palette, const uint8_t *indices,
                         const uint8_t *rgba_pixels)
{
    uint32_t count = width * height;
    uint32_t pixel_bytes;
    uint32_t total;
    uint8_t *cursor;
    uint32_t i;

    if (format == 0u) {
        pixel_bytes = (count + 1u) / 2u;
    } else if (format == 1u) {
        pixel_bytes = count;
    } else {
        pixel_bytes = count * 4u;
    }
    total = 32u + palette_count * 4u + pixel_bytes;

    memset(buffer, 0, 32);
    memcpy(buffer, "MGTX", 4);
    put_u16(buffer + 4, 1);
    put_u16(buffer + 6, 32);
    put_u32(buffer + 8, width);
    put_u32(buffer + 12, height);
    put_u32(buffer + 16, format);
    put_u32(buffer + 20, palette_count);
    put_u32(buffer + 24, total);

    cursor = buffer + 32;
    if (palette_count > 0u) {
        memcpy(cursor, palette, palette_count * 4u);
        cursor += palette_count * 4u;
    }
    if (format == 0u) {
        for (i = 0; i < count; i += 2u) {
            uint32_t low = indices[i];
            uint32_t high = (i + 1u < count) ? indices[i + 1u] : 0u;
            *cursor++ = (uint8_t)(low | (high << 4));
        }
    } else if (format == 1u) {
        memcpy(cursor, indices, count);
        cursor += count;
    } else {
        memcpy(cursor, rgba_pixels, count * 4u);
        cursor += count * 4u;
    }

    fix_checksum(buffer, total);
    return (size_t)total;
}

/* Paletas de teste (RGBA, alfa 255). */
static const uint8_t palette4[4 * 4] = {
    255, 0, 0, 255,     /* 0 vermelho */
    0, 255, 0, 255,     /* 1 verde */
    0, 0, 255, 255,     /* 2 azul */
    255, 255, 0, 255    /* 3 amarelo */
};
static const uint8_t palette5[5 * 4] = {
    255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255,
    255, 255, 0, 255, 255, 0, 255, 255 /* 4 magenta */
};

/* Sentinela: em erro o parse nao pode tocar a saida. */
static uint8_t sentinel_byte;
static void set_sentinel(mge_mgtx_texture *texture)
{
    memset(texture, 0, sizeof(*texture));
    texture->width = 777u;
    texture->height = 888u;
    texture->palette_count = 999u;
    texture->palette = &sentinel_byte;
    texture->pixels = &sentinel_byte;
}

static int sentinel_intact(const mge_mgtx_texture *texture)
{
    return texture->width == 777u && texture->height == 888u &&
           texture->palette_count == 999u &&
           texture->palette == &sentinel_byte &&
           texture->pixels == &sentinel_byte;
}

static void expect_reject(const uint8_t *buffer, size_t size,
                          mge_mgtx_status expected)
{
    mge_mgtx_texture texture;
    set_sentinel(&texture);
    CHECK(mge_mgtx_parse(buffer, size, &texture) == expected);
    CHECK(sentinel_intact(&texture));
}

/* ---------------------------------------------------------- validos */

static void test_valid_4bpp(void)
{
    static const uint8_t indices[8] = { 0, 1, 2, 3, 3, 2, 1, 0 };
    uint8_t buffer[256];
    size_t total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices, NULL);
    mge_mgtx_texture texture;
    uint8_t row[4 * 4];
    uint32_t x, y;

    CHECK(total == 32u + 16u + 4u);
    /* Empacotamento: nibble baixo = primeiro pixel. */
    CHECK(buffer[48] == 0x10u && buffer[49] == 0x32u);
    CHECK(buffer[50] == 0x23u && buffer[51] == 0x01u);

    CHECK(mge_mgtx_parse(buffer, total, &texture) == MGE_MGTX_OK);
    CHECK(texture.width == 4u && texture.height == 2u);
    CHECK(texture.format == MGE_MGTX_FORMAT_4BPP);
    CHECK(texture.palette_count == 4u);
    CHECK(texture.total_bytes == total);
    CHECK(texture.pixel_data_bytes == 4u);
    CHECK(texture.vram_bytes == 16u + 4u);
    CHECK(texture.palette == buffer + 32);
    CHECK(texture.pixels == buffer + 48);
    {
        /* Checksum gravado = FNV-1a com o campo (offset 28) zerado. */
        uint8_t zeroed[256];
        memcpy(zeroed, buffer, total);
        memset(zeroed + 28, 0, 4);
        CHECK(texture.checksum == test_fnv1a(zeroed, total));
    }

    for (y = 0; y < 2u; y++) {
        for (x = 0; x < 4u; x++) {
            uint8_t rgba[4];
            int index = indices[y * 4u + x];
            CHECK(mge_mgtx_pixel_index(&texture, x, y) == index);
            CHECK(mge_mgtx_pixel_rgba(&texture, x, y, rgba) ==
                  MGE_MGTX_OK);
            CHECK(memcmp(rgba, palette4 + index * 4, 4) == 0);
        }
        CHECK(mge_mgtx_expand_row(&texture, y, row, sizeof(row)) ==
              MGE_MGTX_OK);
        for (x = 0; x < 4u; x++) {
            CHECK(memcmp(row + x * 4u,
                         palette4 + indices[y * 4u + x] * 4, 4) == 0);
        }
    }
    printf("valido 4bpp 4x2 ok (%u bytes, vram %u)\n",
           (unsigned int)total, texture.vram_bytes);
}

static void test_valid_4bpp_odd_1x1(void)
{
    static const uint8_t palette2[2 * 4] = {
        10, 20, 30, 255, 200, 210, 220, 255
    };
    static const uint8_t indices[1] = { 1 };
    uint8_t buffer[256];
    size_t total = build_mgtx(buffer, 1, 1, 0, 2, palette2, indices, NULL);
    mge_mgtx_texture texture;
    uint8_t rgba[4];

    CHECK(total == 32u + 8u + 1u);
    CHECK(buffer[40] == 0x01u); /* indice 1 + nibble de preenchimento 0 */
    CHECK(mge_mgtx_parse(buffer, total, &texture) == MGE_MGTX_OK);
    CHECK(mge_mgtx_pixel_index(&texture, 0, 0) == 1);
    CHECK(mge_mgtx_pixel_rgba(&texture, 0, 0, rgba) == MGE_MGTX_OK);
    CHECK(rgba[0] == 200 && rgba[1] == 210 && rgba[2] == 220 &&
          rgba[3] == 255);
    printf("valido 4bpp 1x1 (contagem impar) ok\n");
}

static void test_valid_8bpp(void)
{
    uint8_t indices[16];
    uint8_t buffer[256];
    size_t total;
    mge_mgtx_texture texture;
    uint8_t row[4 * 4];
    uint32_t x, y;

    for (y = 0; y < 4u; y++) {
        for (x = 0; x < 4u; x++) {
            indices[y * 4u + x] = (uint8_t)((x + y) % 5u);
        }
    }
    total = build_mgtx(buffer, 4, 4, 1, 5, palette5, indices, NULL);
    CHECK(total == 32u + 20u + 16u);
    CHECK(mge_mgtx_parse(buffer, total, &texture) == MGE_MGTX_OK);
    CHECK(texture.format == MGE_MGTX_FORMAT_8BPP);
    CHECK(texture.palette_count == 5u);
    CHECK(texture.palette == buffer + 32);
    CHECK(texture.pixels == buffer + 52);
    CHECK(texture.pixel_data_bytes == 16u);
    CHECK(texture.vram_bytes == 20u + 16u);
    for (y = 0; y < 4u; y++) {
        CHECK(mge_mgtx_expand_row(&texture, y, row, sizeof(row)) ==
              MGE_MGTX_OK);
        for (x = 0; x < 4u; x++) {
            int index = indices[y * 4u + x];
            CHECK(mge_mgtx_pixel_index(&texture, x, y) == index);
            CHECK(memcmp(row + x * 4u, palette5 + index * 4, 4) == 0);
        }
    }
    printf("valido 8bpp 4x4 ok (%u bytes, vram %u)\n",
           (unsigned int)total, texture.vram_bytes);
}

static void test_valid_rgba32(void)
{
    static const uint8_t pixels[2 * 2 * 4] = {
        1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255
    };
    uint8_t buffer[256];
    size_t total = build_mgtx(buffer, 2, 2, 2, 0, NULL, NULL, pixels);
    mge_mgtx_texture texture;
    uint8_t rgba[4];
    uint8_t row[2 * 4];

    CHECK(total == 32u + 16u);
    CHECK(mge_mgtx_parse(buffer, total, &texture) == MGE_MGTX_OK);
    CHECK(texture.format == MGE_MGTX_FORMAT_RGBA32);
    CHECK(texture.palette_count == 0u);
    CHECK(texture.palette == NULL);
    CHECK(texture.pixels == buffer + 32);
    CHECK(texture.pixel_data_bytes == 16u);
    CHECK(texture.vram_bytes == 16u);
    CHECK(mge_mgtx_pixel_index(&texture, 0, 0) == -1); /* sem paleta */
    CHECK(mge_mgtx_pixel_rgba(&texture, 1, 1, rgba) == MGE_MGTX_OK);
    CHECK(memcmp(rgba, pixels + 12, 4) == 0);
    CHECK(mge_mgtx_expand_row(&texture, 0, row, sizeof(row)) ==
          MGE_MGTX_OK);
    CHECK(memcmp(row, pixels, 8) == 0);
    printf("valido rgba32 2x2 ok (%u bytes)\n", (unsigned int)total);
}

/* Buffers grandes fora da pilha: dimensao maxima nos dois eixos. */
static uint8_t big_buffer[32 + 16 * 4 + 1024 * 1024 / 2];
static uint8_t big_indices[1024 * 1024];

static void test_valid_max_dimension(void)
{
    uint8_t palette16[16 * 4];
    size_t total;
    mge_mgtx_texture texture;
    uint32_t i;

    for (i = 0; i < 16u; i++) {
        palette16[i * 4u + 0u] = (uint8_t)(i * 16u);
        palette16[i * 4u + 1u] = (uint8_t)(255u - i * 16u);
        palette16[i * 4u + 2u] = (uint8_t)(i * 8u);
        palette16[i * 4u + 3u] = 255u;
    }
    for (i = 0; i < 1024u * 1024u; i++) {
        big_indices[i] = (uint8_t)(i % 16u);
    }
    total = build_mgtx(big_buffer, 1024, 1024, 0, 16, palette16,
                       big_indices, NULL);
    CHECK(total == 32u + 64u + 524288u);
    CHECK(mge_mgtx_parse(big_buffer, total, &texture) == MGE_MGTX_OK);
    CHECK(texture.width == 1024u && texture.height == 1024u);
    CHECK(mge_mgtx_pixel_index(&texture, 1023, 1023) ==
          (int)((1023u * 1024u + 1023u) % 16u));
    printf("valido 4bpp 1024x1024 (dimensao maxima) ok (%u bytes)\n",
           (unsigned int)total);
}

/* -------------------------------------------------------- corrupcao */

static void test_every_single_byte_corruption_rejected(void)
{
    uint8_t indices[16];
    uint8_t buffer[256];
    size_t total;
    size_t pos;
    uint32_t i;

    for (i = 0; i < 16u; i++) {
        indices[i] = (uint8_t)(i % 5u);
    }
    total = build_mgtx(buffer, 4, 4, 1, 5, palette5, indices, NULL);

    /* Virar 1 byte em QUALQUER posicao (header, paleta, pixels,
     * checksum) tem que ser rejeitado, com a saida intocada. */
    for (pos = 0; pos < total; pos++) {
        mge_mgtx_texture texture;
        buffer[pos] ^= 0xFFu;
        set_sentinel(&texture);
        CHECK(mge_mgtx_parse(buffer, total, &texture) != MGE_MGTX_OK);
        CHECK(sentinel_intact(&texture));
        buffer[pos] ^= 0xFFu; /* desfaz */
    }

    /* Posicoes-chave com o erro especifico esperado. */
    buffer[0] ^= 0xFFu;
    expect_reject(buffer, total, MGE_MGTX_ERR_MAGIC);
    buffer[0] ^= 0xFFu;
    buffer[4] ^= 0xFFu; /* versao */
    expect_reject(buffer, total, MGE_MGTX_ERR_VERSION);
    buffer[4] ^= 0xFFu;
    buffer[total - 1] ^= 0x01u; /* ultimo pixel: checksum pega */
    expect_reject(buffer, total, MGE_MGTX_ERR_CHECKSUM);
    buffer[total - 1] ^= 0x01u;
    buffer[28] ^= 0x01u; /* o proprio campo de checksum */
    expect_reject(buffer, total, MGE_MGTX_ERR_CHECKSUM);
    buffer[28] ^= 0x01u;
    buffer[32] ^= 0x01u; /* cor da paleta (alfa continua 255) */
    expect_reject(buffer, total, MGE_MGTX_ERR_CHECKSUM);
    buffer[32] ^= 0x01u;

    /* E o original continua valido depois de tudo. */
    {
        mge_mgtx_texture texture;
        CHECK(mge_mgtx_parse(buffer, total, &texture) == MGE_MGTX_OK);
    }
    printf("corrupcao de 1 byte rejeitada nas %u posicoes ok\n",
           (unsigned int)total);
}

static void test_truncations_and_trailing(void)
{
    static const uint8_t indices[8] = { 0, 1, 2, 3, 3, 2, 1, 0 };
    uint8_t buffer[256];
    size_t total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices, NULL);
    size_t size;

    /* Todo prefixo menor que o arquivo: truncado. */
    for (size = 0; size < total; size++) {
        expect_reject(buffer, size, MGE_MGTX_ERR_TRUNCATED);
    }
    /* Lixo depois da textura. */
    buffer[total] = 0;
    expect_reject(buffer, total + 1, MGE_MGTX_ERR_SIZE);
    printf("truncamentos (0..%u) e lixo depois rejeitados ok\n",
           (unsigned int)(total - 1));
}

/*
 * Adulteracoes estruturais COM checksum recalculado: a rejeicao tem
 * que vir da checagem estrutural, nao do checksum.
 */
static void test_structural_rejections(void)
{
    static const uint8_t indices4[8] = { 0, 1, 2, 3, 3, 2, 1, 0 };
    static const uint8_t rgba_pixels[16] = {
        1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255
    };
    static const uint32_t bad_dimensions[] = {
        0u, 3u, 6u, 12u, 100u, 1023u, 2048u, 4096u, 0xFFFFFFFFu
    };
    uint8_t buffer[256];
    uint8_t indices8[16];
    size_t total;
    size_t i;
    uint32_t n;

    for (n = 0; n < 16u; n++) {
        indices8[n] = (uint8_t)(n % 5u);
    }

    /* Magic/versao/header. */
    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    buffer[0] = 'X';
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_MAGIC);

    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    put_u16(buffer + 4, 2); /* versao futura */
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_VERSION);

    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    put_u16(buffer + 6, 31); /* header de outro tamanho */
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_VERSION);

    /* Dimensoes invalidas nos dois eixos (0, NPOT, acima de 1024). */
    for (i = 0; i < sizeof(bad_dimensions) / sizeof(bad_dimensions[0]);
         i++) {
        total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
        put_u32(buffer + 8, bad_dimensions[i]);
        fix_checksum(buffer, total);
        expect_reject(buffer, total, MGE_MGTX_ERR_DIMENSION);

        total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
        put_u32(buffer + 12, bad_dimensions[i]);
        fix_checksum(buffer, total);
        expect_reject(buffer, total, MGE_MGTX_ERR_DIMENSION);
    }

    /* Formato desconhecido. */
    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    put_u32(buffer + 16, 3u);
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_FORMAT);
    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    put_u32(buffer + 16, 0xFFFFFFFFu);
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_FORMAT);

    /* palette_count fora da faixa de cada formato. */
    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    put_u32(buffer + 20, 0u);
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_PALETTE);
    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    put_u32(buffer + 20, 17u); /* 4bpp: maximo 16 */
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_PALETTE);

    total = build_mgtx(buffer, 4, 4, 1, 5, palette5, indices8, NULL);
    put_u32(buffer + 20, 0u);
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_PALETTE);
    total = build_mgtx(buffer, 4, 4, 1, 5, palette5, indices8, NULL);
    put_u32(buffer + 20, 257u); /* 8bpp: maximo 256 */
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_PALETTE);

    total = build_mgtx(buffer, 2, 2, 2, 0, NULL, NULL, rgba_pixels);
    put_u32(buffer + 20, 1u); /* rgba32 nao tem paleta */
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_PALETTE);

    /* total_bytes que nao bate com as secoes. */
    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    put_u32(buffer + 24, (uint32_t)total + 1u);
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_SIZE);
    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    put_u32(buffer + 24, (uint32_t)total - 1u);
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_SIZE);
    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    put_u32(buffer + 24, 0u);
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_SIZE);

    /* Indice fora da paleta: 8bpp, nibble baixo e nibble alto. */
    total = build_mgtx(buffer, 4, 4, 1, 5, palette5, indices8, NULL);
    buffer[52] = 5; /* paleta tem 5 cores: 0..4 */
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_DATA);

    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    buffer[48] = (uint8_t)((buffer[48] & 0xF0u) | 4u);
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_DATA);
    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    buffer[48] = (uint8_t)((buffer[48] & 0x0Fu) | 0xF0u);
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_DATA);

    /* Alfa != 255: paleta e pixel rgba32 (versao 1 e opaca). */
    total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices4, NULL);
    buffer[32 + 3] = 254;
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_DATA);
    total = build_mgtx(buffer, 2, 2, 2, 0, NULL, NULL, rgba_pixels);
    buffer[32 + 3] = 0;
    fix_checksum(buffer, total);
    expect_reject(buffer, total, MGE_MGTX_ERR_DATA);

    /* Nibble de preenchimento do 4bpp impar diferente de 0. */
    {
        static const uint8_t palette2[2 * 4] = {
            10, 20, 30, 255, 200, 210, 220, 255
        };
        static const uint8_t one_index[1] = { 1 };
        total = build_mgtx(buffer, 1, 1, 0, 2, palette2, one_index, NULL);
        buffer[40] = 0x11u; /* preenchimento 1, indice 1 */
        fix_checksum(buffer, total);
        expect_reject(buffer, total, MGE_MGTX_ERR_DATA);
    }
    printf("rejeicoes estruturais (checksum recalculado) ok\n");
}

/* ---------------------------------------------------------- helpers */

static void test_helpers_and_null(void)
{
    static const uint8_t indices[8] = { 0, 1, 2, 3, 3, 2, 1, 0 };
    uint8_t buffer[256];
    size_t total = build_mgtx(buffer, 4, 2, 0, 4, palette4, indices, NULL);
    mge_mgtx_texture texture;
    uint32_t out_bytes;
    uint8_t rgba[4];
    uint8_t row[4 * 4];
    int status;

    /* Vetores conhecidos do FNV-1a 32 bits. */
    CHECK(mge_mgtx_checksum("", 0) == 2166136261u);
    CHECK(mge_mgtx_checksum("a", 1) == 0xE40C292Cu);
    CHECK(mge_mgtx_checksum("foobar", 6) == 0xBF9CF968u);
    CHECK(mge_mgtx_checksum(NULL, 10) == 0u);

    CHECK(mge_mgtx_bits_per_pixel(MGE_MGTX_FORMAT_4BPP) == 4u);
    CHECK(mge_mgtx_bits_per_pixel(MGE_MGTX_FORMAT_8BPP) == 8u);
    CHECK(mge_mgtx_bits_per_pixel(MGE_MGTX_FORMAT_RGBA32) == 32u);
    CHECK(mge_mgtx_bits_per_pixel((mge_mgtx_format)99) == 0u);

    /* Tamanhos esperados conferidos na mao. */
    out_bytes = 999u;
    CHECK(mge_mgtx_expected_total_bytes(16, 16, MGE_MGTX_FORMAT_4BPP, 4,
                                        &out_bytes) == MGE_MGTX_OK);
    CHECK(out_bytes == 32u + 16u + 128u);
    CHECK(mge_mgtx_expected_total_bytes(16, 16, MGE_MGTX_FORMAT_8BPP, 4,
                                        &out_bytes) == MGE_MGTX_OK);
    CHECK(out_bytes == 32u + 16u + 256u);
    CHECK(mge_mgtx_expected_total_bytes(16, 16, MGE_MGTX_FORMAT_RGBA32, 0,
                                        &out_bytes) == MGE_MGTX_OK);
    CHECK(out_bytes == 32u + 1024u);
    CHECK(mge_mgtx_expected_total_bytes(1024, 1024,
                                        MGE_MGTX_FORMAT_RGBA32, 0,
                                        &out_bytes) == MGE_MGTX_OK);
    CHECK(out_bytes == 32u + 4194304u);

    /* Erros do helper zeram a saida. */
    out_bytes = 999u;
    CHECK(mge_mgtx_expected_total_bytes(12, 16, MGE_MGTX_FORMAT_8BPP, 4,
                                        &out_bytes) ==
          MGE_MGTX_ERR_DIMENSION);
    CHECK(out_bytes == 0u);
    out_bytes = 999u;
    CHECK(mge_mgtx_expected_total_bytes(16, 16, (mge_mgtx_format)7, 4,
                                        &out_bytes) == MGE_MGTX_ERR_FORMAT);
    CHECK(out_bytes == 0u);
    out_bytes = 999u;
    CHECK(mge_mgtx_expected_total_bytes(16, 16, MGE_MGTX_FORMAT_4BPP, 17,
                                        &out_bytes) == MGE_MGTX_ERR_PALETTE);
    CHECK(out_bytes == 0u);
    CHECK(mge_mgtx_expected_total_bytes(16, 16, MGE_MGTX_FORMAT_8BPP, 4,
                                        NULL) == MGE_MGTX_ERR_NULL);

    /* NULL no parse. */
    set_sentinel(&texture);
    CHECK(mge_mgtx_parse(NULL, total, &texture) == MGE_MGTX_ERR_NULL);
    CHECK(sentinel_intact(&texture));
    CHECK(mge_mgtx_parse(buffer, total, NULL) == MGE_MGTX_ERR_NULL);

    /* Helpers de pixel/linha fora da imagem ou sem capacidade:
     * erro sem tocar a saida. */
    CHECK(mge_mgtx_parse(buffer, total, &texture) == MGE_MGTX_OK);
    CHECK(mge_mgtx_pixel_index(&texture, 4, 0) == -1);
    CHECK(mge_mgtx_pixel_index(&texture, 0, 2) == -1);
    CHECK(mge_mgtx_pixel_index(NULL, 0, 0) == -1);

    memset(rgba, 0xAB, sizeof(rgba));
    CHECK(mge_mgtx_pixel_rgba(&texture, 4, 0, rgba) == MGE_MGTX_ERR_DATA);
    CHECK(rgba[0] == 0xAB && rgba[3] == 0xAB);
    CHECK(mge_mgtx_pixel_rgba(&texture, 0, 0, NULL) == MGE_MGTX_ERR_NULL);
    CHECK(mge_mgtx_pixel_rgba(NULL, 0, 0, rgba) == MGE_MGTX_ERR_NULL);

    memset(row, 0xCD, sizeof(row));
    CHECK(mge_mgtx_expand_row(&texture, 0, row, sizeof(row) - 1) ==
          MGE_MGTX_ERR_CAPACITY);
    CHECK(row[0] == 0xCD && row[sizeof(row) - 1] == 0xCD);
    CHECK(mge_mgtx_expand_row(&texture, 2, row, sizeof(row)) ==
          MGE_MGTX_ERR_DATA);
    CHECK(row[0] == 0xCD);
    CHECK(mge_mgtx_expand_row(&texture, 0, NULL, sizeof(row)) ==
          MGE_MGTX_ERR_NULL);
    CHECK(mge_mgtx_expand_row(NULL, 0, row, sizeof(row)) ==
          MGE_MGTX_ERR_NULL);

    /* Vista adulterada depois do parse: indice fora da paleta nao
     * pode deixar pixel nem linha pela metade. */
    buffer[48] = (uint8_t)((buffer[48] & 0xF0u) | 9u);
    memset(rgba, 0xAB, sizeof(rgba));
    CHECK(mge_mgtx_pixel_rgba(&texture, 0, 0, rgba) == MGE_MGTX_ERR_DATA);
    CHECK(rgba[0] == 0xAB && rgba[3] == 0xAB);
    memset(row, 0xCD, sizeof(row));
    CHECK(mge_mgtx_expand_row(&texture, 0, row, sizeof(row)) ==
          MGE_MGTX_ERR_DATA);
    CHECK(row[0] == 0xCD && row[sizeof(row) - 1] == 0xCD);
    buffer[48] = (uint8_t)((buffer[48] & 0xF0u) | 0u);

    /* Texto de erro: nunca NULL, nem para codigo desconhecido. */
    for (status = 0; status <= (int)MGE_MGTX_ERR_CAPACITY; status++) {
        CHECK(mge_mgtx_status_text((mge_mgtx_status)status) != NULL);
    }
    CHECK(mge_mgtx_status_text((mge_mgtx_status)99) != NULL);
    CHECK(strcmp(mge_mgtx_status_text(MGE_MGTX_OK), "ok") == 0);
    printf("helpers, NULL e saidas intocadas ok\n");
}

/* ------------------------------------------- arquivo (prova cruzada) */

static const char *format_name(mge_mgtx_format format)
{
    switch (format) {
    case MGE_MGTX_FORMAT_4BPP: return "4bpp";
    case MGE_MGTX_FORMAT_8BPP: return "8bpp";
    case MGE_MGTX_FORMAT_RGBA32: return "rgba32";
    default: return "?";
    }
}

/* Le um arquivo .mgtx (ex.: do texture_tool.py) e valida no C.
 * O resumo impresso e conferido pelo tests/test_mgtx_cross.py. */
static int check_file(const char *path)
{
    /* Maior .mgtx possivel: 1024x1024 rgba32 + header. */
    static uint8_t file_buffer[32 + 1024 * 1024 * 4];
    mge_mgtx_texture texture;
    mge_mgtx_status status;
    uint8_t first[4];
    uint8_t last[4];
    FILE *file;
    long file_size;
    size_t read_bytes;

    file = fopen(path, "rb");
    if (file == NULL) {
        printf("erro: nao consegui abrir %s\n", path);
        return 1;
    }
    fseek(file, 0, SEEK_END);
    file_size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (file_size <= 0 || (size_t)file_size > sizeof(file_buffer)) {
        printf("erro: tamanho fora do suportado neste teste: %ld\n",
               file_size);
        fclose(file);
        return 1;
    }
    read_bytes = fread(file_buffer, 1, (size_t)file_size, file);
    fclose(file);
    if (read_bytes != (size_t)file_size) {
        printf("erro: leitura curta de %s\n", path);
        return 1;
    }

    status = mge_mgtx_parse(file_buffer, read_bytes, &texture);
    if (status != MGE_MGTX_OK) {
        printf("arquivo REJEITADO pelo C: %s (%s)\n", path,
               mge_mgtx_status_text(status));
        return 1;
    }
    if (mge_mgtx_pixel_rgba(&texture, 0, 0, first) != MGE_MGTX_OK ||
        mge_mgtx_pixel_rgba(&texture, texture.width - 1,
                            texture.height - 1, last) != MGE_MGTX_OK) {
        printf("erro: nao consegui expandir pixel de %s\n", path);
        return 1;
    }
    printf("arquivo ok no C: %s\n", path);
    printf("  textura %ux%u %s paleta=%u bytes=%u checksum=0x%08X "
           "vram=%u\n",
           texture.width, texture.height, format_name(texture.format),
           texture.palette_count, texture.total_bytes, texture.checksum,
           texture.vram_bytes);
    printf("  primeiro pixel RGBA=(%u,%u,%u,%u) "
           "ultimo pixel RGBA=(%u,%u,%u,%u)\n",
           first[0], first[1], first[2], first[3],
           last[0], last[1], last[2], last[3]);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        return check_file(argv[1]);
    }
    test_valid_4bpp();
    test_valid_4bpp_odd_1x1();
    test_valid_8bpp();
    test_valid_rgba32();
    test_valid_max_dimension();
    test_every_single_byte_corruption_rejected();
    test_truncations_and_trailing();
    test_structural_rejections();
    test_helpers_and_null();

    if (failures != 0) {
        printf("test_mgtx: %d de %d checks FALHARAM\n", failures, checks);
        return 1;
    }
    printf("test_mgtx: todos os %d checks passaram\n", checks);
    return 0;
}
