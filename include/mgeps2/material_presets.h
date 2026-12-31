#ifndef MGEPS2_MATERIAL_PRESETS_H
#define MGEPS2_MATERIAL_PRESETS_H
#include "mesh.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
    MGE_PRESET_ASPHALT=0, MGE_PRESET_CONCRETE, MGE_PRESET_DIRT,
    MGE_PRESET_GRASS, MGE_PRESET_ROCK, MGE_PRESET_SAND,
    MGE_PRESET_WOOD, MGE_PRESET_METAL, MGE_PRESET_GLASS,
    MGE_PRESET_WATER, MGE_PRESET_FOLIAGE, MGE_PRESET_CAR_PAINT,
    MGE_PRESET_COUNT
} mge_material_preset;
typedef struct {
    float detail_scale;   /* repeticoes/m da textura de detalhe */
    float macro_scale;    /* repeticoes/m da variacao macro */
    unsigned char detail_strength; /* 0..128 em torno do neutro GS */
    unsigned char macro_strength;
    unsigned char dirt_strength;
} mge_surface_params;
int mge_material_preset_get(mge_material_preset preset, int texture_id,
                            mge_material *out, mge_surface_params *surface);
/* Variacao deterministica barata p/ vertex color: retorno -128..127.
 * Mesma entrada = mesma saida (sem cintilacao entre frames/chunks). */
int mge_surface_macro_variation(float world_x, float world_z, float scale);
int mge_surface_dirt(float world_y, float slope, float world_x, float world_z);
#ifdef __cplusplus
}
#endif
#endif
