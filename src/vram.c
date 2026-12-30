#include "mgeps2/vram.h"

#include <string.h>

void mge_vram_init(mge_vram *vram)
{
    memset(vram, 0, sizeof(*vram));
}

int mge_vram_allocate(mge_vram *vram, int owner_id, int bytes)
{
    int need = (bytes + MGE_VRAM_BLOCK_BYTES - 1) / MGE_VRAM_BLOCK_BYTES;
    int run = 0;
    int i, j;
    if (need <= 0) return -1;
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
    for (i = 0; i < MGE_VRAM_MAX_ALLOCS; i++) {
        if (vram->allocs[i].used && vram->allocs[i].owner_id == owner_id) {
            for (k = 0; k < vram->allocs[i].block_count; k++) {
                vram->blocks[vram->allocs[i].start_block + k] = 0;
            }
            vram->used_blocks -= vram->allocs[i].block_count;
            vram->allocs[i].used = 0;
        }
    }
}

int mge_vram_free_bytes(const mge_vram *vram)
{
    return (MGE_VRAM_BLOCKS - vram->used_blocks) * MGE_VRAM_BLOCK_BYTES;
}

int mge_vram_largest_free_bytes(const mge_vram *vram)
{
    int best = 0, run = 0, i;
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
