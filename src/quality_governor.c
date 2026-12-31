#include "mgeps2/quality_governor.h"
void mge_quality_governor_init(mge_quality_governor *g)
{ g->level=0; g->expensive_streak=0; g->calm_ms=0.0f;
  g->cooldown_ms=0.0f; g->cooldown_base_ms=3000.0f; }
int mge_quality_governor_update(mge_quality_governor *g,
                                float frame_ms, float budget_ms)
{
    if (!(frame_ms > 0.0f) || frame_ms > 250.0f) return g->level;
    if (g->cooldown_ms > 0.0f) g->cooldown_ms -= frame_ms;
    if (frame_ms > budget_ms) {
        g->calm_ms = 0.0f;
        if (++g->expensive_streak >= 4 && g->level < 3) {
            g->level++; g->expensive_streak = 0;
            if (g->cooldown_ms > 0.0f &&
                g->cooldown_base_ms < 24000.0f)
                g->cooldown_base_ms *= 2.0f;
            g->cooldown_ms = g->cooldown_base_ms;
        }
    } else {
        g->expensive_streak = 0;
        g->calm_ms += frame_ms;
        if (g->level > 0 && g->calm_ms >= 3000.0f &&
            g->cooldown_ms <= 0.0f) {
            g->level--; g->calm_ms = 0.0f;
            g->cooldown_ms = g->cooldown_base_ms;
        }
    }
    return g->level;
}
float mge_quality_detail_scale(int level)
{ static const float s[4]={1.0f,0.82f,0.66f,0.52f};
  return s[level<0?0:level>3?3:level]; }
int mge_quality_aa_enabled(int level) { return level <= 0; }
