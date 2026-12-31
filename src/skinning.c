#include "mgeps2/skinning.h"
static int bone_slot(mge_skin_batch *b, unsigned char bone)
{ int i; for(i=0;i<b->bone_count;i++) if(b->bones[i]==bone) return i;
  if(b->bone_count>=MGE_SKIN_MAX_BONES_BATCH) return -1;
  b->bones[b->bone_count]=bone; return b->bone_count++; }
int mge_skin_plan_batches(const mge_skin2_vertex *verts, int count,
                          mge_skin_batch *out, int out_cap)
{ int n=0,i=0;
  if(!verts||count<0||!out||out_cap<=0) return -1;
  while(i<count){ mge_skin_batch *b;
    if(n>=out_cap) return -1;
    b=&out[n]; b->first_vertex=i; b->vertex_count=0; b->bone_count=0;
    while(i<count && b->vertex_count<MGE_SKIN_MAX_VERTS_BATCH){
      mge_skin_batch probe=*b;
      if(bone_slot(&probe,verts[i].bone[0])<0 ||
         bone_slot(&probe,verts[i].bone[1])<0) break;
      *b=probe; b->vertex_count++; i++; }
    if(b->vertex_count==0) return -1;
    n++; }
  return n; }
mge_vec3 mge_skin2_blend_pos(const mge_skin2_vertex *v,
                             const mge_mat4 *bone_mats)
{ mge_vec3 a,b; float w=v->weight0/255.0f;
  if(!mge_mat4_transform_point(&bone_mats[v->bone[0]],v->pos,&a)) a=v->pos;
  if(!mge_mat4_transform_point(&bone_mats[v->bone[1]],v->pos,&b)) b=v->pos;
  return mge_vec3_make(a.x*w+b.x*(1.0f-w),a.y*w+b.y*(1.0f-w),
                       a.z*w+b.z*(1.0f-w)); }
