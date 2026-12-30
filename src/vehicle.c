#include "mgeps2/vehicle.h"

#include <math.h>

#define MGE_PI 3.14159265f
/* Abaixo disso (m/s) o carro conta como parado e a curva nao pega. */
#define MGE_VEHICLE_STOP_EPSILON 0.05f
/* Deslize lateral acima disso (m/s) conta como drift. */
#define MGE_VEHICLE_DRIFT_EPSILON 1.5f

static float clampf(float v, float lo, float hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

/* Move v em direcao a zero de no maximo amount, sem passar do zero. */
static float decay_to_zero(float v, float amount)
{
    if (v > amount) {
        return v - amount;
    }
    if (v < -amount) {
        return v + amount;
    }
    return 0.0f;
}

static float wrap_angle(float angle)
{
    while (angle > MGE_PI) {
        angle -= 2.0f * MGE_PI;
    }
    while (angle <= -MGE_PI) {
        angle += 2.0f * MGE_PI;
    }
    return angle;
}

mge_vehicle_config mge_vehicle_config_default(void)
{
    mge_vehicle_config config;
    config.max_speed = 42.0f;
    config.max_reverse_speed = 10.0f;
    config.engine_accel = 11.0f;
    config.reverse_accel = 7.0f;
    config.brake_decel = 22.0f;
    config.rolling_friction = 3.5f;
    config.drag = 0.08f;
    config.max_turn_rate = 1.9f;
    config.turn_speed_ref = 10.0f;
    config.grip = 9.0f;
    config.drift_grip = 1.6f;
    config.damage_threshold = 4.0f;
    config.damage_scale = 2.2f;
    return config;
}

void mge_vehicle_init_with_config(mge_vehicle *vehicle,
                                  const mge_vehicle_config *config,
                                  mge_vec3 position, float heading)
{
    int i;
    vehicle->config = *config;
    vehicle->position = position;
    vehicle->velocity = mge_vec3_make(0.0f, 0.0f, 0.0f);
    vehicle->heading = wrap_angle(heading);
    vehicle->health = 100.0f;
    for (i = 0; i < MGE_VEHICLE_ZONE_COUNT; i++) {
        vehicle->zone_damage[i] = 0.0f;
    }
    vehicle->parts_present = MGE_VEHICLE_PARTS_ALL;
    vehicle->drifting = 0;
}

void mge_vehicle_init(mge_vehicle *vehicle, mge_vec3 position, float heading)
{
    mge_vehicle_config config = mge_vehicle_config_default();
    mge_vehicle_init_with_config(vehicle, &config, position, heading);
}

mge_vec3 mge_vehicle_forward(const mge_vehicle *vehicle)
{
    return mge_vec3_make(sinf(vehicle->heading), 0.0f,
                         -cosf(vehicle->heading));
}

mge_vec3 mge_vehicle_right(const mge_vehicle *vehicle)
{
    return mge_vec3_make(cosf(vehicle->heading), 0.0f,
                         sinf(vehicle->heading));
}

float mge_vehicle_forward_speed(const mge_vehicle *vehicle)
{
    return mge_vec3_dot(vehicle->velocity, mge_vehicle_forward(vehicle));
}

float mge_vehicle_lateral_speed(const mge_vehicle *vehicle)
{
    return mge_vec3_dot(vehicle->velocity, mge_vehicle_right(vehicle));
}

float mge_vehicle_speed(const mge_vehicle *vehicle)
{
    return sqrtf(vehicle->velocity.x * vehicle->velocity.x +
                 vehicle->velocity.z * vehicle->velocity.z);
}

float mge_vehicle_effective_grip(const mge_vehicle *vehicle, int handbrake)
{
    return handbrake ? vehicle->config.drift_grip : vehicle->config.grip;
}

void mge_vehicle_step(mge_vehicle *vehicle, mge_vehicle_input input, float dt)
{
    const mge_vehicle_config *config = &vehicle->config;
    mge_vec3 forward, right;
    float forward_speed, lateral_speed, throttle, brake, steer;
    float grip, lateral_keep;

    if (dt <= 0.0f) {
        return;
    }
    throttle = clampf(input.throttle, -1.0f, 1.0f);
    brake = clampf(input.brake, 0.0f, 1.0f);
    steer = clampf(input.steer, -1.0f, 1.0f);
    if (vehicle->health <= 0.0f) {
        throttle = 0.0f; /* destruido: motor nao responde */
    }

    forward = mge_vehicle_forward(vehicle);
    forward_speed = mge_vec3_dot(vehicle->velocity, forward);

    /* Motor, freio e re atuam so na componente da frente. */
    if (throttle > 0.0f) {
        float accel = forward_speed < -MGE_VEHICLE_STOP_EPSILON
                          ? config->brake_decel
                          : config->engine_accel;
        forward_speed += throttle * accel * dt;
    } else if (throttle < 0.0f) {
        float accel = forward_speed > MGE_VEHICLE_STOP_EPSILON
                          ? config->brake_decel
                          : config->reverse_accel;
        forward_speed += throttle * accel * dt;
    }
    if (brake > 0.0f) {
        forward_speed = decay_to_zero(forward_speed,
                                      brake * config->brake_decel * dt);
    }
    if (input.handbrake) {
        forward_speed = decay_to_zero(forward_speed,
                                      config->brake_decel * 0.6f * dt);
    }

    /* Atrito: rolamento sem acelerador e arrasto sempre. */
    if (throttle == 0.0f) {
        forward_speed = decay_to_zero(forward_speed,
                                      config->rolling_friction * dt);
    }
    forward_speed -= forward_speed * config->drag * dt;
    if (fabsf(forward_speed) < MGE_VEHICLE_STOP_EPSILON &&
        throttle == 0.0f) {
        forward_speed = 0.0f;
    }
    forward_speed = clampf(forward_speed, -config->max_reverse_speed,
                           config->max_speed);

    /* Direcao: curva cheia em baixa velocidade, limitada conforme a
       velocidade sobe; parado nao vira e de re a curva inverte. */
    if (steer != 0.0f && fabsf(forward_speed) > MGE_VEHICLE_STOP_EPSILON) {
        float speed_abs = fabsf(forward_speed);
        float ramp = clampf(speed_abs / 3.0f, 0.0f, 1.0f);
        float limit = 1.0f / (1.0f + speed_abs / config->turn_speed_ref);
        float direction = forward_speed >= 0.0f ? 1.0f : -1.0f;
        vehicle->heading = wrap_angle(
            vehicle->heading + steer * direction * config->max_turn_rate *
                                   ramp * limit * dt);
    }

    /* Aderencia lateral: o grip apaga o deslize de lado; no drift
       (freio de mao) o grip cai e o deslize sobrevive. A velocidade
       continua a mesma no mundo, so e reexpressa nos eixos novos. */
    forward = mge_vehicle_forward(vehicle);
    right = mge_vehicle_right(vehicle);
    /* O deslize lateral e a componente da velocidade antiga nos eixos
       novos (virar o volante cria deslize); a velocidade da frente ja
       atualizada e preservada, como num arcade. */
    lateral_speed = mge_vec3_dot(vehicle->velocity, right);
    grip = mge_vehicle_effective_grip(vehicle, input.handbrake);
    lateral_keep = 1.0f / (1.0f + grip * dt);
    lateral_speed *= lateral_keep;

    vehicle->velocity = mge_vec3_add(
        mge_vec3_scale(forward, forward_speed),
        mge_vec3_scale(right, lateral_speed));
    vehicle->drifting =
        fabsf(lateral_speed) > MGE_VEHICLE_DRIFT_EPSILON ? 1 : 0;

    vehicle->position.x += vehicle->velocity.x * dt;
    vehicle->position.z += vehicle->velocity.z * dt;
}

void mge_vehicle_step_fixed(mge_vehicle *vehicle, mge_vehicle_input input)
{
    mge_vehicle_step(vehicle, input, MGE_VEHICLE_FIXED_DT);
}

/* Pecas de cada zona, na ordem em que caem. */
static const int zone_parts[MGE_VEHICLE_ZONE_COUNT][2] = {
    { MGE_VEHICLE_PART_FRONT_BUMPER, MGE_VEHICLE_PART_HOOD },
    { MGE_VEHICLE_PART_REAR_BUMPER, MGE_VEHICLE_PART_TRUNK },
    { MGE_VEHICLE_PART_LEFT_MIRROR, MGE_VEHICLE_PART_LEFT_DOOR },
    { MGE_VEHICLE_PART_RIGHT_MIRROR, MGE_VEHICLE_PART_RIGHT_DOOR }
};

float mge_vehicle_apply_impact(mge_vehicle *vehicle, int zone,
                               float impact_speed)
{
    float damage;
    if (zone < 0 || zone >= MGE_VEHICLE_ZONE_COUNT) {
        return 0.0f;
    }
    if (impact_speed <= vehicle->config.damage_threshold) {
        return 0.0f; /* impacto fraco: sem dano */
    }
    damage = (impact_speed - vehicle->config.damage_threshold) *
             vehicle->config.damage_scale;
    vehicle->zone_damage[zone] += damage;
    vehicle->health = clampf(vehicle->health - damage, 0.0f, 100.0f);
    if (vehicle->zone_damage[zone] >= 15.0f) {
        vehicle->parts_present &= ~zone_parts[zone][0];
    }
    if (vehicle->zone_damage[zone] >= 35.0f) {
        vehicle->parts_present &= ~zone_parts[zone][1];
    }
    return damage;
}

/* --- Entrar / dirigir / sair (ocupacao) ------------------------------- */

void mge_vehicle_occupancy_init(mge_vehicle_occupancy *occupancy)
{
    if (!occupancy) {
        return;
    }
    occupancy->occupied = 0;
    occupancy->occupant_id = -1;
    occupancy->enter_radius = MGE_VEHICLE_ENTER_RADIUS;
    occupancy->max_enter_speed = MGE_VEHICLE_MAX_ENTER_SPEED;
    occupancy->door_offset = MGE_VEHICLE_DOOR_OFFSET;
}

int mge_vehicle_is_occupied(const mge_vehicle_occupancy *occupancy)
{
    return occupancy && occupancy->occupied ? 1 : 0;
}

mge_vec3 mge_vehicle_door_position(const mge_vehicle *vehicle,
                                   float door_offset)
{
    mge_vec3 right;
    if (!vehicle) {
        return mge_vec3_make(0.0f, 0.0f, 0.0f);
    }
    if (door_offset <= 0.0f) {
        door_offset = MGE_VEHICLE_DOOR_OFFSET;
    }
    /* Porta do motorista: lado esquerdo, contra o vetor direita. */
    right = mge_vehicle_right(vehicle);
    return mge_vec3_make(vehicle->position.x - right.x * door_offset,
                         vehicle->position.y,
                         vehicle->position.z - right.z * door_offset);
}

int mge_vehicle_can_enter(const mge_vehicle *vehicle,
                          const mge_vehicle_occupancy *occupancy,
                          mge_vec3 player_pos, float enter_radius)
{
    float max_speed, dx, dz;
    if (!vehicle || mge_vehicle_is_occupied(occupancy)) {
        return 0;
    }
    if (enter_radius <= 0.0f) {
        enter_radius = occupancy ? occupancy->enter_radius
                                 : MGE_VEHICLE_ENTER_RADIUS;
    }
    max_speed = occupancy ? occupancy->max_enter_speed
                          : MGE_VEHICLE_MAX_ENTER_SPEED;
    if (mge_vehicle_speed(vehicle) > max_speed) {
        return 0; /* em movimento nao entra */
    }
    dx = player_pos.x - vehicle->position.x;
    dz = player_pos.z - vehicle->position.z;
    return dx * dx + dz * dz <= enter_radius * enter_radius ? 1 : 0;
}

int mge_vehicle_enter(mge_vehicle *vehicle,
                      mge_vehicle_occupancy *occupancy,
                      int occupant_id, mge_vec3 player_pos,
                      float enter_radius)
{
    if (!occupancy ||
        !mge_vehicle_can_enter(vehicle, occupancy, player_pos,
                               enter_radius)) {
        return 0;
    }
    occupancy->occupied = 1;
    occupancy->occupant_id = occupant_id;
    return 1;
}

int mge_vehicle_exit(mge_vehicle *vehicle,
                     mge_vehicle_occupancy *occupancy,
                     mge_vec3 *out_player_pos)
{
    if (!vehicle || !mge_vehicle_is_occupied(occupancy)) {
        return 0;
    }
    if (out_player_pos) {
        *out_player_pos =
            mge_vehicle_door_position(vehicle, occupancy->door_offset);
    }
    occupancy->occupied = 0;
    occupancy->occupant_id = -1;
    return 1;
}

mge_vehicle_input mge_vehicle_gated_input(
    const mge_vehicle_occupancy *occupancy, mge_vehicle_input input)
{
    if (!mge_vehicle_is_occupied(occupancy)) {
        input.throttle = 0.0f;
        input.brake = 0.0f;
        input.steer = 0.0f;
        input.handbrake = 0;
    }
    return input;
}

int mge_vehicle_drive_step(mge_vehicle *vehicle,
                           const mge_vehicle_occupancy *occupancy,
                           mge_vehicle_input input, float dt)
{
    if (!vehicle) {
        return 0;
    }
    /* Livre, o passo roda com input zerado: o veiculo rola por
       inercia e para pelo atrito, sem responder ao jogador. */
    mge_vehicle_step(vehicle, mge_vehicle_gated_input(occupancy, input),
                     dt);
    return mge_vehicle_is_occupied(occupancy);
}
