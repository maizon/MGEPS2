#include <assert.h>
#include <stdio.h>
#include "mgeps2/quality_governor.h"
int main(void){ mge_quality_governor g; int i;
  mge_quality_governor_init(&g);
  for(i=0;i<4;i++) mge_quality_governor_update(&g,50.0f,33.33f);
  assert(g.level==1);
  for(i=0;i<200;i++) mge_quality_governor_update(&g,16.0f,33.33f);
  assert(g.level==0);
  assert(mge_quality_detail_scale(3)<mge_quality_detail_scale(0));
  assert(mge_quality_aa_enabled(0)&&!mge_quality_aa_enabled(1));
  puts("test_quality_governor OK"); return 0; }
