#include "native_particle.h"
#include <math.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif
#if defined(__clang__)
#pragma STDC FENV_ACCESS ON
#endif
bool native_particle_scales(const float matrix[16],float out[3]){
    if(!matrix||!out)return false;
    float result[3];
    for(unsigned i=0;i<3;i++){
        for(unsigned j=0;j<3;j++)if(!isfinite(matrix[4*i+j])||fabsf(matrix[4*i+j])>1000000)return false;
        volatile float x=matrix[4*i]*matrix[4*i],y=matrix[4*i+1]*matrix[4*i+1],z=matrix[4*i+2]*matrix[4*i+2];
        volatile float xy=x+y,total=xy+z;
        result[i]=sqrtf(total);
    }
    memcpy(out,result,sizeof(result));return true;
}
bool native_particle_facing(const float matrix[16],float out[16]){
    if(!matrix||!out)return false;
    float scale[3],result[16]={0};
    if(!native_particle_scales(matrix,scale))return false;
    for(unsigned i=0;i<3;i++)for(unsigned j=0;j<3;j++){
        volatile float value=matrix[4*j+i]*scale[i];result[4*i+j]=value;
    }
    result[15]=1;memcpy(out,result,sizeof(result));return true;
}
/* Preserve the four products and left-associated additions of the actual
 * matrix helper, including signed zero; no initial +0 is inserted. */
static bool multiply(const float a[16],const float b[16],float out[16]){
    float result[16];
    for(unsigned i=0;i<4;i++)for(unsigned j=0;j<4;j++){
        volatile float first=a[4*i]*b[j],second=a[4*i+1]*b[4+j];
        volatile float third=a[4*i+2]*b[8+j],fourth=a[4*i+3]*b[12+j];
        volatile float sum=first+second,next=sum+third,value=next+fourth;
        if(!isfinite(value))return false;
        result[4*i+j]=value;
    }
    memcpy(out,result,sizeof(result));return true;
}
bool native_particle_unrotate(const float matrix[16],float out[16]){
    if(!matrix||!out)return false;
    float scale[3],scaling[16]={0},translation[16]={0};
    if(!native_particle_scales(matrix,scale))return false;
    for(unsigned i=0;i<4;i++)translation[5*i]=1;
    for(unsigned i=0;i<3;i++){
        if(!isfinite(matrix[12+i])||fabsf(matrix[12+i])>1000000)return false;
        volatile float first=matrix[i]*0.f,second=matrix[4+i]*0.f,third=matrix[8+i]*0.f;
        volatile float sum=first+second,next=sum+third,value=next+matrix[12+i];
        translation[12+i]=value;scaling[5*i]=scale[i];
    }
    scaling[15]=1;return multiply(scaling,translation,out);
}
bool native_particle_camera(const float matrix[16],const float camera[16],float out[16]){
    if(!matrix||!camera||!out)return false;
    for(unsigned i=0;i<16;i++)if(!isfinite(matrix[i])||fabsf(matrix[i])>1000000)return false;
    float facing[16];
    if(!native_particle_facing(camera,facing))return false;
    return multiply(facing,matrix,out);
}
bool native_particle_material(int16_t species,uint8_t alpha,uint16_t epoch,NativeRenderPlan *out){
    if(!out)return false;
    NativeRenderPlan result={0};result.count=3;
    result.command[0].first=0xde000000;result.command[0].second=0x8009f448;
    result.command[1].first=0xfa000000u|alpha;
    result.command[1].second=species==126?0xffff05ffu:species==146?0xffffffc8u:0xffffffffu;
    result.command[2].first=0xfb000000;
    result.command[2].second=species==126||species==146?0xff200000u:((180u-10u*(epoch&7u))<<24)|0x00200000u;
    *out=result;return true;
}
/* Fixed concatenation quantizes both inputs and its result. Replacing this
 * with a single float concatenation moves small particles and changes scale. */
static bool fixed_matrix(const float in[16],uint32_t words[16],float decoded[16]){
    int32_t values[16];
    for(unsigned i=0;i<16;i++){
        if(!isfinite(in[i])||in[i]<-32768.f||in[i]>=32768.f)return false;
        volatile float scaled=in[i]*65536.f;values[i]=(int32_t)scaled;
        if(decoded){volatile float integer=(float)values[i],value=integer*0x1p-16f;decoded[i]=value;}
    }
    if(words)for(unsigned i=0;i<8;i++){
        uint32_t a=(uint32_t)values[2*i],b=(uint32_t)values[2*i+1];
        words[i]=(a&0xffff0000u)|(b>>16);words[i+8]=(a<<16)|(b&0xffffu);
    }
    return true;
}
static void particle_emit(NativeRenderPlan *p,uint32_t a,uint32_t b){p->command[p->count++]=(NativeRenderCommand){a,b};}
static bool particle_values(const float *v,unsigned count){
    for(unsigned i=0;i<count;i++)if(!isfinite(v[i])||fabsf(v[i])>1000000.f)return false;
    return true;
}
bool native_particle_draw(const NativeParticleDrawInput *in,NativeParticleDrawOutput *out){
    if(!in||!out||!particle_values(in->actor_scale,3)||!particle_values(in->particle.position,3)||
       !particle_values(in->particle.scale,3)||!particle_values(in->particle.velocity,3)||
       !particle_values(&in->matrix_scale,1))return false;
    NativeParticleDrawOutput result={0};result.particle=in->particle;
    float facing[16],scaling[16]={0},translation[16]={0},combined[16];
    if(!native_particle_facing(in->camera,facing)||!fixed_matrix(facing,0,facing))return false;
    for(unsigned i=0;i<4;i++)translation[5*i]=1;
    for(unsigned i=0;i<3;i++){
        volatile float actor=in->actor_scale[i]*in->particle.scale[i],value=actor*in->matrix_scale;
        scaling[5*i]=value;translation[12+i]=in->species==92?in->origin[i]:in->particle.position[i];
    }
    scaling[15]=1;
    if(!fixed_matrix(scaling,0,scaling)||!fixed_matrix(translation,0,translation)||
       !multiply(scaling,translation,combined)||!fixed_matrix(combined,0,combined)||
       !multiply(facing,combined,combined)||!fixed_matrix(combined,result.matrix,0))return false;
    NativeRenderPlan *p=&result.plan;
    particle_emit(p,0xda380002,in->matrix);particle_emit(p,0xde000000,in->setup);
    bool intensity=in->species==134||in->species==144;
    particle_emit(p,intensity?0xfd700000:0xfd900000,in->texture);
    particle_emit(p,intensity?0xf5700000:0xf5900000,0x07080200);
    particle_emit(p,0xe6000000,0);particle_emit(p,0xf3000000,intensity?0x073ff100:0x070ff400);
    particle_emit(p,0xe7000000,0);particle_emit(p,intensity?0xf5701000:0xf5800400,0x00080200);
    particle_emit(p,0xf2000000,0x0007c07c);
    int age=in->particle.age;uint32_t color;
    if(in->species==92){
        particle_emit(p,0xfb000000,in->palette[1]&0xffffff00u);
        int32_t alpha=age<10?in->alpha:(int16_t)(((655-40*age)*(int32_t)in->alpha)/255);
        color=(in->palette[0]&0xffffff00u)|(alpha&255);
    }else if(in->species==77||in->species==78||in->species==146)color=0xffff0000u|((250u-3u*(uint32_t)age)&255u);
    else if(intensity)color=0xffffff00u|((age<4?180u+20u*(uint32_t)age:290u-10u*(uint32_t)age)&255u);
    else color=0x0a000000u|((200u-13u*(uint32_t)age)&255u);
    particle_emit(p,0xfa000000,color);particle_emit(p,0xde000000,in->geometry);particle_emit(p,0xd8380002,64);
    if(in->update){
        if(!particle_values(in->expansion,4)||!particle_values(&in->damping,1))return false;
        NativeParticle *v=&result.particle;unsigned step=in->species==92?2:1;
        v->age=(int16_t)((uint16_t)v->age+step);
        float rise=0,growth=0;bool growing=true;
        switch(in->species){
        case 109:case 110:rise=.5f;growth=in->expansion[0];break;
        case 146:rise=1.5f;growth=in->expansion[1];break;
        case 77:rise=.75f;growth=in->expansion[2];break;
        case 78:rise=1;growth=in->expansion[3];break;
        default:growing=false;break;
        }
        if(growing){
            volatile float delta=rise*in->actor_scale[1],height=v->position[1]+delta;v->position[1]=height;
            for(unsigned i=0;i<3;i++){volatile float value=v->scale[i]+growth;v->scale[i]=value;}
        }
        if(intensity){
            int index=v->age%12;if(index<0||!particle_values(in->cycle,12))return false;
            if(in->species==144){volatile float delta=.5f*in->actor_scale[1],height=v->position[1]-delta;v->position[1]=height;}
            for(unsigned i=0;i<3;i++)v->scale[i]=in->cycle[index];
            if(v->age>=12||v->position[1]<0)v->active=0;
        }else if(v->age>=16)v->active=0;
        for(unsigned i=0;i<3;i++){
            volatile float position=v->position[i]+v->velocity[i],velocity=v->velocity[i]*in->damping;
            v->position[i]=position;v->velocity[i]=velocity;
        }
        result.updated=true;
    }
    *out=result;return true;
}
static uint32_t particle_random(uint32_t *seed){
    uint32_t value=*seed<<2;*seed=((value+2u)*(value+3u))>>2;return *seed;
}
static bool particle_spawn(const NativeParticleEmitterInput *in,NativeParticleEmitterOutput *out){
    float position[3],scale[3],speed=0;unsigned modulus[3]={0},bias[3]={0},limit=10;
    memcpy(position,in->origin,12);memcpy(scale,in->initial_scale,12);
    switch(in->species){
    case 109:case 110:for(unsigned i=0;i<3;i++)scale[i]=1;speed=.5f;break;
    case 146:for(unsigned i=0;i<3;i++){scale[i]=in->spawn_scale[0];modulus[i]=10;bias[i]=5;}speed=1;break;
    case 77:for(unsigned i=0;i<3;i++){scale[i]=in->spawn_scale[1];modulus[i]=20;bias[i]=10;}speed=.5f;break;
    case 78:for(unsigned i=0;i<3;i++){scale[i]=in->spawn_scale[2];modulus[i]=i==1?10:20;bias[i]=i==1?5:10;}speed=.5f;break;
    case 144:for(unsigned i=0;i<3;i++){scale[i]=in->cycle_start;modulus[i]=20;bias[i]=10;}break;
    case 134:for(unsigned i=0;i<3;i++){scale[i]=in->cycle_start;modulus[i]=i==1?40:60;bias[i]=i==1?10:30;}break;
    case 92:for(unsigned i=0;i<3;i++)scale[i]=20;limit=3;break;
    }
    if(!particle_values(position,3)||!particle_values(scale,3)||!particle_values(in->parent,3)||!particle_values(in->actor_scale,3))return false;
    for(unsigned i=0;i<3;i++)if(modulus[i]){
        int32_t offset=(int32_t)(particle_random(&out->seed)%modulus[i])-(int32_t)bias[i];
        volatile float value=(float)offset,scaled=value*in->actor_scale[i],shifted=position[i]+scaled;position[i]=shifted;
    }
    unsigned slot=0;while(slot<limit&&out->particle[slot].active)slot++;
    if(slot==limit)return true;
    NativeParticle *v=&out->particle[slot];float delta[3];
    for(unsigned i=0;i<3;i++){volatile float value=position[i]-in->parent[i];delta[i]=value;}
    volatile float x=delta[0]*delta[0],y=delta[1]*delta[1],z=delta[2]*delta[2],xy=x+y,total=xy+z;
    float length=sqrtf(total);if(!isfinite(length))return false;
    if(length>0)for(unsigned i=0;i<3;i++){volatile float value=delta[i]/length;delta[i]=value;}
    for(unsigned i=0;i<3;i++){volatile float value=speed*delta[i];v->velocity[i]=value;}
    memcpy(v->position,position,12);memcpy(v->scale,scale,12);v->active=1;v->age=0;out->spawns++;return true;
}
bool native_particle_emit(const NativeParticleEmitterInput *in,NativeParticleEmitterOutput *out){
    if(!in||!out)return false;
    NativeParticleEmitterOutput result={0};memcpy(result.particle,in->particle,sizeof(result.particle));result.seed=in->seed;
    unsigned times=0,divisor=0;
    if(in->dirty)switch(in->species){
    case 109:case 110:
        if(in->pass<18){
            if(in->clip==3){for(unsigned i=2;i<5;i++)times+=in->frame==in->event[i];}
            else times=in->frame==in->event[in->clip==2?5:in->clip==4?1:0];
        }break;
    case 146:divisor=60;break;
    case 144:divisor=30;break;
    case 77:case 78:case 134:divisor=7;break;
    case 92:times=1;break;
    }
    if(divisor)times=particle_random(&result.seed)%divisor==0;
    for(unsigned i=0;i<times;i++)if(!particle_spawn(in,&result))return false;
    *out=result;return true;
}
