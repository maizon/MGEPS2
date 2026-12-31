#ifndef MGEPS2_SKINNING_H
#define MGEPS2_SKINNING_H
#include "mgeps2/math3d.h"
#include "mgeps2/camera.h"
/* Skinning p/ VU1 (conceito estudado, codigo proprio):
 * 2 ossos/vertice, max 15 ossos e 52 vertices por lote --
 * cabe na DMEM com double-buffer. O boneco atual usa pose
 * assada (sem pesos no asset); este modulo e o formato e o
 * planejador de lotes p/ quando o asset tiver pesos. */
#define MGE_SKIN_MAX_BONES_BATCH 15
#define MGE_SKIN_MAX_VERTS_BATCH 52
typedef struct { mge_vec3 pos; mge_vec3 normal;
    unsigned char bone[2]; unsigned char weight0; } mge_skin2_vertex;
typedef struct { int first_vertex; int vertex_count;
    int bone_count; unsigned char bones[MGE_SKIN_MAX_BONES_BATCH];
} mge_skin_batch;
/* Agrupa vertices consecutivos respeitando tetos; retorna
 * n lotes ou -1 se nao couber. bone local = indice no lote. */
int mge_skin_plan_batches(const mge_skin2_vertex *verts, int count,
                          mge_skin_batch *out, int out_cap);
/* Blend CPU de referencia (validacao do formato VU1). */
mge_vec3 mge_skin2_blend_pos(const mge_skin2_vertex *v,
                             const mge_mat4 *bone_mats);
#endif
