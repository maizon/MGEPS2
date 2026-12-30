#ifndef MGEPS2_VEHICLE_H
#define MGEPS2_VEHICLE_H

#include "mgeps2/math3d.h"

/* Veiculo arcade no plano XZ, sem alocacao dinamica.
   Convencoes:
   - heading em radianos; 0 olha para -Z, positivo gira para a direita
     (+X), como a camera de camera.h;
   - velocidade e um vetor: a componente lateral e o que a aderencia
     (grip) apaga; com grip baixo (drift/freio de mao) ela sobrevive e
     o carro desliza de lado;
   - o passo e de dt fixo: quem chama decide o dt (ex.: 1/60) e chama
     sempre com o mesmo valor; mge_vehicle_step_fixed usa 1/60. */

#define MGE_VEHICLE_FIXED_DT (1.0f / 60.0f)
#define MGE_VEHICLE_ZONE_COUNT 4

/* Zonas de dano do veiculo. */
enum {
    MGE_VEHICLE_ZONE_FRONT = 0,
    MGE_VEHICLE_ZONE_REAR = 1,
    MGE_VEHICLE_ZONE_LEFT = 2,
    MGE_VEHICLE_ZONE_RIGHT = 3
};

/* Pecas que podem ser perdidas conforme o dano da zona acumula.
   Cada zona tem duas pecas: a primeira cai com dano de zona >= 15,
   a segunda com >= 35. */
enum {
    MGE_VEHICLE_PART_FRONT_BUMPER = 1 << 0,
    MGE_VEHICLE_PART_HOOD = 1 << 1,
    MGE_VEHICLE_PART_REAR_BUMPER = 1 << 2,
    MGE_VEHICLE_PART_TRUNK = 1 << 3,
    MGE_VEHICLE_PART_LEFT_DOOR = 1 << 4,
    MGE_VEHICLE_PART_LEFT_MIRROR = 1 << 5,
    MGE_VEHICLE_PART_RIGHT_DOOR = 1 << 6,
    MGE_VEHICLE_PART_RIGHT_MIRROR = 1 << 7,
    MGE_VEHICLE_PARTS_ALL = 0xFF
};

typedef struct {
    float max_speed;         /* m/s para a frente */
    float max_reverse_speed; /* m/s de re (positivo) */
    float engine_accel;      /* m/s^2 acelerando */
    float reverse_accel;     /* m/s^2 dando re */
    float brake_decel;       /* m/s^2 freando */
    float rolling_friction;  /* m/s^2 sem acelerador, ate parar */
    float drag;              /* arrasto proporcional a velocidade (1/s) */
    float max_turn_rate;     /* rad/s de curva em baixa velocidade */
    float turn_speed_ref;    /* m/s onde a curva ja cai pela metade */
    float grip;              /* aderencia lateral normal (1/s) */
    float drift_grip;        /* aderencia lateral no drift (1/s) */
    float damage_threshold;  /* m/s de impacto abaixo do qual nao ha dano */
    float damage_scale;      /* dano por m/s acima do limiar */
} mge_vehicle_config;

typedef struct {
    float throttle;  /* -1..1: positivo acelera, negativo freia/da re */
    float brake;     /* 0..1: freio, so desacelera ate parar */
    float steer;     /* -1..1: positivo vira para a direita */
    int handbrake;   /* 1 = freio de mao: grip cai para drift_grip */
} mge_vehicle_input;

typedef struct {
    mge_vehicle_config config;
    mge_vec3 position; /* y nao e usado pelo modelo (fica como entrou) */
    mge_vec3 velocity; /* m/s no plano XZ */
    float heading;     /* radianos, normalizado para -pi..pi */
    float health;      /* 0..100; em 0 o motor nao responde mais */
    float zone_damage[MGE_VEHICLE_ZONE_COUNT];
    int parts_present; /* mascara MGE_VEHICLE_PART_* */
    int drifting;      /* 1 se deslizando de lado no ultimo passo */
} mge_vehicle;

mge_vehicle_config mge_vehicle_config_default(void);
void mge_vehicle_init(mge_vehicle *vehicle, mge_vec3 position, float heading);
void mge_vehicle_init_with_config(mge_vehicle *vehicle,
                                  const mge_vehicle_config *config,
                                  mge_vec3 position, float heading);

/* Um passo de simulacao com dt fixo (segundos). dt <= 0 nao faz nada. */
void mge_vehicle_step(mge_vehicle *vehicle, mge_vehicle_input input, float dt);
void mge_vehicle_step_fixed(mge_vehicle *vehicle, mge_vehicle_input input);

mge_vec3 mge_vehicle_forward(const mge_vehicle *vehicle);
mge_vec3 mge_vehicle_right(const mge_vehicle *vehicle);
/* Componente da velocidade na direcao da frente (negativa = re). */
float mge_vehicle_forward_speed(const mge_vehicle *vehicle);
/* Componente lateral (positiva = deslizando para a direita). */
float mge_vehicle_lateral_speed(const mge_vehicle *vehicle);
float mge_vehicle_speed(const mge_vehicle *vehicle);
/* Aderencia lateral efetiva: drift_grip com freio de mao, grip sem. */
float mge_vehicle_effective_grip(const mge_vehicle *vehicle, int handbrake);

/* Aplica um impacto na zona dada. impact_speed e a velocidade do choque
   em m/s: ate damage_threshold nao causa dano; acima, o dano e
   (impact_speed - damage_threshold) * damage_scale, descontado da
   saude (0..100) e acumulado na zona, derrubando pecas nos limiares.
   Retorna o dano causado (0 se fraco demais ou zona invalida). */
float mge_vehicle_apply_impact(mge_vehicle *vehicle, int zone,
                               float impact_speed);

/* --- Entrar / dirigir / sair (ocupacao) ------------------------------- */

/* Padroes da ocupacao: raio de entrada medido do centro do veiculo,
 * velocidade maxima (quase parado) para poder entrar e distancia
 * lateral da porta do motorista ate o centro do veiculo. */
#define MGE_VEHICLE_ENTER_RADIUS 2.5f
#define MGE_VEHICLE_MAX_ENTER_SPEED 0.5f
#define MGE_VEHICLE_DOOR_OFFSET 1.3f

/* Estado de ocupacao, separado de mge_vehicle para nao mudar a
 * struct de fisica: um por veiculo. occupied 0 = livre, 1 = com
 * motorista; occupant_id e quem entrou (-1 quando livre), para o
 * jogo saber quem esta dirigindo. Os tres floats comecam nos
 * padroes acima e podem ser ajustados apos o init. */
typedef struct {
    int occupied;
    int occupant_id;
    float enter_radius;
    float max_enter_speed;
    float door_offset;
} mge_vehicle_occupancy;

void mge_vehicle_occupancy_init(mge_vehicle_occupancy *occupancy);
int mge_vehicle_is_occupied(const mge_vehicle_occupancy *occupancy);

/* Posicao ao lado da porta do motorista (lado esquerdo do veiculo):
 * centro menos o vetor direita vezes door_offset (<= 0 usa o
 * padrao MGE_VEHICLE_DOOR_OFFSET). E onde o jogador aparece ao
 * sair e um bom ponto de referencia para desenhar o prompt. */
mge_vec3 mge_vehicle_door_position(const mge_vehicle *vehicle,
                                   float door_offset);

/* 1 se o jogador em player_pos pode entrar agora: veiculo livre,
 * distancia XZ ao centro <= enter_radius (<= 0 usa o raio da
 * ocupacao, ou o padrao se occupancy for NULL) e velocidade do
 * veiculo <= max_enter_speed (quase parado). */
int mge_vehicle_can_enter(const mge_vehicle *vehicle,
                          const mge_vehicle_occupancy *occupancy,
                          mge_vec3 player_pos, float enter_radius);

/* Tenta entrar: se mge_vehicle_can_enter aprovar, marca ocupado com
 * o occupant_id dado e retorna 1; senao nao muda nada e retorna 0. */
int mge_vehicle_enter(mge_vehicle *vehicle,
                      mge_vehicle_occupancy *occupancy,
                      int occupant_id, mge_vec3 player_pos,
                      float enter_radius);

/* Sai do veiculo: se estava ocupado, marca livre e escreve em
 * *out_player_pos (se nao for NULL) a posicao ao lado da porta do
 * motorista, retornando 1. Se ja estava livre, retorna 0. Sair nao
 * exige veiculo parado (quem chama decide se permite pular fora);
 * a velocidade do jogador ao sair e responsabilidade de quem chama. */
int mge_vehicle_exit(mge_vehicle *vehicle,
                     mge_vehicle_occupancy *occupancy,
                     mge_vec3 *out_player_pos);

/* Input filtrado pela ocupacao: ocupado devolve o input como veio;
 * livre devolve input zerado (sem acelerador, freio, direcao nem
 * freio de mao), para o input de dirigir so valer com motorista. */
mge_vehicle_input mge_vehicle_gated_input(
    const mge_vehicle_occupancy *occupancy, mge_vehicle_input input);

/* Um passo de simulacao ja com o filtro de ocupacao: livre, o
 * veiculo so rola por inercia/atrito (input zerado); ocupado, o
 * input vale integralmente. Retorna 1 se o input foi aplicado
 * (ocupado), 0 se foi ignorado. */
int mge_vehicle_drive_step(mge_vehicle *vehicle,
                           const mge_vehicle_occupancy *occupancy,
                           mge_vehicle_input input, float dt);

#endif
