/* Cena demonstrativa de mapa REAL (missao suprema realista).
 *
 * Separacao modular:
 *  - ENGINE: main.c/src (batch VU1, fisica, menu) -- intocada aqui.
 *  - PIPELINE: tools/osm_map_bake.py (PC) assa geografia real.
 *  - ASSETS: assets/realmap/ (OSM ODbL + DEM SRTM + atribuicao).
 *  - DEMO (este arquivo): consome crato_baked.h e emite a cena nos
 *    coletores VU1 existentes. Baseline procedural continua no menu
 *    (GRAFICOS > MAPA REAL), nada foi apagado.
 *
 * Mundo: centro de Crato-CE (Praca Francisco Sa, Largo Julio
 * Saraiva, antiga estacao), 247 predios reais extrudados, ruas
 * reais como ribbons sobre o relevo SRTM, pracas com vegetacao.
 * Altura de predio sem tag no OSM e plausivel deterministica
 * (pipeline documenta), nao medicao.
 */
#include "crato_baked.h"
/* spawn ao norte da praca olhando p/ sul: praca + cidade real
 * (predios ficam ao sul, 45m+; norte e vazio no recorte OSM) */
#define RM_DEMO_SPAWN_X (RM_SPAWN_X + 3.2f) /* 0230 eixo da praca */
#define RM_DEMO_SPAWN_Z (RM_SPAWN_Z - 14.5f) /* 0255 no calcadao */

static int cfg_real_map = 1; /* demo realista ligada; menu alterna */

static float rm_height(float x, float z)
{
    /* 0039 EE: sem divisao (24/300=0,08) -- chamada centenas
     * de vezes/frame por terreno/rua/arvore/colisao. */
    float fx = x * 0.08f + 12.0f;
    float fz = z * 0.08f + 12.0f;
    int ix, iz;
    float tx, tz, a, b, c, d;
    if (fx < 0.0f) fx = 0.0f;
    if (fz < 0.0f) fz = 0.0f;
    if (fx > RM_TERRAIN_N - 1.001f) fx = RM_TERRAIN_N - 1.001f;
    if (fz > RM_TERRAIN_N - 1.001f) fz = RM_TERRAIN_N - 1.001f;
    ix = (int)fx; iz = (int)fz; tx = fx - ix; tz = fz - iz;
    a = rm_terrain[iz * RM_TERRAIN_N + ix] * 0.01f;
    b = rm_terrain[iz * RM_TERRAIN_N + ix + 1] * 0.01f;
    c = rm_terrain[(iz + 1) * RM_TERRAIN_N + ix] * 0.01f;
    d = rm_terrain[(iz + 1) * RM_TERRAIN_N + ix + 1] * 0.01f;
    return (a * (1 - tx) + b * tx) * (1 - tz) +
           (c * (1 - tx) + d * tx) * tz;
}

/* Receptor de sombra (definido apos rm_point_in_poly): maior
 * superficie desenhada no ponto -- terreno/praca/parque/rua. */
static float rm_shadow_receiver_y(float x, float z, void *ctx);

static float rm_pt(const short *pts, int i, int axis)
{
    return pts[i * 2 + axis] * 0.1f;
}

/* 0039 EE: bbox/centroide de predio e praca sao ESTATICOS --
 * calculados 1x, nao a cada frame/colisao (247 predios). */
static float rm_bld_cx[RM_BUILDING_COUNT], rm_bld_cz[RM_BUILDING_COUNT];
static float rm_bld_x0[RM_BUILDING_COUNT], rm_bld_x1[RM_BUILDING_COUNT];
static float rm_bld_z0[RM_BUILDING_COUNT], rm_bld_z1[RM_BUILDING_COUNT];
static float rm_park_cx[RM_PARK_COUNT], rm_park_cz[RM_PARK_COUNT];
/* Grade espacial de predios (celulas 32m em [-160,160), indice
 * calculado 1x no rm_cache_init): emissao itera so celulas no
 * raio, nao os 247. rm_bld_detail = histerese de detalhe. */
#define RM_GRID_N 10
static int rm_grid_start[RM_GRID_N * RM_GRID_N + 1];
static int rm_grid_items[RM_BUILDING_COUNT];
static unsigned char rm_bld_detail[RM_BUILDING_COUNT];
static int rm_cache_ready = 0;
static void rm_cache_init(void)
{
    int i, k;
    if (rm_cache_ready) return;
    rm_cache_ready = 1;
    for (i = 0; i < RM_BUILDING_COUNT; i++) {
        int off = rm_building_meta[i][0], cnt = rm_building_meta[i][1];
        float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f, cx = 0, cz = 0;
        for (k = 0; k < cnt; k++) {
            float x = rm_pt(rm_building_pts, off + k, 0);
            float z = rm_pt(rm_building_pts, off + k, 1);
            cx += x; cz += z;
            if (x < x0) x0 = x; if (x > x1) x1 = x;
            if (z < z0) z0 = z; if (z > z1) z1 = z;
        }
        rm_bld_cx[i] = cx / cnt; rm_bld_cz[i] = cz / cnt;
        rm_bld_x0[i] = x0; rm_bld_x1[i] = x1;
        rm_bld_z0[i] = z0; rm_bld_z1[i] = z1;
    }
    for (i = 0; i < RM_PARK_COUNT; i++) {
        int off = rm_park_meta[i][0], cnt = rm_park_meta[i][1];
        float cx = 0, cz = 0;
        for (k = 0; k < cnt; k++) {
            cx += rm_pt(rm_park_pts, off + k, 0);
            cz += rm_pt(rm_park_pts, off + k, 1);
        }
        rm_park_cx[i] = cx / cnt; rm_park_cz[i] = cz / cnt;
    }
    {
        int cursor[RM_GRID_N * RM_GRID_N];
        int c;
        for (c = 0; c < RM_GRID_N * RM_GRID_N; c++) cursor[c] = 0;
        for (i = 0; i < RM_BUILDING_COUNT; i++) {
            int gx = (int)((rm_bld_cx[i] + 160.0f) / 32.0f);
            int gz = (int)((rm_bld_cz[i] + 160.0f) / 32.0f);
            if (gx < 0) gx = 0;
            if (gx > 9) gx = 9;
            if (gz < 0) gz = 0;
            if (gz > 9) gz = 9;
            cursor[gz * RM_GRID_N + gx]++;
        }
        rm_grid_start[0] = 0;
        for (c = 0; c < RM_GRID_N * RM_GRID_N; c++) {
            rm_grid_start[c + 1] = rm_grid_start[c] + cursor[c];
            cursor[c] = rm_grid_start[c];
        }
        for (i = 0; i < RM_BUILDING_COUNT; i++) {
            int gx = (int)((rm_bld_cx[i] + 160.0f) / 32.0f);
            int gz = (int)((rm_bld_cz[i] + 160.0f) / 32.0f);
            if (gx < 0) gx = 0;
            if (gx > 9) gx = 9;
            if (gz < 0) gz = 0;
            if (gz > 9) gz = 9;
            rm_grid_items[cursor[gz * RM_GRID_N + gx]++] = i;
        }
    }
}
/* Objeto inteiro na tela: tri direto pro VU1 (sem guarda EE). */
static int rm_direct_begin(float cx, float cy, float cz, float r)
{
    int prev = batch_skip_guard;
    batch_skip_guard = sphere_fully_inside(cx, cy, cz, r);
    return prev;
}
static void rm_direct_end(int prev) { batch_skip_guard = prev; }

/* Colisao XZ contra a caixa envolvente de cada predio real. */
static void rm_collide(mge_vec3 *pos, float radius)
{
    int i;
    rm_cache_init();
    for (i = 0; i < RM_BUILDING_COUNT; i++) {
        float x0 = rm_bld_x0[i], x1 = rm_bld_x1[i];
        float z0 = rm_bld_z0[i], z1 = rm_bld_z1[i];
        float dx, dz;
        if (pos->x < x0 - radius || pos->x > x1 + radius ||
            pos->z < z0 - radius || pos->z > z1 + radius)
            continue;
        {
            float pl = pos->x - (x0 - radius);
            float pr = (x1 + radius) - pos->x;
            float pt = pos->z - (z0 - radius);
            float pb = (z1 + radius) - pos->z;
            float m = pl;
            dx = -pl; dz = 0.0f;
            if (pr < m) { m = pr; dx = pr; dz = 0.0f; }
            if (pt < m) { m = pt; dx = 0.0f; dz = -pt; }
            if (pb < m) { dx = 0.0f; dz = pb; }
            pos->x += dx; pos->z += dz;
        }
    }
}

static void rm_tri(batch_t *b, const mge_mat4 *vp, mge_vec3 cam,
                   emit_vertex a, emit_vertex c, emit_vertex d)
{
    emit_vertex tri[3];
    tri[0] = a; tri[1] = c; tri[2] = d;
    batch_triangle(b, vp, cam, tri);
}

/* Esfera achatada de folhagem/rocha: aneis com variacao por hash,
 * normal radial = volume Gouraud, sem sprite chapado. */
static void rm_blob_lod(batch_t *b, const mge_mat4 *vp, mge_vec3 cam,
                    float cx, float cy, float cz, float rx, float ry,
                    unsigned char r, unsigned char g, unsigned char bl,
                    unsigned int seed, int detail)
{
    /* 0285 LOD: perto 9x4=72tri, longe 7x3=42tri (9fps->30) */
    int SEG = detail ? 9 : 7;
    int BAND = detail ? 4 : 3;
    static const float COSA[10] = {1,.7660f,.1736f,-.5000f,-.9397f,-.9397f,-.5000f,.1736f,.7660f,1};
    static const float SINA[10] = {0,.6428f,.9848f,.8660f,.3420f,-.3420f,-.8660f,-.9848f,-.6428f,0};
    static const float COSP[5] = {0,.7071f,1,.7071f,0};
    static const float SINP[5] = {-1,-.7071f,0,.7071f,1};
    static const float COSA7[8] = {1,.6235f,-.2225f,-.9010f,-.9010f,-.2225f,.6235f,1};
    static const float SINA7[8] = {0,.7818f,.9749f,.4339f,-.4339f,-.9749f,-.7818f,0};
    static const float COSP3[4] = {0,.8660f,.8660f,0};
    static const float SINP3[4] = {-1,-.5f,.5f,1};
    const float *cosa = detail ? COSA : COSA7;
    const float *sina = detail ? SINA : SINA7;
    const float *cosp = detail ? COSP : COSP3;
    const float *sinp = detail ? SINP : SINP3;
    int i, j;
    unsigned int lcg = seed * 2654435761u + 12345u; /* 0039 EE */
    int direct = rm_direct_begin(cx, cy, cz,
                                 (rx > ry ? rx : ry) * 1.25f);
    for (j = 0; j < BAND; j++) {
        for (i = 0; i < SEG; i++) {
            emit_vertex corner[4];
            int k;
            static const float aa[4] = {0, 1, 1, 0};
            static const float pp[4] = {0, 0, 1, 1};
            for (k = 0; k < 4; k++) {
                int ai = i + (aa[k] ? 1 : 0);
                int pi = j + (pp[k] ? 1 : 0);
                lcg = lcg * 1664525u + 1013904223u;
                float wob = 0.82f + ((lcg >> 16) & 0xFF) * 0.00141f;
                float nx = cosp[pi] * cosa[ai];
                float ny = sinp[pi];
                float nz = cosp[pi] * sina[ai];
                lcg = lcg * 1664525u + 1013904223u;
                float shade = 0.68f + ((lcg >> 16) & 0xFF) * 0.00185f; /* 0230 volume */
                corner[k] = evn(cx + nx * rx * wob,
                                cy + ny * ry * wob,
                                cz + nz * rx * wob, (nx + 1.0f) * 0.7f, (ny + 1.0f) * 0.7f,
                                (unsigned char)(r * shade > 255 ? 255 : r * shade),
                                (unsigned char)(g * shade > 255 ? 255 : g * shade),
                                (unsigned char)(bl * shade > 255 ? 255 : bl * shade),
                                nx, ny, nz, 0.92f);
            }
            rm_tri(b, vp, cam, corner[0], corner[1], corner[2]);
            rm_tri(b, vp, cam, corner[0], corner[2], corner[3]);
        }
    }
    rm_direct_end(direct);
}

static void rm_blob(batch_t *b, const mge_mat4 *vp, mge_vec3 cam,
                    float cx, float cy, float cz, float rx, float ry,
                    unsigned char r, unsigned char g, unsigned char bl,
                    unsigned int seed)
{
    rm_blob_lod(b, vp, cam, cx, cy, cz, rx, ry, r, g, bl, seed, 0);
}
static void rm_tree(batch_t *b, batch_t *b_alpha, const mge_mat4 *vp,
                    mge_vec3 cam, float x, float z, float s,
                    unsigned int seed)
{
    float y = rm_height(x, z);
    float ddx = x - cam.x, ddz = z - cam.z;
    float dist2 = ddx * ddx + ddz * ddz;
    int i, palm = hash01((int)seed, 7, 7) < 0.18f;
    if (dist2 < 8.5f * 8.5f) return; /* 0230 copa fora das bordas */
    float lean = palm ? 0.55f * s : (hash01((int)seed, 2, 6) - 0.5f) * 0.35f * s;
    float top_x = x + lean, top_y = y + (palm ? 4.8f : 3.15f) * s;
    /* sombra da copa no receptor real (fade 34-44 m, sem pop) */
    if (b_alpha != NULL && cfg_shadows && dist2 < 44.0f * 44.0f)
        emit_contact_shadow_ex(b_alpha, vp, cam, x, 0.035f, z,
                               mge_vec3_make(1, 0, 0),
                               mge_vec3_make(0, 0, 1),
                               (palm ? 1.2f : 1.95f) * s,
                               (palm ? 1.2f : 1.95f) * s, 58,
                               top_y - y, 34.0f, 44.0f,
                               rm_shadow_receiver_y, NULL);
    /* tronco afunilado 5 lados (tabela, sem trig: 0039 EE) */
    {
    static const float TC[6] = {1,.3090f,-.8090f,-.8090f,.3090f,1};
    static const float TS[6] = {0,.9511f,.5878f,-.5878f,-.9511f,0};
    int direct = rm_direct_begin(x, y + 2.6f * s, z, 4.2f * s);
    for (i = 0; i < 5; i++) {
        float ca0 = TC[i], sa0 = TS[i], ca1 = TC[i+1], sa1 = TS[i+1];
        float r0 = (palm ? 0.16f : 0.22f) * s;
        float r1 = (palm ? 0.11f : 0.13f) * s;
        rm_tri(b, vp, cam,
            evn(x + ca0*r0, y, z + sa0*r0, 0,0, 96,72,52,
                ca0, 0.2f, sa0, 0.8f),
            evn(x + ca1*r0, y, z + sa1*r0, 0,0, 88,66,48,
                ca1, 0.2f, sa1, 0.8f),
            evn(top_x + ca1*r1, top_y, z + sa1*r1, 0,0, 104,78,56,
                ca1, 0.3f, sa1, 0.9f));
        rm_tri(b, vp, cam,
            evn(x + ca0*r0, y, z + sa0*r0, 0,0, 96,72,52,
                ca0, 0.2f, sa0, 0.8f),
            evn(top_x + ca1*r1, top_y, z + sa1*r1, 0,0, 104,78,56,
                ca1, 0.3f, sa1, 0.9f),
            evn(top_x + ca0*r1, top_y, z + sa0*r1, 0,0, 100,75,54,
                ca0, 0.3f, sa0, 0.9f));
    }
    if (palm) {
        /* palmeira (identidade praca nordestina): 8 folhas caidas */
        for (i = 0; i < 8; i++) {
            float a = i / 8.0f * 6.2832f + hash01((int)seed, i, 1) * 0.5f;
            float ca = cosf(a), sa = sinf(a);
            float mx = top_x + ca * 1.5f * s, mz = z + sa * 1.5f * s;
            float ex = top_x + ca * 2.7f * s, ez = z + sa * 2.7f * s;
            float wdt = 0.52f * s;
            rm_tri(b, vp, cam,
                evn(top_x, top_y + 0.15f * s, z, 0,0, 74,138,66, 0,1,0, 1.0f),
                evn(mx - sa * wdt, top_y + 0.85f * s, mz + ca * wdt, 0,0,
                    86,152,72, ca*0.4f, 0.8f, sa*0.4f, 1.0f),
                evn(mx + sa * wdt, top_y + 0.85f * s, mz - ca * wdt, 0,0,
                    80,144,68, ca*0.4f, 0.8f, sa*0.4f, 1.0f));
            rm_tri(b, vp, cam,
                evn(mx - sa * wdt, top_y + 0.85f * s, mz + ca * wdt, 0,0,
                    86,152,72, ca*0.4f, 0.8f, sa*0.4f, 1.0f),
                evn(ex, top_y - 0.35f * s, ez, 0,0, 66,126,58,
                    ca*0.6f, 0.3f, sa*0.6f, 0.95f),
                evn(mx + sa * wdt, top_y + 0.85f * s, mz - ca * wdt, 0,0,
                    80,144,68, ca*0.4f, 0.8f, sa*0.4f, 1.0f));
        }
        /* cacho de cocos (so perto: blob = 42 tri) */
        if (dist2 < 45.0f * 45.0f)
            rm_blob(b, vp, cam, top_x, top_y - 0.12f * s, z,
                    0.30f * s, 0.26f * s, 96, 104, 52, seed + 91);
        rm_direct_end(direct);
        return;
    }
    /* 0230 galhos estruturais ligando tronco e copa */
    {
        int br;
        for (br = 0; br < 3; br++) {
            float ba = hash01((int)seed, br, 21) * 6.2832f;
            float bx2 = top_x + cosf(ba) * 0.95f * s;
            float bz2 = z + sinf(ba) * 0.95f * s;
            rm_tri(b, vp, cam,
                evn(top_x, top_y - 0.25f*s, z, 0,0, 92,68,48, 0,1,0, 0.85f),
                evn(bx2, top_y + 0.75f*s, bz2, 0,0, 104,78,54, cosf(ba),0.6f,sinf(ba), 0.95f),
                evn(top_x + 0.10f*s, top_y + 0.10f*s, z, 0,0, 88,64,46, 0,1,0, 0.9f));
        }
    }
    /* copa: LOD por distancia (longe 1 volume, perto 3 assimetricos)
     * -- mesmo volume visual, menos tri/hash no EE e no VU1. */
    {
        float t = hash01((int)seed, 3, 9);
        /* ~1/5 das copas em tom seco de caatinga (oliva/amarelo) */
        int dry = hash01((int)seed, 8, 4) < 0.20f;
        unsigned char r = (unsigned char)(dry ? 112 + t * 44 : 56 + t * 58);
        unsigned char g = (unsigned char)(dry ? 118 + t * 30 : 104 + t * 42);
        unsigned char bl = (unsigned char)(dry ? 52 + t * 18 : 46 + t * 24);
        float ax = (hash01((int)seed, 5, 1) - 0.5f) * 0.7f * s;
        rm_blob_lod(b, vp, cam, top_x + ax, y + 4.15f * s, z,
                (dist2 > 40.0f*40.0f ? 1.60f : 1.38f) * s, 1.16f * s,
                r, g, bl, seed, dist2 < 30.0f * 30.0f);
        if (dist2 < 32.0f * 32.0f) {
            rm_blob(b, vp, cam, top_x + 0.95f * s, y + 3.55f * s,
                    z + 0.45f * s, 1.02f * s, 0.86f * s, r, g, bl,
                    seed + 31);
            rm_blob(b, vp, cam, top_x - 0.92f * s, y + 3.70f * s,
                    z - 0.40f * s, 0.96f * s, 0.82f * s, r, g, bl,
                    seed + 57);
        }
    }
    rm_direct_end(direct);
    }
}

/* Arbusto 3D (blob Gouraud, nunca sprite): 1 volume ate 38m,
 * 2o volume assimetrico so <25m; ~1/4 florido (topo rosado).
 * Custo: 42-84 tri, so perto -- LOD duro por distancia. */
static void rm_bush(batch_t *b, batch_t *b_alpha, const mge_mat4 *vp,
                    mge_vec3 cam, float x, float z, float s,
                    unsigned int seed)
{
    float y = rm_height(x, z);
    float ddx = x - cam.x, ddz = z - cam.z;
    float dist2 = ddx * ddx + ddz * ddz;
    float t;
    unsigned char r, g, bl;
    if (dist2 > 38.0f * 38.0f || dist2 < 6.5f * 6.5f) return; /* sem arbusto gigante na camera */
    if (b_alpha != NULL && cfg_shadows)
        emit_contact_shadow_ex(b_alpha, vp, cam, x, 0.035f, z,
                               mge_vec3_make(1, 0, 0),
                               mge_vec3_make(0, 0, 1),
                               0.85f * s, 0.85f * s, 46,
                               0.9f * s, 28.0f, 38.0f,
                               rm_shadow_receiver_y, NULL);
    t = hash01((int)seed, 6, 2);
    r = (unsigned char)(52 + t * 40);
    g = (unsigned char)(98 + t * 44);
    bl = (unsigned char)(44 + t * 22);
    rm_blob_lod(b, vp, cam, x, y + 0.55f * s, z, 0.64f * s, 0.48f * s,
            r, g, bl, seed, dist2 < 20.0f * 20.0f);
    if (dist2 < 18.0f * 18.0f) {
        float ox = (hash01((int)seed, 1, 8) - 0.5f) * 0.9f * s;
        float oz = (hash01((int)seed, 2, 8) - 0.5f) * 0.9f * s;
        int florido = hash01((int)seed, 9, 3) < 0.25f;
        rm_blob(b, vp, cam, x + ox, y + 0.78f * s, z + oz,
                0.42f * s, 0.36f * s,
                florido ? (unsigned char)196 : r,
                florido ? (unsigned char)118 : g,
                florido ? (unsigned char)148 : bl, seed + 17);
    }
}

static int rm_point_in_poly(float x, float z, const short *pts,
                            int off, int cnt)
{
    int i, inside = 0;
    for (i = 0; i < cnt; i++) {
        float x0 = rm_pt(pts, off + i, 0), z0 = rm_pt(pts, off + i, 1);
        float x1 = rm_pt(pts, off + (i + 1) % cnt, 0);
        float z1 = rm_pt(pts, off + (i + 1) % cnt, 1);
        if ((z0 > z) != (z1 > z) &&
            x < (x1 - x0) * (z - z0) / (z1 - z0) + x0)
            inside = !inside;
    }
    return inside;
}

/* ===== 0210 TERRENO FINO ASSADO (mudanca grande) =====
 * Print 0206: celula SRTM de 12,5m = triangulo gigante escuro
 * vazando pelo piso da praca + grama neon em tudo, sem rua nem
 * calcada legivel. Correcao estrutural: grade fina 97x97 (3,125m)
 * assada 1x no boot (altura/normal/cor/AO por vertice, ~113KB),
 * cor por USO DO SOLO real: parque=verde, margem de rua=calcada,
 * nucleo urbano=terra seca/pavimento, fora=caatinga. Praca
 * nivelada no terreno (blend p/ altura do piso) p/ o relevo nao
 * furar o piso. Render em aneis LOD 3,125/6,25/12,5m com
 * sobreposicao e offset de profundidade (sem crack visivel). */
#define RM_FINE_N 97
#define RM_FINE_STEP (RM_SIZE / (RM_FINE_N - 1))
typedef struct {
    float y;
    unsigned char r, g, b, ao;
    signed char nx, nz;
    unsigned char pad[2];
} rm_fine_vert;
static rm_fine_vert rm_fine[RM_FINE_N * RM_FINE_N];
static int rm_fine_ready = 0;
static float rm_vnoise(float x, float z, float scale, int seed)
{
    float fx = x * scale, fz = z * scale;
    int ix = (int)floorf(fx), iz = (int)floorf(fz);
    float tx = fx - ix, tz = fz - iz;
    float a = hash01(ix, iz, seed), b = hash01(ix + 1, iz, seed);
    float c = hash01(ix, iz + 1, seed), d = hash01(ix + 1, iz + 1, seed);
    tx = tx * tx * (3.0f - 2.0f * tx);
    tz = tz * tz * (3.0f - 2.0f * tz);
    return (a * (1 - tx) + b * tx) * (1 - tz) +
           (c * (1 - tx) + d * tx) * tz;
}
static float rm_road_margin(float x, float z)
{
    /* distancia alem da borda do asfalto (negativo = sobre a rua) */
    float best = 1e9f;
    int i, k;
    for (i = 0; i < RM_ROAD_COUNT; i++) {
        int off = rm_road_meta[i][0], cnt = rm_road_meta[i][1];
        float half_w = rm_road_meta[i][2] * 0.05f;
        for (k = 0; k + 1 < cnt; k++) {
            float x0 = rm_pt(rm_road_pts, off + k, 0);
            float z0 = rm_pt(rm_road_pts, off + k, 1);
            float ex = rm_pt(rm_road_pts, off + k + 1, 0) - x0;
            float ez = rm_pt(rm_road_pts, off + k + 1, 1) - z0;
            float len2 = ex * ex + ez * ez;
            float t = len2 > 0.0f ?
                ((x - x0) * ex + (z - z0) * ez) / len2 : 0.0f;
            float qx, qz, d;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            qx = x - (x0 + ex * t); qz = z - (z0 + ez * t);
            d = sqrtf(qx * qx + qz * qz) - half_w;
            if (d < best) best = d;
        }
    }
    return best;
}

/* SOMBRA DEFINITIVA (sem mancha preta): sombra de predio NAO e
 * poligono alpha dinamico. Dezenas de cascos translucidos se
 * sobrepunham na praca e o alpha ACUMULAVA ate virar o trapezio
 * preto das fotos (cada um alpha 5, 30 sobrepostos = opaco).
 * Agora assa 1x no boot no AO do vertice do terreno: visibilidade
 * e MAXIMO (sombreado ou nao), nunca soma. 4 amostras com jitter
 * dao penumbra suave na grade de 3,125 m. Custo zero por frame. */
static int rm_seg_hits_aabb(float x, float z, float dx, float dz,
                            float x0, float z0, float x1, float z1)
{
    float t0 = 0.0f, t1 = 1.0f, ta, tb, tmp;
    if (dx > -0.0001f && dx < 0.0001f) {
        if (x < x0 || x > x1) return 0;
    } else {
        ta = (x0 - x) / dx; tb = (x1 - x) / dx;
        if (ta > tb) { tmp = ta; ta = tb; tb = tmp; }
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
        if (t0 > t1) return 0;
    }
    if (dz > -0.0001f && dz < 0.0001f) {
        if (z < z0 || z > z1) return 0;
    } else {
        ta = (z0 - z) / dz; tb = (z1 - z) / dz;
        if (ta > tb) { tmp = ta; ta = tb; tb = tmp; }
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
        if (t0 > t1) return 0;
    }
    return 1;
}
static float rm_baked_shadow_vis(float x, float z)
{
    static const float jit[4][2] = {
        {-1.1f,-0.7f},{1.1f,-0.7f},{-1.1f,0.7f},{1.1f,0.7f}
    };
    int lit = 0, s, i;
    for (s = 0; s < 4; s++) {
        float px = x + jit[s][0], pz = z + jit[s][1];
        int shadowed = 0;
        for (i = 0; i < RM_BUILDING_COUNT && !shadowed; i++) {
            float h = rm_building_meta[i][2] * 0.01f;
            float dx = SUN_DIR_X / SUN_DIR_Y * h;
            float dz = SUN_DIR_Z / SUN_DIR_Y * h;
            float x0 = rm_bld_x0[i], x1 = rm_bld_x1[i];
            float z0 = rm_bld_z0[i], z1 = rm_bld_z1[i];
            /* rejeicao rapida: caixa da sombra inteira */
            float sx0 = x0 < x0 - dx ? x0 : x0 - dx;
            float sx1 = x1 > x1 - dx ? x1 : x1 - dx;
            float sz0 = z0 < z0 - dz ? z0 : z0 - dz;
            float sz1 = z1 > z1 - dz ? z1 : z1 - dz;
            if (px < sx0 || px > sx1 || pz < sz0 || pz > sz1)
                continue;
            /* dentro da pegada: terreno escondido, nao escurece */
            if (px >= x0 && px <= x1 && pz >= z0 && pz <= z1)
                continue;
            /* raio do ponto em direcao ao sol cruza o predio? */
            if (rm_seg_hits_aabb(px, pz, dx, dz, x0, z0, x1, z1))
                shadowed = 1;
        }
        if (!shadowed) lit++;
    }
    return lit * 0.25f;
}
static void rm_fine_init(void)
{
    int gx, gz, i;
    float plaza_y;
    if (rm_fine_ready) return;
    rm_fine_ready = 1;
    rm_cache_init(); /* bbox p/ sombra assada */
    plaza_y = rm_height(RM_SPAWN_X, RM_SPAWN_Z);
    for (gz = 0; gz < RM_FINE_N; gz++)
    for (gx = 0; gx < RM_FINE_N; gx++) {
        float x = -RM_SIZE * 0.5f + gx * RM_FINE_STEP;
        float z = -RM_SIZE * 0.5f + gz * RM_FINE_STEP;
        float y = rm_height(x, z);
        float hx = rm_height(x + 3.0f, z) - rm_height(x - 3.0f, z);
        float hz = rm_height(x, z + 3.0f) - rm_height(x, z - 3.0f);
        float slope = fabsf(hx) + fabsf(hz);
        float dxp = x - RM_SPAWN_X, dzp = z - RM_SPAWN_Z;
        float dp2 = dxp * dxp + dzp * dzp;
        float margin = rm_road_margin(x, z);
        float n1 = rm_vnoise(x, z, 0.045f, 71);  /* mancha ~22m */
        float n2 = rm_vnoise(x, z, 0.16f, 73);   /* detalhe ~6m */
        float fr, fg, fb, ao = 1.0f;
        int park = 0;
        rm_fine_vert *v = &rm_fine[gz * RM_FINE_N + gx];
        for (i = 0; i < RM_PARK_COUNT; i++)
            if (rm_point_in_poly(x, z, rm_park_pts,
                                 rm_park_meta[i][0], rm_park_meta[i][1]))
                park = 1;
        if (dp2 < 40.0f * 40.0f) {
            /* 0348 transicao suave praca->urbano (borda dura do
             * anel 24m era o retalho claro/escuro do print) */
            float d = sqrtf(dp2);
            float k = d < 18.0f ? 0.0f :
                      d > 38.0f ? 1.0f : (d - 18.0f) / 20.0f;
            float gr = 168 + n1 * 10 + n2 * 4; /* 0364 grama clara = tom aprovado, sem mancha */
            float gg = 176 + n1 * 8 + n2 * 4;
            float gb = 122 + n1 * 6;
            float ur = 172 + n1 * 10 + n2 * 5;
            float ug = 164 + n1 * 8 + n2 * 5;
            float ub = 126 + n1 * 6 + n2 * 4;
            k = k * k * (3.0f - 2.0f * k);
            fr = gr + (ur - gr) * k;
            fg = gg + (ug - gg) * k;
            fb = gb + (ub - gb) * k;
            if (park) {
                float pk = (0.14f + n1 * 0.08f) * (1.0f - k * 0.5f); /* parque sem retalho escuro */
                fr += (158 - fr) * pk;
                fg += (172 - fg) * pk;
                fb += (116 - fb) * pk;
            }
        } else if (dp2 < 95.0f * 95.0f) {
            /* nucleo urbano: terra seca/pavimento, nao gramado */
            float green = n1 > 0.78f ? (n1 - 0.78f) * 3.0f : 0.0f;
            fr = 172 + n1 * 10 + n2 * 5;
            fg = 164 + n1 * 8 + n2 * 5;
            fb = 124 + n1 * 6 + n2 * 4;
            fr += (150 - fr) * green;
            fg += (172 - fg) * green;
            fb += (112 - fb) * green;
            if (park) { /* poligono OSM gigante: verde so como mancha */
                float pk = 0.14f + n1 * 0.08f; /* 0361 parque claro, sem mancha */
                fr += (152 - fr) * pk;
                fg += (170 - fg) * pk;
                fb += (114 - fb) * pk;
            }
        } else {
            /* caatinga: oliva seco com terra aparecendo */
            fr = 150 + n1 * 18 + n2 * 8;
            fg = 162 + n1 * 12 + n2 * 6;
            fb = 108 + n1 * 12;
            if (n2 > 0.75f) { fr += 10; fg += 4; }
        }
        if (slope > 0.9f) { /* encosta: rocha/cascalho */
            float k = (slope - 0.9f) * 0.8f;
            if (k > 0.85f) k = 0.85f;
            fr += (188 - fr) * k; fg += (176 - fg) * k;
            fb += (156 - fb) * k;
        }
        if (margin < 2.6f && dp2 > 13.0f * 13.0f) {
            /* calcada assada na margem da rua (leitura urbana) */
            float k = margin < 0.4f ? 1.0f :
                      1.0f - (margin - 0.4f) / 2.2f;
            float sr = margin < 0.35f ? 150 : 204;
            float sg = margin < 0.35f ? 144 : 196;
            float sb = margin < 0.35f ? 132 : 178;
            fr += (sr - fr) * k; fg += (sg - fg) * k;
            fb += (sb - fb) * k;
        }
        /* micro-relevo assado (fora de praca/rua): quebra o plano */
        if (dp2 > 15.0f * 15.0f && margin > 1.5f)
            y += (rm_vnoise(x, z, 0.30f, 79) - 0.5f) * 0.16f;
        /* praca nivelada: relevo nao fura mais o piso */
        if (dp2 < 21.0f * 21.0f) {
            float d = sqrtf(dp2);
            float k = d < 12.5f ? 1.0f :
                      1.0f - (d - 12.5f) / 8.5f;
            k = k * k * (3.0f - 2.0f * k);
            y += (plaza_y - y) * k;
        }
        /* AO de vale suave */
        {
            float avg = (rm_height(x + 6, z) + rm_height(x - 6, z) +
                         rm_height(x, z + 6) + rm_height(x, z - 6)) *
                        0.25f;
            if (avg > y) {
                ao -= (avg - y) * 0.04f;
                if (ao < 0.965f) ao = 0.965f; /* 0345 sem mancha escura */
            }
        }
        /* sombra assada de predio: escurece no maximo 20%,
         * uma vez so, sem acumulo de alpha (mancha preta morta) */
        ao *= 0.90f + 0.10f * rm_baked_shadow_vis(x, z); /* 0361 sombra suave, nao preta */
        v->y = y;
        v->r = (unsigned char)(fr > 255 ? 255 : fr);
        v->g = (unsigned char)(fg > 255 ? 255 : fg);
        v->b = (unsigned char)(fb > 255 ? 255 : fb);
        v->ao = (unsigned char)(ao * 255.0f);
        /* 0345 normal suave: 22x gerava triangulo escuro/claro
         * gigante no gramado (mancha preta do print). */
        v->nx = (signed char)(-hx * 8.0f > 127 ? 127 :
                -hx * 8.0f < -127 ? -127 : -hx * 8.0f);
        v->nz = (signed char)(-hz * 8.0f > 127 ? 127 :
                -hz * 8.0f < -127 ? -127 : -hz * 8.0f);
        v->pad[0] = v->pad[1] = 0;
    }
}

/* Y da superficie que recebe sombra em (x,z). Sem isto a sombra
 * precisava flutuar +0,20..0,24 m p/ nao afundar sob piso da
 * praca (+0,14), gramado (+0,07) e asfalto (+0,16) -- e a faixa
 * escura retangular no gramado era esse plano flutuante cortando
 * o relevo. Agora o emissor soma so um bias de 0,035 m. */
static float rm_shadow_receiver_raw(float x, float z)
{
    float y = rm_height(x, z);
    float lift = 0.0f;
    float dx = x - RM_SPAWN_X, dz = z - RM_SPAWN_Z;
    int i, k;
    if (dx * dx + dz * dz < 11.0f * 11.0f) {
        lift = 0.14f; /* piso da praca */
    } else if (dx * dx + dz * dz < 12.6f * 12.6f) {
        lift = 0.11f; /* anel de transicao */
    }
    for (i = 0; i < RM_PARK_COUNT; i++) {
        if (rm_point_in_poly(x, z, rm_park_pts,
                             rm_park_meta[i][0], rm_park_meta[i][1]) &&
            lift < 0.07f) {
            lift = 0.07f; /* gramado da praca real */
        }
    }
    for (i = 0; i < RM_ROAD_COUNT; i++) {
        int off = rm_road_meta[i][0], cnt = rm_road_meta[i][1];
        float half_w = rm_road_meta[i][2] * 0.05f;
        float side_w = half_w + (rm_road_meta[i][3] ? 1.6f : 1.2f);
        for (k = 0; k + 1 < cnt; k++) {
            float x0 = rm_pt(rm_road_pts, off + k, 0);
            float z0 = rm_pt(rm_road_pts, off + k, 1);
            float x1 = rm_pt(rm_road_pts, off + k + 1, 0);
            float z1 = rm_pt(rm_road_pts, off + k + 1, 1);
            float ex = x1 - x0, ez = z1 - z0;
            float len2 = ex * ex + ez * ez;
            float t = len2 > 0.0f ?
                ((x - x0) * ex + (z - z0) * ez) / len2 : 0.0f;
            float qx, qz, d2;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            qx = x - (x0 + ex * t);
            qz = z - (z0 + ez * t);
            d2 = qx * qx + qz * qz;
            if (d2 < half_w * half_w) {
                if (lift < 0.16f) lift = 0.16f; /* asfalto */
            } else if (d2 < side_w * side_w && lift < 0.10f) {
                lift = 0.10f; /* calcada */
            }
        }
    }
    return y + lift;
}

/* 0295 cache do receptor: grade 97x97 assada 1x; antes cada
 * vertice de sombra varria parques+ruas (gargalo EE -> 9fps). */
static float rm_receiver[RM_FINE_N * RM_FINE_N];
static int rm_receiver_ready = 0;
static float rm_shadow_receiver_y(float x, float z, void *ctx)
{
    int gx, gz;
    (void)ctx;
    if (!rm_receiver_ready) return rm_shadow_receiver_raw(x, z);
    gx = (int)((x + RM_SIZE * 0.5f) / RM_FINE_STEP + 0.5f);
    gz = (int)((z + RM_SIZE * 0.5f) / RM_FINE_STEP + 0.5f);
    if (gx < 0) gx = 0;
    if (gx >= RM_FINE_N) gx = RM_FINE_N - 1;
    if (gz < 0) gz = 0;
    if (gz >= RM_FINE_N) gz = RM_FINE_N - 1;
    return rm_receiver[gz * RM_FINE_N + gx];
}
static void rm_receiver_init(void)
{
    int gx, gz;
    if (rm_receiver_ready) return;
    rm_receiver_ready = 1;
    for (gz = 0; gz < RM_FINE_N; gz++)
    for (gx = 0; gx < RM_FINE_N; gx++) {
        float x = -RM_SIZE * 0.5f + gx * RM_FINE_STEP;
        float z = -RM_SIZE * 0.5f + gz * RM_FINE_STEP;
        rm_receiver[gz * RM_FINE_N + gx] =
            rm_shadow_receiver_raw(x, z);
    }
}

/* ============ AUGE MUNDO REAL (strips/distritos/AO/sombras) ============
 * DECISAO DE MODO POR BATCH (regra da regiao strip = fim do coletor):
 * cada batch com strip (b_ground terreno, b_road asfalto, b_build
 * fachadas) tem um modo local por frame: -1 indeciso, 0 lista,
 * 1 strip. A PRIMEIRA emissao decide: se batch_strip_add entra,
 * modo=1 e NENHUM triangulo lista entra depois nesse batch (falha
 * posterior por espaco = trecho pulado, nunca fallback lista);
 * se a primeira falha (VU1 desligado), modo=0 e o frame inteiro
 * vai de lista com clipping CPU (fallback debug integro).
 * b_flat NUNCA recebe strip (boneco usa a regiao strip dele depois
 * do mapa real): detalhes/vegetacao/modelos = rm_tri/boxes lista.
 * Vertice fora do frustum em strip: clamp de guarda do VU1 +
 * culling por objeto/celula/trecho aqui (box_visible/distancia);
 * parede a <0,55m do plano da camera e pulada (near-plane). */
enum { RM_DIST_CENTRO = 0, RM_DIST_RESID = 1, RM_DIST_LESTE = 2 };
static int rm_district(float cx, float cz)
{
    float dx = cx - RM_SPAWN_X, dz = cz - RM_SPAWN_Z;
    if (dx * dx + dz * dz < 85.0f * 85.0f) return RM_DIST_CENTRO;
    if (cx > 45.0f) return RM_DIST_LESTE; /* bairro leste, laje clara */
    return RM_DIST_RESID;                 /* residencial oeste/sul */
}
static unsigned char rm_clamp_c(float v)
{
    if (v < 0.0f) return 0;
    if (v > 255.0f) return 255;
    return (unsigned char)v;
}
/* tint multiplicativo + mistura p/ cor do fog (fade anti-pop) */
static void rm_tint(unsigned char *r, unsigned char *g, unsigned char *b,
                    float sr, float sg, float sb, float fogf)
{
    float fr = *r * sr, fg = *g * sg, fb = *b * sb;
    if (fogf > 0.0f) {
        fr += (FOG_R - fr) * fogf;
        fg += (FOG_G - fg) * fogf;
        fb += (FOG_B - fb) * fogf;
    }
    *r = rm_clamp_c(fr); *g = rm_clamp_c(fg); *b = rm_clamp_c(fb);
}
/* banda 95-112m: cor funde no fog antes do corte de distancia,
 * somando ao fog atmosferico do VU1/CPU (45-120m) p/ nao dar pop */
static float rm_fog_fade(float dist2)
{
    float t;
    if (dist2 < 95.0f * 95.0f) return 0.0f;
    if (dist2 > 112.0f * 112.0f) return 0.88f;
    t = (sqrtf(dist2) - 95.0f) / 17.0f;
    return 0.88f * t * t * (3.0f - 2.0f * t);
}
/* Parede como strip de 2 colunas x rows alturas (rows=3 perto:
 * faixa intermediaria de AO; rows=2 longe). col0/col1 = cantos
 * x0/x1 de baixo p/ cima; flip inverte o winding (parede vista
 * pelo outro lado do poligono). */
static void rm_wall_emit(batch_t *b, const mge_mat4 *vp, mge_vec3 cam,
                         const emit_vertex col0[3],
                         const emit_vertex col1[3], int rows, int flip,
                         int *mode)
{
    emit_vertex v[6];
    int i;
    for (i = 0; i < rows; i++) {
        v[i * 2]     = flip ? col1[i] : col0[i];
        v[i * 2 + 1] = flip ? col0[i] : col1[i];
    }
    /* guarda EE: dentro = strip VU1, cruzando = clipping CPU */
    batch_strip_add_guarded(b, vp, cam, v, rows * 2, mode);
}
/* Ribbon (rua/terreno): pares de vertices [esq,dir,esq,dir...],
 * npairs >= 2. Mesmo contrato de modo do rm_wall_emit. */
static void rm_ribbon_emit(batch_t *b, const mge_mat4 *vp, mge_vec3 cam,
                           const emit_vertex *v, int npairs, int *mode)
{
    if (npairs < 2) return;
    batch_strip_add_guarded(b, vp, cam, v, npairs * 2, mode);
}
/* Tufo de grama: 3 laminas triangulares inclinadas + flor opcional
 * (geometria real barata, lista em b_flat, so perto da camera). */
static void rm_tuft(batch_t *b, const mge_mat4 *vp, mge_vec3 cam,
                    float x, float z, unsigned int seed)
{
    static const unsigned char flor[4][3] = {
        {238, 120, 140}, {246, 210, 90}, {240, 240, 235}, {200, 130, 220}};
    float y = rm_height(x, z);
    int i, dry = hash01((int)seed, 4, 12) < 0.30f;
    unsigned char br = dry ? 128 : 70, bg = dry ? 128 : 124,
                  bb = dry ? 66 : 56, tr = dry ? 168 : 122,
                  tg = dry ? 158 : 172, tb = dry ? 88 : 80;
    for (i = 0; i < 3; i++) {
        float a = hash01((int)seed, i, 3) * 6.2832f;
        float ca = cosf(a), sa = sinf(a);
        float lean = 0.16f + hash01((int)seed, i, 4) * 0.22f;
        float h = 0.40f + hash01((int)seed, i, 5) * 0.32f;
        rm_tri(b, vp, cam,
            evn(x - ca * 0.10f, y, z - sa * 0.10f, 0, 0, br, bg, bb,
                0, 1, 0, 0.85f),
            evn(x + ca * 0.10f, y, z + sa * 0.10f, 0, 0,
                (unsigned char)(br + 12), (unsigned char)(bg + 14),
                (unsigned char)(bb + 6), 0, 1, 0, 0.85f),
            evn(x + sa * lean, y + h, z - ca * lean, 0, 0, tr, tg, tb,
                ca * 0.4f, 0.8f, sa * 0.4f, 1.0f));
    }
    if (hash01((int)seed, 9, 9) < 0.45f) {
        const unsigned char *fc = flor[seed & 3];
        float fy = y + 0.34f, r = 0.11f;
        rm_tri(b, vp, cam,
            evn(x - r, fy, z, 0, 0, fc[0], fc[1], fc[2], 0, 1, 0, 1.0f),
            evn(x + r, fy, z, 0, 0, fc[0], fc[1], fc[2], 0, 1, 0, 1.0f),
            evn(x, fy + 0.05f, z + r, 0, 0, fc[0], fc[1], fc[2],
                0, 1, 0, 1.0f));
        rm_tri(b, vp, cam,
            evn(x + r, fy, z, 0, 0, fc[0], fc[1], fc[2], 0, 1, 0, 1.0f),
            evn(x - r, fy, z, 0, 0, fc[0], fc[1], fc[2], 0, 1, 0, 1.0f),
            evn(x, fy + 0.05f, z - r, 0, 0, fc[0], fc[1], fc[2],
                0, 1, 0, 1.0f));
    }
}
/* Banca/quiosque de praca: balcao + faixa + telhado (boxes lista);
 * postes e mercadoria so com detail (perto). */
static void rm_kiosk(batch_t *b, const mge_mat4 *vp, mge_vec3 cam,
                     float x, float z, float ang, int detail,
                     unsigned char ar, unsigned char ag, unsigned char ab)
{
    float y = rm_height(x, z);
    float ca = cosf(ang), sa = sinf(ang);
    mge_vec3 bx = mge_vec3_make(ca, 0, sa);
    mge_vec3 by = mge_vec3_make(0, 1, 0);
    mge_vec3 bz = mge_vec3_make(-sa, 0, ca); /* bz = bx x by */
    emit_oriented_box(b, vp, cam, mge_vec3_make(x, y + 0.55f, z),
                      bx, by, bz, 1.15f, 0.55f, 0.72f, 234, 228, 212);
    emit_oriented_box(b, vp, cam, mge_vec3_make(x, y + 1.04f, z),
                      bx, by, bz, 1.18f, 0.09f, 0.75f, ar, ag, ab);
    emit_oriented_box(b, vp, cam, mge_vec3_make(x, y + 2.22f, z),
                      bx, by, bz, 1.50f, 0.09f, 1.02f, 172, 96, 70);
    emit_oriented_box(b, vp, cam, mge_vec3_make(x, y + 2.38f, z),
                      bx, by, bz, 0.72f, 0.08f, 0.52f, 188, 110, 80);
    if (detail) {
        static const float pc[4][2] = {{-1,-1},{1,-1},{1,1},{-1,1}};
        static const unsigned char goods[3][3] = {
            {220, 90, 60}, {240, 190, 70}, {110, 180, 90}};
        int i;
        for (i = 0; i < 4; i++)
            emit_oriented_box(b, vp, cam,
                mge_vec3_make(x + bx.x * pc[i][0] * 1.32f +
                              bz.x * pc[i][1] * 0.88f, y + 1.62f,
                              z + bx.z * pc[i][0] * 1.32f +
                              bz.z * pc[i][1] * 0.88f),
                bx, by, bz, 0.05f, 0.58f, 0.05f, 90, 86, 80);
        for (i = 0; i < 3; i++)
            emit_oriented_box(b, vp, cam,
                mge_vec3_make(x + bx.x * (i - 1) * 0.62f, y + 1.28f,
                              z + bx.z * (i - 1) * 0.62f),
                bx, by, bz, 0.24f, 0.15f, 0.30f,
                goods[i][0], goods[i][1], goods[i][2]);
    }
}
/* Cor da agua por vertice: normal animada + Fresnel/especular
 * dependentes da vista (reflexo do ceu/sol), nao pulso uniforme.
 * Valores pre-Gouraud: o shade do VU1/CPU ainda multiplica. */
static void rm_water_color(float x, float y, float z, mge_vec3 cam,
                           float elapsed,
                           unsigned char *out_r, unsigned char *out_g,
                           unsigned char *out_b)
{
    mge_vec3 normal = mge_fx_water_normal(x, z, elapsed, 0.85f);
    mge_fx_reflection refl = mge_fx_reflection_sample(
        normal, mge_vec3_make(cam.x - x, cam.y - y, cam.z - z),
        mge_vec3_make(SUN_DIR_X, SUN_DIR_Y, SUN_DIR_Z),
        0.12f, 0.92f);
    float e = refl.energy;
    float spec = refl.specular * 190.0f;
    float r = 42.0f + (168.0f - 42.0f) * e + spec;
    float g = 96.0f + (216.0f - 96.0f) * e + spec * 0.92f;
    float b = 128.0f + (242.0f - 128.0f) * e + spec * 0.76f;
    *out_r = rm_clamp_c(r);
    *out_g = rm_clamp_c(g);
    *out_b = rm_clamp_c(b);
}


/* 0240 pessoas vivas da praca: corpo articulado simples com
 * pernas/bracos animados, cores variadas (modelo 3D, nao sprite). */
static void rm_person(batch_t *b, const mge_mat4 *vp, mge_vec3 cam,
                      float x, float z, float heading, float phase,
                      float elapsed, unsigned int seed)
{
    static const unsigned char shirts[6][3] = {
        {172,84,70},{76,112,156},{84,140,102},{206,168,92},
        {140,104,156},{224,220,208}};
    static const unsigned char pants[4][3] = {
        {52,58,84},{72,64,56},{96,72,52},{40,44,52}};
    const unsigned char *sh = shirts[seed % 6];
    const unsigned char *pa = pants[(seed / 6) % 4];
    float y = rm_height(x, z);
    float sw = sinf(elapsed * 5.2f + phase);
    float ca = cosf(heading), sa = sinf(heading);
    mge_vec3 bx = mge_vec3_make(ca, 0, sa);
    mge_vec3 by = mge_vec3_make(0, 1, 0);
    mge_vec3 bz = mge_vec3_make(-sa, 0, ca);
    int side;
    for (side = -1; side <= 1; side += 2) {
        float fwd = sw * 0.22f * side;
        emit_oriented_box(b, vp, cam,
            mge_vec3_make(x + bx.x * side * 0.11f + bz.x * fwd,
                          y + 0.42f,
                          z + bx.z * side * 0.11f + bz.z * fwd),
            bx, by, bz, 0.085f, 0.42f, 0.10f, pa[0], pa[1], pa[2]);
        emit_oriented_box(b, vp, cam,
            mge_vec3_make(x + bx.x * side * 0.30f - bz.x * fwd,
                          y + 1.08f,
                          z + bx.z * side * 0.30f - bz.z * fwd),
            bx, by, bz, 0.07f, 0.34f, 0.08f, sh[0], sh[1], sh[2]);
    }
    emit_oriented_box(b, vp, cam, mge_vec3_make(x, y + 1.10f, z),
                      bx, by, bz, 0.185f, 0.40f, 0.125f,
                      sh[0], sh[1], sh[2]);
    /* 0345 cabeca esfera Gouraud + cabelo calota, nao caixa */
    rm_blob(b, vp, cam, x, y + 1.66f, z, 0.145f, 0.17f,
            198, 152, 116, seed + 77u);
    rm_blob(b, vp, cam, x - bz.x * 0.03f, y + 1.76f,
            z - bz.z * 0.03f, 0.15f, 0.11f, 54, 42, 36, seed + 78u);
}
/* Marcador de missao: diamante 3D girando sobre a banca. */
static void rm_mission_marker(batch_t *b, const mge_mat4 *vp,
                              mge_vec3 cam, float x, float y, float z,
                              float elapsed)
{
    float bob = sinf(elapsed * 2.4f) * 0.18f;
    float a = elapsed * 1.8f, ca = cosf(a), sa = sinf(a);
    int i;
    for (i = 0; i < 4; i++) {
        float a0 = a + i * 1.5708f, a1 = a + (i + 1) * 1.5708f;
        rm_tri(b, vp, cam,
            evn(x, y + 0.55f + bob, z, 0,0, 255,214,64, 0,1,0, 1.0f),
            evn(x + cosf(a0)*0.34f, y + bob, z + sinf(a0)*0.34f,
                0,0, 240,170,40, cosf(a0),0.3f,sinf(a0), 1.0f),
            evn(x + cosf(a1)*0.34f, y + bob, z + sinf(a1)*0.34f,
                0,0, 255,196,56, cosf(a1),0.3f,sinf(a1), 1.0f));
        rm_tri(b, vp, cam,
            evn(x, y - 0.55f + bob, z, 0,0, 220,140,32, 0,-1,0, 0.9f),
            evn(x + cosf(a1)*0.34f, y + bob, z + sinf(a1)*0.34f,
                0,0, 255,196,56, cosf(a1),-0.3f,sinf(a1), 1.0f),
            evn(x + cosf(a0)*0.34f, y + bob, z + sinf(a0)*0.34f,
                0,0, 240,170,40, cosf(a0),-0.3f,sinf(a0), 1.0f));
    }
    (void)ca; (void)sa;
}

static void emit_real_map(batch_t *b_ground, batch_t *b_road,
                          batch_t *b_build,
                          batch_t *b_flat, batch_t *b_alpha,
                          const mge_mat4 *vp, mge_vec3 cam,
                          float elapsed)
{
    /* paleta dessaturada/variada; distrito aplica tint por cima */
    static const unsigned char palette[8][3] = {
        {206, 196, 178}, {196, 180, 158}, {168, 186, 196},
        {196, 192, 182}, {192, 180, 166}, {202, 190, 168},
        {170, 192, 172}, {202, 176, 166}
    }; /* 0230 paleta saturada */
    int i, k;
    int road_mode = -1, build_mode = -1, ground_mode = -1;
    rm_cache_init();
    rm_receiver_init(); /* 0295 sombra sem varredura por vertice */
    /* Ordem dos blocos = contrato strip: b_ground recebe lista
     * (praca/parques/calcadas) e o terreno strip vai por ULTIMO;
     * b_road so asfalto; b_build so fachadas; resto lista. */

    /* 0255 calcadao de entrada: pavimento largo do spawn ate a
     * praca, com canteiros e meio-fio -- primeiro plano urbano
     * legivel em vez de gramado em retalhos. */
    {
        float px0 = RM_SPAWN_X + 3.2f, pz0 = RM_SPAWN_Z - 30.0f;
        float px1 = RM_SPAWN_X + 2.2f, pz1 = RM_SPAWN_Z - 4.0f;
        int segp;
        for (segp = 0; segp < 9; segp++) {
            float t0 = segp / 9.0f, t1 = (segp + 1) / 9.0f;
            float ax = px0 + (px1 - px0) * t0, az = pz0 + (pz1 - pz0) * t0;
            float bx2 = px0 + (px1 - px0) * t1, bz2 = pz0 + (pz1 - pz0) * t1;
            float hw = 2.35f; /* 0348 calcadao estreito, grama nas bordas */
            unsigned char pr = (segp & 1) ? 150 : 158;
            unsigned char pg = (segp & 1) ? 146 : 154;
            unsigned char pb = (segp & 1) ? 134 : 142;
            rm_tri(b_ground, vp, cam,
                evn(ax-hw, rm_height(ax-hw,az)+0.36f, az, (ax-hw)/1.15f, az/1.15f, pr,pg,pb, 0,1,0, 0.96f),
                evn(ax+hw, rm_height(ax+hw,az)+0.36f, az, (ax+hw)/1.15f, az/1.15f, pr,pg,pb, 0,1,0, 0.96f),
                evn(bx2+hw, rm_height(bx2+hw,bz2)+0.36f, bz2, (bx2+hw)/1.15f, bz2/1.15f, pr,pg,pb, 0,1,0, 0.96f));
            rm_tri(b_ground, vp, cam,
                evn(ax-hw, rm_height(ax-hw,az)+0.36f, az, (ax-hw)/1.15f, az/1.15f, pr,pg,pb, 0,1,0, 0.96f),
                evn(bx2+hw, rm_height(bx2+hw,bz2)+0.36f, bz2, (bx2+hw)/1.15f, bz2/1.15f, pr,pg,pb, 0,1,0, 0.96f),
                evn(bx2-hw, rm_height(bx2-hw,bz2)+0.36f, bz2, (bx2-hw)/1.15f, bz2/1.15f, pr,pg,pb, 0,1,0, 0.96f));
            /* canteiros floridos nas laterais */
            if (segp >= 5 && (segp & 1) == 0) {
                rm_bush(b_ground, b_alpha, vp, cam, ax - hw - 2.3f, az + 1.0f,
                        0.55f, (unsigned)(12000 + segp * 31));
                rm_bush(b_ground, b_alpha, vp, cam, ax + hw + 2.3f, az + 1.0f,
                        0.55f, (unsigned)(12100 + segp * 37));
            }
        }
    }
    /* ---- praca central: piso, fonte animada, bancos, quiosques,
     * anel de arvores, tufos de grama/flores ---- */
    {
        float px = RM_SPAWN_X, pz = RM_SPAWN_Z;
        float py = rm_height(px, pz);
        float ddx = px - cam.x, ddz = pz - cam.z;
        float plaza_d2 = ddx * ddx + ddz * ddz;
        if (plaza_d2 < 90.0f * 90.0f) {
            int seg;
            int direct = rm_direct_begin(px, py + 1.0f, pz, 18.0f);
            /* pulso do blob da fonte; agua usa reflexo por vertice */
            float wpulse = 0.5f + 0.5f * sinf(elapsed * 2.3f);
            /* Agua: 17 vertices unicos (centro + borda), nao 48
             * amostras repetidas do leque. */
            unsigned char water_center[3];
            unsigned char water_rim[16][3];
            rm_water_color(px, py + 0.68f, pz, cam, elapsed,
                           &water_center[0], &water_center[1],
                           &water_center[2]);
            for (seg = 0; seg < 16; seg++) {
                float a = seg / 16.0f * 6.2832f;
                rm_water_color(px + cosf(a) * 2.45f, py + 0.68f,
                               pz + sinf(a) * 2.45f, cam, elapsed,
                               &water_rim[seg & 15][0], &water_rim[seg & 15][1],
                               &water_rim[seg & 15][2]);
            }
            for (seg = 0; seg < 24; seg++) {
                float a0 = seg / 24.0f * 6.2832f;
                float a1 = (seg + 1) / 24.0f * 6.2832f;
                float ca0 = cosf(a0), sa0 = sinf(a0);
                float ca1 = cosf(a1), sa1 = sinf(a1);
                /* piso com AO de canto: centro e borda escurecem */
                rm_tri(b_ground, vp, cam,
                    evn(px, py + 0.14f, pz, px/1.6f, pz/1.6f, (seg&1)?196:206,(seg&1)?188:198,(seg&1)?170:180, 0,1,0, 0.98f),
                    evn(px + ca0*11.0f, rm_height(px+ca0*11.0f, pz+sa0*11.0f)+0.14f,
                        pz + sa0*11.0f, (px+ca0*11.0f)/3.0f, (pz+sa0*11.0f)/3.0f, 202,194,178, 0,1,0, 0.97f),
                    evn(px + ca1*11.0f, rm_height(px+ca1*11.0f, pz+sa1*11.0f)+0.14f,
                        pz + sa1*11.0f, (px+ca1*11.0f)/3.0f, (pz+sa1*11.0f)/3.0f, 202,194,178, 0,1,0, 0.97f));
                /* faixa externa de transicao p/ grama (AO de borda) */
                rm_tri(b_ground, vp, cam,
                    evn(px + ca0*11.0f, rm_height(px+ca0*11.0f, pz+sa0*11.0f)+0.12f,
                        pz + sa0*11.0f, (px+ca0*11.0f)/3.0f, (pz+sa0*11.0f)/3.0f, 178,176,140, 0,1,0, 0.96f),
                    evn(px + ca0*12.6f, rm_height(px+ca0*12.6f, pz+sa0*12.6f)+0.10f,
                        pz + sa0*12.6f, (px+ca0*12.6f)/3.0f, (pz+sa0*12.6f)/3.0f, 164,166,128, 0,1,0, 0.97f),
                    evn(px + ca1*12.6f, rm_height(px+ca1*12.6f, pz+sa1*12.6f)+0.10f,
                        pz + sa1*12.6f, (px+ca1*12.6f)/3.0f, (pz+sa1*12.6f)/3.0f, 164,166,128, 0,1,0, 0.97f));
                rm_tri(b_ground, vp, cam,
                    evn(px + ca0*11.0f, rm_height(px+ca0*11.0f, pz+sa0*11.0f)+0.12f,
                        pz + sa0*11.0f, (px+ca0*11.0f)/3.0f, (pz+sa0*11.0f)/3.0f, 178,176,140, 0,1,0, 0.96f),
                    evn(px + ca1*12.6f, rm_height(px+ca1*12.6f, pz+sa1*12.6f)+0.10f,
                        pz + sa1*12.6f, (px+ca1*12.6f)/3.0f, (pz+sa1*12.6f)/3.0f, 164,166,128, 0,1,0, 0.97f),
                    evn(px + ca1*11.0f, rm_height(px+ca1*11.0f, pz+sa1*11.0f)+0.12f,
                        pz + sa1*11.0f, (px+ca1*11.0f)/3.0f, (pz+sa1*11.0f)/3.0f, 178,176,140, 0,1,0, 0.96f));
                /* anel de pedra escura ao redor da fonte */
                rm_tri(b_ground, vp, cam,
                    evn(px + ca0*5.6f, py + 0.17f, pz + sa0*5.6f,
                        (px+ca0*5.6f)/3.0f, (pz+sa0*5.6f)/3.0f, 150,142,130, 0,1,0, 0.9f),
                    evn(px + ca0*6.4f, py + 0.17f, pz + sa0*6.4f,
                        (px+ca0*6.4f)/3.0f, (pz+sa0*6.4f)/3.0f, 150,142,130, 0,1,0, 1.0f),
                    evn(px + ca1*6.4f, py + 0.17f, pz + sa1*6.4f,
                        (px+ca1*6.4f)/3.0f, (pz+sa1*6.4f)/3.0f, 150,142,130, 0,1,0, 1.0f));
                rm_tri(b_ground, vp, cam,
                    evn(px + ca0*5.6f, py + 0.17f, pz + sa0*5.6f,
                        (px+ca0*5.6f)/3.0f, (pz+sa0*5.6f)/3.0f, 150,142,130, 0,1,0, 0.9f),
                    evn(px + ca1*6.4f, py + 0.17f, pz + sa1*6.4f,
                        (px+ca1*6.4f)/3.0f, (pz+sa1*6.4f)/3.0f, 150,142,130, 0,1,0, 1.0f),
                    evn(px + ca1*5.6f, py + 0.17f, pz + sa1*5.6f,
                        (px+ca1*5.6f)/3.0f, (pz+sa1*5.6f)/3.0f, 150,142,130, 0,1,0, 0.9f));
                /* jatos da fonte animados (alpha, arco centro->bacia) */
                if (cfg_effects && (seg & 1) == 0) {
                    float pulse = 0.75f + 0.25f * sinf(elapsed * 4.0f + seg);
                    unsigned char ja = (unsigned char)(52 * pulse);
                    rm_tri(b_alpha, vp, cam,
                        eva(px, py + 2.75f, pz, 190, 226, 244, ja),
                        eva(px + ca0*1.3f, py + 2.15f, pz + sa0*1.3f, 170, 214, 238, ja/2),
                        eva(px + ca0*2.3f, py + 0.75f, pz + sa0*2.3f, 160, 206, 234, 0));
                }
                /* bacia + agua com brilho animado + anel de espuma */
                rm_tri(b_flat, vp, cam,
                    evn(px + ca0*2.6f, py + 0.75f, pz + sa0*2.6f, 0,0, 170,164,152, ca0,0.4f,sa0, 1.0f),
                    evn(px + ca1*2.6f, py + 0.75f, pz + sa1*2.6f, 0,0, 170,164,152, ca1,0.4f,sa1, 1.0f),
                    evn(px + ca1*2.6f, py + 0.15f, pz + sa1*2.6f, 0,0, 150,144,134, ca1,0.2f,sa1, 0.9f));
                {
                    int seg2 = (seg + 1) & 15;
                    rm_tri(b_flat, vp, cam,
                        evn(px, py + 0.68f, pz, 0,0,
                            water_center[0], water_center[1],
                            water_center[2], 0,1,0, 1.0f),
                        evn(px + ca0*2.45f, py + 0.68f, pz + sa0*2.45f,
                            0,0, water_rim[seg & 15][0], water_rim[seg & 15][1],
                            water_rim[seg & 15][2], 0,1,0, 1.0f),
                        evn(px + ca1*2.45f, py + 0.68f, pz + sa1*2.45f,
                            0,0, water_rim[seg2][0], water_rim[seg2][1],
                            water_rim[seg2][2], 0,1,0, 1.0f));
                }
                if (cfg_effects) {
                    float foam = 0.5f + 0.5f * sinf(elapsed * 3.1f + seg * 1.7f);
                    unsigned char fa = (unsigned char)(26 + 34 * foam);
                    rm_tri(b_alpha, vp, cam,
                        eva(px + ca0*2.02f, py + 0.72f, pz + sa0*2.02f, 238, 248, 250, 0),
                        eva(px + ca0*2.42f, py + 0.72f, pz + sa0*2.42f, 238, 248, 250, fa),
                        eva(px + ca1*2.42f, py + 0.72f, pz + sa1*2.42f, 238, 248, 250, fa));
                    rm_tri(b_alpha, vp, cam,
                        eva(px + ca0*2.02f, py + 0.72f, pz + sa0*2.02f, 238, 248, 250, 0),
                        eva(px + ca1*2.42f, py + 0.72f, pz + sa1*2.42f, 238, 248, 250, fa),
                        eva(px + ca1*2.02f, py + 0.72f, pz + sa1*2.02f, 238, 248, 250, 0));
                }
            }
            emit_oriented_box(b_flat, vp, cam,
                mge_vec3_make(px, py + 1.5f, pz),
                mge_vec3_make(1,0,0), mge_vec3_make(0,1,0),
                mge_vec3_make(0,0,1), 0.32f, 0.85f, 0.32f, 176,170,158);
            rm_blob(b_flat, vp, cam, px, py + 2.6f, pz, 0.85f, 0.55f,
                    (unsigned char)(140 + 30 * wpulse),
                    (unsigned char)(190 + 26 * wpulse), 228, 4242);
            for (seg = 0; seg < 8; seg++) {
                float a = seg / 8.0f * 6.2832f + 0.39f;
                float tx = px + cosf(a) * 16.0f;
                float tz = pz + sinf(a) * 16.0f;
                float bx = px + cosf(a) * 8.6f;
                float bz = pz + sinf(a) * 8.6f;
                rm_tree(b_ground, b_alpha, vp, cam, tx, tz, 0.92f,
                        (unsigned)(900 + seg * 13));
                /* banco virado p/ fonte */
                emit_oriented_box(b_flat, vp, cam,
                    mge_vec3_make(bx, rm_height(bx,bz) + 0.48f, bz),
                    mge_vec3_make(-sinf(a),0,cosf(a)),
                    mge_vec3_make(0,1,0),
                    mge_vec3_make(cosf(a),0,sinf(a)),
                    0.95f, 0.07f, 0.26f, 168, 128, 88);
                emit_oriented_box(b_flat, vp, cam,
                    mge_vec3_make(bx - sinf(a)*0.75f, rm_height(bx,bz) + 0.22f, bz + cosf(a)*0.75f),
                    mge_vec3_make(-sinf(a),0,cosf(a)), mge_vec3_make(0,1,0),
                    mge_vec3_make(cosf(a),0,sinf(a)), 0.07f, 0.22f, 0.22f, 112, 106, 100);
                emit_oriented_box(b_flat, vp, cam,
                    mge_vec3_make(bx + sinf(a)*0.75f, rm_height(bx,bz) + 0.22f, bz - cosf(a)*0.75f),
                    mge_vec3_make(-sinf(a),0,cosf(a)), mge_vec3_make(0,1,0),
                    mge_vec3_make(cosf(a),0,sinf(a)), 0.07f, 0.22f, 0.22f, 112, 106, 100);
                emit_oriented_box(b_flat, vp, cam,
                    mge_vec3_make(bx + cosf(a)*0.3f,
                                  rm_height(bx,bz) + 0.85f,
                                  bz + sinf(a)*0.3f),
                    mge_vec3_make(-sinf(a),0,cosf(a)),
                    mge_vec3_make(0,1,0),
                    mge_vec3_make(cosf(a),0,sinf(a)),
                    0.95f, 0.34f, 0.06f, 158, 118, 80);
            }
            /* bancas da praca (modelos 3D, LOD por distancia) */
            if (plaza_d2 < 70.0f * 70.0f) {
                int kdetail = plaza_d2 < 42.0f * 42.0f;
                rm_kiosk(b_flat, vp, cam, px + 12.9f, pz + 5.2f,
                         -0.4f, kdetail, 64, 140, 84);
                rm_kiosk(b_flat, vp, cam, px - 11.8f, pz + 7.4f,
                         0.55f, kdetail, 196, 84, 60);
                rm_mission_marker(b_flat, vp, cam, px + 12.9f,
                                  rm_height(px + 12.9f, pz + 5.2f) + 3.6f,
                                  pz + 5.2f, elapsed);
            }
            /* 0240 vida na praca: 14 pessoas andando no anel */
            if (plaza_d2 < 75.0f * 75.0f) {
                int pi;
                for (pi = 0; pi < 9; pi++) {
                    float ang = elapsed * (0.035f + (pi % 3) * 0.008f) +
                                pi * 0.449f;
                    float rad = 8.8f + (pi % 4) * 1.35f;
                    float tx = px + cosf(ang) * rad;
                    float tz = pz + sinf(ang) * rad;
                    rm_person(b_flat, vp, cam, tx, tz,
                              -ang + 1.5708f, pi * 1.37f, elapsed,
                              (unsigned)(pi * 17 + 3));
                }
                /* postes da praca com globo claro */
                for (pi = 0; pi < 6; pi++) {
                    float ang = pi * 1.0472f + 0.52f;
                    float tx = px + cosf(ang) * 10.4f;
                    float tz = pz + sinf(ang) * 10.4f;
                    float ty = rm_height(tx, tz);
                    emit_oriented_box(b_flat, vp, cam,
                        mge_vec3_make(tx, ty + 1.7f, tz),
                        mge_vec3_make(1,0,0), mge_vec3_make(0,1,0),
                        mge_vec3_make(0,0,1), 0.06f, 1.7f, 0.06f,
                        58, 62, 68);
                    emit_oriented_box(b_flat, vp, cam,
                        mge_vec3_make(tx, ty + 3.55f, tz),
                        mge_vec3_make(1,0,0), mge_vec3_make(0,1,0),
                        mge_vec3_make(0,0,1), 0.22f, 0.22f, 0.22f,
                        246, 238, 204);
                }
            }
            /* tufos de grama/flores no anel externo (so perto) */
            if (plaza_d2 < 55.0f * 55.0f) {
                int t;
                for (t = 0; t < 14; t++) {
                    float a = hash01(t, 41, 1) * 6.2832f;
                    float r = 12.9f + hash01(t, 41, 2) * 3.4f;
                    float tx = px + cosf(a) * r, tz = pz + sinf(a) * r;
                    float ddx2 = tx - cam.x, ddz2 = tz - cam.z;
                    if (ddx2*ddx2 + ddz2*ddz2 > 38.0f * 38.0f) continue;
                    if (tz < pz && tx > px - 1.0f && tx < px + 7.5f)
                        continue; /* calcadao livre */
                    if (t % 3 == 0)
                        rm_bush(b_ground, b_alpha, vp, cam, tx, tz, 1.0f,
                                (unsigned)(7100 + t * 53));
                    else
                        rm_tuft(b_flat, vp, cam, tx, tz,
                                (unsigned)(7000 + t * 37));
                }
            }
            rm_direct_end(direct);
        }
    }
    /* ---- pracas reais: gramado com AO/noise + arvores + tufos ---- */
    for (i = 0; i < RM_PARK_COUNT; i++) {
        int off = rm_park_meta[i][0], cnt = rm_park_meta[i][1];
        float cx = rm_park_cx[i], cz = rm_park_cz[i];
        float cy = rm_height(cx, cz) + 0.07f;
        if ((cx-cam.x)*(cx-cam.x) + (cz-cam.z)*(cz-cam.z) > 110.0f*110.0f)
            continue;
        /* 0203: leque do gramado REMOVIDO -- triangulos gigantes
         * do poligono OSM afundavam sob o terreno SRTM e o relevo
         * vazava como faixa retangular escura no print. O terreno
         * ja e grama; arvores/tufos do parque continuam. */
        for (k = 0; k < 0; k++) {
            float x0 = rm_pt(rm_park_pts, off + k, 0);
            float z0 = rm_pt(rm_park_pts, off + k, 1);
            float x1 = rm_pt(rm_park_pts, off + (k + 1) % cnt, 0);
            float z1 = rm_pt(rm_park_pts, off + (k + 1) % cnt, 1);
            /* AO de canto: borda do gramado escurece, centro respira;
             * variacao deterministica por vertice (sem xadrez) */
            float n0 = 0.94f + hash01((int)(x0 * 2), (int)(z0 * 2), 31) * 0.12f;
            float n1 = 0.94f + hash01((int)(x1 * 2), (int)(z1 * 2), 31) * 0.12f;
            rm_tri(b_ground, vp, cam,
                evn(cx, cy, cz, cx/6.0f, cz/6.0f, 196, 214, 132, 0, 1, 0, 1.0f /* 0200 parque=terreno */),
                evn(x0, rm_height(x0, z0) + 0.07f, z0, x0/6.0f, z0/6.0f,
                    rm_clamp_c(188 * n0), rm_clamp_c(210 * n0),
                    rm_clamp_c(130 * n0), 0, 1, 0, 1.0f),
                evn(x1, rm_height(x1, z1) + 0.07f, z1, x1/6.0f, z1/6.0f,
                    rm_clamp_c(188 * n1), rm_clamp_c(210 * n1),
                    rm_clamp_c(130 * n1), 0, 1, 0, 1.0f));
        }
        /* arvores da praca em grade irregular deterministica */
        {
            int gx, gz, placed = 0;
            for (gz = -4; gz <= 4 && placed < 10; gz++)
            for (gx = -4; gx <= 4 && placed < 10; gx++) {
                float tx = cx + gx * 5.2f +
                           (hash01(i, gx + 9, gz + 9) - 0.5f) * 3.0f;
                float tz = cz + gz * 5.2f +
                           (hash01(i, gz + 4, gx + 4) - 0.5f) * 3.0f;
                float ddx = tx - cam.x, ddz = tz - cam.z;
                if (!rm_point_in_poly(tx, tz, rm_park_pts, off, cnt))
                    continue;
                if ((tx-RM_SPAWN_X)*(tx-RM_SPAWN_X) +
                    (tz-RM_SPAWN_Z)*(tz-RM_SPAWN_Z) < 21.0f*21.0f)
                    continue;
                if (ddx*ddx + ddz*ddz > 52.0f * 52.0f) continue;
                rm_tree(b_ground, b_alpha, vp, cam, tx, tz,
                        0.9f + hash01(i, gx, gz) * 0.5f,
                        (unsigned)(i * 977 + gx * 31 + gz * 7 + 400));
                placed++;
            }
        }
        /* tufos/flores do parque (perto, dentro do poligono) */
        {
            int gx, gz, placed = 0;
            for (gz = -5; gz <= 5 && placed < 20; gz++)
            for (gx = -5; gx <= 5 && placed < 20; gx++) {
                float tx = cx + gx * 3.7f +
                           (hash01(i + 60, gx + 9, gz + 9) - 0.5f) * 2.4f;
                float tz = cz + gz * 3.7f +
                           (hash01(i + 60, gz + 4, gx + 4) - 0.5f) * 2.4f;
                float ddx = tx - cam.x, ddz = tz - cam.z;
                if (ddx*ddx + ddz*ddz > 36.0f * 36.0f) continue;
                if ((tx-RM_SPAWN_X)*(tx-RM_SPAWN_X) +
                    (tz-RM_SPAWN_Z)*(tz-RM_SPAWN_Z) < 13.0f*13.0f)
                    continue; /* piso da praca fica limpo */
                if (!rm_point_in_poly(tx, tz, rm_park_pts, off, cnt))
                    continue;
                if (placed % 5 == 2)
                    rm_bush(b_ground, b_alpha, vp, cam, tx, tz,
                            0.85f + hash01(i, gx, gz) * 0.5f,
                            (unsigned)(i * 7919 + gx * 131 + gz * 17 + 5000));
                else
                    rm_tuft(b_flat, vp, cam, tx, tz,
                            (unsigned)(i * 31337 + gx * 101 + gz * 17 + 9000));
                placed++;
            }
        }
    }
    /* ---- ruas reais: asfalto strip ribbon subdividido seguindo o
     * relevo (trecho continuo visivel = 1 strip; trecho cortado
     * quebra o strip), calcada lista sob o asfalto (perto), faixa
     * so em arterial (cls 1), material por classe da via ---- */
    for (i = 0; i < RM_ROAD_COUNT; i++) {
        int off = rm_road_meta[i][0], cnt = rm_road_meta[i][1];
        float w = rm_road_meta[i][2] * 0.1f;
        int cls = rm_road_meta[i][3];
        float u_acc = 0.0f;
        /* cls1 arterial: asfalto escuro/frio, UV /4; cls0 local:
         * asfalto gasto claro/terroso, UV /3, calcada mais escura */
        unsigned char ar0 = cls ? 176 : 198, ag0 = cls ? 178 : 190,
                      ab0 = cls ? 186 : 176;
        unsigned char ar1 = cls ? 168 : 190, ag1 = cls ? 170 : 182,
                      ab1 = cls ? 178 : 168;
        unsigned char sr = cls ? 218 : 206, sg = cls ? 210 : 196,
                      sb = cls ? 198 : 182;
        float uv_div = cls ? 4.0f : 3.0f;
        for (k = 0; k + 1 < cnt; k++) {
            float x0 = rm_pt(rm_road_pts, off + k, 0);
            float z0 = rm_pt(rm_road_pts, off + k, 1);
            float x1 = rm_pt(rm_road_pts, off + k + 1, 0);
            float z1 = rm_pt(rm_road_pts, off + k + 1, 1);
            float mx = (x0 + x1) * 0.5f, mz = (z0 + z1) * 0.5f;
            float dx = x1 - x0, dz = z1 - z0;
            float len = sqrtf(dx*dx + dz*dz);
            float px, pz, hw, sw;
            int side, sub, s;
            emit_vertex pairs[42]; /* sub <= 20 => 21 pares */
            int sub_vis[20];
            if (len < 0.5f) continue;
            /* pre-cull do trecho inteiro (EE: nao calcula pares) */
            {
                float reach = 115.0f + len * 0.5f;
                if ((mx-cam.x)*(mx-cam.x) + (mz-cam.z)*(mz-cam.z) >
                    reach * reach) { u_acc += len; continue; }
            }
            px = -dz / len; pz = dx / len;
            hw = w * 0.5f; sw = hw + (cls ? 1.6f : 1.2f);
            sub = (int)(len / 16.0f) + 1;
            if (sub > 20) sub = 20;
            for (s = 0; s <= sub; s++) {
                float t = (float)s / sub;
                float cxp = x0 + dx * t, czp = z0 + dz * t;
                float y = rm_height(cxp, czp) + 0.16f;
                float u = (u_acc + len * t) / uv_div;
                /* AO de borda do asfalto (junto a calcada) */
                pairs[s * 2] = evn(cxp + px*hw, y, czp + pz*hw,
                    u, -hw/uv_div, ar0, ag0, ab0, 0, 1, 0, 0.93f);
                pairs[s * 2 + 1] = evn(cxp - px*hw, y, czp - pz*hw,
                    u, hw/uv_div, ar1, ag1, ab1, 0, 1, 0, 0.93f);
            }
            for (s = 0; s < sub; s++) {
                float t0 = (float)s / sub, t1 = (float)(s + 1) / sub;
                float smx = x0 + dx * (t0 + t1) * 0.5f;
                float smz = z0 + dz * (t0 + t1) * 0.5f;
                float ddx = smx - cam.x, ddz = smz - cam.z;
                float dist2 = ddx * ddx + ddz * ddz;
                sub_vis[s] = dist2 < 115.0f * 115.0f &&
                    box_visible(smx, rm_height(smx, smz) + 0.2f, smz,
                                fabsf(dx) / sub * 0.5f + hw + 1.0f, 2.5f,
                                fabsf(dz) / sub * 0.5f + hw + 1.0f);
                if (!sub_vis[s]) continue;
                {
                int direct = rm_direct_begin(smx, rm_height(smx, smz),
                                             smz, len / sub * 0.5f + sw + 1.0f);
                float ax0 = x0 + dx * t0, az0 = z0 + dz * t0;
                float ax1 = x0 + dx * t1, az1 = z0 + dz * t1;
                /* calcada lista (b_ground) so perto: longe e subpixel
                 * e a regiao strip do b_ground e do terreno */
                if (dist2 < 70.0f * 70.0f) {
                    rm_tri(b_ground, vp, cam,
                        evn(ax0+px*sw, rm_height(ax0+px*sw, az0+pz*sw)+0.10f,
                            az0+pz*sw, (ax0+px*sw)/3.0f, (az0+pz*sw)/3.0f, sr,sg,sb, 0,1,0, 0.94f),
                        evn(ax0-px*sw, rm_height(ax0-px*sw, az0-pz*sw)+0.10f,
                            az0-pz*sw, (ax0-px*sw)/3.0f, (az0-pz*sw)/3.0f,
                            (unsigned char)(sr-10),(unsigned char)(sg-10),(unsigned char)(sb-10), 0,1,0, 0.90f),
                        evn(ax1-px*sw, rm_height(ax1-px*sw, az1-pz*sw)+0.10f,
                            az1-pz*sw, (ax1-px*sw)/3.0f, (az1-pz*sw)/3.0f,
                            (unsigned char)(sr-10),(unsigned char)(sg-10),(unsigned char)(sb-10), 0,1,0, 0.90f));
                    rm_tri(b_ground, vp, cam,
                        evn(ax0+px*sw, rm_height(ax0+px*sw, az0+pz*sw)+0.10f,
                            az0+pz*sw, (ax0+px*sw)/3.0f, (az0+pz*sw)/3.0f, sr,sg,sb, 0,1,0, 0.94f),
                        evn(ax1-px*sw, rm_height(ax1-px*sw, az1-pz*sw)+0.10f,
                            az1-pz*sw, (ax1-px*sw)/3.0f, (az1-pz*sw)/3.0f,
                            (unsigned char)(sr-10),(unsigned char)(sg-10),(unsigned char)(sb-10), 0,1,0, 0.90f),
                        evn(ax1+px*sw, rm_height(ax1+px*sw, az1+pz*sw)+0.10f,
                            az1+pz*sw, (ax1+px*sw)/3.0f, (az1+pz*sw)/3.0f, sr,sg,sb, 0,1,0, 0.94f));
                }
                /* faixa central tracejada so arterial, fase por u */
                if (cls && dist2 < 80.0f * 80.0f &&
                    ((int)((u_acc + len * t0) / 6.0f) & 1) == 0) {
                    float ex = dx / len * 1.5f, ez = dz / len * 1.5f;
                    float qx = px * 0.16f, qz = pz * 0.16f;
                    float yy = rm_height(smx, smz) + 0.20f;
                    rm_tri(b_flat, vp, cam,
                        evn(smx-ex+qx, yy, smz-ez+qz, 0,0, 238,228,190, 0,1,0, 1.0f),
                        evn(smx-ex-qx, yy, smz-ez-qz, 0,0, 238,228,190, 0,1,0, 1.0f),
                        evn(smx+ex-qx, yy, smz+ez-qz, 0,0, 238,228,190, 0,1,0, 1.0f));
                    rm_tri(b_flat, vp, cam,
                        evn(smx-ex+qx, yy, smz-ez+qz, 0,0, 238,228,190, 0,1,0, 1.0f),
                        evn(smx+ex-qx, yy, smz+ez-qz, 0,0, 238,228,190, 0,1,0, 1.0f),
                        evn(smx+ex+qx, yy, smz+ez+qz, 0,0, 238,228,190, 0,1,0, 1.0f));
                }
                rm_direct_end(direct);
                }
            }
            /* asfalto: runs contiguos visiveis viram strip (ou lista
             * se a 1a emissao decidiu lista); run cortado nao emite */
            for (s = 0; s < sub; ) {
                int start;
                if (!sub_vis[s]) { s++; continue; }
                start = s;
                while (s < sub && sub_vis[s]) s++;
                rm_ribbon_emit(b_road, vp, cam, pairs + start * 2,
                               s - start + 1, &road_mode);
            }
            /* arvores/postes de rua: trecho longo ganha 2 pontos */
            {
                int npt = len > 55.0f ? 2 : 1, pi;
                for (pi = 0; pi < npt; pi++) {
                    float ft = npt == 1 ? 0.5f : (pi ? 0.75f : 0.25f);
                    float fx = x0 + dx * ft, fz = z0 + dz * ft;
                    for (side = -1; side <= 1; side += 2) {
                        float tx = fx + px * side * (hw + 2.3f);
                        float tz = fz + pz * side * (hw + 2.3f);
                        float ddx = tx - cam.x, ddz = tz - cam.z;
                        unsigned int seed = (unsigned)(i * 131 + k * 17 +
                                                       pi * 7 +
                                                       (side > 0 ? 5 : 0));
                        if (ddx*ddx + ddz*ddz > 50.0f * 50.0f) continue;
                        if (hash01((int)seed, 1, 2) < 0.42f)
                            rm_tree(b_ground, b_alpha, vp, cam, tx, tz,
                                    0.8f + hash01((int)seed, 4, 4) * 0.45f, seed);
                        else if (cfg_effects) {
                            float y = rm_height(tx, tz);
                            emit_oriented_box(b_flat, vp, cam,
                                mge_vec3_make(tx, y + 2.6f, tz),
                                mge_vec3_make(1,0,0), mge_vec3_make(0,1,0),
                                mge_vec3_make(0,0,1), 0.07f, 2.6f, 0.07f,
                                70, 74, 80);
                            emit_oriented_box(b_flat, vp, cam,
                                mge_vec3_make(tx - px * side * 0.8f, y + 5.15f,
                                              tz - pz * side * 0.8f),
                                mge_vec3_make(px,0,pz), mge_vec3_make(0,1,0),
                                mge_vec3_make(-pz,0,px), 0.85f, 0.06f, 0.06f,
                                70, 74, 80);
                            emit_oriented_box(b_flat, vp, cam,
                                mge_vec3_make(tx - px * side * 1.55f, y + 5.05f,
                                              tz - pz * side * 1.55f),
                                mge_vec3_make(1,0,0), mge_vec3_make(0,1,0),
                                mge_vec3_make(0,0,1), 0.34f, 0.09f, 0.18f,
                                240, 232, 200);
                        }
                    }
                }
            }
            u_acc += len;
        }
    }
    /* ---- predios reais: iteracao pela grade espacial (celulas
     * 32m, perto primeiro p/ o teto VU1 cortar longe, nao perto),
     * fachada strip com AO assada em 2 alturas + escurecimento
     * direcional (sol +x/+z), distrito define tint/telhado/vitrine,
     * detalhes 3D perto (sacada/AC/placa/porta/caixa d'agua) ---- */
    {
        int cells[100], ncells = 0, ci;
        float cell_d2[100];
        int gx0 = (int)((cam.x - 112.0f + 160.0f) / 32.0f);
        int gx1 = (int)((cam.x + 112.0f + 160.0f) / 32.0f);
        int gz0 = (int)((cam.z - 112.0f + 160.0f) / 32.0f);
        int gz1 = (int)((cam.z + 112.0f + 160.0f) / 32.0f);
        int gx, gz;
        if (gx0 < 0) gx0 = 0;
        if (gz0 < 0) gz0 = 0;
        if (gx1 > 9) gx1 = 9;
        if (gz1 > 9) gz1 = 9;
        for (gz = gz0; gz <= gz1; gz++)
        for (gx = gx0; gx <= gx1; gx++) {
            float ccx = -160.0f + gx * 32.0f + 16.0f;
            float ccz = -160.0f + gz * 32.0f + 16.0f;
            float ddx = ccx - cam.x, ddz = ccz - cam.z;
            if (ddx*ddx + ddz*ddz > 140.0f * 140.0f) continue;
            cells[ncells] = gz * 10 + gx;
            cell_d2[ncells] = ddx*ddx + ddz*ddz;
            ncells++;
        }
        for (ci = 1; ci < ncells; ci++) { /* insertion sort: perto 1o */
            int cv = cells[ci], cj = ci - 1;
            float dv = cell_d2[ci];
            while (cj >= 0 && cell_d2[cj] > dv) {
                cells[cj + 1] = cells[cj];
                cell_d2[cj + 1] = cell_d2[cj];
                cj--;
            }
            cells[cj + 1] = cv; cell_d2[cj + 1] = dv;
        }
        for (ci = 0; ci < ncells; ci++) {
            int gi;
            for (gi = rm_grid_start[cells[ci]];
                 gi < rm_grid_start[cells[ci] + 1]; gi++) {
        int off, cnt, roof, dist, detail, direct, door_done = 0;
        float h, cx, cz, base, dist2, fogf;
        unsigned char col[3], rr, rg, rb;
        i = rm_grid_items[gi];
        off = rm_building_meta[i][0];
        cnt = rm_building_meta[i][1];
        h = rm_building_meta[i][2] * 0.01f;
        roof = rm_building_meta[i][3];
        cx = rm_bld_cx[i]; cz = rm_bld_cz[i];
        dist2 = (cx-cam.x)*(cx-cam.x) + (cz-cam.z)*(cz-cam.z);
        if (dist2 > 112.0f * 112.0f) continue;
        base = rm_height(cx, cz);
        if (!box_visible(cx, base + h * 0.5f, cz, 16.0f, h, 16.0f))
            continue;
        /* detalhe com histerese: liga <58m, desliga >66m */
        if (dist2 < 42.0f * 42.0f) rm_bld_detail[i] = 1;
        else if (dist2 > 50.0f * 50.0f) rm_bld_detail[i] = 0;
        detail = rm_bld_detail[i];
        dist = rm_district(cx, cz);
        fogf = rm_fog_fade(dist2);
        col[0] = palette[rm_building_meta[i][4] & 7][0];
        col[1] = palette[rm_building_meta[i][4] & 7][1];
        col[2] = palette[rm_building_meta[i][4] & 7][2];
        /* tint de distrito: centro quente/saturado, residencial
         * pastel, leste frio/claro; fade p/ fog na banda final */
        if (dist == RM_DIST_CENTRO)
            rm_tint(&col[0], &col[1], &col[2], 1.00f, 0.99f, 0.96f, fogf);
        else if (dist == RM_DIST_LESTE)
            rm_tint(&col[0], &col[1], &col[2], 0.95f, 1.00f, 1.06f, fogf);
        else
            rm_tint(&col[0], &col[1], &col[2], 0.99f, 1.01f, 0.97f, fogf);
        /* telhado por distrito: centro terracota forte, residencial
         * varia por hash, leste laje clara predominante */
        if (roof) {
            if (dist == RM_DIST_CENTRO) { rr = 176; rg = 94; rb = 66; }
            else if (dist == RM_DIST_LESTE) { rr = 164; rg = 108; rb = 84; }
            else if (hash01(i, 3, 3) < 0.5f) { rr = 168; rg = 96; rb = 72; }
            else { rr = 146; rg = 104; rb = 82; }
        } else {
            if (dist == RM_DIST_LESTE) { rr = 176; rg = 172; rb = 164; }
            else if (dist == RM_DIST_CENTRO) { rr = 158; rg = 146; rb = 132; }
            else { rr = 150; rg = 142; rb = 134; }
        }
        rm_tint(&rr, &rg, &rb, 1.0f, 1.0f, 1.0f, fogf);
        {
            float hx = (rm_bld_x1[i] - rm_bld_x0[i]) * 0.5f + 1.0f;
            float hz = (rm_bld_z1[i] - rm_bld_z0[i]) * 0.5f + 1.0f;
            float hy = h * 0.5f + 1.6f;
            direct = rm_direct_begin(cx, base + h * 0.5f, cz,
                sqrtf(hx*hx + hz*hz + hy*hy));
        }
        {
            float per = 0.0f;
            for (k = 0; k < cnt; k++) {
                int k2 = (k + 1) % cnt;
                float x0 = rm_pt(rm_building_pts, off + k, 0);
                float z0 = rm_pt(rm_building_pts, off + k, 1);
                float x1 = rm_pt(rm_building_pts, off + k2, 0);
                float z1 = rm_pt(rm_building_pts, off + k2, 1);
                float dx = x1 - x0, dz = z1 - z0;
                float len = sqrtf(dx*dx + dz*dz);
                float nx, nz, u0, u1, v1, facing, orient, shade;
                unsigned char wc[3], bc[3], tc[3];
                emit_vertex col0[3], col1[3];
                int rows;
                if (len < 0.3f) continue;
                nx = dz / len; nz = -dx / len;
                if (((x0 - cx) * nx + (z0 - cz) * nz) < 0.0f) {
                    nx = -nx; nz = -nz;
                }
                facing = nx * (cam.x - x0) + nz * (cam.z - z0);
                if (facing < -0.5f) { /* parede de costas */
                    per += len;
                    continue;
                }
                if (facing < 0.55f) {
                    /* strip sem clipping CPU: parede cruzando o
                     * near-plane (camera junto ao plano e ao
                     * segmento) e pulada; parede de raspao longe
                     * continua (winding invertido abaixo) */
                    float mdx = (x0 + x1) * 0.5f - cam.x;
                    float mdz = (z0 + z1) * 0.5f - cam.z;
                    float reach = len * 0.5f + 1.2f;
                    if (mdx * mdx + mdz * mdz < reach * reach) {
                        per += len;
                        continue;
                    }
                }
                /* AO/lightmap assada: orientacao vs sol (+x/+z),
                 * sutil p/ nao dobrar o Gouraud do VU1 */
                orient = (nx + nz) * 0.7071f; /* -1..1 */
                shade = 0.93f + 0.07f * orient;
                wc[0] = col[0]; wc[1] = col[1]; wc[2] = col[2];
                rm_tint(&wc[0], &wc[1], &wc[2], shade, shade, shade, 0.0f);
                bc[0] = wc[0]; bc[1] = wc[1]; bc[2] = wc[2];
                rm_tint(&bc[0], &bc[1], &bc[2], 0.86f, 0.84f, 0.82f, 0.0f);
                tc[0] = wc[0]; tc[1] = wc[1]; tc[2] = wc[2];
                rm_tint(&tc[0], &tc[1], &tc[2], 1.03f, 1.03f, 1.02f, 0.0f);
                u0 = per / 8.4f; u1 = (per + len) / 8.4f; /* 0230 janela legivel */
                v1 = h / 8.4f;
                rows = detail ? 3 : 2;
                col0[0] = evn(x0, base - 1.2f, z0, u0, v1 + 0.09f,
                    bc[0], bc[1], bc[2], nx, -0.15f, nz,
                    0.52f + 0.07f * orient);
                col1[0] = evn(x1, base - 1.2f, z1, u1, v1 + 0.09f,
                    bc[0], bc[1], bc[2], nx, -0.15f, nz,
                    0.52f + 0.07f * orient);
                if (rows == 3) {
                    /* faixa intermediaria: gradiente de AO em
                     * 2 alturas (base escura -> meio -> topo) */
                    float hm = h * 0.34f;
                    if (hm > 2.8f) hm = 2.8f;
                    if (hm < 1.4f) hm = 1.4f;
                    col0[1] = evn(x0, base + hm, z0, u0, (h - hm) / 8.4f,
                        wc[0], wc[1], wc[2], nx, 0.10f, nz,
                        0.83f + 0.06f * orient);
                    col1[1] = evn(x1, base + hm, z1, u1, (h - hm) / 8.4f,
                        wc[0], wc[1], wc[2], nx, 0.10f, nz,
                        0.83f + 0.06f * orient);
                    col0[2] = evn(x0, base + h, z0, u0, 0.0f,
                        tc[0], tc[1], tc[2], nx, 0.35f, nz, 0.98f);
                    col1[2] = evn(x1, base + h, z1, u1, 0.0f,
                        tc[0], tc[1], tc[2], nx, 0.35f, nz, 0.98f);
                } else {
                    col0[1] = evn(x0, base + h, z0, u0, 0.0f,
                        tc[0], tc[1], tc[2], nx, 0.35f, nz, 0.98f);
                    col1[1] = evn(x1, base + h, z1, u1, 0.0f,
                        tc[0], tc[1], tc[2], nx, 0.35f, nz, 0.98f);
                }
                rm_wall_emit(b_build, vp, cam, col0, col1, rows,
                             facing < 0.0f, &build_mode);
                if (detail) {
                    float ox = nx * 0.07f, oz = nz * 0.07f;
                    float mxw = (x0 + x1) * 0.5f, mzw = (z0 + z1) * 0.5f;
                    mge_vec3 bx = mge_vec3_make(dx / len, 0, dz / len);
                    mge_vec3 by = mge_vec3_make(0, 1, 0);
                    mge_vec3 bz = mge_vec3_make(-dz / len, 0, dx / len);
                    if (dist == RM_DIST_CENTRO && h > 4.0f) {
                        /* terreo comercial SO no centro: vitrine +
                         * toldo + placa */
                        static const unsigned char awn[4][3] = {
                            {176,64,52},{52,110,140},{64,140,84},{196,140,52}};
                        const unsigned char *ac = awn[(i + k) & 3];
                        emit_vertex s0 = evn(x0+ox, base+0.1f, z0+oz, 0,0, 46,58,72, nx,0.1f,nz, 0.9f);
                        emit_vertex s1 = evn(x1+ox, base+0.1f, z1+oz, 0,0, 46,58,72, nx,0.1f,nz, 0.9f);
                        emit_vertex s2 = evn(x1+ox, base+2.7f, z1+oz, 0,0, 62,78,96, nx,0.2f,nz, 1.0f);
                        emit_vertex s3 = evn(x0+ox, base+2.7f, z0+oz, 0,0, 62,78,96, nx,0.2f,nz, 1.0f);
                        rm_tri(b_flat, vp, cam, s0, s1, s2);
                        rm_tri(b_flat, vp, cam, s0, s2, s3);
                        rm_tri(b_flat, vp, cam, s0, s2, s1);
                        rm_tri(b_flat, vp, cam, s0, s3, s2);
                        {
                            float ax2 = nx * 0.85f, az2 = nz * 0.85f;
                            emit_vertex w0 = evn(x0+ox, base+3.05f, z0+oz, 0,0, ac[0],ac[1],ac[2], nx,0.7f,nz, 1.0f);
                            emit_vertex w1 = evn(x1+ox, base+3.05f, z1+oz, 0,0, ac[0],ac[1],ac[2], nx,0.7f,nz, 1.0f);
                            emit_vertex w2 = evn(x1+ax2, base+2.62f, z1+az2, 0,0, ac[0],ac[1],ac[2], nx,0.7f,nz, 0.95f);
                            emit_vertex w3 = evn(x0+ax2, base+2.62f, z0+az2, 0,0, ac[0],ac[1],ac[2], nx,0.7f,nz, 0.95f);
                            rm_tri(b_flat, vp, cam, w0, w1, w2);
                            rm_tri(b_flat, vp, cam, w0, w2, w3);
                            rm_tri(b_flat, vp, cam, w0, w2, w1);
                            rm_tri(b_flat, vp, cam, w0, w3, w2);
                        }
                        if (dist2 < 50.0f * 50.0f && len > 3.5f) {
                            /* placa comercial sobre o toldo */
                            float pw = len * 0.36f;
                            if (pw > 2.3f) pw = 2.3f;
                            emit_oriented_box(b_flat, vp, cam,
                                mge_vec3_make(mxw + nx * 0.20f,
                                              base + 3.62f,
                                              mzw + nz * 0.20f),
                                bx, by, bz, pw, 0.34f, 0.09f,
                                ac[0], ac[1], ac[2]);
                        }
                    } else if (!door_done && len > 3.2f &&
                               hash01(i, 1, 1) < 0.85f) {
                        /* porta residencial/leste + degrau */
                        float dw = 0.52f;
                        float ddxw = bx.x * dw, ddzw = bx.z * dw;
                        emit_vertex d0 = evn(mxw-ddxw+ox, base+0.05f, mzw-ddzw+oz, 0,0, 92,64,44, nx,0.1f,nz, 0.9f);
                        emit_vertex d1 = evn(mxw+ddxw+ox, base+0.05f, mzw+ddzw+oz, 0,0, 92,64,44, nx,0.1f,nz, 0.9f);
                        emit_vertex d2 = evn(mxw+ddxw+ox, base+2.15f, mzw+ddzw+oz, 0,0, 108,76,52, nx,0.2f,nz, 1.0f);
                        emit_vertex d3 = evn(mxw-ddxw+ox, base+2.15f, mzw-ddzw+oz, 0,0, 108,76,52, nx,0.2f,nz, 1.0f);
                        rm_tri(b_flat, vp, cam, d0, d1, d2);
                        rm_tri(b_flat, vp, cam, d0, d2, d3);
                        rm_tri(b_flat, vp, cam, d0, d2, d1);
                        rm_tri(b_flat, vp, cam, d0, d3, d2);
                        emit_oriented_box(b_flat, vp, cam,
                            mge_vec3_make(mxw + nx * 0.35f, base + 0.09f,
                                          mzw + nz * 0.35f),
                            bx, by, bz, 0.75f, 0.09f, 0.35f,
                            196, 188, 172);
                        door_done = 1;
                    }
                    /* sacada (perto, predio alto): laje + gradil */
                    if (dist2 < 38.0f * 38.0f && h > 6.5f && len > 4.5f &&
                        hash01(i, k, 5) < 0.55f) {
                        float bw = len * 0.28f;
                        float byy = base + (h > 10.0f &&
                            hash01(i, k, 8) < 0.5f ? 6.1f : 3.15f);
                        if (bw > 1.7f) bw = 1.7f;
                        emit_oriented_box(b_flat, vp, cam,
                            mge_vec3_make(mxw + nx * 0.58f, byy,
                                          mzw + nz * 0.58f),
                            bx, by, bz, bw, 0.08f, 0.58f,
                            214, 206, 192);
                        {
                            float fx = mxw + nx * 1.14f, fz = mzw + nz * 1.14f;
                            float ex = bx.x * bw, ez = bx.z * bw;
                            emit_vertex r0 = evn(fx-ex, byy+0.06f, fz-ez, 0,0, 70,74,80, nx,0.2f,nz, 0.95f);
                            emit_vertex r1 = evn(fx+ex, byy+0.06f, fz+ez, 0,0, 70,74,80, nx,0.2f,nz, 0.95f);
                            emit_vertex r2 = evn(fx+ex, byy+0.62f, fz+ez, 0,0, 88,92,98, nx,0.3f,nz, 1.0f);
                            emit_vertex r3 = evn(fx-ex, byy+0.62f, fz-ez, 0,0, 88,92,98, nx,0.3f,nz, 1.0f);
                            rm_tri(b_flat, vp, cam, r0, r1, r2);
                            rm_tri(b_flat, vp, cam, r0, r2, r3);
                            rm_tri(b_flat, vp, cam, r0, r2, r1);
                            rm_tri(b_flat, vp, cam, r0, r3, r2);
                        }
                        if (hash01(i, k, 9) < 0.5f) /* floreira */
                            emit_oriented_box(b_flat, vp, cam,
                                mge_vec3_make(mxw + nx * 0.95f,
                                              byy + 0.30f,
                                              mzw + nz * 0.95f),
                                bx, by, bz, bw * 0.7f, 0.16f, 0.18f,
                                84, 140, 70);
                    }
                    /* caixa de ar-condicionado na fachada */
                    if (dist2 < 45.0f * 45.0f && h > 5.0f &&
                        hash01(i, k, 6) < 0.5f) {
                        float along = (hash01(i, k, 7) - 0.5f) * len * 0.55f;
                        float ay = base + 2.9f +
                            hash01(i, k, 10) * (h - 4.2f);
                        emit_oriented_box(b_flat, vp, cam,
                            mge_vec3_make(mxw + bx.x * along + nx * 0.30f,
                                          ay,
                                          mzw + bx.z * along + nz * 0.30f),
                            bx, by, bz, 0.44f, 0.31f, 0.24f,
                            206, 208, 210);
                    }
                    /* cornija: faixa saliente no topo da fachada */
                    {
                        float cox = nx * 0.22f, coz = nz * 0.22f;
                        unsigned char cr = 238, cg = 232, cb = 220;
                        rm_tint(&cr, &cg, &cb, shade, shade, shade, fogf);
                        emit_vertex e0 = evn(x0+cox, base+h-0.32f, z0+coz, 0,0,
                            cr, cg, cb, nx, 0.4f, nz, 1.0f);
                        emit_vertex e1 = evn(x1+cox, base+h-0.32f, z1+coz, 0,0,
                            cr, cg, cb, nx, 0.4f, nz, 1.0f);
                        emit_vertex e2 = evn(x1+cox, base+h+0.10f, z1+coz, 0,0,
                            244, 238, 226, nx, 0.5f, nz, 1.0f);
                        emit_vertex e3 = evn(x0+cox, base+h+0.10f, z0+coz, 0,0,
                            244, 238, 226, nx, 0.5f, nz, 1.0f);
                        rm_tri(b_flat, vp, cam, e0, e1, e2);
                        rm_tri(b_flat, vp, cam, e0, e2, e3);
                    }
                }
                per += len;
            }
        }
        /* telhado: leque p/ centro elevado ou laje + caixa d'agua */
        {
            float ry = base + h + (roof ? 1.5f : 0.12f);
            for (k = 0; k < cnt; k++) {
                int k2 = (k + 1) % cnt;
                float x0 = rm_pt(rm_building_pts, off + k, 0);
                float z0 = rm_pt(rm_building_pts, off + k, 1);
                float x1 = rm_pt(rm_building_pts, off + k2, 0);
                float z1 = rm_pt(rm_building_pts, off + k2, 1);
                float nx = (x0 + x1) * 0.5f - cx;
                float nz = (z0 + z1) * 0.5f - cz;
                float nl = sqrtf(nx*nx + nz*nz) + 0.001f;
                rm_tri(b_flat, vp, cam,
                    evn(x0, base + h, z0, 0,0, rr, rg, rb,
                        nx/nl*0.6f, 1.0f, nz/nl*0.6f, 1.0f),
                    evn(x1, base + h, z1, 0,0, rr, rg, rb,
                        nx/nl*0.6f, 1.0f, nz/nl*0.6f, 1.0f),
                    evn(cx, ry, cz, 0,0,
                        rm_clamp_c(rr + 22), rm_clamp_c(rg + 18),
                        rm_clamp_c(rb + 14), 0, 1, 0, 1.0f));
            }
            if (detail && dist2 < 50.0f * 50.0f &&
                hash01(i, 12, 12) < 0.35f) {
                float tx = cx + (hash01(i, 13, 1) - 0.5f) * 3.0f;
                float tz = cz + (hash01(i, 13, 2) - 0.5f) * 3.0f;
                float ty = base + h + (roof ? 1.05f : 0.55f);
                emit_oriented_box(b_flat, vp, cam,
                    mge_vec3_make(tx, ty, tz),
                    mge_vec3_make(1,0,0), mge_vec3_make(0,1,0),
                    mge_vec3_make(0,0,1), 0.58f, 0.52f, 0.58f,
                    52, 84, 120);
                emit_oriented_box(b_flat, vp, cam,
                    mge_vec3_make(tx, ty + 0.58f, tz),
                    mge_vec3_make(1,0,0), mge_vec3_make(0,1,0),
                    mge_vec3_make(0,0,1), 0.66f, 0.08f, 0.66f,
                    44, 72, 104);
            }
        }
        /* Sombra de predio: ASSADA no terreno (rm_baked_shadow_vis).
         * Poligono alpha dinamico removido de vez: sobreposicao
         * acumulava alpha e virava trapezio preto na praca. */
        rm_direct_end(direct);
            }
        }
    }
    /* ---- rochas e arbustos em lotes vazios (deterministico) ---- */
    {
        int gx, gz;
        for (gz = -7; gz <= 7; gz++) for (gx = -7; gx <= 7; gx++) {
            float x = cam.x + gx * 17.0f +
                      (hash01(gx + 40, gz + 40, 3) - 0.5f) * 9.0f;
            float z = cam.z + gz * 17.0f +
                      (hash01(gx + 40, gz + 40, 8) - 0.5f) * 9.0f;
            float ddx = x - cam.x, ddz = z - cam.z;
            unsigned int seed;
            if (fabsf(x) > RM_SIZE * 0.5f || fabsf(z) > RM_SIZE * 0.5f)
                continue;
            if (ddx*ddx + ddz*ddz > 42.0f * 42.0f) continue;
            seed = (unsigned)((gx + 40) * 733 + (gz + 40) * 37);
            if (hash01(gx + 40, gz + 40, 5) < 0.4f)
                rm_blob(b_flat, vp, cam, x, rm_height(x, z) + 0.35f, z,
                        0.9f + hash01(gx, gz, 6) * 0.9f, 0.55f,
                        148, 140, 128, seed);
            else
                rm_blob(b_flat, vp, cam, x, rm_height(x, z) + 0.45f, z,
                        0.85f, 0.6f, 86, 128, 66, seed);
        }
    }
    /* ---- 0210 terreno fino assado por ULTIMO no b_ground:
     * aneis LOD (perto 3,125m / meio 6,25m / longe 12,5m) com
     * sobreposicao + offset Y por anel (fino por cima, sem crack
     * nem z-fight), cor por uso do solo assada no boot. Linhas
     * perto primeiro p/ o teto VU1 cortar longe, nao perto. */
    {
        int ring;
        rm_fine_init();
        for (ring = 0; ring < 3; ring++) {
            int step_i = ring == 0 ? 1 : ring == 1 ? 2 : 4;
            float radius = ring == 0 ? 40.0f :
                           ring == 1 ? 82.0f : 120.0f;
            float yoff = ring == 0 ? -0.02f :
                         ring == 1 ? -0.07f : -0.12f;
            float cell = RM_FINE_STEP * step_i;
            int izc = (int)((cam.z + RM_SIZE * 0.5f) / cell);
            int off, side;
            for (off = 0; off * cell < radius + cell; off++)
            for (side = 0; side < 2; side++) {
                int iz = izc + (side ? -off : off);
                float row_z0, row_cz, dzr, half_chord;
                int gx0, gx1, gx;
                emit_vertex rv[100];
                int npairs = 0;
                if (off == 0 && side) continue;
                if (iz < 0 || iz * step_i >= RM_FINE_N - 1) continue;
                row_z0 = -RM_SIZE * 0.5f + iz * cell;
                row_cz = row_z0 + cell * 0.5f;
                dzr = row_cz - cam.z;
                if (dzr * dzr > radius * radius) continue;
                half_chord = sqrtf(radius * radius - dzr * dzr);
                gx0 = (int)((cam.x - half_chord + RM_SIZE * 0.5f) /
                            cell);
                gx1 = (int)((cam.x + half_chord + RM_SIZE * 0.5f) /
                            cell);
                if (gx0 < 0) gx0 = 0;
                if (gx1 * step_i > RM_FINE_N - 1)
                    gx1 = (RM_FINE_N - 1) / step_i;
                if (gx1 - gx0 < 1) continue;
                if (!box_visible((gx0 + gx1) * 0.5f * cell -
                                     RM_SIZE * 0.5f,
                                 rm_height(cam.x, row_cz), row_cz,
                                 (gx1 - gx0) * cell * 0.5f + cell,
                                 14.0f, cell))
                    continue;
                for (gx = gx0; gx <= gx1 && npairs < 49; gx++) {
                    int fx = gx * step_i;
                    int fz = iz * step_i;
                    float px = -RM_SIZE * 0.5f + fx * RM_FINE_STEP;
                    const rm_fine_vert *a =
                        &rm_fine[fz * RM_FINE_N + fx];
                    const rm_fine_vert *b =
                        &rm_fine[(fz + step_i) * RM_FINE_N + fx];
                    rv[npairs * 2] = evn(px, a->y + yoff, row_z0,
                        px / 4.5f, row_z0 / 4.5f, a->r, a->g, a->b,
                        a->nx * 0.0039f, 1.0f, a->nz * 0.0039f,
                        a->ao * 0.00392f);
                    rv[npairs * 2 + 1] = evn(px, b->y + yoff,
                        row_z0 + cell, px / 4.5f,
                        (row_z0 + cell) / 4.5f, b->r, b->g, b->b,
                        b->nx * 0.0039f, 1.0f, b->nz * 0.0039f,
                        b->ao * 0.00392f);
                    npairs++;
                }
                rm_ribbon_emit(b_ground, vp, cam, rv, npairs,
                               &ground_mode);
            }
        }
    }
}
