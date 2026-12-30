#include "mgeps2/hud.h"

#include <math.h>
#include <stddef.h>

static float clampf(float value, float low, float high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static mge_hud_rect make_rect(float x, float y, float w, float h)
{
    mge_hud_rect rect;
    rect.x = x;
    rect.y = y;
    rect.w = w;
    rect.h = h;
    return rect;
}

void mge_hud_layout_compute(float screen_w, float screen_h,
                            mge_hud_layout *out_layout)
{
    float margin, radar_size;
    if (!out_layout) return;
    if (screen_w <= 0.0f || screen_h <= 0.0f) {
        out_layout->health_bar = make_rect(0.0f, 0.0f, 0.0f, 0.0f);
        out_layout->radar = make_rect(0.0f, 0.0f, 0.0f, 0.0f);
        out_layout->money = make_rect(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    margin = screen_w * 0.03f;
    radar_size = screen_h * 0.28f;
    out_layout->health_bar =
        make_rect(margin, margin, screen_w * 0.30f, screen_h * 0.025f);
    out_layout->radar = make_rect(margin, screen_h - margin - radar_size,
                                  radar_size, radar_size);
    out_layout->money =
        make_rect(screen_w - margin - screen_w * 0.20f, margin,
                  screen_w * 0.20f, screen_h * 0.04f);
}

float mge_hud_bar_fraction(float value, float max_value)
{
    if (max_value <= 0.0f) return 0.0f;
    return clampf(value / max_value, 0.0f, 1.0f);
}

void mge_hud_bar_rects(mge_hud_rect area, float fraction,
                       mge_hud_rect *out_background,
                       mge_hud_rect *out_fill)
{
    if (out_background) *out_background = area;
    if (out_fill) {
        *out_fill = area;
        out_fill->w = area.w * clampf(fraction, 0.0f, 1.0f);
    }
}

int mge_hud_radar_point(float center_x, float center_y, float radius,
                        mge_vec3 player_position, float heading,
                        mge_vec3 target_position, float world_range,
                        float *out_x, float *out_y)
{
    float dx, dz, forward_x, forward_z, right_x, right_z;
    float local_right, local_forward, scale, px, py, length;
    int clamped = 0;
    if (!out_x || !out_y) return 0;
    if (radius <= 0.0f || world_range <= 0.0f) {
        *out_x = center_x;
        *out_y = center_y;
        return 1;
    }
    dx = target_position.x - player_position.x;
    dz = target_position.z - player_position.z;
    /* heading 0 = -Z; pi/2 = +X (horario visto de cima). */
    forward_x = sinf(heading);
    forward_z = -cosf(heading);
    right_x = cosf(heading);
    right_z = sinf(heading);
    local_right = dx * right_x + dz * right_z;
    local_forward = dx * forward_x + dz * forward_z;
    scale = radius / world_range;
    px = local_right * scale;
    py = -local_forward * scale; /* frente vira topo (y menor) */
    length = sqrtf(px * px + py * py);
    if (length > radius) {
        px = px / length * radius;
        py = py / length * radius;
        clamped = 1;
    }
    *out_x = center_x + px;
    *out_y = center_y + py;
    return clamped;
}

void mge_hud_menu_init(mge_hud_menu *menu)
{
    int i;
    if (!menu) return;
    for (i = 0; i < MGE_HUD_MENU_MAX_ITEMS; i++) menu->items[i] = NULL;
    menu->count = 0;
    menu->cursor = 0;
}

int mge_hud_menu_add(mge_hud_menu *menu, const char *label)
{
    if (!menu || !label || menu->count >= MGE_HUD_MENU_MAX_ITEMS)
        return -1;
    menu->items[menu->count] = label;
    return menu->count++;
}

void mge_hud_menu_move_up(mge_hud_menu *menu)
{
    if (!menu || menu->count <= 0) return;
    menu->cursor = (menu->cursor - 1 + menu->count) % menu->count;
}

void mge_hud_menu_move_down(mge_hud_menu *menu)
{
    if (!menu || menu->count <= 0) return;
    menu->cursor = (menu->cursor + 1) % menu->count;
}

int mge_hud_menu_select(const mge_hud_menu *menu)
{
    if (!menu || menu->count <= 0) return -1;
    return menu->cursor;
}

const char *mge_hud_menu_current(const mge_hud_menu *menu)
{
    if (!menu || menu->count <= 0) return NULL;
    return menu->items[menu->cursor];
}
