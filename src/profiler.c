#include "mgeps2/profiler.h"

#include <string.h>

void mge_profiler_init(mge_profiler *profiler)
{
    memset(profiler, 0, sizeof(*profiler));
}

void mge_profiler_record(mge_profiler *profiler, const char *name, float ms)
{
    mge_profiler_section *section = NULL;
    int i;
    for (i = 0; i < profiler->count; i++) {
        if (strcmp(profiler->sections[i].name, name) == 0) {
            section = &profiler->sections[i];
            break;
        }
    }
    if (section == NULL) {
        if (profiler->count >= MGE_PROFILER_SECTIONS) return;
        section = &profiler->sections[profiler->count++];
        section->name = name;
        section->average_ms = 0.0f;
        section->worst_ms = 0.0f;
        section->samples = 0;
    }
    section->samples++;
    section->average_ms += (ms - section->average_ms) / (float)section->samples;
    if (ms > section->worst_ms) section->worst_ms = ms;
}

float mge_profiler_total_average_ms(const mge_profiler *profiler)
{
    float total = 0.0f;
    int i;
    for (i = 0; i < profiler->count; i++) {
        total += profiler->sections[i].average_ms;
    }
    return total;
}

int mge_profiler_over_budget(const mge_profiler *profiler)
{
    return mge_profiler_total_average_ms(profiler) > MGE_FRAME_BUDGET_MS;
}
