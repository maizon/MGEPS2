#include "mgeps2/material_presets.h"
#include <math.h>
#include <stddef.h>
typedef struct { unsigned char r,g,b,a; float spec,shine; unsigned char er,eg,eb,flags;
                 float ds,ms; unsigned char dst,mst,dirt; } row;
static const row rows[MGE_PRESET_COUNT]={
 {92,94,98,128,.08f,8,0,0,0,MGE_MATERIAL_FOG,2.0f,.035f,28,18,22},
 {150,148,140,128,.04f,6,0,0,0,MGE_MATERIAL_FOG,1.5f,.045f,22,16,26},
 {116,88,62,128,0,4,0,0,0,MGE_MATERIAL_FOG,2.5f,.06f,34,24,30},
 {78,128,58,128,0,4,0,0,0,MGE_MATERIAL_FOG,3.0f,.05f,38,26,12},
 {112,106,98,128,.05f,10,0,0,0,MGE_MATERIAL_FOG,1.8f,.04f,36,22,18},
 {196,168,116,128,.02f,6,0,0,0,MGE_MATERIAL_FOG,2.2f,.055f,24,20,8},
 {128,88,54,128,.06f,12,0,0,0,MGE_MATERIAL_FOG,1.2f,.08f,30,18,20},
 {150,156,164,128,.55f,48,0,0,0,MGE_MATERIAL_FOG|MGE_MATERIAL_ENV_MAP,1,.1f,14,10,16},
 {110,150,180,64,.75f,96,8,14,20,MGE_MATERIAL_FOG|MGE_MATERIAL_ENV_MAP|MGE_MATERIAL_TRANSPARENT,1,.1f,8,6,6},
 {42,96,128,96,.65f,80,4,10,14,MGE_MATERIAL_FOG|MGE_MATERIAL_ENV_MAP|MGE_MATERIAL_TRANSPARENT,1.4f,.03f,18,14,0},
 {62,116,48,128,0,4,0,0,0,MGE_MATERIAL_FOG|MGE_MATERIAL_DOUBLE_SIDED,3,.07f,42,28,10},
 {180,34,38,128,.8f,110,0,0,0,MGE_MATERIAL_FOG|MGE_MATERIAL_ENV_MAP,1,.1f,6,5,8}
};
int mge_material_preset_get(mge_material_preset p,int texture_id,
                            mge_material *out,mge_surface_params *s){
    const row *r;
    if(p<0||p>=MGE_PRESET_COUNT||!out||texture_id<MGE_MATERIAL_NO_TEXTURE) return 0;
    r=&rows[p]; mge_material_default(out);
    out->albedo_r=r->r; out->albedo_g=r->g; out->albedo_b=r->b; out->alpha=r->a;
    out->texture_id=texture_id; out->specular=r->spec; out->shininess=r->shine;
    out->emissive_r=r->er; out->emissive_g=r->eg; out->emissive_b=r->eb;
    out->flags=r->flags;
    if(s){ s->detail_scale=r->ds; s->macro_scale=r->ms;
           s->detail_strength=r->dst; s->macro_strength=r->mst;
           s->dirt_strength=r->dirt; }
    return mge_material_is_valid(out);
}
static unsigned hash2(int x,int z){ unsigned h=(unsigned)x*374761393u+(unsigned)z*668265263u;
    h=(h^(h>>13))*1274126177u; return h^(h>>16); }
int mge_surface_macro_variation(float x,float z,float scale){
    int ix,iz,fx,fz,a,b,c,d,top,bot;
    if(!isfinite(x)||!isfinite(z)||!isfinite(scale)||scale<=0) return 0;
    x*=scale; z*=scale; ix=(int)floorf(x); iz=(int)floorf(z);
    fx=(int)((x-ix)*256); fz=(int)((z-iz)*256);
    a=(int)(hash2(ix,iz)&255)-128; b=(int)(hash2(ix+1,iz)&255)-128;
    c=(int)(hash2(ix,iz+1)&255)-128; d=(int)(hash2(ix+1,iz+1)&255)-128;
    top=a+(b-a)*fx/256; bot=c+(d-c)*fx/256;
    return top+(bot-top)*fz/256;
}
int mge_surface_dirt(float y,float slope,float x,float z){
    int v;
    if(!isfinite(y)||!isfinite(slope)) return 0;
    if(slope<0) slope=0;
    if(slope>1) slope=1;
    v=(int)((1.0f-slope)*36.0f)+(y<1.2f?(int)((1.2f-y)*24.0f):0);
    v+=mge_surface_macro_variation(x,z,.11f)/4;
    return v<0?0:(v>96?96:v);
}
