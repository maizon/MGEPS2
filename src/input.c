#include "mgeps2/input.h"

void mge_input_init(mge_input *input)
{
    input->buttons = 0;
    input->previous = 0;
    input->lx = input->ly = input->rx = input->ry = 0.0f;
}

float mge_input_deadzone(float value, float deadzone)
{
    float magnitude = value < 0.0f ? -value : value;
    float scaled;
    if (magnitude <= deadzone) return 0.0f;
    scaled = (magnitude - deadzone) / (1.0f - deadzone);
    if (scaled > 1.0f) scaled = 1.0f;
    return value < 0.0f ? -scaled : scaled;
}

void mge_input_update(mge_input *input, unsigned int buttons,
                      float lx, float ly, float rx, float ry)
{
    input->previous = input->buttons;
    input->buttons = buttons;
    input->lx = mge_input_deadzone(lx, 0.15f);
    input->ly = mge_input_deadzone(ly, 0.15f);
    input->rx = mge_input_deadzone(rx, 0.15f);
    input->ry = mge_input_deadzone(ry, 0.15f);
}

int mge_input_held(const mge_input *input, unsigned int button)
{
    return (input->buttons & button) != 0;
}

int mge_input_pressed(const mge_input *input, unsigned int button)
{
    return (input->buttons & button) != 0 && (input->previous & button) == 0;
}

int mge_input_released(const mge_input *input, unsigned int button)
{
    return (input->buttons & button) == 0 && (input->previous & button) != 0;
}
