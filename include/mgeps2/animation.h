#ifndef MGEPS2_ANIMATION_H
#define MGEPS2_ANIMATION_H

#include "mgeps2/camera.h"
#include "mgeps2/math3d.h"

/* Animacao esqueletica de referencia, sem alocacao dinamica.
   Convencoes:
   - quaternion (x, y, z, w), w e a parte escalar;
   - matrizes mge_mat4 em column-major, como em camera.h;
   - a pose guarda o transform LOCAL de cada osso (relativo ao pai);
   - matriz de skin = matriz mundo do osso * inversa do bind pose. */

#define MGE_MAX_BONES 32
#define MGE_MAX_INFLUENCES 4
#define MGE_BONE_NO_PARENT (-1)

typedef struct {
    float x, y, z, w;
} mge_quat;

typedef struct {
    int bone_count;
    int parent[MGE_MAX_BONES]; /* indice do pai ou MGE_BONE_NO_PARENT */
    mge_mat4 inverse_bind[MGE_MAX_BONES];
} mge_skeleton;

typedef struct {
    int bone_count;
    mge_vec3 translation[MGE_MAX_BONES];
    mge_quat rotation[MGE_MAX_BONES];
} mge_pose;

/* Vertice com ate MGE_MAX_INFLUENCES influencias de ossos. */
typedef struct {
    mge_vec3 position;
    mge_vec3 normal;
    int bones[MGE_MAX_INFLUENCES];
    float weights[MGE_MAX_INFLUENCES];
    int influence_count;
} mge_skin_vertex;

/* --- Quaternion ------------------------------------------------------- */

mge_quat mge_quat_identity(void);
mge_quat mge_quat_make(float x, float y, float z, float w);
/* Eixo nao precisa estar normalizado; eixo nulo gera identidade. */
mge_quat mge_quat_from_axis_angle(mge_vec3 axis, float angle_rad);
/* Produto de Hamilton: aplica b primeiro, depois a. */
mge_quat mge_quat_multiply(mge_quat a, mge_quat b);
mge_quat mge_quat_normalize(mge_quat q);
mge_quat mge_quat_conjugate(mge_quat q);
float mge_quat_dot(mge_quat a, mge_quat b);
/* Interpolacao esferica pelo caminho mais curto; t e limitado a 0..1. */
mge_quat mge_quat_slerp(mge_quat a, mge_quat b, float t);
mge_vec3 mge_quat_rotate_vec3(mge_quat q, mge_vec3 v);
/* Matriz de rotacao + translacao (sem escala), column-major. */
mge_mat4 mge_quat_to_mat4(mge_quat q, mge_vec3 translation);

/* --- Esqueleto e pose ------------------------------------------------- */

void mge_skeleton_init(mge_skeleton *skeleton);
/* Adiciona osso com o pai dado (ou MGE_BONE_NO_PARENT). Retorna o indice
   do osso, ou -1 se o esqueleto esta cheio ou o pai e invalido. A inversa
   do bind comeca como identidade. */
int mge_skeleton_add_bone(mge_skeleton *skeleton, int parent);
int mge_skeleton_set_inverse_bind(mge_skeleton *skeleton, int bone,
                                  const mge_mat4 *inverse_bind);

/* Pose identidade (translacao zero, rotacao identidade) com bone_count
   ossos, limitado a 0..MGE_MAX_BONES. */
void mge_pose_init_identity(mge_pose *pose, int bone_count);
int mge_pose_set_bone(mge_pose *pose, int bone, mge_vec3 translation,
                      mge_quat rotation);
/* Mistura duas poses: translacao interpolada linearmente, rotacao por
   slerp. weight 0 = a, 1 = b (limitado a 0..1). out pode ser a ou b.
   Retorna 0 se as poses tem contagens de ossos diferentes. */
int mge_pose_blend(const mge_pose *a, const mge_pose *b, float weight,
                   mge_pose *out);
/* Avalia as matrizes mundo de todos os ossos da pose. O pai pode vir
   depois do filho na lista. Retorna 1 em sucesso, 0 se houver ciclo,
   pai invalido ou contagens incompativeis. */
int mge_pose_evaluate_world(const mge_skeleton *skeleton,
                            const mge_pose *pose,
                            mge_mat4 out_world[MGE_MAX_BONES]);
/* Matrizes de skin prontas para o skinning: mundo * inversa do bind. */
int mge_pose_evaluate_skin(const mge_skeleton *skeleton,
                           const mge_pose *pose,
                           mge_mat4 out_skin[MGE_MAX_BONES]);

/* --- Skinning CPU de referencia --------------------------------------- */

/* Normaliza os pesos das influencias para somarem 1 (pesos negativos
   contam como 0). Retorna a soma original; se ela for ~0, nao altera
   nada e retorna 0. */
float mge_skin_normalize_weights(mge_skin_vertex *vertex);
/* Transforma posicao e normal pelas matrizes de skin, ponderando pelas
   influencias com pesos normalizados. Influencias com osso fora de
   0..matrix_count-1 sao ignoradas. out_normal pode ser NULL; a normal
   de saida e renormalizada. Retorna 0 se nenhuma influencia valida
   restar (nesse caso as saidas copiam a entrada). */
int mge_skin_transform_vertex(const mge_skin_vertex *vertex,
                              const mge_mat4 *skin_matrices,
                              int matrix_count,
                              mge_vec3 *out_position,
                              mge_vec3 *out_normal);
/* Versao em lote; retorna quantos vertices foram transformados. */
int mge_skin_transform_vertices(const mge_skin_vertex *vertices, int count,
                                const mge_mat4 *skin_matrices,
                                int matrix_count,
                                mge_vec3 *out_positions,
                                mge_vec3 *out_normals);

/* --- Caminhada procedural --------------------------------------------- */

/* Esqueleto humanoide procedural da caminhada (11 ossos). Convencao:
 * personagem olhando para -Z, +Y para cima, +X para a direita dele;
 * LEFT/RIGHT sao os lados do personagem. Pais:
 *   HIPS (raiz) -> TORSO -> HEAD, UPPER_ARM_LEFT/RIGHT -> FOREARM_*;
 *   HIPS -> THIGH_LEFT/RIGHT -> SHIN_LEFT/RIGHT.
 * As translacoes locais da pose gerada ja sao os offsets de repouso
 * (quadril a ~0.95 m, coxa 0.42 m, canela abaixo dela, braco
 * 0.28 m etc.); a inversa do bind comeca identidade, quem for fazer
 * skinning de uma malha propria ajusta com
 * mge_skeleton_set_inverse_bind. Rotacao positiva no eixo X balanca
 * o membro para a frente (-Z). */
enum {
    MGE_WALK_BONE_HIPS = 0,
    MGE_WALK_BONE_TORSO = 1,
    MGE_WALK_BONE_HEAD = 2,
    MGE_WALK_BONE_UPPER_ARM_LEFT = 3,
    MGE_WALK_BONE_FOREARM_LEFT = 4,
    MGE_WALK_BONE_UPPER_ARM_RIGHT = 5,
    MGE_WALK_BONE_FOREARM_RIGHT = 6,
    MGE_WALK_BONE_THIGH_LEFT = 7,
    MGE_WALK_BONE_SHIN_LEFT = 8,
    MGE_WALK_BONE_THIGH_RIGHT = 9,
    MGE_WALK_BONE_SHIN_RIGHT = 10,
    MGE_WALK_BONE_COUNT = 11
};

/* Monta o esqueleto humanoide acima (pais na ordem dos indices).
 * Retorna 1 em sucesso, 0 se out_skeleton for NULL. */
int mge_walk_skeleton_init(mge_skeleton *out_skeleton);

/* Pose de caminhada deterministica, sem alocacao: phase e o ciclo
 * 0..1 (valores fora da faixa dao a volta; fase 0 e fase 1 sao a
 * mesma pose) e amplitude e um multiplicador 0..1.5 (0 = parado na
 * pose neutra, 1 = caminhada normal, coxa balancando ~0.55 rad).
 * Pernas em oposicao de fase, bracos contrarios as pernas do mesmo
 * lado, joelho dobrando na fase de balanco da perna, cotovelo com
 * dobra leve, tronco inclinado e girando de leve contra o quadril e
 * balanco vertical do quadril (dois por ciclo). Todos os quaternions
 * saem normalizados. Retorna 1 em sucesso, 0 se out_pose for NULL. */
int mge_walk_pose(float phase, float amplitude, mge_pose *out_pose);

#endif
