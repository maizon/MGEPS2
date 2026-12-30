#include "mgeps2/mgtx.h"

/*
 * Leitura byte a byte em little-endian: o arquivo e identico no PC
 * (tools/texture_tool.py) e no PS2, sem depender de padding de
 * struct nem da ordem de bytes da maquina que leu. Sem alocacao:
 * a vista aponta para dentro do buffer do chamador.
 */

/* Offsets do header (ver layout no mgtx.h). */
#define OFF_MAGIC 0u
#define OFF_VERSION 4u
#define OFF_HEADER_BYTES 6u
#define OFF_WIDTH 8u
#define OFF_HEIGHT 12u
#define OFF_FORMAT 16u
#define OFF_PALETTE_COUNT 20u
#define OFF_TOTAL_BYTES 24u
#define OFF_CHECKSUM 28u

static uint16_t read_u16(const uint8_t *src)
{
    return (uint16_t)((uint16_t)src[0] | ((uint16_t)src[1] << 8));
}

static uint32_t read_u32(const uint8_t *src)
{
    return (uint32_t)src[0] | ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) | ((uint32_t)src[3] << 24);
}

uint32_t mge_mgtx_checksum(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t hash = 2166136261u; /* base FNV-1a 32 bits */
    size_t i;

    if (bytes == NULL) {
        return 0;
    }
    for (i = 0; i < size; i++) {
        hash ^= (uint32_t)bytes[i];
        hash *= 16777619u; /* primo FNV-1a 32 bits */
    }
    return hash;
}

/*
 * Checksum do arquivo inteiro com o campo de checksum tratado como
 * zero, para nao precisar de copia do buffer (mesmo truque do
 * chunk_io e do texture_tool.py).
 */
static uint32_t checksum_with_zeroed_field(const uint8_t *data, size_t size)
{
    uint32_t hash = 2166136261u;
    size_t i;

    for (i = 0; i < size; i++) {
        uint8_t byte = data[i];
        if (i >= OFF_CHECKSUM && i < OFF_CHECKSUM + 4u) {
            byte = 0;
        }
        hash ^= (uint32_t)byte;
        hash *= 16777619u;
    }
    return hash;
}

static int dimension_is_valid(uint32_t value)
{
    return value >= 1u && value <= MGE_MGTX_MAX_DIMENSION &&
           (value & (value - 1u)) == 0u; /* potencia de 2 */
}

static int format_is_valid(mge_mgtx_format format)
{
    return format == MGE_MGTX_FORMAT_4BPP ||
           format == MGE_MGTX_FORMAT_8BPP ||
           format == MGE_MGTX_FORMAT_RGBA32;
}

uint32_t mge_mgtx_bits_per_pixel(mge_mgtx_format format)
{
    switch (format) {
    case MGE_MGTX_FORMAT_4BPP: return 4u;
    case MGE_MGTX_FORMAT_8BPP: return 8u;
    case MGE_MGTX_FORMAT_RGBA32: return 32u;
    default: return 0u;
    }
}

/* Bytes dos pixels para dimensoes ja validadas (sem overflow:
 * no maximo 1024*1024*4). */
static uint32_t pixel_data_bytes_for(uint32_t width, uint32_t height,
                                     mge_mgtx_format format)
{
    uint32_t count = width * height;
    switch (format) {
    case MGE_MGTX_FORMAT_4BPP: return (count + 1u) / 2u;
    case MGE_MGTX_FORMAT_8BPP: return count;
    default: return count * 4u; /* rgba32 */
    }
}

static mge_mgtx_status validate_shape(uint32_t width, uint32_t height,
                                      mge_mgtx_format format,
                                      uint32_t palette_count)
{
    if (!dimension_is_valid(width) || !dimension_is_valid(height)) {
        return MGE_MGTX_ERR_DIMENSION;
    }
    if (!format_is_valid(format)) {
        return MGE_MGTX_ERR_FORMAT;
    }
    if (format == MGE_MGTX_FORMAT_RGBA32) {
        if (palette_count != 0u) {
            return MGE_MGTX_ERR_PALETTE;
        }
    } else {
        uint32_t limit = (format == MGE_MGTX_FORMAT_4BPP)
                             ? MGE_MGTX_PALETTE_MAX_4BPP
                             : MGE_MGTX_PALETTE_MAX_8BPP;
        if (palette_count < 1u || palette_count > limit) {
            return MGE_MGTX_ERR_PALETTE;
        }
    }
    return MGE_MGTX_OK;
}

mge_mgtx_status mge_mgtx_expected_total_bytes(uint32_t width,
                                              uint32_t height,
                                              mge_mgtx_format format,
                                              uint32_t palette_count,
                                              uint32_t *out_bytes)
{
    mge_mgtx_status status;

    if (out_bytes == NULL) {
        return MGE_MGTX_ERR_NULL;
    }
    *out_bytes = 0;

    status = validate_shape(width, height, format, palette_count);
    if (status != MGE_MGTX_OK) {
        return status;
    }
    /* Dimensoes e paleta ja limitadas: a soma nao estoura u32. */
    *out_bytes = MGE_MGTX_HEADER_BYTES +
                 palette_count * MGE_MGTX_PALETTE_ENTRY_BYTES +
                 pixel_data_bytes_for(width, height, format);
    return MGE_MGTX_OK;
}

/*
 * Valida o payload direto do buffer: alfa da paleta, indices dentro
 * da paleta, nibble de preenchimento do 4bpp e alfa do rgba32
 * (versao 1 e opaca, igual ao parse_and_validate do Python).
 */
static mge_mgtx_status validate_payload(const uint8_t *palette,
                                        uint32_t palette_count,
                                        const uint8_t *pixels,
                                        uint32_t width, uint32_t height,
                                        mge_mgtx_format format)
{
    uint32_t count = width * height;
    uint32_t i;

    for (i = 0; i < palette_count; i++) {
        if (palette[i * MGE_MGTX_PALETTE_ENTRY_BYTES + 3u] != 255u) {
            return MGE_MGTX_ERR_DATA;
        }
    }

    if (format == MGE_MGTX_FORMAT_RGBA32) {
        for (i = 0; i < count; i++) {
            if (pixels[i * 4u + 3u] != 255u) {
                return MGE_MGTX_ERR_DATA;
            }
        }
    } else if (format == MGE_MGTX_FORMAT_8BPP) {
        for (i = 0; i < count; i++) {
            if ((uint32_t)pixels[i] >= palette_count) {
                return MGE_MGTX_ERR_DATA;
            }
        }
    } else { /* 4bpp: nibble baixo primeiro, alto depois */
        uint32_t packed = (count + 1u) / 2u;
        for (i = 0; i < packed; i++) {
            uint32_t low = (uint32_t)(pixels[i] & 0x0Fu);
            uint32_t high = (uint32_t)(pixels[i] >> 4);
            if (low >= palette_count) {
                return MGE_MGTX_ERR_DATA;
            }
            if (2u * i + 1u < count) {
                if (high >= palette_count) {
                    return MGE_MGTX_ERR_DATA;
                }
            } else if (high != 0u) {
                return MGE_MGTX_ERR_DATA; /* preenchimento != 0 */
            }
        }
    }
    return MGE_MGTX_OK;
}

mge_mgtx_status mge_mgtx_parse(const uint8_t *data, size_t size,
                               mge_mgtx_texture *out)
{
    mge_mgtx_texture texture;
    mge_mgtx_status status;
    uint32_t expected_bytes = 0;

    if (data == NULL || out == NULL) {
        return MGE_MGTX_ERR_NULL;
    }
    if (size < (size_t)MGE_MGTX_HEADER_BYTES) {
        return MGE_MGTX_ERR_TRUNCATED;
    }
    if (data[OFF_MAGIC + 0] != (uint8_t)MGE_MGTX_MAGIC_0 ||
        data[OFF_MAGIC + 1] != (uint8_t)MGE_MGTX_MAGIC_1 ||
        data[OFF_MAGIC + 2] != (uint8_t)MGE_MGTX_MAGIC_2 ||
        data[OFF_MAGIC + 3] != (uint8_t)MGE_MGTX_MAGIC_3) {
        return MGE_MGTX_ERR_MAGIC;
    }
    if (read_u16(data + OFF_VERSION) !=
            (uint16_t)MGE_MGTX_FORMAT_VERSION ||
        read_u16(data + OFF_HEADER_BYTES) !=
            (uint16_t)MGE_MGTX_HEADER_BYTES) {
        return MGE_MGTX_ERR_VERSION;
    }

    texture.width = read_u32(data + OFF_WIDTH);
    texture.height = read_u32(data + OFF_HEIGHT);
    texture.format = (mge_mgtx_format)read_u32(data + OFF_FORMAT);
    texture.palette_count = read_u32(data + OFF_PALETTE_COUNT);
    texture.total_bytes = read_u32(data + OFF_TOTAL_BYTES);
    texture.checksum = read_u32(data + OFF_CHECKSUM);

    /* Forma primeiro: dimensao/formato/paleta antes de confiar em
     * qualquer tamanho (nada de multiplicar dimensao absurda). */
    status = validate_shape(texture.width, texture.height,
                            texture.format, texture.palette_count);
    if (status != MGE_MGTX_OK) {
        return status;
    }
    status = mge_mgtx_expected_total_bytes(texture.width, texture.height,
                                           texture.format,
                                           texture.palette_count,
                                           &expected_bytes);
    if (status != MGE_MGTX_OK) {
        return status; /* inalcancavel apos validate_shape, por seguranca */
    }
    if (texture.total_bytes != expected_bytes) {
        return MGE_MGTX_ERR_SIZE;
    }
    if (size < (size_t)texture.total_bytes) {
        return MGE_MGTX_ERR_TRUNCATED;
    }
    if (size > (size_t)texture.total_bytes) {
        return MGE_MGTX_ERR_SIZE; /* lixo depois da textura */
    }
    if (checksum_with_zeroed_field(data, size) != texture.checksum) {
        return MGE_MGTX_ERR_CHECKSUM;
    }

    texture.palette = (texture.palette_count > 0u)
                          ? data + MGE_MGTX_HEADER_BYTES
                          : NULL;
    texture.pixels = data + MGE_MGTX_HEADER_BYTES +
                     texture.palette_count * MGE_MGTX_PALETTE_ENTRY_BYTES;
    texture.pixel_data_bytes = pixel_data_bytes_for(
        texture.width, texture.height, texture.format);
    texture.vram_bytes = texture.palette_count *
                             MGE_MGTX_PALETTE_ENTRY_BYTES +
                         texture.pixel_data_bytes;

    status = validate_payload(texture.palette, texture.palette_count,
                              texture.pixels, texture.width,
                              texture.height, texture.format);
    if (status != MGE_MGTX_OK) {
        return status;
    }

    /* Tudo valido: so agora a saida e tocada. */
    *out = texture;
    return MGE_MGTX_OK;
}

/*
 * Vista minimamente sã para os helpers: quem monta a struct na mao
 * (sem passar pelo parse) nao pode derrubar a leitura. Nao confere
 * checksum nem o payload inteiro, so a forma e os ponteiros.
 */
static mge_mgtx_status validate_view(const mge_mgtx_texture *texture)
{
    if (texture == NULL) {
        return MGE_MGTX_ERR_NULL;
    }
    if (validate_shape(texture->width, texture->height, texture->format,
                       texture->palette_count) != MGE_MGTX_OK) {
        return MGE_MGTX_ERR_DATA;
    }
    if (texture->pixels == NULL ||
        (texture->palette_count > 0u && texture->palette == NULL)) {
        return MGE_MGTX_ERR_NULL;
    }
    return MGE_MGTX_OK;
}

/* Indice do pixel de ordem n (linha a linha); vista ja validada e
 * formato indexado. */
static uint32_t index_at(const mge_mgtx_texture *texture, uint32_t n)
{
    if (texture->format == MGE_MGTX_FORMAT_8BPP) {
        return (uint32_t)texture->pixels[n];
    }
    /* 4bpp: pixel par no nibble baixo, impar no alto. */
    if ((n & 1u) == 0u) {
        return (uint32_t)(texture->pixels[n / 2u] & 0x0Fu);
    }
    return (uint32_t)(texture->pixels[n / 2u] >> 4);
}

int mge_mgtx_pixel_index(const mge_mgtx_texture *texture,
                         uint32_t x, uint32_t y)
{
    if (validate_view(texture) != MGE_MGTX_OK ||
        texture->format == MGE_MGTX_FORMAT_RGBA32 ||
        x >= texture->width || y >= texture->height) {
        return -1;
    }
    return (int)index_at(texture, y * texture->width + x);
}

mge_mgtx_status mge_mgtx_pixel_rgba(const mge_mgtx_texture *texture,
                                    uint32_t x, uint32_t y,
                                    uint8_t out_rgba[4])
{
    mge_mgtx_status status = validate_view(texture);
    const uint8_t *entry;

    if (status != MGE_MGTX_OK) {
        return status;
    }
    if (out_rgba == NULL) {
        return MGE_MGTX_ERR_NULL;
    }
    if (x >= texture->width || y >= texture->height) {
        return MGE_MGTX_ERR_DATA;
    }

    if (texture->format == MGE_MGTX_FORMAT_RGBA32) {
        entry = texture->pixels + (y * texture->width + x) * 4u;
    } else {
        uint32_t index = index_at(texture, y * texture->width + x);
        if (index >= texture->palette_count) {
            return MGE_MGTX_ERR_DATA;
        }
        entry = texture->palette + index * MGE_MGTX_PALETTE_ENTRY_BYTES;
    }
    out_rgba[0] = entry[0];
    out_rgba[1] = entry[1];
    out_rgba[2] = entry[2];
    out_rgba[3] = entry[3];
    return MGE_MGTX_OK;
}

mge_mgtx_status mge_mgtx_expand_row(const mge_mgtx_texture *texture,
                                    uint32_t y,
                                    uint8_t *out_rgba,
                                    size_t out_capacity)
{
    mge_mgtx_status status = validate_view(texture);
    uint32_t x;

    if (status != MGE_MGTX_OK) {
        return status;
    }
    if (out_rgba == NULL) {
        return MGE_MGTX_ERR_NULL;
    }
    if (y >= texture->height) {
        return MGE_MGTX_ERR_DATA;
    }
    if (out_capacity < (size_t)texture->width * 4u) {
        return MGE_MGTX_ERR_CAPACITY;
    }

    /* Confere os indices da linha antes de escrever qualquer byte:
     * vista adulterada depois do parse nao deixa linha pela metade. */
    if (texture->format != MGE_MGTX_FORMAT_RGBA32) {
        for (x = 0; x < texture->width; x++) {
            if (index_at(texture, y * texture->width + x) >=
                texture->palette_count) {
                return MGE_MGTX_ERR_DATA;
            }
        }
    }

    for (x = 0; x < texture->width; x++) {
        /* Nao pode falhar: forma, linha, capacidade e indices ja
         * conferidos acima. */
        (void)mge_mgtx_pixel_rgba(texture, x, y, out_rgba + x * 4u);
    }
    return MGE_MGTX_OK;
}

const char *mge_mgtx_status_text(mge_mgtx_status status)
{
    switch (status) {
    case MGE_MGTX_OK: return "ok";
    case MGE_MGTX_ERR_NULL: return "ponteiro nulo";
    case MGE_MGTX_ERR_MAGIC: return "magic errado";
    case MGE_MGTX_ERR_VERSION: return "versao nao suportada";
    case MGE_MGTX_ERR_TRUNCATED: return "buffer truncado";
    case MGE_MGTX_ERR_SIZE: return "tamanho nao bate";
    case MGE_MGTX_ERR_CHECKSUM: return "checksum nao bate";
    case MGE_MGTX_ERR_DIMENSION: return "dimensao invalida";
    case MGE_MGTX_ERR_FORMAT: return "formato desconhecido";
    case MGE_MGTX_ERR_PALETTE: return "paleta fora da faixa";
    case MGE_MGTX_ERR_DATA: return "dado invalido no payload";
    case MGE_MGTX_ERR_CAPACITY: return "buffer do chamador pequeno";
    default: return "erro desconhecido";
    }
}
