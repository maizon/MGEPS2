#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/animation.h"
#include "mgeps2/vehicle.h"

#define MGE_TEST_PI 3.14159265f

static int near(float a, float b) { return fabsf(a - b) < 0.001f; }

static void test_quaternion(void)
{
    mge_quat identity = mge_quat_identity();
    mge_quat y90 = mge_quat_from_axis_angle(mge_vec3_make(0, 1, 0),
                                            MGE_TEST_PI * 0.5f);
    mge_quat half, doubled, normalized;
    mge_vec3 rotated;

    /* Slerp na metade do caminho: identidade -> 90 graus = 45 graus. */
    half = mge_quat_slerp(identity, y90, 0.5f);
    assert(near(half.x, 0.0f) && near(half.z, 0.0f));
    assert(near(half.y, 0.382683f)); /* sin(22.5 graus) */
    assert(near(half.w, 0.923880f)); /* cos(22.5 graus) */
    rotated = mge_quat_rotate_vec3(half, mge_vec3_make(0, 0, -1));
    assert(near(rotated.x, -0.707107f) && near(rotated.y, 0.0f));
    assert(near(rotated.z, -0.707107f));

    /* Extremos do slerp devolvem as pontas. */
    half = mge_quat_slerp(identity, y90, 0.0f);
    assert(near(half.y, 0.0f) && near(half.w, 1.0f));
    half = mge_quat_slerp(identity, y90, 1.0f);
    assert(near(half.y, y90.y) && near(half.w, y90.w));

    /* Multiplicar 90 + 90 graus em Y gira -Z para +Z. */
    doubled = mge_quat_multiply(y90, y90);
    rotated = mge_quat_rotate_vec3(doubled, mge_vec3_make(0, 0, -1));
    assert(near(rotated.x, 0.0f) && near(rotated.z, 1.0f));

    /* Normalizar corrige escala e quaternion nulo vira identidade. */
    normalized = mge_quat_normalize(mge_quat_make(0, 3, 0, 4));
    assert(near(mge_quat_dot(normalized, normalized), 1.0f));
    normalized = mge_quat_normalize(mge_quat_make(0, 0, 0, 0));
    assert(near(normalized.w, 1.0f));
    printf("quaternion ok\n");
}

static void test_pose_blend(void)
{
    mge_pose a, b, out;

    mge_pose_init_identity(&a, 2);
    mge_pose_init_identity(&b, 2);
    assert(mge_pose_set_bone(&a, 0, mge_vec3_make(0, 0, 0),
                             mge_quat_identity()));
    assert(mge_pose_set_bone(
        &b, 0, mge_vec3_make(2, 4, -6),
        mge_quat_from_axis_angle(mge_vec3_make(0, 1, 0),
                                 MGE_TEST_PI * 0.5f)));

    /* Blend 0 = pose a, blend 1 = pose b. */
    assert(mge_pose_blend(&a, &b, 0.0f, &out));
    assert(near(out.translation[0].x, 0.0f));
    assert(near(out.rotation[0].w, 1.0f));
    assert(mge_pose_blend(&a, &b, 1.0f, &out));
    assert(near(out.translation[0].x, 2.0f));
    assert(near(out.translation[0].y, 4.0f));
    assert(near(out.translation[0].z, -6.0f));
    assert(near(out.rotation[0].y, 0.707107f));

    /* Meio do caminho interpola translacao e rotacao. */
    assert(mge_pose_blend(&a, &b, 0.5f, &out));
    assert(near(out.translation[0].x, 1.0f));
    assert(near(out.rotation[0].y, 0.382683f));

    /* Contagens diferentes nao misturam. */
    mge_pose_init_identity(&b, 3);
    assert(!mge_pose_blend(&a, &b, 0.5f, &out));
    printf("pose blend ok\n");
}

static void test_skeleton_world(void)
{
    mge_skeleton skeleton;
    mge_pose pose;
    mge_mat4 world[MGE_MAX_BONES];
    int root, child, grandchild;

    mge_skeleton_init(&skeleton);
    root = mge_skeleton_add_bone(&skeleton, MGE_BONE_NO_PARENT);
    child = mge_skeleton_add_bone(&skeleton, root);
    grandchild = mge_skeleton_add_bone(&skeleton, child);
    assert(root == 0 && child == 1 && grandchild == 2);
    assert(mge_skeleton_add_bone(&skeleton, 99) == -1);

    mge_pose_init_identity(&pose, skeleton.bone_count);
    /* Raiz em (1,0,0) girada 90 graus em Y: o -Z local aponta -X. */
    assert(mge_pose_set_bone(
        &pose, root, mge_vec3_make(1, 0, 0),
        mge_quat_from_axis_angle(mge_vec3_make(0, 1, 0),
                                 MGE_TEST_PI * 0.5f)));
    /* Filho 2 unidades a frente da raiz, neto mais 1: herdam o pai. */
    assert(mge_pose_set_bone(&pose, child, mge_vec3_make(0, 0, -2),
                             mge_quat_identity()));
    assert(mge_pose_set_bone(&pose, grandchild, mge_vec3_make(0, 1, -1),
                             mge_quat_identity()));

    assert(mge_pose_evaluate_world(&skeleton, &pose, world));
    assert(near(world[root].m[12], 1.0f) && near(world[root].m[14], 0.0f));
    assert(near(world[child].m[12], -1.0f)); /* 1 - 2 */
    assert(near(world[child].m[13], 0.0f));
    assert(near(world[child].m[14], 0.0f));
    assert(near(world[grandchild].m[12], -2.0f)); /* 1 - 2 - 1 */
    assert(near(world[grandchild].m[13], 1.0f));
    printf("esqueleto ok\n");
}

static void test_skinning(void)
{
    mge_mat4 skin[2];
    mge_skin_vertex vertex;
    mge_vec3 position, normal;
    float sum;

    /* Um osso so: transform rigido, mesmo com peso fora de 1. */
    skin[0] = mge_quat_to_mat4(
        mge_quat_from_axis_angle(mge_vec3_make(0, 1, 0),
                                 MGE_TEST_PI * 0.5f),
        mge_vec3_make(10, 0, 0));
    skin[1] = mge_quat_to_mat4(mge_quat_identity(),
                               mge_vec3_make(4, 0, 0));
    memset(&vertex, 0, sizeof(vertex));
    vertex.position = mge_vec3_make(1, 0, 0);
    vertex.normal = mge_vec3_make(1, 0, 0);
    vertex.bones[0] = 0;
    vertex.weights[0] = 2.5f;
    vertex.influence_count = 1;
    assert(mge_skin_transform_vertex(&vertex, skin, 2, &position, &normal));
    assert(near(position.x, 10.0f) && near(position.y, 0.0f));
    assert(near(position.z, -1.0f)); /* (1,0,0) girado 90 graus em Y */
    assert(near(normal.x, 0.0f) && near(normal.z, -1.0f));

    /* Pesos normalizam para somar 1. */
    vertex.bones[1] = 1;
    vertex.weights[0] = 1.0f;
    vertex.weights[1] = 3.0f;
    vertex.influence_count = 2;
    sum = mge_skin_normalize_weights(&vertex);
    assert(near(sum, 4.0f));
    assert(near(vertex.weights[0], 0.25f));
    assert(near(vertex.weights[1], 0.75f));
    assert(near(vertex.weights[0] + vertex.weights[1], 1.0f));

    /* Dois ossos com pesos iguais: meio do caminho entre os transforms. */
    vertex.position = mge_vec3_make(0, 0, 0);
    vertex.bones[0] = 0;
    vertex.bones[1] = 1;
    vertex.weights[0] = 2.0f;
    vertex.weights[1] = 2.0f;
    skin[0] = mge_mat4_identity();
    skin[1] = mge_quat_to_mat4(mge_quat_identity(), mge_vec3_make(4, 0, 0));
    assert(mge_skin_transform_vertex(&vertex, skin, 2, &position, NULL));
    assert(near(position.x, 2.0f));

    /* Sem influencia valida, copia a entrada e retorna 0. */
    vertex.bones[0] = 31;
    vertex.bones[1] = -1;
    vertex.position = mge_vec3_make(7, 8, 9);
    assert(!mge_skin_transform_vertex(&vertex, skin, 2, &position, NULL));
    assert(near(position.x, 7.0f) && near(position.z, 9.0f));
    printf("skinning ok\n");
}

static mge_vehicle_input input_make(float throttle, float brake, float steer,
                                    int handbrake)
{
    mge_vehicle_input input;
    input.throttle = throttle;
    input.brake = brake;
    input.steer = steer;
    input.handbrake = handbrake;
    return input;
}

static void test_vehicle_drive(void)
{
    mge_vehicle vehicle;
    mge_vec3 stopped_at;
    int i;

    mge_vehicle_init(&vehicle, mge_vec3_make(0, 0, 0), 0.0f);
    assert(near(vehicle.health, 100.0f));
    assert(vehicle.parts_present == MGE_VEHICLE_PARTS_ALL);

    /* Acelera por 1 segundo de passos fixos: anda para -Z. */
    for (i = 0; i < 60; i++) {
        mge_vehicle_step_fixed(&vehicle, input_make(1, 0, 0, 0));
    }
    assert(mge_vehicle_forward_speed(&vehicle) > 5.0f);
    assert(vehicle.position.z < -1.0f);
    assert(near(vehicle.position.x, 0.0f));

    /* Freia ate parar de vez e fica parado. */
    for (i = 0; i < 300; i++) {
        mge_vehicle_step_fixed(&vehicle, input_make(0, 1, 0, 0));
    }
    assert(near(mge_vehicle_forward_speed(&vehicle), 0.0f));
    stopped_at = vehicle.position;
    for (i = 0; i < 60; i++) {
        mge_vehicle_step_fixed(&vehicle, input_make(0, 0, 0, 0));
    }
    assert(near(vehicle.position.z, stopped_at.z));

    /* Re: throttle negativo parado anda para +Z, com teto proprio. */
    mge_vehicle_init(&vehicle, mge_vec3_make(0, 0, 0), 0.0f);
    for (i = 0; i < 600; i++) {
        mge_vehicle_step_fixed(&vehicle, input_make(-1, 0, 0, 0));
    }
    assert(mge_vehicle_forward_speed(&vehicle) < -2.0f);
    assert(mge_vehicle_forward_speed(&vehicle) >=
           -vehicle.config.max_reverse_speed - 0.001f);
    assert(vehicle.position.z > 1.0f);

    /* Velocidade maxima e respeitada acelerando sem parar. */
    mge_vehicle_init(&vehicle, mge_vec3_make(0, 0, 0), 0.0f);
    for (i = 0; i < 3600; i++) {
        mge_vehicle_step_fixed(&vehicle, input_make(1, 0, 0, 0));
    }
    assert(mge_vehicle_forward_speed(&vehicle) <=
           vehicle.config.max_speed + 0.001f);
    assert(mge_vehicle_forward_speed(&vehicle) > 30.0f);
    printf("veiculo dirigir ok\n");
}

static void test_vehicle_steering_and_drift(void)
{
    mge_vehicle slow, fast, grippy, drifty;
    float slow_turn, fast_turn;
    int i;

    /* Mesma curva, um passo: em baixa velocidade o heading muda mais. */
    mge_vehicle_init(&slow, mge_vec3_make(0, 0, 0), 0.0f);
    slow.velocity = mge_vec3_make(0, 0, -5);
    mge_vehicle_init(&fast, mge_vec3_make(0, 0, 0), 0.0f);
    fast.velocity = mge_vec3_make(0, 0, -30);
    mge_vehicle_step_fixed(&slow, input_make(0, 0, 1, 0));
    mge_vehicle_step_fixed(&fast, input_make(0, 0, 1, 0));
    slow_turn = slow.heading;
    fast_turn = fast.heading;
    assert(slow_turn > 0.0f && fast_turn > 0.0f);
    assert(slow_turn > fast_turn * 1.5f);

    /* Parado, virar o volante nao muda o heading. */
    mge_vehicle_init(&slow, mge_vec3_make(0, 0, 0), 0.0f);
    mge_vehicle_step_fixed(&slow, input_make(0, 0, 1, 0));
    assert(near(slow.heading, 0.0f));

    /* Drift: com freio de mao a aderencia cai e o deslize lateral
       sobrevive; sem ele, o grip apaga o deslize. */
    mge_vehicle_init(&grippy, mge_vec3_make(0, 0, 0), 0.0f);
    grippy.velocity = mge_vec3_make(5, 0, -10);
    mge_vehicle_init(&drifty, mge_vec3_make(0, 0, 0), 0.0f);
    drifty.velocity = mge_vec3_make(5, 0, -10);
    assert(mge_vehicle_effective_grip(&drifty, 1) <
           mge_vehicle_effective_grip(&drifty, 0));
    for (i = 0; i < 30; i++) {
        mge_vehicle_step_fixed(&grippy, input_make(0, 0, 0, 0));
        mge_vehicle_step_fixed(&drifty, input_make(0, 0, 0, 1));
    }
    assert(fabsf(mge_vehicle_lateral_speed(&drifty)) >
           fabsf(mge_vehicle_lateral_speed(&grippy)) * 3.0f);
    assert(drifty.drifting == 1);
    assert(grippy.drifting == 0);
    printf("veiculo curva/drift ok\n");
}

static void test_vehicle_damage(void)
{
    mge_vehicle vehicle;
    float damage;

    mge_vehicle_init(&vehicle, mge_vec3_make(0, 0, 0), 0.0f);

    /* Impacto fraco, abaixo do limiar: sem dano, sem perder peca. */
    damage = mge_vehicle_apply_impact(&vehicle, MGE_VEHICLE_ZONE_FRONT,
                                      3.0f);
    assert(near(damage, 0.0f));
    assert(near(vehicle.health, 100.0f));
    assert(vehicle.parts_present == MGE_VEHICLE_PARTS_ALL);

    /* Impacto forte na frente: dano, saude cai, para-choque cai. */
    damage = mge_vehicle_apply_impact(&vehicle, MGE_VEHICLE_ZONE_FRONT,
                                      14.0f);
    assert(damage > 0.0f);
    assert(near(vehicle.health, 100.0f - damage));
    assert((vehicle.parts_present & MGE_VEHICLE_PART_FRONT_BUMPER) == 0);
    assert((vehicle.parts_present & MGE_VEHICLE_PART_HOOD) != 0);
    assert((vehicle.parts_present & MGE_VEHICLE_PART_REAR_BUMPER) != 0);

    /* Segundo impacto forte na mesma zona derruba a segunda peca. */
    mge_vehicle_apply_impact(&vehicle, MGE_VEHICLE_ZONE_FRONT, 14.0f);
    assert((vehicle.parts_present & MGE_VEHICLE_PART_HOOD) == 0);

    /* Zona invalida nao faz nada; impacto brutal zera a saude. */
    assert(near(mge_vehicle_apply_impact(&vehicle, 99, 50.0f), 0.0f));
    mge_vehicle_apply_impact(&vehicle, MGE_VEHICLE_ZONE_REAR, 1000.0f);
    assert(near(vehicle.health, 0.0f));
    printf("veiculo dano ok\n");
}

int main(void)
{
    test_quaternion();
    test_pose_blend();
    test_skeleton_world();
    test_skinning();
    test_vehicle_drive();
    test_vehicle_steering_and_drift();
    test_vehicle_damage();
    printf("test_anim_vehicle: todos os testes passaram\n");
    return 0;
}
