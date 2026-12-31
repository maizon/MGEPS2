/* Teste host do Terrain Renderer reutilizavel. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "mgeps2/terrain.h"

static int fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL %s\n", msg); fails++; } \
} while (0)

int main(void)
{
    static float h[33 * 33];
    static float h2[33 * 33];
    mge_terrain t;
    mge_vec3 n;
    int i, same = 1;
    float mn = 1e9f, mx = -1e9f;

    mge_terrain_generate(h, 33, 256.0f, 42u, 30.0f, 2.0f, 0.0f);
    mge_terrain_generate(h2, 33, 256.0f, 42u, 30.0f, 2.0f, 0.0f);
    for (i = 0; i < 33 * 33; i++) {
        if (h[i] != h2[i]) same = 0;
        if (h[i] < mn) mn = h[i];
        if (h[i] > mx) mx = h[i];
    }
    CHECK(same, "geracao deterministica por seed");
    CHECK(mx - mn > 8.0f, "relevo com amplitude real");

    t.height = h; t.n = 33; t.size = 256.0f;
    t.origin_x = -128.0f; t.origin_z = -128.0f;
    CHECK(fabsf(mge_terrain_height(&t, -128.0f, -128.0f) - h[0]) <
          0.001f, "canto = vertice");
    CHECK(fabsf(mge_terrain_height(&t, -999.0f, -128.0f) - h[0]) <
          0.001f, "fora clampado na borda (sem crack)");
    n = mge_terrain_normal(&t, 0.0f, 0.0f);
    CHECK(fabsf(sqrtf(n.x*n.x + n.y*n.y + n.z*n.z) - 1.0f) < 0.01f,
          "normal unitaria");
    CHECK(n.y > 0.0f, "normal p/ cima");
    CHECK(mge_terrain_slope(&t, 0.0f, 0.0f) >= 0.0f &&
          mge_terrain_slope(&t, 0.0f, 0.0f) <= 1.0f, "slope 0..1");
    CHECK(mge_terrain_lod_step(10.0f) == 1 &&
          mge_terrain_lod_step(60.0f) == 2 &&
          mge_terrain_lod_step(120.0f) == 4 &&
          mge_terrain_lod_step(300.0f) == 8, "LOD 1/2/4/8");

    /* planicie: flat_mask 1 = tudo na base */
    mge_terrain_generate(h2, 33, 256.0f, 7u, 30.0f, 3.5f, 1.0f);
    CHECK(fabsf(h2[500] - 3.5f) < 0.001f, "mascara de planicie");

    /* material: encosta forte = rocha */
    {
        static float steep[3 * 3] = {0,0,0, 0,20,0, 0,0,0};
        mge_terrain st;
        st.height = steep; st.n = 3; st.size = 4.0f;
        st.origin_x = -2.0f; st.origin_z = -2.0f;
        CHECK(mge_terrain_material_at(&st, 0.8f, 0.0f, 0.5f) ==
              MGE_TERRAIN_ROCK, "encosta forte = rocha");
    }

    /* chunks vizinhos em mundo: borda compartilhada identica */
    {
        static float west[17 * 17], east[17 * 17];
        int r, border_ok = 1;
        mge_terrain_generate_world(west, 17, 128.0f, -128.0f, -64.0f,
                                   99u, 26.0f, 1.0f, 0.0f, 180.0f);
        mge_terrain_generate_world(east, 17, 128.0f, 0.0f, -64.0f,
                                   99u, 26.0f, 1.0f, 0.0f, 180.0f);
        for (r = 0; r < 17; r++)
            if (west[r * 17 + 16] != east[r * 17 + 0]) border_ok = 0;
        CHECK(border_ok, "borda entre chunks identica (sem crack)");
        /* borda distante exata = vertice */
        t.height = west; t.n = 17; t.size = 128.0f;
        t.origin_x = -128.0f; t.origin_z = -64.0f;
        CHECK(fabsf(mge_terrain_height(&t, 0.0f, 64.0f) -
                    west[16 * 17 + 16]) < 0.0001f,
              "canto distante exato");
    }
    /* erosao termica reduz desnivel maximo entre vizinhos */
    {
        static float eh[33 * 33], scratch[33 * 33];
        float before = 0.0f, after = 0.0f;
        int x, z;
        mge_terrain_generate(eh, 33, 256.0f, 5u, 60.0f, 0.0f, 0.0f);
        for (z = 0; z < 33; z++)
            for (x = 0; x < 32; x++) {
                float d = fabsf(eh[z*33+x] - eh[z*33+x+1]);
                if (d > before) before = d;
            }
        mge_terrain_erode_thermal(eh, scratch, 33, 1.2f, 24);
        for (z = 0; z < 33; z++)
            for (x = 0; x < 32; x++) {
                float d = fabsf(eh[z*33+x] - eh[z*33+x+1]);
                if (d > after) after = d;
            }
        CHECK(after < before, "erosao reduz encosta artificial");
    }
    /* blend de material: soma 1, rocha domina encosta */
    {
        static float steep[9 * 9];
        float w[6], sum = 0.0f;
        int x, z;
        mge_terrain st;
        unsigned char r, g, b;
        for (z = 0; z < 9; z++)
            for (x = 0; x < 9; x++)
                steep[z * 9 + x] = (float)x * 3.0f;
        st.height = steep; st.n = 9; st.size = 16.0f;
        st.origin_x = -8.0f; st.origin_z = -8.0f;
        mge_terrain_material_blend(&st, 0.0f, 0.0f, 0.5f, w);
        for (i = 0; i < 6; i++) sum += w[i];
        CHECK(fabsf(sum - 1.0f) < 0.001f, "pesos somam 1");
        CHECK(w[MGE_TERRAIN_ROCK] > w[MGE_TERRAIN_GRASS],
              "rocha domina encosta no blend");
        mge_terrain_blended_color(&st, 0.0f, 0.0f, 0.5f, &r, &g, &b);
        CHECK(r > 90 && g > 80, "cor misturada valida");
        /* bounds */
        {
            float mn2, mx2;
            mge_terrain_bounds(&st, -8.0f, -8.0f, 8.0f, 8.0f,
                               &mn2, &mx2);
            CHECK(mn2 <= 0.01f && mx2 >= 23.9f, "bounds min/max");
        }
    }
    /* estrada: faixa achatada e inclinacao longitudinal limitada */
    {
        static float rh[33 * 33], scratch[33 * 33];
        float prev, worst = 0.0f;
        int x;
        mge_terrain rt;
        mge_terrain_generate(rh, 33, 256.0f, 11u, 40.0f, 5.0f, 0.0f);
        mge_terrain_flatten_road(rh, scratch, 33, 256.0f,
                                 -128.0f, -128.0f,
                                 -110.0f, 0.0f, 110.0f, 0.0f,
                                 5.0f, 10.0f, 0.08f);
        rt.height = rh; rt.n = 33; rt.size = 256.0f;
        rt.origin_x = -128.0f; rt.origin_z = -128.0f;
        prev = mge_terrain_height(&rt, -104.0f, 0.0f);
        for (x = -96; x <= 104; x += 8) {
            float cur = mge_terrain_height(&rt, (float)x, 0.0f);
            float grade = fabsf(cur - prev) / 8.0f;
            if (grade > worst) worst = grade;
            prev = cur;
        }
        CHECK(worst < 0.14f, "estrada sem rampa absurda");
        CHECK(fabsf(mge_terrain_height(&rt, 0.0f, 3.0f) -
                    mge_terrain_height(&rt, 0.0f, -3.0f)) < 1.2f,
              "faixa da estrada nivelada transversal");
    }
    /* LOD strip indices + geomorph */
    {
        static unsigned short idx[4096];
        int cnt = mge_terrain_lod_indices(17, 2, idx, 4096);
        int restarts = 0;
        CHECK(cnt == 8 * 18 + 7, "contagem strip LOD 9x9");
        for (i = 0; i < cnt; i++)
            if (idx[i] == 0xFFFFu) restarts++;
        CHECK(restarts == 7, "restart ADC entre linhas");
        CHECK(mge_terrain_lod_indices(17, 3, idx, 4096) == 0,
              "passo invalido rejeitado");
        CHECK(mge_terrain_geomorph(10.0f, 96.0f) == 0.0f &&
              mge_terrain_geomorph(96.0f, 96.0f) == 1.0f,
              "geomorph 0..1");
    }
    if (fails) { printf("test_terrain: %d FAIL\n", fails); return 1; }
    printf("test_terrain OK (relevo %.1f..%.1f m)\n", mn, mx);
    return 0;
}
