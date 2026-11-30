#include "native_camera.h"
#include <math.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif
static bool finite_values(const float *v,unsigned n) {
    for(unsigned i=0;i<n;i++)if(!isfinite(v[i]))return false;
    return true;
}
/* Degree conversion and polynomial coefficients are exact binary constants.
 * This is a scalar camera-domain approximation, independent of guest tables. */
static double polynomial(double x) {
    double square=x*x;
    double p=0x1.5dbdf0e314bfep-19*square+(-0x1.9f6ffeea56814p-13);
    p=p*square+0x1.110ed3804c2a0p-7;
    p=p*square+(-0x1.55554bc83656dp-3);
    return (x*square)*p+x;
}
static float camera_sine(float angle) {
    uint32_t bits;memcpy(&bits,&angle,4);
    unsigned exponent=(bits>>22)&511;
    if(exponent<0xe6)return angle;
    double x=angle;
    if(exponent<0xff)return (float)polynomial(x);
    double turns=x*0x1.45f306dc9c883p-2;
    int count=(int)(turns>=0?turns+.5:turns-.5);
    x=(x-count*0x1.921fb50000000p+1)-count*0x1.110b4611a6263p-25;
    float value=(float)polynomial(x);return count&1?-value:value;
}
static float camera_cosine(float angle) {
    float positive=angle>0?angle:-angle;
    double x=positive;
    double turns=x*0x1.45f306dc9c883p-2+.5;
    int count=(int)(turns>=0?turns+.5:turns-.5);
    double phase=(double)count-.5;
    x=(x-phase*0x1.921fb50000000p+1)-phase*0x1.110b4611a6263p-25;
    float value=(float)polynomial(x);return count&1?-value:value;
}
static bool encode(const float matrix[16],uint32_t words[16]) {
    int32_t fixed[16];
    for(unsigned i=0;i<16;i++) {
        if(!isfinite(matrix[i])||matrix[i]<-32768.f||matrix[i]>=32768.f)return false;
        fixed[i]=(int32_t)(matrix[i]*65536.f);
    }
    for(unsigned i=0;i<8;i++) {
        uint32_t a=(uint32_t)fixed[2*i],b=(uint32_t)fixed[2*i+1];
        words[i]=(a&0xffff0000u)|(b>>16);words[8+i]=(a<<16)|(b&65535u);
    }
    return true;
}
static bool normalize(float v[3],double sign) {
    float length=sqrtf((v[0]*v[0]+v[1]*v[1])+v[2]*v[2]);
    if(!isfinite(length)||length==0)return false;
    float reciprocal=(float)(sign/(double)length);
    for(unsigned i=0;i<3;i++)v[i]*=reciprocal;
    return finite_values(v,3);
}
static void cross(const float a[3],const float b[3],float v[3]) {
    v[0]=a[1]*b[2]-a[2]*b[1];v[1]=a[2]*b[0]-a[0]*b[2];v[2]=a[0]*b[1]-a[1]*b[0];
}
bool native_camera_prepare(const NativeCameraInput *in,NativeCameraOutput *out) {
    if(!in||!out||!finite_values(in->ortho,7)||!finite_values(in->perspective,5)||
       !finite_values(in->eye,3)||!finite_values(in->target,3)||!finite_values(in->up,3))return false;
    NativeCameraOutput value={0};
    const float *o=in->ortho,*p=in->perspective;
    float width=o[1]-o[0],height=o[3]-o[2],distance=o[5]-o[4];
    if(width==0||height==0||distance==0||p[0]<=0||p[0]>=180||p[1]==0||p[2]==p[3])return false;
    value.ortho[0]=2.f/width;value.ortho[5]=2.f/height;value.ortho[10]=-2.f/distance;
    value.ortho[12]=-(o[1]+o[0])/width;value.ortho[13]=-(o[3]+o[2])/height;
    value.ortho[14]=-(o[5]+o[4])/distance;value.ortho[15]=1;
    for(unsigned i=0;i<16;i++)value.ortho[i]*=o[6];
    float radians=(float)((double)p[0]*0x1.1df469d353918p-6),half_angle=radians/2.f;
    float cotangent=camera_cosine(half_angle)/camera_sine(half_angle);
    float sum=p[2]+p[3],delta=p[2]-p[3];
    value.perspective[0]=cotangent/p[1];value.perspective[5]=cotangent;
    value.perspective[10]=sum/delta;value.perspective[11]=-1;
    value.perspective[14]=((2.f*p[2])*p[3])/delta;
    for(unsigned i=0;i<16;i++)value.perspective[i]*=p[4];
    if(!isfinite(sum))return false;
    if((double)sum<=2.)value.normalization=65535;
    else {
        double norm=131072./(double)sum;
        if(!isfinite(norm)||norm<0||norm>UINT32_MAX)return false;
        value.normalization=(uint16_t)(uint32_t)norm;
        if(!value.normalization)value.normalization=1;
    }
    float look[3],right[3],up[3];
    for(unsigned i=0;i<3;i++)look[i]=in->target[i]-in->eye[i];
    if(!normalize(look,-1.))return false;
    cross(in->up,look,right);if(!normalize(right,1.))return false;
    cross(look,right,up);if(!normalize(up,1.))return false;
    for(unsigned i=0;i<3;i++) {
        value.view[4*i]=right[i];value.view[4*i+1]=up[i];value.view[4*i+2]=look[i];
        float *basis=i==0?right:i==1?up:look;
        value.view[12+i]=-((in->eye[0]*basis[0]+in->eye[1]*basis[1])+in->eye[2]*basis[2]);
        float r=right[i]*128.f,u=up[i]*128.f;
        value.reflection[0][i]=(int8_t)(int)(r<127.f?r:127.f);
        value.reflection[1][i]=(int8_t)(int)(u<127.f?u:127.f);
    }
    value.view[15]=1;
    if(!encode(value.ortho,value.ortho_fixed)||!encode(value.perspective,value.perspective_fixed)||
       !encode(value.view,value.view_fixed))return false;
    int x=in->viewport[0],y=in->viewport[1],w=in->viewport[2],h=in->viewport[3];
    value.viewport[0]=(uint16_t)(w*2);value.viewport[1]=(uint16_t)(h*2);value.viewport[2]=511;
    value.viewport[4]=(uint16_t)(x*4+w*2);value.viewport[5]=(uint16_t)(y*4+h*2);value.viewport[6]=511;
    value.scissor[0]=0xed000000u|(((uint32_t)(x*4)&4095u)<<12)|((uint32_t)(y*4)&4095u);
    value.scissor[1]=(((uint32_t)((x+w)*4)&4095u)<<12)|((uint32_t)((y+h)*4)&4095u);
    *out=value;return true;
}
