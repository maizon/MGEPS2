#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "mgeps2/ai.h"
#include "mgeps2/animation.h"
#include "mgeps2/vehicle.h"

/* Round 48: desvio de obstaculos dinamicos do pedestre, caminhada
 * procedural e entrar/dirigir/sair do veiculo. */

static int near(float a, float b) { return fabsf(a - b) < 0.001f; }

static float dist_xz(mge_vec3 a, mge_vec3 b)
{
    float dx = a.x - b.x;
    float dz = a.z - b.z;
    return sqrtf(dx * dx + dz * dz);
}

/* Sem obstaculo anda reto; de frente para o predio desvia para a
 * direita (deterministico) e a mesma chamada repete o resultado. */
static void test_steer_basico(void)
{
    mge_ai_obstacle predio;
    mge_vec3 livre, desvio, repetido;

    livre = mge_ai_steer_avoid(mge_vec3_make(-6, 0, 0),
                               mge_vec3_make(6, 0, 0), 1.6f, 0.35f,
                               NULL, 0, 0.25f);
    assert(near(livre.x, 1.6f) && near(livre.y, 0.0f));
    assert(near(livre.z, 0.0f));

    predio.position = mge_vec3_make(0, 0, 0);
    predio.radius = 2.0f;
    predio.velocity = mge_vec3_make(0, 0, 0);
    desvio = mge_ai_steer_avoid(mge_vec3_make(-5, 0, 0),
                                mge_vec3_make(6, 0, 0), 1.6f, 0.35f,
                                &predio, 1, 0.25f);
    repetido = mge_ai_steer_avoid(mge_vec3_make(-5, 0, 0),
                                  mge_vec3_make(6, 0, 0), 1.6f, 0.35f,
                                  &predio, 1, 0.25f);
    /* Olhando para +X, a direita e +Z: o desvio tem z positivo. */
    assert(desvio.z > 0.05f);
    assert(desvio.x > 0.0f);
    assert(near(desvio.x, repetido.x) && near(desvio.z, repetido.z));
    printf("steering basico ok\n");
}

/* Pedestre atravessa a rua com um predio circular bem no caminho:
 * nunca entra em raio + raio do agente + folga e chega ao alvo. */
static void test_desvia_predio(void)
{
    mge_ai_walker walker;
    mge_ai_obstacle predio;
    float min_dist = 1.0e30f;
    float limite;
    int ticks = 0;

    predio.position = mge_vec3_make(0, 0, 0);
    predio.radius = 3.0f;
    predio.velocity = mge_vec3_make(0, 0, 0);
    limite = predio.radius + 0.35f + 0.25f;

    mge_ai_walker_init(&walker, mge_vec3_make(-10, 0, 0),
                       mge_vec3_make(10, 0, 0), 1.6f);
    while (!walker.arrived && ticks < 60 * 60) {
        float d;
        mge_ai_walker_update_avoid(&walker, &predio, 1, 0.35f, 0.25f,
                                   1.0f / 60.0f);
        d = dist_xz(walker.position, predio.position);
        if (d < min_dist) min_dist = d;
        ticks++;
    }
    assert(walker.arrived);
    assert(dist_xz(walker.position, walker.target) < 0.1f);
    assert(min_dist >= limite - 0.02f);
    printf("desvia de predio ok (dist minima %.3f, limite %.3f, "
           "%.1f s)\n",
           (double)min_dist, (double)limite, (double)ticks / 60.0);
}

/* Veiculo cruzando a trajetoria em rota de colisao: o pedestre
 * antecipa a posicao do veiculo, nao entra no raio+folga e chega. */
static void test_desvia_veiculo(void)
{
    mge_ai_walker walker;
    mge_ai_obstacle veiculo;
    float min_dist = 1.0e30f;
    float limite;
    int ticks = 0;

    /* Sem desvio os dois se encontrariam perto da origem em ~5.6 s. */
    veiculo.position = mge_vec3_make(0, 0, -25.0f);
    veiculo.radius = 1.3f;
    veiculo.velocity = mge_vec3_make(0, 0, 4.5f);
    limite = veiculo.radius + 0.35f + 0.25f;

    mge_ai_walker_init(&walker, mge_vec3_make(-9, 0, 0),
                       mge_vec3_make(9, 0, 0), 1.6f);
    while (!walker.arrived && ticks < 60 * 60) {
        float d;
        mge_ai_walker_update_avoid(&walker, &veiculo, 1, 0.35f, 0.25f,
                                   1.0f / 60.0f);
        veiculo.position.x += veiculo.velocity.x / 60.0f;
        veiculo.position.z += veiculo.velocity.z / 60.0f;
        d = dist_xz(walker.position, veiculo.position);
        if (d < min_dist) min_dist = d;
        ticks++;
    }
    assert(walker.arrived);
    assert(dist_xz(walker.position, walker.target) < 0.1f);
    assert(min_dist >= limite - 0.02f);
    printf("desvia de veiculo em movimento ok (dist minima %.3f, "
           "limite %.3f, %.1f s)\n",
           (double)min_dist, (double)limite, (double)ticks / 60.0);
}

/* Caminhada: pernas em oposicao, bracos contrarios, quadril
 * oscilando, fase 0 igual a fase 1 e quaternions normalizados. */
static void test_caminhada(void)
{
    mge_skeleton skeleton;
    mge_pose pose, pose0, pose1;
    mge_mat4 world[MGE_MAX_BONES];
    float hip_min = 1.0e30f, hip_max = -1.0e30f;
    int i;

    assert(mge_walk_skeleton_init(&skeleton));
    assert(skeleton.bone_count == MGE_WALK_BONE_COUNT);
    assert(skeleton.parent[MGE_WALK_BONE_HIPS] == MGE_BONE_NO_PARENT);
    assert(skeleton.parent[MGE_WALK_BONE_SHIN_LEFT] ==
           MGE_WALK_BONE_THIGH_LEFT);
    assert(skeleton.parent[MGE_WALK_BONE_FOREARM_RIGHT] ==
           MGE_WALK_BONE_UPPER_ARM_RIGHT);

    /* Fase 0.25: coxa esquerda a frente (x do quaternion positivo),
       direita atras, braco esquerdo contrario a perna esquerda. */
    assert(mge_walk_pose(0.25f, 1.0f, &pose));
    assert(pose.bone_count == MGE_WALK_BONE_COUNT);
    assert(pose.rotation[MGE_WALK_BONE_THIGH_LEFT].x > 0.2f);
    assert(pose.rotation[MGE_WALK_BONE_THIGH_RIGHT].x < -0.2f);
    assert(near(pose.rotation[MGE_WALK_BONE_THIGH_LEFT].x,
                -pose.rotation[MGE_WALK_BONE_THIGH_RIGHT].x));
    assert(pose.rotation[MGE_WALK_BONE_UPPER_ARM_LEFT].x < -0.1f);
    assert(pose.rotation[MGE_WALK_BONE_UPPER_ARM_RIGHT].x > 0.1f);
    /* Joelho esquerdo reto com a perna plantada, direito dobrado. */
    assert(near(pose.rotation[MGE_WALK_BONE_SHIN_LEFT].x, 0.0f));
    assert(pose.rotation[MGE_WALK_BONE_SHIN_RIGHT].x < -0.2f);

    /* Meio ciclo depois as pernas trocam de lado. */
    assert(mge_walk_pose(0.75f, 1.0f, &pose));
    assert(pose.rotation[MGE_WALK_BONE_THIGH_LEFT].x < -0.2f);
    assert(pose.rotation[MGE_WALK_BONE_THIGH_RIGHT].x > 0.2f);

    /* Quadril oscila ao longo do ciclo e tudo e normalizado. */
    for (i = 0; i <= 20; i++) {
        int bone;
        assert(mge_walk_pose((float)i / 20.0f, 1.0f, &pose));
        if (pose.translation[MGE_WALK_BONE_HIPS].y < hip_min)
            hip_min = pose.translation[MGE_WALK_BONE_HIPS].y;
        if (pose.translation[MGE_WALK_BONE_HIPS].y > hip_max)
            hip_max = pose.translation[MGE_WALK_BONE_HIPS].y;
        for (bone = 0; bone < pose.bone_count; bone++) {
            assert(near(mge_quat_dot(pose.rotation[bone],
                                     pose.rotation[bone]),
                        1.0f));
        }
    }
    assert(hip_max - hip_min > 0.02f);

    /* Continuidade do loop: fase 0 e fase 1 sao a mesma pose. */
    assert(mge_walk_pose(0.0f, 1.0f, &pose0));
    assert(mge_walk_pose(1.0f, 1.0f, &pose1));
    for (i = 0; i < MGE_WALK_BONE_COUNT; i++) {
        assert(fabsf(pose0.rotation[i].x - pose1.rotation[i].x) <
               0.0001f);
        assert(fabsf(pose0.rotation[i].w - pose1.rotation[i].w) <
               0.0001f);
        assert(fabsf(pose0.translation[i].y -
                     pose1.translation[i].y) < 0.0001f);
    }

    /* Amplitude 0 e a pose neutra e a pose avalia no esqueleto. */
    assert(mge_walk_pose(0.25f, 0.0f, &pose));
    assert(near(pose.rotation[MGE_WALK_BONE_THIGH_LEFT].x, 0.0f));
    assert(near(pose.translation[MGE_WALK_BONE_HIPS].y, 0.95f));
    assert(mge_walk_pose(0.3f, 1.0f, &pose));
    assert(mge_pose_evaluate_world(&skeleton, &pose, world));
    printf("caminhada procedural ok (quadril %.3f..%.3f)\n",
           (double)hip_min, (double)hip_max);
}

/* Entrar/dirigir/sair: longe ou em movimento nao entra, perto e
 * parado entra, input so vale ocupado e sai ao lado da porta. */
static void test_veiculo_ocupacao(void)
{
    mge_vehicle vehicle;
    mge_vehicle_occupancy occupancy;
    mge_vehicle_input input;
    mge_vec3 player, exit_pos;
    int i;

    mge_vehicle_init(&vehicle, mge_vec3_make(0, 0, 0), 0.0f);
    mge_vehicle_occupancy_init(&occupancy);
    assert(!mge_vehicle_is_occupied(&occupancy));
    assert(occupancy.occupant_id == -1);

    /* Longe nao entra, nem tentando de verdade. */
    player = mge_vec3_make(10, 0, 0);
    assert(!mge_vehicle_can_enter(&vehicle, &occupancy, player, 0.0f));
    assert(!mge_vehicle_enter(&vehicle, &occupancy, 7, player, 0.0f));
    assert(!mge_vehicle_is_occupied(&occupancy));

    /* Perto mas com o veiculo em movimento tambem nao. */
    player = mge_vec3_make(-1.5f, 0, 0);
    vehicle.velocity = mge_vec3_make(3.0f, 0, 0);
    assert(!mge_vehicle_can_enter(&vehicle, &occupancy, player, 0.0f));
    assert(!mge_vehicle_enter(&vehicle, &occupancy, 7, player, 0.0f));
    vehicle.velocity = mge_vec3_make(0, 0, 0);

    /* Input de dirigir com o veiculo livre e ignorado: nao anda. */
    input.throttle = 1.0f;
    input.brake = 0.0f;
    input.steer = 0.5f;
    input.handbrake = 1;
    assert(near(mge_vehicle_gated_input(&occupancy, input).throttle,
                0.0f));
    for (i = 0; i < 120; i++) {
        assert(!mge_vehicle_drive_step(&vehicle, &occupancy, input,
                                       MGE_VEHICLE_FIXED_DT));
    }
    assert(near(mge_vehicle_speed(&vehicle), 0.0f));
    assert(near(vehicle.position.x, 0.0f));
    assert(near(vehicle.position.z, 0.0f));

    /* Perto e parado entra; um segundo motorista nao entra. */
    assert(mge_vehicle_can_enter(&vehicle, &occupancy, player, 0.0f));
    assert(mge_vehicle_enter(&vehicle, &occupancy, 7, player, 0.0f));
    assert(mge_vehicle_is_occupied(&occupancy));
    assert(occupancy.occupant_id == 7);
    assert(!mge_vehicle_enter(&vehicle, &occupancy, 8, player, 0.0f));
    assert(near(mge_vehicle_gated_input(&occupancy, input).throttle,
                1.0f));

    /* Ocupado o input vale: acelera para a frente (-Z). */
    input.steer = 0.0f;
    input.handbrake = 0;
    for (i = 0; i < 120; i++) {
        assert(mge_vehicle_drive_step(&vehicle, &occupancy, input,
                                      MGE_VEHICLE_FIXED_DT));
    }
    assert(mge_vehicle_forward_speed(&vehicle) > 5.0f);
    assert(vehicle.position.z < -5.0f);

    /* Freia ate quase parar e sai ao lado da porta do motorista
       (esquerda: heading 0 olha -Z, direita e +X, porta em -X). */
    input.throttle = 0.0f;
    input.brake = 1.0f;
    for (i = 0; i < 600 && mge_vehicle_speed(&vehicle) > 0.01f; i++) {
        mge_vehicle_drive_step(&vehicle, &occupancy, input,
                               MGE_VEHICLE_FIXED_DT);
    }
    assert(mge_vehicle_exit(&vehicle, &occupancy, &exit_pos));
    assert(!mge_vehicle_is_occupied(&occupancy));
    assert(occupancy.occupant_id == -1);
    assert(near(exit_pos.x,
                vehicle.position.x - MGE_VEHICLE_DOOR_OFFSET));
    assert(near(exit_pos.z, vehicle.position.z));
    assert(dist_xz(exit_pos, vehicle.position) > 1.0f);
    /* Sair de novo, ja livre, nao faz nada. */
    assert(!mge_vehicle_exit(&vehicle, &occupancy, &exit_pos));
    printf("veiculo entrar/dirigir/sair ok\n");
}

int main(void)
{
    test_steer_basico();
    test_desvia_predio();
    test_desvia_veiculo();
    test_caminhada();
    test_veiculo_ocupacao();
    printf("round48 core: todos os testes passaram\n");
    return 0;
}
