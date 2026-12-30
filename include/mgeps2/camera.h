#ifndef MGEPS2_CAMERA_H
#define MGEPS2_CAMERA_H

#include "mgeps2/math3d.h"

/* Matriz 4x4 column-major: m[coluna * 4 + linha]. */
typedef struct { float m[16]; } mge_mat4;

typedef struct {
    mge_vec3 position;
    mge_vec3 target;
    float fov_y_deg;
    float aspect;
    float near_z;
    float far_z;
} mge_camera;

mge_mat4 mge_mat4_identity(void);
mge_mat4 mge_mat4_multiply(const mge_mat4 *a, const mge_mat4 *b);
/* Perspectiva com degradacao segura: a matriz nunca tem NaN/inf.
 * fov_y_deg fora de [1,179] e limitado a faixa (nao finito vira 60);
 * aspect <= 0 ou nao finito vira 1 (o resto e limitado a
 * [0.001,1000]); near_z <= 0 ou nao finito vira 0.1; far_z que nao
 * passa do near (ou nao finito) vira near_z*100. */
mge_mat4 mge_mat4_perspective(float fov_y_deg, float aspect, float near_z, float far_z);
/* eye == target (direcao degenerada) olha para -Z; up zero ou
 * paralelo a direcao e trocado por um eixo nao paralelo; componentes
 * nao finitos viram 0. A matriz resultante nunca tem NaN/inf. */
mge_mat4 mge_mat4_look_at(mge_vec3 eye, mge_vec3 target, mge_vec3 up);
/* Transforma ponto e divide por w. Retorna 0 se w ~ 0, se algum
 * ponteiro for NULL ou se o resultado nao for finito. */
int mge_mat4_transform_point(const mge_mat4 *mat, mge_vec3 p, mge_vec3 *out);
/* Extrai os 6 planos do frustum de view-projection (convencao dot(n,p)+d>=0). */
void mge_frustum_from_view_projection(const mge_mat4 *vp, mge_plane planes[6]);
/* NULL em qualquer ponteiro nao faz nada. Parametros invalidos da
 * camera degradam como em mge_mat4_perspective/mge_mat4_look_at. */
void mge_camera_view_projection(const mge_camera *cam, mge_mat4 *out_vp);

#endif
