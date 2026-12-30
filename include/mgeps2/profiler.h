#ifndef MGEPS2_PROFILER_H
#define MGEPS2_PROFILER_H

/* Profiler de secoes com media movel: base do profiler na tela,
 * o extra que a referencia nao tem. Orcamento de frame a 30 fps. */

#define MGE_PROFILER_SECTIONS 16
#define MGE_FRAME_BUDGET_MS 33.33f

typedef struct {
    const char *name;
    float average_ms;
    float worst_ms;
    int samples;
} mge_profiler_section;

typedef struct {
    mge_profiler_section sections[MGE_PROFILER_SECTIONS];
    int count;
} mge_profiler;

void mge_profiler_init(mge_profiler *profiler);
void mge_profiler_record(mge_profiler *profiler, const char *name, float ms);
float mge_profiler_total_average_ms(const mge_profiler *profiler);
int mge_profiler_over_budget(const mge_profiler *profiler);

#endif
