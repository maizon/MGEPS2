#ifndef MGEPS2_QUALITY_GOVERNOR_H
#define MGEPS2_QUALITY_GOVERNOR_H
/* Governador de qualidade (conceito estudado em engines PS2
 * abertas, codigo proprio): nivel 0=cheio .. 3=alivio.
 * Sobe apos frames caros seguidos, desce apos calma longa,
 * cooldown dobra se voltar a falhar cedo (sem oscilar). */
typedef struct {
    int level; int expensive_streak; float calm_ms;
    float cooldown_ms; float cooldown_base_ms;
} mge_quality_governor;
void mge_quality_governor_init(mge_quality_governor *g);
int mge_quality_governor_update(mge_quality_governor *g,
                                float frame_ms, float budget_ms);
float mge_quality_detail_scale(int level); /* 1, .82, .66, .52 */
int mge_quality_aa_enabled(int level);     /* AA so nivel 0 */
#endif
