#include "mgeps2/vram.h"

#include <string.h>

void mge_vram_init(mge_vram *vram)
{
    if (vram == NULL) {
        return;
    }
    memset(vram, 0, sizeof(*vram));
}

int mge_vram_allocate(mge_vram *vram, int owner_id, int bytes)
{
    int need;
    int run = 0;
    int i, j;
    /*
     * Validar antes de qualquer conta: (bytes + BLOCK - 1) com
     * bytes perto de INT_MAX estoura int (UB) antes de a checagem
     * de need ver o resultado. bytes valido esta em
     * 1..MGE_VRAM_TOTAL_BYTES, entao (bytes - 1) / BLOCK + 1
     * nunca estoura.
     */
    if (vram == NULL || bytes <= 0 || bytes > MGE_VRAM_TOTAL_BYTES) {
        return -1;
    }
    need = (bytes - 1) / MGE_VRAM_BLOCK_BYTES + 1;
    for (i = 0; i < MGE_VRAM_BLOCKS; i++) {
        if (!vram->blocks[i]) {
            run++;
            if (run == need) {
                int start = i - need + 1;
                for (j = 0; j < MGE_VRAM_MAX_ALLOCS; j++) {
                    if (!vram->allocs[j].used) {
                        int k;
                        for (k = start; k < start + need; k++) vram->blocks[k] = 1;
                        vram->allocs[j].owner_id = owner_id;
                        vram->allocs[j].start_block = start;
                        vram->allocs[j].block_count = need;
                        vram->allocs[j].used = 1;
                        /* used_blocks corrompido nao estoura na soma. */
                        if (vram->used_blocks < 0) {
                            vram->used_blocks = 0;
                        }
                        if (vram->used_blocks > MGE_VRAM_BLOCKS - need) {
                            vram->used_blocks = MGE_VRAM_BLOCKS - need;
                        }
                        vram->used_blocks += need;
                        if (vram->used_blocks > vram->peak_blocks) {
                            vram->peak_blocks = vram->used_blocks;
                        }
                        return start;
                    }
                }
                return -1;
            }
        } else {
            run = 0;
        }
    }
    return -1;
}

void mge_vram_free(mge_vram *vram, int owner_id)
{
    int i, k;
    if (vram == NULL) {
        return;
    }
    for (i = 0; i < MGE_VRAM_MAX_ALLOCS; i++) {
        if (vram->allocs[i].used && vram->allocs[i].owner_id == owner_id) {
            /*
             * Recorta o registro para dentro de blocks[] antes de
             * limpar: start_block/block_count corrompidos nao podem
             * escrever fora do array. Num registro legitimo o
             * recorte nao muda nada.
             */
            int start = vram->allocs[i].start_block;
            int count = vram->allocs[i].block_count;
            if (count < 0) {
                count = 0;
            }
            if (start < 0) {
                count += start;
                start = 0;
                if (count < 0) {
                    count = 0;
                }
            }
            if (start > MGE_VRAM_BLOCKS) {
                start = MGE_VRAM_BLOCKS;
            }
            if (count > MGE_VRAM_BLOCKS - start) {
                count = MGE_VRAM_BLOCKS - start;
            }
            for (k = 0; k < count; k++) {
                vram->blocks[start + k] = 0;
            }
            vram->used_blocks -= count;
            if (vram->used_blocks < 0) {
                vram->used_blocks = 0;
            }
            if (vram->used_blocks > MGE_VRAM_BLOCKS) {
                vram->used_blocks = MGE_VRAM_BLOCKS;
            }
            vram->allocs[i].used = 0;
        }
    }
}

int mge_vram_free_bytes(const mge_vram *vram)
{
    int used;
    if (vram == NULL) {
        return 0;
    }
    /* used_blocks corrompido nao vira total absurdo nem negativo. */
    used = vram->used_blocks;
    if (used < 0) {
        used = 0;
    }
    if (used > MGE_VRAM_BLOCKS) {
        used = MGE_VRAM_BLOCKS;
    }
    return (MGE_VRAM_BLOCKS - used) * MGE_VRAM_BLOCK_BYTES;
}

int mge_vram_largest_free_bytes(const mge_vram *vram)
{
    int best = 0, run = 0, i;
    if (vram == NULL) {
        return 0;
    }
    for (i = 0; i < MGE_VRAM_BLOCKS; i++) {
        if (!vram->blocks[i]) {
            run++;
            if (run > best) best = run;
        } else {
            run = 0;
        }
    }
    return best * MGE_VRAM_BLOCK_BYTES;
}
