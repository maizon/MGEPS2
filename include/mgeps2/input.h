#ifndef MGEPS2_INPUT_H
#define MGEPS2_INPUT_H

/* Estado de controle abstrato: a camada PS2 preenche, o jogo le.
 * Botoes em bits, analogicos -1..1 com zona morta. */

enum {
    MGE_BTN_CROSS = 1 << 0,
    MGE_BTN_CIRCLE = 1 << 1,
    MGE_BTN_SQUARE = 1 << 2,
    MGE_BTN_TRIANGLE = 1 << 3,
    MGE_BTN_L1 = 1 << 4,
    MGE_BTN_R1 = 1 << 5,
    MGE_BTN_L2 = 1 << 6,
    MGE_BTN_R2 = 1 << 7,
    MGE_BTN_START = 1 << 8,
    MGE_BTN_SELECT = 1 << 9,
    MGE_BTN_UP = 1 << 10,
    MGE_BTN_DOWN = 1 << 11,
    MGE_BTN_LEFT = 1 << 12,
    MGE_BTN_RIGHT = 1 << 13
};

typedef struct {
    unsigned int buttons;
    unsigned int previous;
    float lx, ly, rx, ry;
} mge_input;

void mge_input_init(mge_input *input);
void mge_input_update(mge_input *input, unsigned int buttons,
                      float lx, float ly, float rx, float ry);
int mge_input_held(const mge_input *input, unsigned int button);
int mge_input_pressed(const mge_input *input, unsigned int button);
int mge_input_released(const mge_input *input, unsigned int button);
float mge_input_deadzone(float value, float deadzone);

#endif
