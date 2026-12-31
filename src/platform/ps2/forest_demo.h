/* Cena LOW POLY FOREST (mapa do Maicon, FBX assado offline
 * por tools/forest_bake.py em forest_baked.h).
 *
 * Substitui o terreno/mapa anterior inteiro: chao com relevo,
 * lago, casa, poco, barris (estatico em celulas de 12 m com
 * culling) + 258 instancias de arvore/pinheiro com 2 LODs.
 * Mantem a interface que o main.c ja usava da demo anterior
 * (rm_height/rm_collide/emit_real_map/spawn) para nao mexer
 * em fisica, camera, menu e sombras: so o mundo trocou.
 *
 * Mundo: ~94x96 m, spawn ao sul da casa olhando p/ norte
 * (casa, poco e a floresta no quadro; norte era montanha+
 * pinheiro na camera). Emissao perto->longe: se o coletor
 * VU1 lotar, some o fundo no fog, nunca o primeiro plano. */
#include "forest_baked.h"
#include "forest_subcells.h"

#define RM_DEMO_SPAWN_X (-12.0f)
#define RM_DEMO_SPAWN_Z (-12.0f)

static int cfg_real_map = 1; /* floresta sempre ligada */

static float rm_height(float x, float z)
{
    /* Grade assada do chao (97x97, passo 1 m): bilinear. */
    float fx = x + 48.0f, fz = z + 48.0f;
    int ix, iz;
    float tx, tz, h00, h10, h01, h11;
    if (fx < 0.0f) fx = 0.0f;
    if (fx > 95.99f) fx = 95.99f;
    if (fz < 0.0f) fz = 0.0f;
    if (fz > 95.99f) fz = 95.99f;
    ix = (int)fx;
    iz = (int)fz;
    tx = fx - ix;
    tz = fz - iz;
    h00 = forest_height[iz][ix] * 0.01f;
    h10 = forest_height[iz][ix + 1] * 0.01f;
    h01 = forest_height[iz + 1][ix] * 0.01f;
    h11 = forest_height[iz + 1][ix + 1] * 0.01f;
    return (h00 + (h10 - h00) * tx) * (1.0f - tz) +
           (h01 + (h11 - h01) * tx) * tz;
}

static float rm_shadow_receiver_y(float x, float z, void *ctx)
{
    (void)ctx;
    return rm_height(x, z) + 0.03f;
}

/* Colisao XZ: troncos (instancias), casa, poco e barris.
 * Empurra para fora no plano; altura continua rm_height. */
static void rm_collide(mge_vec3 *pos, float radius)
{
    int i;
    /* Casa (AABB do FBX) e poco: caixas. */
    static const float boxes[2][4] = {
        { -6.66f, -27.85f, 2.43f, -18.79f },  /* casa */
        { -12.75f, -16.48f, -8.86f, -13.56f } /* poco */
    };
    for (i = 0; i < 2; i++) {
        float x0 = boxes[i][0] - radius, z0 = boxes[i][1] - radius;
        float x1 = boxes[i][2] + radius, z1 = boxes[i][3] + radius;
        if (pos->x > x0 && pos->x < x1 && pos->z > z0 && pos->z < z1) {
            float dl = pos->x - x0, dr = x1 - pos->x;
            float dn = pos->z - z0, df = z1 - pos->z;
            float m = dl;
            if (dr < m) m = dr;
            if (dn < m) m = dn;
            if (df < m) m = df;
            if (m == dl) pos->x = x0;
            else if (m == dr) pos->x = x1;
            else if (m == dn) pos->z = z0;
            else pos->z = z1;
        }
    }
    for (i = 0; i < FOREST_INSTANCES; i++) {
        float tx = forest_inst[i][1] * 0.01f;
        float tz = forest_inst[i][3] * 0.01f;
        float dx = pos->x - tx, dz = pos->z - tz;
        float rr = radius + 0.32f;
        float d2 = dx * dx + dz * dz;
        if (d2 < rr * rr && d2 > 0.0001f) {
            float d = sqrtf(d2);
            /* So bloqueia perto da altura do tronco: quem esta
             * na montanha acima/abaixo nao bate em arvore longe
             * no Y. */
            float ty = forest_inst[i][2] * 0.01f;
            if (pos->y > ty - 1.0f && pos->y < ty + 4.0f) {
                pos->x = tx + dx / d * rr;
                pos->z = tz + dz / d * rr;
            }
        }
    }
    if (pos->x < -45.0f) pos->x = -45.0f;
    if (pos->x > 45.0f) pos->x = 45.0f;
    if (pos->z < -45.0f) pos->z = -45.0f;
    if (pos->z > 45.0f) pos->z = 45.0f;
}


static void forest_emit_static(batch_t *b, const mge_mat4 *vp,
                               mge_vec3 cam)
{
    /* Fase 2 EE x VU: subcelulas XZ 4 m com esfera real
     * (forest_subcells.h). Subcelula inteira no frustum usa
     * skip-guard: tris vao crus ao VU1 sem vu0_clip3 por
     * triangulo no EE. Cortada pela borda: guarda completa
     * por triangulo, como antes (ADC nunca mata pedaco). */
    int cell, j, k, pass;
    batch_trusted = 1;
    for (pass = 0; pass < 2; pass++)
    for (cell = 0; cell < FOREST_SUBCELLS; cell++) {
        const short *meta = forest_sub_meta[cell];
        float cx = meta[2] * 0.01f;
        float cy = meta[3] * 0.01f;
        float cz = meta[4] * 0.01f;
        float radius = meta[5] * 0.01f;
        float dx = cx - cam.x, dz = cz - cam.z;
        float d2 = dx * dx + dz * dz;
        int start, count, sg;
        if (d2 > 105.0f * 105.0f) continue;
        if ((pass == 0) != (d2 < 48.0f * 48.0f)) continue;
        if (!box_visible(cx, cy, cz, radius, radius, radius))
            continue;
        start = meta[0];
        count = meta[1];
        /* Estatico residente REVERTIDO 13:07: fotos do Maicon
         * (lago em lascas) + lab divergente em angulos que a
         * captura curta nao pegou. Terreno/agua voltam ao
         * caminho do marco (subcelula + skip-guard + coletor
         * formato VU); residente so reentra provado no angulo
         * do lago em movimento. */
        /* Lote2 fase2: skip-guard por AABB exata contra os
         * planos da guarda EE (aabb_skip_guard_begin). A esfera
         * no frustum quebrou o lago (13:10); a AABB testa o
         * predicado real da guarda no pior canto, entao o
         * conjunto pulado e subconjunto do aceito por
         * triangulo. Celula cortada: guarda completa. */
        sg = aabb_skip_guard_begin(forest_sub_aabb[cell], vp);
        for (j = start; j < start + count; j++) {
            int i = forest_sub_index[j];
            emit_vertex tri[3];
            /* Backface culling: winding do bake e consistente
             * com a normal flat (5820/5822 tris conferidos
             * offline); face de costas nao emite, nao paga
             * guarda VU0, nao vai ao VU1 nem rasteriza. */
            {
                const short *p0 = forest_static_pos[i * 3];
                float nx = forest_static_nor[i][0];
                float ny = forest_static_nor[i][1];
                float nz = forest_static_nor[i][2];
                if (nx * (cam.x - p0[0] * 0.01f) +
                    ny * (cam.y - p0[1] * 0.01f) +
                    nz * (cam.z - p0[2] * 0.01f) <= 0.0f)
                    continue;
            }
            for (k = 0; k < 3; k++) {
                const short *p = forest_static_pos[i * 3 + k];
                tri[k] = evn(p[0] * 0.01f, p[1] * 0.01f, p[2] * 0.01f,
                             0, 0,
                             forest_static_col[i][0],
                             forest_static_col[i][1],
                             forest_static_col[i][2],
                             forest_static_nor[i][0] * (1.0f / 127.0f),
                             forest_static_nor[i][1] * (1.0f / 127.0f),
                             forest_static_nor[i][2] * (1.0f / 127.0f),
                             1.0f);
            }
            batch_triangle(b, vp, cam, tri);
        }
        skip_guard_end(sg);
    }
}

static void forest_emit_instances(batch_t *b, batch_t *b_alpha,
                                  const mge_mat4 *vp, mge_vec3 cam)
{
    int i, t, k, pass;
    batch_trusted = 1;
    for (pass = 0; pass < 2; pass++)
    for (i = 0; i < FOREST_INSTANCES; i++) {
        int type = forest_inst[i][0];
        float x = forest_inst[i][1] * 0.01f;
        float y = forest_inst[i][2] * 0.01f;
        float z = forest_inst[i][3] * 0.01f;
        float dx = x - cam.x, dz = z - cam.z;
        float d2 = dx * dx + dz * dz;
        float yaw, cs, sn, scale;
        const short (*pos)[3];
        const signed char (*nor)[3];
        const unsigned char (*col)[3];
        int tris, sg;
        if (d2 > 80.0f * 80.0f) continue;
        if ((pass == 0) != (d2 < 30.0f * 30.0f)) continue;
        if (!box_visible(x, y + 3.0f, z, 3.2f, 3.6f, 3.2f)) continue;
        /* Yaw e fixo por instancia: cos/sin 1x, nao por frame. */
        {
            static float cs_cache[FOREST_INSTANCES];
            static float sn_cache[FOREST_INSTANCES];
            static unsigned char cs_ready[FOREST_INSTANCES];
            if (!cs_ready[i]) {
                yaw = forest_inst[i][4] * (3.14159265f / 1800.0f);
                cs_cache[i] = cosf(yaw);
                sn_cache[i] = sinf(yaw);
                cs_ready[i] = 1;
            }
            cs = cs_cache[i];
            sn = sn_cache[i];
        }
        if (type == 0) { /* arvore: escala ja assada no local */
            scale = 1.0f;
            if (d2 < 22.0f * 22.0f) {
                pos = forest_tree_lod0_pos;
                nor = forest_tree_lod0_nor;
                col = forest_tree_lod0_col;
                tris = FOREST_TREE_LOD0_TRIS;
            } else {
                pos = forest_tree_lod1_pos;
                nor = forest_tree_lod1_nor;
                col = forest_tree_lod1_col;
                tris = FOREST_TREE_LOD1_TRIS;
            }
        } else { /* pinheiro: escala por instancia */
            scale = forest_inst[i][5] * 0.001f;
            if (d2 < 22.0f * 22.0f) {
                pos = forest_pine_lod0_pos;
                nor = forest_pine_lod0_nor;
                col = forest_pine_lod0_col;
                tris = FOREST_PINE_LOD0_TRIS;
            } else {
                pos = forest_pine_lod1_pos;
                nor = forest_pine_lod1_nor;
                col = forest_pine_lod1_col;
                tris = FOREST_PINE_LOD1_TRIS;
            }
        }
        /* Instancia residente (modelo VU1) REVERTIDA 12:58:
         * quebrava fundo/terreno nas cenas do lago (lab MAE
         * 5-14, fotos do Maicon) -- sem quebrar manda. Estatico
         * residente limpo fica; instancia volta quando o
         * caminho modelo/list provar equivalencia. */
        /* Esfera precisa CONTER a arvore (canto do LOD0 a
         * 4,53 m do centro): raio 3,9 deixava tri de borda ir
         * cru ao VU1 e o ADC matar o tri inteiro. */
        sg = skip_guard_begin(x, y + 3.0f, z,
                              type == 0 ? 4.6f : 3.9f, cam);
        for (t = 0; t < tris; t++) {
            emit_vertex tri[3];
            float nx = nor[t][0] * (1.0f / 127.0f);
            float ny = nor[t][1] * (1.0f / 127.0f);
            float nz = nor[t][2] * (1.0f / 127.0f);
            float wnx = nx * cs + nz * sn;
            float wnz = -nx * sn + nz * cs;
            /* Backface ANTES de montar os 3 evn: ~40% dos tris
             * de instancia nao pagam mais a montagem no EE. */
            {
                const short *p0 = pos[t * 3];
                float lx = p0[0] * 0.001f * scale;
                float lz = p0[2] * 0.001f * scale;
                if (wnx * (cam.x - (x + lx * cs + lz * sn)) +
                    ny * (cam.y - (y + p0[1] * 0.001f * scale)) +
                    wnz * (cam.z - (z - lx * sn + lz * cs)) <= 0.0f)
                    continue;
            }
            for (k = 0; k < 3; k++) {
                const short *p = pos[t * 3 + k];
                float lx = p[0] * 0.001f * scale;
                float ly = p[1] * 0.001f * scale;
                float lz = p[2] * 0.001f * scale;
                tri[k] = evn(x + lx * cs + lz * sn, y + ly,
                             z - lx * sn + lz * cs, 0, 0,
                             col[t][0], col[t][1], col[t][2],
                             wnx, ny, wnz, 1.0f);
            }
            batch_triangle(b, vp, cam, tri);
        }
        skip_guard_end(sg);
        /* Sombra de contato da arvore (ancora no chao; sem ela
         * a floresta flutua). So perto (<24 m, fade 20-30):
         * nucleo DATE + penumbra no VU1 alpha, receptor segue
         * o relevo. Alpha teto baixo: copa vizinha nao empilha
         * ate preto. */
        if (b_alpha && d2 < 24.0f * 24.0f) {
            float r = type == 0 ? 1.9f : 0.30f * scale;
            emit_contact_shadow_ex(
                b_alpha, vp, cam, x, 0.04f, z,
                mge_vec3_make(1.0f, 0, 0), mge_vec3_make(0, 0, 1.0f),
                r, r, 64, type == 0 ? 3.0f : 0.45f * scale,
                20.0f, 30.0f, rm_shadow_receiver_y, NULL);
        }
    }
}

/* Mesma assinatura da demo anterior: mundo inteiro no batch
 * flat (cor chapada, sem textura -- o mapa nao tem textura). */
static void emit_real_map(batch_t *b_ground, batch_t *b_road,
                          batch_t *b_build, batch_t *b_flat,
                          batch_t *b_alpha, const mge_mat4 *vp,
                          mge_vec3 cam, float elapsed)
{
    (void)b_ground;
    (void)b_road;
    (void)b_build;
    (void)elapsed;
    forest_emit_static(b_flat, vp, cam);
    forest_emit_instances(b_flat, b_alpha, vp, cam);
    batch_trusted = 0;
    /* Sombra da casa e do poco: elipses fixas ancorando os
     * volumes grandes (antes flutuavam sem sombra nenhuma). */
    if (b_alpha) {
        emit_contact_shadow_ex(
            b_alpha, vp, cam, -2.1f, 0.04f, -23.3f,
            mge_vec3_make(1.0f, 0, 0), mge_vec3_make(0, 0, 1.0f),
            5.2f, 5.2f, 56, 4.0f, 34.0f, 52.0f,
            rm_shadow_receiver_y, NULL);
        emit_contact_shadow_ex(
            b_alpha, vp, cam, -10.8f, 0.04f, -15.0f,
            mge_vec3_make(1.0f, 0, 0), mge_vec3_make(0, 0, 1.0f),
            2.4f, 1.9f, 64, 1.6f, 26.0f, 40.0f,
            rm_shadow_receiver_y, NULL);
    }
}
