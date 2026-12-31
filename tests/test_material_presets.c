#include "mgeps2/material_presets.h"
#include <assert.h>
#include <stdio.h>
int main(void){ int i;
 for(i=0;i<MGE_PRESET_COUNT;i++){ mge_material m; mge_surface_params s;
  assert(mge_material_preset_get((mge_material_preset)i,0,&m,&s));
  assert(mge_material_is_valid(&m)); assert(s.detail_scale>0&&s.macro_scale>0); }
 { mge_material m; assert(!mge_material_preset_get(MGE_PRESET_COUNT,0,&m,0));
   assert(mge_material_preset_get(MGE_PRESET_GLASS,-1,&m,0));
   assert(m.flags&MGE_MATERIAL_TRANSPARENT); assert(m.alpha<128); }
 assert(mge_surface_macro_variation(12.5f,-3.25f,.05f)==
        mge_surface_macro_variation(12.5f,-3.25f,.05f));
 assert(mge_surface_dirt(0,0,1,2)>mge_surface_dirt(8,1,1,2));
 puts("test_material_presets OK"); return 0; }
