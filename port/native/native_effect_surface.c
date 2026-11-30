#include "native_effect_surface.h"
#include <math.h>
#if defined(__clang__)
#pragma STDC FENV_ACCESS ON
#endif
static void emit(NativeRenderPlan *p,uint32_t a,uint32_t b){p->command[p->count++]=(NativeRenderCommand){a,b};}
static int32_t shift(int32_t a,unsigned n){return a>=0?a/(1<<n):-1-(-1-a)/(1<<n);}
bool native_effect_texture(const NativeEffectTexture *t,uint32_t image,uint32_t tmem,uint32_t bank,NativeRenderPlan *out){
    if(!t||!out)return false;
    NativeRenderPlan p={0};uint32_t fd=0,f5=0,render=0;int32_t pixels=t->width,bytes=0;
    unsigned load_shift=2;
    if(t->format==0&&(t->size==2||t->size==3)){
        fd=0xfd000000|((uint32_t)t->size<<19);f5=0xf5000000|((uint32_t)t->size<<19);bytes=2*pixels;
        if(t->size==3&&tmem==0x100)tmem=0x80;
    }else if(t->format==3&&(t->size==1||t->size==2)){
        fd=t->size==1?0xfd680000:0xfd700000;f5=t->size==1?0xf5680000:0xf5700000;
        bytes=t->size==1?pixels:2*pixels;
    }else if(t->format==4&&(t->size==0||t->size==1)){
        fd=0xfd880000;f5=0xf5880000;
        if(!t->size){pixels=shift(pixels,1);render=0xf5800000;load_shift=1;}
        bytes=pixels;
    }else{*out=p;return true;}
    uint32_t line=((uint32_t)shift(bytes+7,3)&511)<<9,offset=tmem&511,tile=(bank&7)<<24;
    uint32_t flags=((t->wrap_t&3u)<<18)|((t->mask_t&15u)<<14)|((t->shift_t&15u)<<10)|
        ((t->wrap_s&3u)<<8)|((t->mask_s&15u)<<4)|(t->shift_s&15u);
    uint32_t right=(((uint32_t)(t->width-1)<<2)&4095)<<12,bottom=((uint32_t)(t->height-1)<<2)&4095;
    emit(&p,fd|((uint32_t)(pixels-1)&4095),image);
    emit(&p,f5|line|offset,0x07000000|flags);emit(&p,0xe6000000,0);
    emit(&p,0xf4000000,0x07000000|((((uint32_t)(t->width-1)<<load_shift)&4095)<<12)|bottom);
    emit(&p,0xe7000000,0);emit(&p,(render?render:f5)|line|offset,tile|flags);
    emit(&p,0xf2000000,tile|right|bottom);*out=p;return true;
}
bool native_effect_scroll(const NativeEffectScroll *s,uint32_t frame,unsigned bank,NativeRenderPlan *out){
    if(!s||!out||bank>1)return false;
    uint32_t x=(uint32_t)(int32_t)s->x+(uint32_t)(int32_t)s->speed_s*frame;
    uint32_t y=(uint32_t)(int32_t)s->y-(uint32_t)(int32_t)s->speed_t*frame;
    NativeRenderPlan p={0};
    emit(&p,0xf2000000|((x&4095)<<12)|(y&4095),
        (bank<<24)|((((x+(uint32_t)(int32_t)s->width-1)<<2)&4095)<<12)|(((y+(uint32_t)(int32_t)s->height-1)<<2)&4095));
    *out=p;return true;
}
bool native_effect_linear(uint8_t start,uint8_t end,uint8_t first,uint8_t last,uint8_t frame,uint8_t *out){
    if(!out)return false;
    if(start==frame){*out=first;return true;}
    if(start==end)return false;
    volatile float delta=(float)last-(float)first,span=(float)end-(float)start,elapsed=(float)frame-(float)start;
    volatile float ratio=delta/span,product=ratio*elapsed,result=product+(float)first;
    if(!isfinite(result))return false;
    *out=result>-1&&result<2147483648.0f?(uint8_t)(int32_t)result:255;return true;
}
bool native_effect_curve(const uint8_t *times,const uint8_t *values,unsigned count,uint8_t frame,uint8_t *out){
    if(!times||!values||!out||!count||count>48)return false;
    float coefficients[48];
    for(unsigned i=0;i<count;i++){
        volatile float product=1;
        for(unsigned j=0;j<count;j++)if(i!=j){
            if(times[i]==times[j])return false;
            volatile float delta=(float)times[i]-(float)times[j];product=product*delta;
        }
        volatile float coefficient=(float)values[i]/product;
        if(!isfinite(coefficient))return false;
        coefficients[i]=coefficient;
    }
    volatile float result=0;
    for(unsigned i=0;i<count;i++){
        volatile float product=1;
        for(unsigned j=0;j<count;j++)if(i!=j){volatile float delta=(float)frame-(float)times[j];product=product*delta;}
        volatile float term=coefficients[i]*product;result=result+term;
    }
    if(!isfinite(result))return false;
    if(result>255)result=255;
    if(result<0)result=0;
    *out=(uint8_t)(uint32_t)result;return true;
}
