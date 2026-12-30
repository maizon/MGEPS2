#include <stdio.h>
#include <string.h>

#include "mgeps2/camera.h"
#include "mgeps2/visgrid.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond, msg)                                                \
    do {                                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failures++;                                                 \
            printf("FALHA %s:%d: %s\n", __FILE__, __LINE__, msg);       \
        }                                                               \
    } while (0)

static mge_aabb box(float x0, float y0, float z0,
                    float x1, float y1, float z1)
{
    mge_aabb b;
    b.min = mge_vec3_make(x0, y0, z0);
    b.max = mge_vec3_make(x1, y1, z1);
    return b;
}

/* Grade 20x20, celula 10 m, origem (-100,-100), chao 0. */
static mge_visgrid grid;
static const mge_vec3 CAM = { -55.0f, 2.0f, 5.0f };

static void setup_building(void)
{
    mge_aabb building = box(-30.0f, 0.0f, -10.0f, -10.0f, 30.0f, 10.0f);
    int marked;
    CHECK(mge_visgrid_init(&grid, -100.0f, -100.0f, 10.0f, 20, 20, 0.0f),
          "init ok");
    marked = mge_visgrid_mark_aabb(&grid, &building);
    /* Predio 20x20 alinhado a grade cobre exatamente 2x2 celulas. */
    CHECK(marked == 4, "predio alinhado marca 4 celulas");
    CHECK(mge_visgrid_cell_opaque(&grid, 7, 9) == 1, "celula do predio opaca");
    CHECK(mge_visgrid_cell_top(&grid, 7, 9) == 30.0f, "topo da celula = 30");
    CHECK(mge_visgrid_cell_opaque(&grid, 0, 0) == 0, "celula livre nao opaca");
    CHECK(mge_visgrid_cell_top(&grid, -1, 0) == 0.0f, "fora da grade = chao");
}

static void test_open_and_occluded(void)
{
    mge_aabb target = box(10.0f, 0.0f, -5.0f, 20.0f, 10.0f, 5.0f);
    mge_aabb front = box(-50.0f, 0.0f, 0.0f, -40.0f, 10.0f, 10.0f);

    /* Cena aberta: sem oclusores, tudo visivel. */
    CHECK(mge_visgrid_init(&grid, -100.0f, -100.0f, 10.0f, 20, 20, 0.0f),
          "init cena aberta");
    CHECK(mge_visgrid_visible(&grid, CAM, &target) == 1,
          "cena aberta: alvo visivel");

    setup_building();
    /* Predio alto (30) entre camera (y=2) e alvo (topo 10): invisivel. */
    CHECK(mge_visgrid_visible(&grid, CAM, &target) == 0,
          "atras de predio alto: invisivel provado");
    /* Alvo na frente do predio: visivel. */
    CHECK(mge_visgrid_visible(&grid, CAM, &front) == 1,
          "na frente do predio: visivel");

    /* Limpar remove a oclusao. */
    mge_visgrid_clear(&grid);
    CHECK(mge_visgrid_visible(&grid, CAM, &target) == 1,
          "apos clear: visivel de novo");
    printf("aberta/ocluido ok\n");
}

static void test_conservative_cases(void)
{
    mge_aabb tall = box(10.0f, 0.0f, -5.0f, 20.0f, 80.0f, 5.0f);
    mge_aabb side = box(10.0f, 0.0f, 40.0f, 20.0f, 10.0f, 50.0f);
    mge_aabb behind = box(10.0f, 0.0f, -5.0f, 20.0f, 10.0f, 5.0f);
    mge_aabb outside = box(150.0f, 0.0f, -5.0f, 160.0f, 10.0f, 5.0f);
    mge_aabb half_out = box(95.0f, 0.0f, -5.0f, 105.0f, 10.0f, 5.0f);
    mge_vec3 inside = mge_vec3_make(-25.0f, 2.0f, 5.0f);
    mge_vec3 above = mge_vec3_make(-55.0f, 50.0f, 5.0f);
    mge_vec3 cam_out = mge_vec3_make(-150.0f, 2.0f, 5.0f);

    setup_building();
    /* Alvo alto espiando por cima do oclusor: visivel. */
    CHECK(mge_visgrid_visible(&grid, CAM, &tall) == 1,
          "alvo alto acima do oclusor: visivel");
    /* Alvo ao lado do predio (vao livre): visivel. */
    CHECK(mge_visgrid_visible(&grid, CAM, &side) == 1,
          "alvo ao lado: visivel");
    /* Camera dentro de celula oclusora: conservador, visivel. */
    CHECK(mge_visgrid_visible(&grid, inside, &behind) == 1,
          "camera dentro do oclusor: visivel");
    /* Camera acima do predio olhando por cima: visivel. */
    CHECK(mge_visgrid_visible(&grid, above, &behind) == 1,
          "camera acima do oclusor: visivel");
    /* Fora da grade (alvo, alvo parcial, camera): visivel. */
    CHECK(mge_visgrid_visible(&grid, CAM, &outside) == 1,
          "alvo fora da grade: visivel");
    CHECK(mge_visgrid_visible(&grid, CAM, &half_out) == 1,
          "alvo meio fora da grade: visivel");
    CHECK(mge_visgrid_visible(&grid, cam_out, &behind) == 1,
          "camera fora da grade: visivel");
    /* NULL / invalido: visivel, nunca some. */
    CHECK(mge_visgrid_visible(NULL, CAM, &behind) == 1, "grid NULL: visivel");
    CHECK(mge_visgrid_visible(&grid, CAM, NULL) == 1, "alvo NULL: visivel");
    printf("casos conservadores ok\n");
}

static void test_unprovable_occluders(void)
{
    mge_aabb floating = box(-30.0f, 10.0f, -10.0f, -10.0f, 30.0f, 10.0f);
    mge_aabb partial = box(-25.0f, 0.0f, -5.0f, -15.0f, 30.0f, 5.0f);
    mge_aabb target = box(10.0f, 0.0f, -5.0f, 20.0f, 10.0f, 5.0f);

    CHECK(mge_visgrid_init(&grid, -100.0f, -100.0f, 10.0f, 20, 20, 0.0f),
          "init oclusores fracos");
    /* Flutuante (pilotis): nao prova bloqueio, marca 0, alvo desenha. */
    CHECK(mge_visgrid_mark_aabb(&grid, &floating) == 0,
          "oclusor flutuante marca 0 celulas");
    CHECK(mge_visgrid_visible(&grid, CAM, &target) == 1,
          "atras de flutuante: visivel (conservador)");
    /* Desalinhado, cobrindo celulas so em parte: idem. */
    CHECK(mge_visgrid_mark_aabb(&grid, &partial) == 0,
          "oclusor parcial marca 0 celulas");
    CHECK(mge_visgrid_visible(&grid, CAM, &target) == 1,
          "atras de parcial: visivel (conservador)");

    /* Parametros invalidos de init. */
    CHECK(mge_visgrid_init(&grid, 0.0f, 0.0f, 0.0f, 20, 20, 0.0f) == 0,
          "cell_size 0 rejeitado");
    CHECK(mge_visgrid_init(&grid, 0.0f, 0.0f, 10.0f, 65, 20, 0.0f) == 0,
          "width 65 rejeitado");
    CHECK(mge_visgrid_visible(&grid, CAM, &target) == 1,
          "grade invalida: visivel");
    printf("oclusores nao provaveis ok\n");
}

static void test_frustum_first(void)
{
    mge_aabb behind = box(10.0f, 0.0f, -5.0f, 20.0f, 10.0f, 5.0f);
    mge_plane planes[6];
    mge_visgrid_stats stats;
    int i;

    setup_building();
    /* Planos permissivos, exceto um que corta x > 0 (dot(n,p)+d >= 0). */
    for (i = 0; i < 6; i++) {
        planes[i].normal = mge_vec3_make(0.0f, 0.0f, 0.0f);
        planes[i].d = 1.0f;
    }
    planes[0].normal = mge_vec3_make(-1.0f, 0.0f, 0.0f);
    planes[0].d = 0.0f;

    mge_visgrid_stats_reset(&stats);
    CHECK(mge_visgrid_should_draw(&grid, CAM, &behind, planes, &stats) == 0,
          "frustum corta alvo atras do predio");
    CHECK(stats.tested == 1 && stats.frustum_culled == 1 &&
              stats.occlusion_culled == 0 && stats.drawn == 0,
          "frustum conta antes da oclusao");

    /* Frustum permissivo: quem corta e a oclusao. */
    planes[0].normal = mge_vec3_make(0.0f, 0.0f, 0.0f);
    planes[0].d = 1.0f;
    CHECK(mge_visgrid_should_draw(&grid, CAM, &behind, planes, &stats) == 0,
          "oclusao corta com frustum permissivo");
    CHECK(stats.tested == 2 && stats.frustum_culled == 1 &&
              stats.occlusion_culled == 1 && stats.drawn == 0,
          "contadores frustum+oclusao");

    /* Sem planos e sem stats / sem grade: nao quebra. */
    CHECK(mge_visgrid_should_draw(&grid, CAM, &behind, NULL, NULL) == 0,
          "sem frustum, oclusao ainda corta");
    CHECK(mge_visgrid_should_draw(NULL, CAM, &behind, planes, NULL) == 1,
          "sem grade, frustum permissivo desenha");
    CHECK(mge_visgrid_should_draw(&grid, CAM, NULL, planes, &stats) == 0,
          "alvo NULL nao desenha");
    printf("frustum antes da oclusao ok\n");
}

/*
 * Cidade sintetica: 10x10 predios de 20x20 m alinhados a grade (celula
 * 10 m), ruas de 10 m, alturas deterministicas de 24..32 m. Camera na
 * rua a oeste, y=2, olhando para leste com frustum real (camera.h).
 * Todos os predios sao oclusores e alvos (como num renderer de verdade).
 */
static void run_city(mge_visgrid_stats *with_frustum,
                     mge_visgrid_stats *occlusion_only, int *total)
{
    static mge_visgrid city;
    mge_aabb buildings[100];
    mge_camera cam;
    mge_mat4 vp;
    mge_plane planes[6];
    int col, row, n = 0, i;

    CHECK(mge_visgrid_init(&city, -160.0f, -160.0f, 10.0f, 32, 32, 0.0f),
          "init cidade");
    for (row = 0; row < 10; row++) {
        for (col = 0; col < 10; col++) {
            float cx = -140.0f + 30.0f * (float)col;
            float cz = -140.0f + 30.0f * (float)row;
            float h = 24.0f + (float)((col * 7 + row * 13) % 5) * 2.0f;
            buildings[n] = box(cx - 10.0f, 0.0f, cz - 10.0f,
                               cx + 10.0f, h, cz + 10.0f);
            CHECK(mge_visgrid_mark_aabb(&city, &buildings[n]) == 4,
                  "predio da cidade marca 4 celulas");
            n++;
        }
    }
    *total = n;

    cam.position = mge_vec3_make(-155.0f, 2.0f, -20.0f);
    cam.target = mge_vec3_make(0.0f, 2.0f, -20.0f);
    cam.fov_y_deg = 65.0f;
    cam.aspect = 4.0f / 3.0f;
    cam.near_z = 1.0f;
    cam.far_z = 500.0f;
    mge_camera_view_projection(&cam, &vp);
    mge_frustum_from_view_projection(&vp, planes);

    mge_visgrid_stats_reset(with_frustum);
    mge_visgrid_stats_reset(occlusion_only);
    for (i = 0; i < n; i++) {
        mge_visgrid_should_draw(&city, cam.position, &buildings[i],
                                planes, with_frustum);
        mge_visgrid_should_draw(&city, cam.position, &buildings[i],
                                NULL, occlusion_only);
    }
}

static void test_city_and_determinism(void)
{
    mge_visgrid_stats a, b, occ_a, occ_b;
    int total_a = 0, total_b = 0;
    mge_aabb behind = box(10.0f, 0.0f, -5.0f, 20.0f, 10.0f, 5.0f);
    int i, same = 1;

    run_city(&a, &occ_a, &total_a);
    run_city(&b, &occ_b, &total_b);
    printf("cidade: %d predios | frustum culled %d | oclusao culled %d | "
           "desenha %d\n",
           total_a, a.frustum_culled, a.occlusion_culled, a.drawn);
    printf("cidade sem frustum (so oclusao): culled %d de %d, desenha %d\n",
           occ_a.occlusion_culled, total_a, occ_a.drawn);
    CHECK(total_a == 100, "cidade tem 100 predios");
    CHECK(a.tested == 100 &&
              a.frustum_culled + a.occlusion_culled + a.drawn == 100,
          "contadores da cidade somam o total");
    CHECK(a.occlusion_culled > 0, "oclusao culla alem do frustum");
    CHECK(occ_a.occlusion_culled > a.occlusion_culled,
          "sem frustum a oclusao culla ainda mais");
    CHECK(a.drawn > 0 && a.drawn < 100, "desenha um subconjunto real");

    /* Determinismo: mesma cena, mesmos numeros, bit a bit. */
    CHECK(memcmp(&a, &b, sizeof(a)) == 0 &&
              memcmp(&occ_a, &occ_b, sizeof(occ_a)) == 0,
          "cidade deterministica entre execucoes");
    setup_building();
    for (i = 0; i < 50; i++) {
        if (mge_visgrid_visible(&grid, CAM, &behind) != 0) {
            same = 0;
        }
    }
    CHECK(same, "consulta repetida 50x deterministica");
    printf("cidade/determinismo ok\n");
}

int main(void)
{
    test_open_and_occluded();
    test_conservative_cases();
    test_unprovable_occluders();
    test_frustum_first();
    test_city_and_determinism();
    printf("test_visgrid: %d checks, %d falhas\n", checks, failures);
    return failures ? 1 : 0;
}
