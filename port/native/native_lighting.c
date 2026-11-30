#include "native_lighting.h"
#include <math.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif
static bool valid(const NativeLighting *s){return s&&s->count<=7&&s->saved<=7&&s->points<=127;}
static void append(NativeRenderPlan *p,uint32_t a,uint32_t b){p->command[p->count++]=(NativeRenderCommand){a,b};}
static void half(uint8_t *p,uint16_t v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static void color(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(24-8*i));}
static void load(NativeLightingResult *v,unsigned first){
    for(unsigned i=first;i<v->state.count;i++)append(&v->plan,0xdc08000a|((6+3*i)<<8),v->state.resource+8+16*i);
    append(&v->plan,0xdc08000a|((6+3*(first>v->state.count?first:v->state.count))<<8),v->state.resource);
}
bool native_lighting_add(const NativeLighting *s,const NativeLightInput *in,const float *sine,
                         const float *cosine,NativeLightingResult *out){
    if(!valid(s)||!in||!out)return false;
    NativeLightingResult v={0};v.state=*s;
    if(s->count==7){*out=v;return true;}
    uint8_t *p=v.state.lights[s->count];color(p,in->color);color(p+4,in->color);
    if(in->point){
        if(s->points==127)return false;
        for(unsigned i=0;i<3;i++)half(p+8+2*i,(uint16_t)in->position[i]);
        p[3]=in->attenuation[0];p[7]=in->attenuation[1];p[14]=in->attenuation[2];v.state.points++;
    }else{
        if(!sine||!cosine)return false;
        float sy=sine[in->elevation>>4],cy=cosine[in->elevation>>4];
        float sx=sine[in->azimuth>>4],cx=cosine[in->azimuth>>4];
        float level=120.f*cy,components[3]={sx*level,sy*120.f,cx*level};
        for(unsigned i=0;i<3;i++){
            float x=components[i];if(!isfinite(x)||x< -2147483648.f||x>=2147483648.f)return false;
            p[8+i]=(uint8_t)(int32_t)x;
        }
    }
    v.state.count++;
    if(in->submit){append(&v.plan,0xdb020000,v.state.count*24);load(&v,s->saved);}
    *out=v;return true;
}
bool native_lighting_ambient(const NativeLighting *s,const uint8_t rgb[3],NativeLightingResult *out){
    if(!valid(s)||!rgb||!out)return false;
    NativeLightingResult v={0};v.state=*s;
    if(rgb[0]==255&&rgb[1]==255&&rgb[2]==255)memcpy(v.state.ambient+4,s->ambient,3);
    else{memcpy(v.state.ambient,rgb,3);memcpy(v.state.ambient+4,rgb,3);}
    v.state.saved=s->count;append(&v.plan,0xd9ffffff,0x20000);
    if(s->points)append(&v.plan,0xd9ffffff,0x400000);
    append(&v.plan,0xdb020000,s->count*24);load(&v,0);*out=v;return true;
}
bool native_lighting_restore(const NativeLighting *s,NativeLightingResult *out){
    if(!valid(s)||!out)return false;
    NativeLightingResult v={0};v.state=*s;
    if(s->count!=s->saved){v.state.count=s->saved;append(&v.plan,0xdb020000,v.state.count*24);load(&v,0);}
    *out=v;return true;
}
bool native_lighting_fog(int16_t near,int16_t far,uint32_t color_value,NativeRenderPlan *out){
    int delta=(int)far-near;if(!out||!delta)return false;
    NativeRenderPlan v={0};uint32_t packed=((uint32_t)(128000/delta)<<16)|((uint32_t)((128000-(int)near*256)/delta)&65535);
    append(&v,0xdb080000,packed);append(&v,0xd9ffffff,0x10000);append(&v,0xf8000000,color_value);*out=v;return true;
}
