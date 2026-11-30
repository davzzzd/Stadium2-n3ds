#include "native_model_effect.h"
#include <math.h>
#include <string.h>
#if defined(__clang__)
#pragma STDC FENV_ACCESS ON
#endif
static void command(NativeRenderPlan *p,uint32_t a,uint32_t b){
    p->command[p->count++]=(NativeRenderCommand){a,b};
}
static int32_t signed16(uint32_t x){return (int32_t)(x&32767u)-(int32_t)(x&32768u);}
static int32_t shift(int32_t x,unsigned n){
    return x>=0?x/(1<<n):-1-(-1-x)/(1<<n);
}
bool native_model_effect(const NativeModelEffectInput *in,NativeModelEffectResult *out){
    if(!in||!out||(unsigned)in->kind>NATIVE_MODEL_SCROLL)return false;
    NativeModelEffectResult r;memset(&r,0,sizeof(r));r.result=in->output;
    NativeRenderPlan *p=&r.plan;
    switch(in->kind){
    case NATIVE_MODEL_LIST:case NATIVE_MODEL_TWO_LISTS:
        if(!in->reflection)command(p,0xde000000,in->list[0]);
        if(in->kind==NATIVE_MODEL_TWO_LISTS){
            r.result=in->output+8*p->count;command(p,0xde000000,in->list[1]);
        }
        break;
    case NATIVE_MODEL_TEXTURE:
        command(p,0xfd100000,in->texture);command(p,0xf5100000,0x07080200);
        command(p,0xe6000000,0);command(p,0xf3000000,0x073ff100);
        command(p,0xe7000000,0);command(p,0xf5101000,0x00080200);
        command(p,0xf2000000,0x0007c07c);r.result=in->output+64;
        break;
    case NATIVE_MODEL_DOUBLE_SCROLL:
        if(!in->reflection){
            int32_t t=signed16((0u-in->epoch)<<4),a=shift(t,4);
            int32_t b=signed16(0x4000u-(uint32_t)a),c=signed16(0x4000u-(uint32_t)shift(t,3));
            command(p,0xde000000,in->setup);
            command(p,0xfd10001f,in->list[0]);command(p,0xf5101000,0x07014050);
            command(p,0xe6000000,0);command(p,0xf4000000,0x0707c07c);
            command(p,0xe7000000,0);command(p,0xf5101000,0x00014050);
            command(p,0xf2000000,0x0007c07c);
            command(p,0xf2000000|(((uint32_t)a&4095)<<12)|((uint32_t)b&4095),
                      (((uint32_t)(a+31)&4095)<<12)|((uint32_t)(b+31)&4095));
            command(p,0xfd10001f,in->list[1]);command(p,0xf5101100,0x07014050);
            command(p,0xe6000000,0);command(p,0xf4000000,0x0707c07c);
            command(p,0xe7000000,0);command(p,0xf5101100,0x01014050);
            command(p,0xf2000000,0x0107c07c);
            /* The second tile's right edge intentionally keeps b unchanged. */
            command(p,0xf2000000|(((uint32_t)b&4095)<<12)|((uint32_t)c&4095),
                      0x01000000|(((uint32_t)b&4095)<<12)|((uint32_t)(c+31)&4095));
            r.result=0xf5101100;
        }
        break;
    case NATIVE_MODEL_SCROLL:
        if(!in->reflection){
            int32_t phase=signed16(0x4000u-(uint32_t)(int32_t)in->speed*in->epoch);
            command(p,0xfd100000,in->texture);command(p,0xf5100000,0x07094060);
            command(p,0xe6000000,0);command(p,0xf3000000,0x077ff080);
            command(p,0xe7000000,0);command(p,0xf5102000,0x00094060);
            command(p,0xf2000000,0x000fc07c);
            command(p,0xf2000000|(((uint32_t)phase&4095)<<12),
                      ((((uint32_t)(phase+63)*4)&4095)<<12)|0x7c);
            r.result=(uint32_t)phase;
        }
        break;
    }
    command(p,0xdf000000,0);*out=r;return true;
}
unsigned native_model_texture_frame(int16_t species,int16_t clip,int16_t frame,uint16_t epoch){
    if(species!=0x58)return epoch&7;
    int f=frame>=0x42?frame-0x42:0;
    return f<8&&clip<2?(unsigned)f:0;
}
bool native_model_visible(int16_t clip,uint16_t frame,const uint16_t range[3],bool inverted){
    bool match=(int32_t)range[0]==clip&&frame>=range[1]&&frame<=range[2];
    return match!=inverted;
}
bool native_model_color(const int16_t *times,const uint8_t (*colors)[4],unsigned count,uint32_t frame,uint8_t out[4]){
    if(!times||!colors||!out||count<2||count>4096)return false;
    unsigned index=count-2;
    for(unsigned i=0;i<count-1;i++)if(frame>=(uint32_t)(int32_t)times[i]&&frame<(uint32_t)(int32_t)times[i+1]){index=i;break;}
    uint8_t value[4];unsigned start=(uint8_t)times[index],end=(uint8_t)times[index+1],at=(uint8_t)frame;
    if(start!=at&&start==end)return false;
    for(unsigned i=0;i<4;i++){
        if(start==at){value[i]=colors[index][i];continue;}
        volatile float delta=(float)colors[index+1][i]-(float)colors[index][i];
        volatile float span=(float)end-(float)start;
        volatile float elapsed=(float)at-(float)start;
        volatile float ratio=delta/span;
        volatile float product=ratio*elapsed;
        volatile float result=product+(float)colors[index][i];
        value[i]=isfinite(result)&&result>-1&&result<2147483648.0f?(uint8_t)(int32_t)result:255;
    }
    memcpy(out,value,4);return true;
}
void native_model_effect_tick(NativeModelEffectClock *clock,uint16_t epoch){
    if(!clock)return;
    clock->phase=0;clock->age=(uint16_t)(clock->age+1);
    clock->dirty=clock->epoch!=epoch;clock->epoch=epoch;
}
bool native_model_effect_combine(const uint8_t descriptor[16],int32_t mode,uint8_t layer,
                                int16_t species,uint8_t alpha,NativeRenderPlan *out){
    if(!descriptor||!out)return false;
    uint8_t m[16];memcpy(m,descriptor,16);
    if(mode==1&&!(species==0xdb&&layer==4)){
        if(alpha==255){m[12]=m[13]=m[14]=7;m[15]=0;}
        else{m[12]=0;m[14]=6;m[13]=m[15]=7;}
    }
    NativeRenderPlan p={0};
    uint32_t a=0xfc000000|((m[0]&15u)<<20)|((m[2]&31u)<<15)|((m[4]&7u)<<12)|
        ((m[6]&7u)<<9)|((m[8]&15u)<<5)|(m[10]&31u);
    uint32_t b=((uint32_t)m[1]<<28)|((m[3]&7u)<<15)|((m[5]&7u)<<12)|((m[7]&7u)<<9)|
        ((m[9]&15u)<<24)|((m[12]&7u)<<21)|((m[14]&7u)<<18)|((m[11]&7u)<<6)|((m[13]&7u)<<3)|(m[15]&7u);
    command(&p,a,b);*out=p;return true;
}
