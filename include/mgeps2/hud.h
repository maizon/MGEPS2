#ifndef MGEPS2_HUD_H
#define MGEPS2_HUD_H

#include "mgeps2/math3d.h"

/* Layout 2D do HUD, matematica do radar/minimapa e menu simples.
 * So geometria e estado: quem desenha e a camada grafica.
 * Coordenadas de tela com origem no canto superior esquerdo,
 * y crescendo para baixo. */

typedef struct {
    float x, y, w, h;
} mge_hud_rect;

typedef struct {
    mge_hud_rect health_bar;  /* barra de vida, canto superior esquerdo */
    mge_hud_rect radar;       /* quadrado do radar, canto inferior esquerdo */
    mge_hud_rect money;       /* area do dinheiro, canto superior direito */
} mge_hud_layout;

/* Calcula as areas a partir do tamanho da tela, com margens
 * proporcionais. Tamanhos invalidos geram retangulos zerados. */
void mge_hud_layout_compute(float screen_w, float screen_h,
                            mge_hud_layout *out_layout);

/* Fracao 0..1 de uma barra (vida, progresso). max<=0 retorna 0. */
float mge_hud_bar_fraction(float value, float max_value);

/* Divide a area da barra em fundo (area inteira) e preenchimento
 * (largura proporcional a fracao, limitada a 0..1). Qualquer saida
 * pode ser NULL se nao for necessaria. */
void mge_hud_bar_rects(mge_hud_rect area, float fraction,
                       mge_hud_rect *out_background,
                       mge_hud_rect *out_fill);

/* Radar: projeta um alvo do mundo (plano XZ) para o circulo do
 * radar centrado em (center_x, center_y) com o raio dado.
 * heading e o rumo do jogador em radianos: 0 olhando para -Z,
 * crescendo no sentido horario visto de cima (pi/2 olha para +X).
 * Quem esta na frente aparece no topo do radar; quem esta a direita
 * aparece a direita. world_range e a distancia de mundo que
 * corresponde a borda do radar (escala = raio / world_range).
 * Alvos alem da borda sao limitados (clamp) sobre a circunferencia.
 * Retorna 1 se houve clamp, 0 se o ponto ficou dentro. */
int mge_hud_radar_point(float center_x, float center_y, float radius,
                        mge_vec3 player_position, float heading,
                        mge_vec3 target_position, float world_range,
                        float *out_x, float *out_y);

#define MGE_HUD_MENU_MAX_ITEMS 16

typedef struct {
    const char *items[MGE_HUD_MENU_MAX_ITEMS]; /* textos do chamador */
    int count;
    int cursor;                                /* item destacado */
} mge_hud_menu;

void mge_hud_menu_init(mge_hud_menu *menu);

/* Adiciona um item; retorna o indice ou -1 se o menu estiver cheio. */
int mge_hud_menu_add(mge_hud_menu *menu, const char *label);

/* Move o cursor com volta (wrap) nas pontas. Menu vazio: sem efeito. */
void mge_hud_menu_move_up(mge_hud_menu *menu);
void mge_hud_menu_move_down(mge_hud_menu *menu);

/* Indice selecionado, ou -1 se o menu estiver vazio. */
int mge_hud_menu_select(const mge_hud_menu *menu);

/* Texto do item destacado, ou NULL se o menu estiver vazio. */
const char *mge_hud_menu_current(const mge_hud_menu *menu);

#endif
