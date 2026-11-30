#include "native_actor_root.h"
#include <math.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif
static bool finite_values(const float *p,unsigned n){
    if(!p)return false;
    for(unsigned i=0;i<n;i++)if(!isfinite(p[i]))return false;
    return true;
}
static bool actor_tr(const NativeJointTrig *trig,const NativeJointTrs *t,bool inverse,float out[16]){
    if(!trig||!trig->sine||!trig->cosine||trig->count<4096)return false;
    float sn[3],cs[3];for(unsigned i=0;i<3;i++){
        unsigned at=t->rotation[i]>>4;sn[i]=trig->sine[at];cs[i]=trig->cosine[at];
        if(!isfinite(sn[i])||!isfinite(cs[i]))return false;
    }
    float sx=sn[0],sy=sn[1],sz=sn[2],cx=cs[0],cy=cs[1],cz=cs[2];
    float xy=sx*sy,xc=sx*cy,r[16]={0};r[15]=1;
    r[0]=cy*cz+xy*sz;r[4]=(-cy)*sz+xy*cz;r[8]=cx*sy;
    r[1]=cx*sz;r[5]=cx*cz;r[9]=-sx;
    r[2]=(-sy)*cz+xc*sz;r[6]=sy*sz+xc*cz;r[10]=cx*cy;
    if(inverse){
        for(unsigned i=0;i<3;i++)for(unsigned j=0;j<3;j++)out[4*i+j]=r[4*j+i];
        out[3]=out[7]=out[11]=0;out[15]=1;
        for(unsigned i=0;i<3;i++){
            float x=out[i]*t->translation[0],y=out[4+i]*t->translation[1],z=out[8+i]*t->translation[2];
            out[12+i]=z+(x+y);
        }
    }else{memcpy(out,r,64);memcpy(out+12,t->translation,12);}
    return finite_values(out,16);
}
bool native_actor_transform(const NativeJointTrig *trig,const NativeJointTrs *t,
                            const float parent[16],float out[16]){
    float local[16];
    return out&&t&&finite_values(t->translation,3)&&actor_tr(trig,t,false,local)&&
           native_matrix_concat(local,parent,out);
}
bool native_actor_local(const NativeJointTrig *trig,const NativeJointTrs *t,float out[16]){
    if(!out||!t||!finite_values(t->translation,3))return false;
    float local[16];if(!actor_tr(trig,t,false,local))return false;
    memcpy(out,local,64);return true;
}
static bool normalized(float v[3]){
    float x=v[0]*v[0],y=v[1]*v[1],z=v[2]*v[2];float length=sqrtf((x+y)+z);
    if(!isfinite(length)||length==0)return false;
    float inverse=1.f/length;for(unsigned i=0;i<3;i++)v[i]=v[i]*inverse;return finite_values(v,3);
}
static void crossed(const float a[3],const float b[3],float out[3]){
    out[0]=a[1]*b[2]-b[1]*a[2];out[1]=a[2]*b[0]-b[2]*a[0];out[2]=a[0]*b[1]-b[0]*a[1];
}
bool native_actor_shadow(const NativeJointTrig *trig,const float parent[16],uint16_t heading,
                         int16_t width,int16_t depth,float out[16],uint8_t *alpha){
    if(!trig||!trig->sine||!trig->cosine||trig->count<4096||!out||!alpha||!finite_values(parent,16))return false;
    float scale[3];for(unsigned i=0;i<3;i++){
        float x=parent[4*i],y=parent[4*i+1],z=parent[4*i+2];scale[i]=sqrtf(z*z+(x*x+y*y));
    }
    float factor=1.f-(parent[13]-0.f)/1000.f;if(factor<.5f)factor=.5f;if(factor>1.f)factor=1.f;
    float sx=((float)width/100.f)*factor,sz=((float)depth/100.f)*factor;
    scale[0]=scale[0]*sx;scale[2]=scale[2]*sz;
    float normal[3]={0,1,0},forward[3]={trig->sine[heading>>4],0,trig->cosine[heading>>4]},right[3],back[3];
    if(!normalized(normal))return false;
    crossed(normal,forward,right);if(!normalized(right))return false;
    crossed(right,normal,back);if(!normalized(back))return false;
    float local[16]={0},world[16];for(unsigned i=0;i<3;i++){local[i]=right[i];local[4+i]=normal[i];local[8+i]=back[i];}
    local[12]=parent[12];local[13]=0;local[14]=parent[14];local[15]=1;
    if(!native_joint_scale(local,scale,world))return false;
    memcpy(out,world,64);*alpha=(uint8_t)(int32_t)(120.f*factor);return true;
}
bool native_actor_billboard(const float parent[16],const NativeJointCamera *camera,
                            const float translation[3],float size,float out[16]){
    if(!out||!camera||!finite_values(parent,16)||!finite_values(camera->matrix,16)||
       !finite_values(translation,3)||!isfinite(size))return false;
    float world[16]={0};world[15]=1;
    for(unsigned axis=0;axis<3;axis++){
        float x=parent[4*axis],y=parent[4*axis+1],z=parent[4*axis+2];
        float length=sqrtf(z*z+(x*x+y*y))*size;
        for(unsigned col=0;col<3;col++)world[4*axis+col]=camera->matrix[4*col+axis]*length;
    }
    for(unsigned i=0;i<3;i++){
        float x=parent[i]*translation[0],y=parent[4+i]*translation[1],z=parent[8+i]*translation[2];
        world[12+i]=parent[12+i]+((x+y)+z);
    }
    if(!finite_values(world,16))return false;
    memcpy(out,world,64);return true;
}
bool native_actor_world(const NativeJointTrig *trig,unsigned mode,const NativeJointTrs *t,
                        const float parent[16],const float matrix[16],const NativeJointCamera *camera,float out[16]){
    if(!out||!t||mode>NATIVE_ACTOR_MATRIX||!finite_values(parent,16)||!finite_values(t->scale,3))return false;
    float local[16]={0},world[16],value[16];
    if(mode==NATIVE_ACTOR_MATRIX){
        if(!matrix||!native_matrix_concat(matrix,parent,world))return false;
    }else if(mode==NATIVE_ACTOR_CAMERA){
        if(!camera||!finite_values(camera->matrix,16)||!finite_values(t->translation,3))return false;
        world[3]=world[7]=world[11]=0;world[15]=1;
        for(unsigned axis=0;axis<3;axis++){
            float x=parent[4*axis],y=parent[4*axis+1],z=parent[4*axis+2];
            float length=sqrtf(z*z+(x*x+y*y))*1.f;
            for(unsigned col=0;col<3;col++)world[4*axis+col]=camera->matrix[4*col+axis]*length;
        }
        for(unsigned i=0;i<3;i++){
            float x=parent[i]*t->translation[0],y=parent[4+i]*t->translation[1],z=parent[8+i]*t->translation[2];
            world[12+i]=parent[12+i]+((x+y)+z);
        }
    }else{
        if(!finite_values(t->translation,3)||!actor_tr(trig,t,mode==NATIVE_ACTOR_INVERSE_TR,local)||
           !native_matrix_concat(local,parent,world))return false;
    }
    if(!native_joint_scale(world,t->scale,value))return false;
    memcpy(out,value,64);return true;
}
bool native_actor_camera_depth(const float world[16],const NativeJointCamera *camera,int16_t *out){
    if(!out||!camera||!finite_values(world,16)||!finite_values(camera->matrix,16))return false;
    float x=world[12]*camera->matrix[2],y=world[13]*camera->matrix[6],z=world[14]*camera->matrix[10];
    float depth=camera->matrix[14]+((x+y)+z);
    if(!isfinite(depth)||depth< -2147483648.f||depth>=2147483648.f)return false;
    uint16_t low=(uint16_t)(int32_t)depth;
    *out=(int16_t)(low<=32767?(int)low:-1-(int)(65535-low));return true;
}
