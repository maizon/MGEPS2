#ifndef MGEPS2_VRAM_H
#define MGEPS2_VRAM_H

/* Orcamento da VRAM de 4 MB do GS: blocos de 8 KB, alocacao first-fit
 * com relatorio de fragmentacao. O conversor usa o mesmo calculo para
 * avisar antes de gerar um chunk que nao cabe. */

#define MGE_VRAM_TOTAL_BYTES (4 * 1024 * 1024)
#define MGE_VRAM_BLOCK_BYTES (8 * 1024)
#define MGE_VRAM_BLOCKS (MGE_VRAM_TOTAL_BYTES / MGE_VRAM_BLOCK_BYTES)
#define MGE_VRAM_MAX_ALLOCS 128

typedef struct {
    int owner_id;
    int start_block;
    int block_count;
    int used;
} mge_vram_alloc;

typedef struct {
    unsigned char blocks[MGE_VRAM_BLOCKS];
    mge_vram_alloc allocs[MGE_VRAM_MAX_ALLOCS];
    int used_blocks;
    int peak_blocks;
} mge_vram;

void mge_vram_init(mge_vram *vram);
/* Retorna o bloco inicial ou -1 se nao couber. */
int mge_vram_allocate(mge_vram *vram, int owner_id, int bytes);
void mge_vram_free(mge_vram *vram, int owner_id);
int mge_vram_free_bytes(const mge_vram *vram);
int mge_vram_largest_free_bytes(const mge_vram *vram);

#endif
