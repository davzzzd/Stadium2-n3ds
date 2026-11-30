#include "native_transform_state.h"
#include <string.h>
bool native_transform_parent(const NativeTransformState *s,unsigned mode,NativeJointState *out) {
    if(!s||!out||mode>3||s->depth>=NATIVE_TRANSFORM_LEVELS||
       (!mode&&s->scale_depth>=NATIVE_TRANSFORM_LEVELS-1))return false;
    NativeJointState value={0};memcpy(value.world,s->world[s->depth],64);
    memcpy(value.unscaled,value.world,64);
    for(unsigned i=0;i<3;i++)value.inherited_scale[i]=1;
    if(!mode){
        value.separate_scale=s->separate[s->depth]==1;
        if(value.separate_scale)memcpy(value.unscaled,s->unscaled[s->depth],64);
        memcpy(value.inherited_scale,s->scale[s->scale_depth],12);
    }
    *out=value;return true;
}
bool native_transform_push(NativeTransformState *s,const NativeJointState *value,NativeTransformRef fixed) {
    if(!s||!value||s->depth>=NATIVE_TRANSFORM_LEVELS-1||
       (value->separate_scale&&s->scale_depth>=NATIVE_TRANSFORM_LEVELS-1))return false;
    /* Copy first so a caller can use storage contained in the current state. */
    NativeJointState v=*value;unsigned next=s->depth+1;
    memcpy(s->world[next],v.world,64);s->fixed[next]=fixed;
    s->separate[next]=v.separate_scale?1:0;
    if(v.separate_scale){
        memcpy(s->unscaled[next],v.unscaled,64);
        memcpy(s->scale[s->scale_depth+1],v.inherited_scale,12);++s->scale_depth;
    }
    s->depth=next;return true;
}
void native_transform_pop(NativeTransformState *s,bool separate) {
    if(s){--s->depth;if(separate)--s->scale_depth;}
}
void native_transform_model_begin(NativeTransformState *s,NativeTransformRef model) {
    if(s){s->model=model;memset(s->bones,0,sizeof(s->bones));}
}
void native_transform_model_end(NativeTransformState *s){if(s)s->model=0;}
