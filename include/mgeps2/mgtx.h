#ifndef MGEPS2_MGTX_H
#define MGEPS2_MGTX_H

#include <stddef.h>
#include <stdint.h>

/*
 * Parser/validador do formato proprio de textura .mgtx, versao 1.
 * Codigo original da MGEPS2; o lado host que grava o arquivo e o
 * tools/texture_tool.py, e este modulo e o lado C/PS2 que le.
 * Sem alocacao dinamica: a textura validada e uma vista (view) com
 * ponteiros para dentro do buffer do chamador, que precisa continuar
 * vivo enquanto a vista for usada. Todos os inteiros sao
 * little-endian, lidos byte a byte (sem depender de padding de
 * struct nem da ordem de bytes da maquina).
 *
 * Layout exato (offsets em bytes), identico ao texture_tool.py:
 *
 *   Header (32 bytes):
 *     0  char[4]  magic "MGTX"
 *     4  u16      versao do formato (MGE_MGTX_FORMAT_VERSION = 1)
 *     6  u16      tamanho do header (MGE_MGTX_HEADER_BYTES = 32)
 *     8  u32      largura em pixels (potencia de 2, 1..1024)
 *    12  u32      altura em pixels (potencia de 2, 1..1024)
 *    16  u32      formato: 0 = 4bpp, 1 = 8bpp, 2 = rgba32
 *    20  u32      palette_count (0 no rgba32; 1..16 no 4bpp;
 *                 1..256 no 8bpp)
 *    24  u32      total_bytes (tamanho do arquivo inteiro)
 *    28  u32      checksum FNV-1a 32 bits de TODO o arquivo, com
 *                 estes 4 bytes tratados como zero no calculo
 *
 *   Payload, nesta ordem, sem padding entre secoes:
 *    32  paleta: palette_count entradas RGBA de 4 bytes (alfa = 255;
 *                a versao 1 e opaca), ausente no rgba32
 *        pixels, linha a linha, de cima para baixo:
 *          - 4bpp: 2 pixels por byte, o primeiro no nibble baixo e o
 *            segundo no nibble alto; se largura*altura for impar, o
 *            ultimo nibble alto e preenchimento e vale 0;
 *          - 8bpp: 1 byte de indice de paleta por pixel;
 *          - rgba32: 4 bytes RGBA por pixel (alfa = 255).
 *
 * total_bytes = 32 + palette_count*4 + bytes dos pixels, onde os
 * bytes dos pixels sao teto(largura*altura/2) no 4bpp,
 * largura*altura no 8bpp e largura*altura*4 no rgba32.
 *
 * Largura e altura precisam ser potencia de 2 (1..1024): o GS
 * endereca textura por deslocamento de bits e o wrap/repeat so e
 * limpo assim; dimensao fora disso e rejeitada, nunca redimensionada
 * nem preenchida em silencio (mesma decisao do texture_tool.py).
 *
 * Validacao total na leitura: magic, versao, header, dimensoes,
 * formato, faixa da paleta, total_bytes contra as secoes, buffer
 * truncado ou com lixo depois, checksum, alfa da paleta e dos
 * pixels rgba32, indices dentro da paleta e nibble de
 * preenchimento do 4bpp. Em qualquer erro, a struct de saida nao e
 * tocada.
 */

#define MGE_MGTX_MAGIC_0 'M'
#define MGE_MGTX_MAGIC_1 'G'
#define MGE_MGTX_MAGIC_2 'T'
#define MGE_MGTX_MAGIC_3 'X'
#define MGE_MGTX_FORMAT_VERSION 1
#define MGE_MGTX_HEADER_BYTES 32u
#define MGE_MGTX_MAX_DIMENSION 1024u
#define MGE_MGTX_PALETTE_ENTRY_BYTES 4u
#define MGE_MGTX_PALETTE_MAX_4BPP 16u
#define MGE_MGTX_PALETTE_MAX_8BPP 256u

/* Codigos de formato gravados no header (offset 16). */
typedef enum {
    MGE_MGTX_FORMAT_4BPP = 0,
    MGE_MGTX_FORMAT_8BPP = 1,
    MGE_MGTX_FORMAT_RGBA32 = 2
} mge_mgtx_format;

typedef enum {
    MGE_MGTX_OK = 0,
    MGE_MGTX_ERR_NULL = 1,       /* ponteiro nulo onde nao pode */
    MGE_MGTX_ERR_MAGIC = 2,      /* magic errado: nao e um .mgtx */
    MGE_MGTX_ERR_VERSION = 3,    /* versao/header de outro formato */
    MGE_MGTX_ERR_TRUNCATED = 4,  /* buffer menor que o declarado */
    MGE_MGTX_ERR_SIZE = 5,       /* total_bytes nao bate / lixo depois */
    MGE_MGTX_ERR_CHECKSUM = 6,   /* conteudo corrompido */
    MGE_MGTX_ERR_DIMENSION = 7,  /* dimensao fora de 1..1024 ou NPOT */
    MGE_MGTX_ERR_FORMAT = 8,     /* codigo de formato desconhecido */
    MGE_MGTX_ERR_PALETTE = 9,    /* palette_count fora da faixa */
    MGE_MGTX_ERR_DATA = 10,      /* indice fora da paleta, alfa != 255
                                    ou nibble de preenchimento != 0 */
    MGE_MGTX_ERR_CAPACITY = 11   /* buffer do chamador pequeno demais */
} mge_mgtx_status;

/*
 * Vista zero-copy da textura validada. `palette` e `pixels` apontam
 * para dentro do buffer passado ao parse (paleta NULL no rgba32);
 * nada e copiado nem alocado. O buffer precisa viver enquanto a
 * vista for usada e nao deve ser alterado por baixo dela.
 */
typedef struct {
    uint32_t width;
    uint32_t height;
    mge_mgtx_format format;
    uint32_t palette_count;
    uint32_t total_bytes;      /* tamanho do arquivo inteiro */
    uint32_t checksum;         /* checksum gravado (ja conferido) */
    uint32_t pixel_data_bytes; /* so os pixels, sem paleta/header */
    uint32_t vram_bytes;       /* paleta + pixels (sem o header) */
    const uint8_t *palette;    /* palette_count entradas RGBA, ou NULL */
    const uint8_t *pixels;     /* indices (4/8bpp) ou RGBA (rgba32) */
} mge_mgtx_texture;

/* FNV-1a 32 bits sobre um buffer qualquer (mesmo do texture_tool.py
 * e do chunk_io). NULL devolve 0. */
uint32_t mge_mgtx_checksum(const void *data, size_t size);

/* Bits por pixel do formato (4, 8 ou 32), ou 0 se desconhecido. */
uint32_t mge_mgtx_bits_per_pixel(mge_mgtx_format format);

/*
 * total_bytes esperado para dimensoes/formato/paleta dados, com a
 * mesma validacao do parse (dimensoes potencia de 2 em 1..1024,
 * formato conhecido, palette_count na faixa). MGE_MGTX_OK e
 * *out_bytes preenchido, ou erro (e *out_bytes zerado).
 */
mge_mgtx_status mge_mgtx_expected_total_bytes(uint32_t width,
                                              uint32_t height,
                                              mge_mgtx_format format,
                                              uint32_t palette_count,
                                              uint32_t *out_bytes);

/*
 * Valida o .mgtx inteiro e preenche a vista (ver layout acima). O
 * buffer precisa ter exatamente total_bytes: menor e truncado, maior
 * e tamanho errado. Em erro, *out nao e tocado.
 */
mge_mgtx_status mge_mgtx_parse(const uint8_t *data, size_t size,
                               mge_mgtx_texture *out);

/*
 * Indice de paleta do pixel (x, y) nos formatos indexados (4bpp:
 * nibble baixo = pixel par na ordem de leitura). Retorna -1 se a
 * textura for rgba32, se (x, y) sair da imagem ou se a vista for
 * invalida.
 */
int mge_mgtx_pixel_index(const mge_mgtx_texture *texture,
                         uint32_t x, uint32_t y);

/*
 * Cor RGBA do pixel (x, y) em out_rgba[4] (R, G, B, A; alfa 255 na
 * versao 1), resolvendo a paleta nos formatos indexados. Em erro
 * (coordenada fora, vista invalida, indice fora da paleta),
 * out_rgba nao e tocado.
 */
mge_mgtx_status mge_mgtx_pixel_rgba(const mge_mgtx_texture *texture,
                                    uint32_t x, uint32_t y,
                                    uint8_t out_rgba[4]);

/*
 * Expande a linha y inteira para RGBA contiguo: width*4 bytes em
 * out_rgba, que precisa ter out_capacity >= width*4. A linha e
 * conferida antes de escrever: em erro, out_rgba nao e tocado.
 */
mge_mgtx_status mge_mgtx_expand_row(const mge_mgtx_texture *texture,
                                    uint32_t y,
                                    uint8_t *out_rgba,
                                    size_t out_capacity);

/* Texto curto do erro, para log. Nunca retorna NULL. */
const char *mge_mgtx_status_text(mge_mgtx_status status);

#endif
