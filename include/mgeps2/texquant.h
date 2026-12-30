#ifndef MGEPS2_TEXQUANT_H
#define MGEPS2_TEXQUANT_H

#include <stdint.h>

/* Quantizacao de textura RGBA32 para indexado 4bpp/8bpp (CLUT do GS).
 *
 * Formato do pixel de entrada e da paleta: uint32_t 0xRRGGBBAA.
 * A paleta sai no mesmo formato, pronta para virar CLUT (o chamador
 * converte o alfa para a escala do GS se precisar; aqui alfa 255 e
 * opaco).
 *
 * Algoritmo (original, sem alocacao dinamica):
 *   1. Median-cut deterministico sobre os pixels: comeca com uma caixa
 *      contendo a imagem inteira e divide repetidamente a caixa de maior
 *      pontuacao (populacao x maior faixa de canal RGBA) pelo canal de
 *      maior faixa, no limite de cor mais proximo da mediana. Empates
 *      sempre resolvem para o menor indice de caixa/canal, entao a mesma
 *      entrada gera sempre a mesma paleta e os mesmos indices.
 *   2. Cada cor da paleta e o centroide (media arredondada de R, G, B e
 *      A) dos pixels da sua caixa.
 *   3. Cada pixel e mapeado para a cor de paleta mais proxima por
 *      distancia quadratica RGBA (o termo do alfa evita fundir, por
 *      exemplo, transparente (0,0,0,0) com preto opaco (0,0,0,255),
 *      que so no RGB seriam identicos). Um cache direto pequeno
 *      acelera imagens com cores repetidas. Sem dithering.
 *
 * Erro esperado:
 *   - Se o numero de cores distintas for <= tamanho da paleta, o erro e
 *     ZERO: as divisoes continuam ate cada caixa ser uniforme e o
 *     centroide de caixa uniforme e a cor exata.
 *   - Acima disso nao ha garantia teorica pequena (o pior caso depende
 *     da distribuicao de cores), mas em imagem suave (gradiente) o erro
 *     medio por canal fica em poucos niveis em 8bpp; os testes medem e
 *     imprimem o erro real de um gradiente 128x128 nos dois formatos.
 *   - O arredondamento do centroide contribui no maximo 0,5 nivel por
 *     canal.
 *
 * Buffers sao todos do chamador: paleta, indices empacotados e um
 * scratch de uint32_t com capacidade >= width*height (area de trabalho
 * do median-cut; o conteudo sai destruido). Nada e alocado aqui dentro
 * alem de arrays fixos pequenos na pilha.
 */

#define MGE_TEXQUANT_PALETTE_4BPP 16
#define MGE_TEXQUANT_PALETTE_8BPP 256
/* Bytes por entrada da CLUT em VRAM (RGBA32). */
#define MGE_TEXQUANT_CLUT_ENTRY_BYTES 4

typedef enum {
    MGE_TEXQUANT_4BPP = 4,
    MGE_TEXQUANT_8BPP = 8
} mge_texquant_format;

typedef enum {
    MGE_TEXQUANT_OK = 0,
    MGE_TEXQUANT_ERR_NULL = -1,     /* ponteiro obrigatorio NULL */
    MGE_TEXQUANT_ERR_FORMAT = -2,   /* formato diferente de 4/8bpp */
    MGE_TEXQUANT_ERR_DIM = -3,      /* dimensao invalida (<=0, overflow
                                       ou largura impar em 4bpp) */
    MGE_TEXQUANT_ERR_CAPACITY = -4  /* buffer do chamador pequeno */
} mge_texquant_status;

typedef struct {
    int palette_used;      /* cores realmente usadas (<= tamanho da paleta) */
    double mean_abs_error; /* erro medio absoluto por canal RGB, 0..255 */
    int max_abs_error;     /* maior erro absoluto de canal RGB, 0..255 */
} mge_texquant_stats;

/* Numero de cores da paleta do formato (16 ou 256), ou -1 se invalido. */
int mge_texquant_palette_size(int format);

/* Bytes dos indices empacotados para width x height, ou -1 se o formato
 * ou as dimensoes forem invalidos. 4bpp: (width/2)*height, exige width
 * par (nibble baixo = pixel de x par, nibble alto = pixel de x impar,
 * linha a linha sem padding). 8bpp: width*height. */
int mge_texquant_packed_size(int format, int width, int height);

/* Estimativa de bytes em VRAM: indices empacotados + CLUT completa do
 * formato (16 ou 256 entradas de 4 bytes). Nao inclui alinhamento de
 * pagina/bloco do GS nem swizzle; e o piso linear para orcamento.
 * Retorna -1 se formato/dimensoes invalidos. */
int mge_texquant_vram_bytes(int format, int width, int height);

/* Quantiza rgba (width*height pixels 0xRRGGBBAA).
 *   palette:          recebe palette_size(format) entradas; as nao usadas
 *                     (palette_used em diante) saem zeradas.
 *   packed:           recebe os indices empacotados (ver packed_size).
 *   scratch:          area de trabalho, capacidade >= width*height.
 *   stats:            opcional, pode ser NULL.
 * Capacidades sao em elementos (palette/scratch) e bytes (packed).
 * Retorna MGE_TEXQUANT_OK ou um codigo de erro; em erro nada e escrito
 * de forma confiavel (validacao acontece antes de qualquer escrita). */
int mge_texquant_quantize(const uint32_t *rgba, int width, int height,
                          int format,
                          uint32_t *palette, int palette_capacity,
                          uint8_t *packed, int packed_capacity,
                          uint32_t *scratch, int scratch_capacity,
                          mge_texquant_stats *stats);

/* Le o indice do pixel (x, y) de um buffer empacotado, ou -1 se algum
 * argumento for invalido. Util para depuracao e testes. */
int mge_texquant_unpack_index(const uint8_t *packed, int format,
                              int width, int height, int x, int y);

#endif
