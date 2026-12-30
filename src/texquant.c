#include "mgeps2/texquant.h"

#include <limits.h>
#include <stddef.h>
#include <string.h>

/* Implementacao do median-cut descrito em texquant.h. Tudo original,
 * sem alocacao dinamica: caixas (max. 256) e cache de mapeamento sao
 * arrays fixos na pilha; os pixels de trabalho vivem no scratch do
 * chamador. */

#define MGE_TEXQUANT_MAX_BOXES MGE_TEXQUANT_PALETTE_8BPP
#define MGE_TEXQUANT_CACHE_SIZE 256 /* potencia de 2 */

typedef struct {
    int start; /* inicio no scratch */
    int count; /* numero de pixels */
} mge_texquant_box;

typedef struct {
    uint32_t color;
    uint8_t index;
    uint8_t valid;
} mge_texquant_cache_entry;

/* Canal: 0=R, 1=G, 2=B, 3=A no formato 0xRRGGBBAA. */
static int channel_value(uint32_t color, int channel)
{
    return (int)((color >> (24 - 8 * channel)) & 0xFFu);
}

static int valid_format(int format)
{
    return format == MGE_TEXQUANT_4BPP || format == MGE_TEXQUANT_8BPP;
}

/* Valida formato/dimensoes e devolve o total de pixels, ou -1. */
static int pixel_count(int format, int width, int height)
{
    long long total;
    if (!valid_format(format) || width <= 0 || height <= 0) {
        return -1;
    }
    if (format == MGE_TEXQUANT_4BPP && (width & 1) != 0) {
        return -1; /* 2 pixels por byte exigem largura par */
    }
    total = (long long)width * (long long)height;
    if (total > (long long)INT_MAX) {
        return -1;
    }
    return (int)total;
}

int mge_texquant_palette_size(int format)
{
    if (format == MGE_TEXQUANT_4BPP) {
        return MGE_TEXQUANT_PALETTE_4BPP;
    }
    if (format == MGE_TEXQUANT_8BPP) {
        return MGE_TEXQUANT_PALETTE_8BPP;
    }
    return -1;
}

int mge_texquant_packed_size(int format, int width, int height)
{
    int pixels = pixel_count(format, width, height);
    if (pixels < 0) {
        return -1;
    }
    return format == MGE_TEXQUANT_4BPP ? pixels / 2 : pixels;
}

int mge_texquant_vram_bytes(int format, int width, int height)
{
    int packed = mge_texquant_packed_size(format, width, height);
    long long total;
    if (packed < 0) {
        return -1;
    }
    total = (long long)packed +
            (long long)mge_texquant_palette_size(format) *
                MGE_TEXQUANT_CLUT_ENTRY_BYTES;
    if (total > (long long)INT_MAX) {
        return -1;
    }
    return (int)total;
}

/* Ordem total deterministica: valor do canal, depois a cor inteira. */
static int color_less(uint32_t a, uint32_t b, int channel)
{
    int ca = channel_value(a, channel);
    int cb = channel_value(b, channel);
    if (ca != cb) {
        return ca < cb;
    }
    return a < b;
}

static void swap_colors(uint32_t *a, uint32_t *b)
{
    uint32_t tmp = *a;
    *a = *b;
    *b = tmp;
}

/* Quicksort proprio (sem estado global, reentrante) sobre [lo, hi).
 * Pivo no meio: os dados ja vem parcialmente ordenados das divisoes
 * anteriores, entao o meio e um pivo razoavel e deterministico.
 * Recorre primeiro no lado menor para limitar a profundidade. */
static void sort_range(uint32_t *data, int lo, int hi, int channel)
{
    while (hi - lo > 16) {
        int mid = lo + (hi - lo) / 2;
        uint32_t pivot;
        int store;
        int i;
        swap_colors(&data[mid], &data[hi - 1]);
        pivot = data[hi - 1];
        store = lo;
        for (i = lo; i < hi - 1; i++) {
            if (color_less(data[i], pivot, channel)) {
                swap_colors(&data[i], &data[store]);
                store++;
            }
        }
        swap_colors(&data[store], &data[hi - 1]);
        if (store - lo < hi - (store + 1)) {
            sort_range(data, lo, store, channel);
            lo = store + 1;
        } else {
            sort_range(data, store + 1, hi, channel);
            hi = store;
        }
    }
    /* Insertion sort no trecho pequeno final. */
    {
        int i;
        for (i = lo + 1; i < hi; i++) {
            uint32_t value = data[i];
            int j = i - 1;
            while (j >= lo && color_less(value, data[j], channel)) {
                data[j + 1] = data[j];
                j--;
            }
            data[j + 1] = value;
        }
    }
}

/* Maior faixa de canal RGBA da caixa; devolve tambem o canal (empate
 * resolve para R, depois G, B, A). */
static int box_range(const uint32_t *data, const mge_texquant_box *box,
                     int *out_channel)
{
    int min_v[4];
    int max_v[4];
    int channel;
    int i;
    int best_range = 0;
    int best_channel = 0;

    for (channel = 0; channel < 4; channel++) {
        min_v[channel] = 255;
        max_v[channel] = 0;
    }
    for (i = 0; i < box->count; i++) {
        uint32_t color = data[box->start + i];
        for (channel = 0; channel < 4; channel++) {
            int v = channel_value(color, channel);
            if (v < min_v[channel]) {
                min_v[channel] = v;
            }
            if (v > max_v[channel]) {
                max_v[channel] = v;
            }
        }
    }
    for (channel = 0; channel < 4; channel++) {
        int range = max_v[channel] - min_v[channel];
        if (range > best_range) {
            best_range = range;
            best_channel = channel;
        }
    }
    *out_channel = best_channel;
    return best_range;
}

/* Divide a caixa em duas no limite de valor de canal mais proximo da
 * mediana (nunca separa pixels com o mesmo valor no canal de corte,
 * o que evita gastar paleta fatiando duplicatas da mesma cor).
 * Pre-condicao: faixa > 0, logo existe ao menos um limite valido. */
static void split_box(uint32_t *data, mge_texquant_box *boxes,
                      int box_index, int *box_count, int channel)
{
    mge_texquant_box *box = &boxes[box_index];
    int half;
    int best_split = -1;
    int best_distance = INT_MAX;
    int i;

    sort_range(data, box->start, box->start + box->count, channel);
    half = box->count / 2;
    for (i = 1; i < box->count; i++) {
        int before = channel_value(data[box->start + i - 1], channel);
        int after = channel_value(data[box->start + i], channel);
        if (before != after) {
            int distance = i > half ? i - half : half - i;
            if (distance < best_distance) {
                best_distance = distance;
                best_split = i;
            }
        }
    }
    /* best_split sempre existe: faixa > 0 implica algum limite. */
    boxes[*box_count].start = box->start + best_split;
    boxes[*box_count].count = box->count - best_split;
    box->count = best_split;
    (*box_count)++;
}

/* Centroide arredondado da caixa; caixa uniforme devolve a cor exata. */
static uint32_t box_centroid(const uint32_t *data,
                             const mge_texquant_box *box)
{
    unsigned long long sum[4];
    uint32_t color = 0;
    int channel;
    int i;

    for (channel = 0; channel < 4; channel++) {
        sum[channel] = 0;
    }
    for (i = 0; i < box->count; i++) {
        uint32_t pixel = data[box->start + i];
        for (channel = 0; channel < 4; channel++) {
            sum[channel] += (unsigned long long)channel_value(pixel, channel);
        }
    }
    for (channel = 0; channel < 4; channel++) {
        unsigned long long avg =
            (sum[channel] + (unsigned long long)(box->count / 2)) /
            (unsigned long long)box->count;
        color |= (uint32_t)avg << (24 - 8 * channel);
    }
    return color;
}

static int nearest_index(const uint32_t *palette, int palette_used,
                         uint32_t color)
{
    int r = channel_value(color, 0);
    int g = channel_value(color, 1);
    int b = channel_value(color, 2);
    int a = channel_value(color, 3);
    int best = 0;
    int best_distance = INT_MAX;
    int i;

    for (i = 0; i < palette_used; i++) {
        int dr = r - channel_value(palette[i], 0);
        int dg = g - channel_value(palette[i], 1);
        int db = b - channel_value(palette[i], 2);
        int da = a - channel_value(palette[i], 3);
        int distance = dr * dr + dg * dg + db * db + da * da;
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
            if (distance == 0) {
                break;
            }
        }
    }
    return best;
}

int mge_texquant_quantize(const uint32_t *rgba, int width, int height,
                          int format,
                          uint32_t *palette, int palette_capacity,
                          uint8_t *packed, int packed_capacity,
                          uint32_t *scratch, int scratch_capacity,
                          mge_texquant_stats *stats)
{
    mge_texquant_box boxes[MGE_TEXQUANT_MAX_BOXES];
    mge_texquant_cache_entry cache[MGE_TEXQUANT_CACHE_SIZE];
    int palette_size;
    int pixels;
    int packed_size;
    int box_count;
    int palette_used;
    int x;
    int y;
    double abs_error_sum = 0.0;
    int max_abs_error = 0;

    if (rgba == NULL || palette == NULL || packed == NULL ||
        scratch == NULL) {
        return MGE_TEXQUANT_ERR_NULL;
    }
    if (!valid_format(format)) {
        return MGE_TEXQUANT_ERR_FORMAT;
    }
    pixels = pixel_count(format, width, height);
    if (pixels < 0) {
        return MGE_TEXQUANT_ERR_DIM;
    }
    palette_size = mge_texquant_palette_size(format);
    packed_size = mge_texquant_packed_size(format, width, height);
    if (palette_capacity < palette_size || packed_capacity < packed_size ||
        scratch_capacity < pixels) {
        return MGE_TEXQUANT_ERR_CAPACITY;
    }

    /* 1) Median-cut sobre a copia no scratch. */
    memcpy(scratch, rgba, (size_t)pixels * sizeof(uint32_t));
    boxes[0].start = 0;
    boxes[0].count = pixels;
    box_count = 1;
    while (box_count < palette_size) {
        int best_box = -1;
        int best_channel = 0;
        long long best_score = 0;
        int i;
        for (i = 0; i < box_count; i++) {
            int channel = 0;
            int range = box_range(scratch, &boxes[i], &channel);
            long long score;
            if (range == 0) {
                continue; /* caixa uniforme nao divide mais */
            }
            score = (long long)boxes[i].count * (long long)range;
            if (score > best_score) {
                best_score = score;
                best_box = i;
                best_channel = channel;
            }
        }
        if (best_box < 0) {
            break; /* todas uniformes: cores distintas <= paleta */
        }
        split_box(scratch, boxes, best_box, &box_count, best_channel);
    }

    /* 2) Paleta = centroides; resto zerado. */
    palette_used = box_count;
    {
        int i;
        for (i = 0; i < palette_size; i++) {
            palette[i] = i < palette_used
                             ? box_centroid(scratch, &boxes[i])
                             : 0u;
        }
    }

    /* 3) Mapeamento pixel -> indice mais proximo, com cache direto. */
    memset(cache, 0, sizeof(cache));
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            uint32_t color = rgba[y * width + x];
            unsigned int slot =
                ((color ^ (color >> 16)) * 2654435761u) >>
                (32 - 8); /* topo de 8 bits = slot em 256 */
            int index;
            int channel;

            if (cache[slot].valid && cache[slot].color == color) {
                index = cache[slot].index;
            } else {
                index = nearest_index(palette, palette_used, color);
                cache[slot].color = color;
                cache[slot].index = (uint8_t)index;
                cache[slot].valid = 1;
            }

            for (channel = 0; channel < 3; channel++) {
                int diff = channel_value(color, channel) -
                           channel_value(palette[index], channel);
                if (diff < 0) {
                    diff = -diff;
                }
                abs_error_sum += (double)diff;
                if (diff > max_abs_error) {
                    max_abs_error = diff;
                }
            }

            if (format == MGE_TEXQUANT_8BPP) {
                packed[y * width + x] = (uint8_t)index;
            } else if ((x & 1) == 0) {
                packed[y * (width / 2) + x / 2] = (uint8_t)index;
            } else {
                packed[y * (width / 2) + x / 2] |=
                    (uint8_t)(index << 4);
            }
        }
    }

    if (stats != NULL) {
        stats->palette_used = palette_used;
        stats->mean_abs_error =
            abs_error_sum / ((double)pixels * 3.0);
        stats->max_abs_error = max_abs_error;
    }
    return MGE_TEXQUANT_OK;
}

int mge_texquant_unpack_index(const uint8_t *packed, int format,
                              int width, int height, int x, int y)
{
    if (packed == NULL || pixel_count(format, width, height) < 0 ||
        x < 0 || x >= width || y < 0 || y >= height) {
        return -1;
    }
    if (format == MGE_TEXQUANT_8BPP) {
        return packed[y * width + x];
    }
    {
        uint8_t byte = packed[y * (width / 2) + x / 2];
        return (x & 1) == 0 ? (byte & 0x0F) : (byte >> 4);
    }
}
