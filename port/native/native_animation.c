#include "native_animation.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Static_assert(sizeof(NativeAnimHeader)==64,"PSA1 header size");
_Static_assert(sizeof(NativeSkin)==16&&sizeof(NativeClip)==24&&sizeof(NativeTRS)==36,"PSA1 table sizes");

static bool fail(char *error,size_t cap,const char *why) {
    if(error&&cap)snprintf(error,cap,"Animation: %s",why);return false;
}
bool native_animation_view(const void *data,size_t bytes,uint32_t vertices,NativeAnimation *out,char *error,size_t cap) {
    if(!out)return fail(error,cap,"no destination");memset(out,0,sizeof(*out));
    if(!data||((uintptr_t)data&3)||bytes<sizeof(NativeAnimHeader)||bytes>NATIVE_MAX_BYTES)return fail(error,cap,"invalid size/alignment");
    const NativeAnimHeader *h=data;
    if(h->magic!=NATIVE_ANIM_MAGIC||h->version!=1||h->bytes!=bytes||h->reserved)return fail(error,cap,"invalid header");
    if(!h->bones||h->bones>NATIVE_MAX_BONES||!h->clips||h->clips>64||h->vertices!=vertices||!vertices||vertices>196608||!h->samples||h->samples>200000)return fail(error,cap,"invalid counts");
    size_t at=sizeof(*h);
    if(h->bone_offset!=at)return fail(error,cap,"bone offset");at+=(size_t)h->bones*4;
    if(h->vertex_offset!=at)return fail(error,cap,"vertex offset");at+=(size_t)h->vertices*sizeof(NativeSkin);
    if(h->clip_offset!=at)return fail(error,cap,"clip offset");at+=(size_t)h->clips*sizeof(NativeClip);
    if(h->sample_offset!=at)return fail(error,cap,"sample offset");at+=(size_t)h->samples*sizeof(NativeTRS);
    if(at!=bytes)return fail(error,cap,"truncated/trailing data");
    if(!isfinite(h->scale)||h->scale<=0||h->scale>100)return fail(error,cap,"normalization scale");
    for(unsigned j=0;j<3;j++)if(!isfinite(h->center[j])||fabsf(h->center[j])>1e7f)return fail(error,cap,"normalization center");
    const uint8_t *p=data;
    const int32_t *parents=(const int32_t*)(p+h->bone_offset);
    const NativeSkin *skin=(const NativeSkin*)(p+h->vertex_offset);
    const NativeClip *clips=(const NativeClip*)(p+h->clip_offset);
    const NativeTRS *samples=(const NativeTRS*)(p+h->sample_offset);
    for(unsigned i=0;i<h->bones;i++)if(parents[i]<-1||parents[i]>=(int32_t)i)return fail(error,cap,"joint hierarchy");
    for(unsigned i=0;i<h->vertices;i++) {
        if(skin[i].bone>=h->bones)return fail(error,cap,"skin joint");
        for(unsigned j=0;j<3;j++)if(!isfinite(skin[i].position[j])||fabsf(skin[i].position[j])>1e6f)return fail(error,cap,"local position");
    }
    uint32_t next=0;
    for(unsigned i=0;i<h->clips;i++) {
        const NativeClip *c=&clips[i];
        if(c->first!=next||!c->frames||c->frames>4096||c->start>=c->frames||c->loop>=c->frames||c->flags>1)return fail(error,cap,"clip range");
        next+=c->frames*h->bones;if(next>h->samples)return fail(error,cap,"clip samples");
    }
    if(next!=h->samples)return fail(error,cap,"unclaimed samples");
    for(unsigned i=0;i<h->samples;i++)for(unsigned j=0;j<3;j++) {
        if(!isfinite(samples[i].translation[j])||fabsf(samples[i].translation[j])>1e6f||
           !isfinite(samples[i].rotation[j])||fabsf(samples[i].rotation[j])>65536||
           !isfinite(samples[i].scale[j])||fabsf(samples[i].scale[j])>100)return fail(error,cap,"invalid TRS");
    }
    *out=(NativeAnimation){NULL,h,parents,skin,clips,samples};return true;
}
bool native_animation_load(const char *path,uint32_t vertices,NativeAnimation *out,char *error,size_t cap) {
    memset(out,0,sizeof(*out));FILE *f=fopen(path,"rb");if(!f)return fail(error,cap,"cannot open PSA1");
    if(fseek(f,0,SEEK_END)){fclose(f);return fail(error,cap,"seek");}
    long n=ftell(f);if(n<64||n>NATIVE_MAX_BYTES||fseek(f,0,SEEK_SET)){fclose(f);return fail(error,cap,"file size");}
    void *data=malloc((size_t)n);if(!data){fclose(f);return fail(error,cap,"allocation");}
    bool ok=fread(data,1,(size_t)n,f)==(size_t)n;if(fclose(f))ok=false;
    if(ok)ok=native_animation_view(data,(size_t)n,vertices,out,error,cap);else fail(error,cap,"read");
    if(!ok){free(data);return false;}out->storage=data;return true;
}
void native_animation_free(NativeAnimation *a) {if(a){free(a->storage);memset(a,0,sizeof(*a));}}

float native_animation_frame(const NativeClip *c,float frame) {
    if(!isfinite(frame)||frame<0)return (float)c->start;
    if(!(c->flags&1))return fminf(frame,(float)(c->frames-1));
    if(frame<c->frames)return frame;
    return c->loop+fmodf(frame-c->loop,(float)(c->frames-c->loop));
}
bool native_animation_sample(const NativeAnimation *a,unsigned clip,unsigned frame,unsigned bone,NativeTRS *out) {
    if(!a||!a->header||!a->clips||!a->samples||!out||clip>=a->header->clips||bone>=a->header->bones)return false;
    const NativeClip *c=&a->clips[clip];
    if(frame>=c->frames)return false;
    uint64_t index=(uint64_t)c->first+(uint64_t)frame*a->header->bones+bone;
    if(index>=a->header->samples)return false;
    NativeTRS value=a->samples[index];*out=value;return true;
}
bool native_animation_scale_units(int32_t units,NativeRounding mode,float *out) {
    if(!out||(unsigned)mode>NATIVE_ROUND_DOWN||units<-65535||units>65535)return false;
    uint32_t sign=units<0?0x80000000u:0,bits=0;
    uint64_t n=units<0?-(int64_t)units:units,d=1000;
    if(n) {
        int exponent=0;
        while(n<d){n<<=1;exponent--;}
        while(n>=2*d){d<<=1;exponent++;}
        uint64_t scaled=n<<23,q=scaled/d,rem=scaled%d;
        bool increment=mode==NATIVE_ROUND_NEAREST?(2*rem>d||(2*rem==d&&(q&1))):
            rem&&((mode==NATIVE_ROUND_UP&&!sign)||(mode==NATIVE_ROUND_DOWN&&sign));
        q+=increment;if(q==0x1000000){q>>=1;exponent++;}
        bits=sign|((uint32_t)(exponent+127)<<23)|((uint32_t)q&0x7fffff);
    }
    memcpy(out,&bits,4);return true;
}
bool native_animation_sample_exact(const NativeAnimation *a,unsigned clip,unsigned frame,unsigned bone,NativeRounding mode,NativeTRS *out) {
    return native_animation_sample_masked(a,clip,frame,bone,7,mode,out);
}
bool native_animation_sample_masked(const NativeAnimation *a,unsigned clip,unsigned frame,unsigned bone,unsigned mask,NativeRounding mode,NativeTRS *out) {
    if(!out||mask>7||(unsigned)mode>NATIVE_ROUND_DOWN)return false;
    NativeTRS value;if(!native_animation_sample(a,clip,frame,bone,&value))return false;
    for(unsigned i=0;i<3;i++) {
        if(!(mask&(1u<<i)))continue;
        float v=value.scale[i];if(!isfinite(v)||fabsf(v)>66)return false;
        /* A binary32 significand times integer 1000 is exact in binary64.
         * The half-unit offset is exact in this bounded track range too.
         * Recover the integer, then verify the nearest export representation. */
        double units=(double)v*1000.0;
        int32_t raw=(int32_t)(units+(units<0?-.5:.5));float nearest;
        if(!native_animation_scale_units(raw,NATIVE_ROUND_NEAREST,&nearest)||memcmp(&nearest,&v,4)||
           !native_animation_scale_units(raw,mode,&value.scale[i]))return false;
    }
    *out=value;return true;
}
static void rotation_quaternion(const float rotation[3],float q[4]) {
    /* qz * qy * qx. Equivalent Euler triples must produce the same
     * interpolated orientation, including flips of all three axes by pi. */
    const float half_angle=3.141592653589793f/65536.f;
    float cx=cosf(rotation[0]*half_angle),sx=sinf(rotation[0]*half_angle);
    float cy=cosf(rotation[1]*half_angle),sy=sinf(rotation[1]*half_angle);
    float cz=cosf(rotation[2]*half_angle),sz=sinf(rotation[2]*half_angle);
    q[0]=sx*cy*cz-cx*sy*sz;q[1]=cx*sy*cz+sx*cy*sz;
    q[2]=cx*cy*sz-sx*sy*cz;q[3]=cx*cy*cz+sx*sy*sz;
}
static void interpolate_rotation(const float a[3],const float b[3],float blend,float m[3][4]) {
    float q0[4],q1[4],q[4],dot=0,norm=0;
    rotation_quaternion(a,q0);rotation_quaternion(b,q1);
    for(unsigned i=0;i<4;i++)dot+=q0[i]*q1[i];
    /* q and -q are the same orientation. Align signs before normalized
     * interpolation so nearby rotations never take the long way around. */
    float sign=dot<0?-1.f:1.f;
    for(unsigned i=0;i<4;i++){q[i]=q0[i]+blend*(sign*q1[i]-q0[i]);norm+=q[i]*q[i];}
    norm=1.f/sqrtf(norm);for(unsigned i=0;i<4;i++)q[i]*=norm;
    float x=q[0],y=q[1],z=q[2],w=q[3];
    m[0][0]=1-2*(y*y+z*z);m[0][1]=2*(x*y-z*w);m[0][2]=2*(x*z+y*w);
    m[1][0]=2*(x*y+z*w);m[1][1]=1-2*(x*x+z*z);m[1][2]=2*(y*z-x*w);
    m[2][0]=2*(x*z-y*w);m[2][1]=2*(y*z+x*w);m[2][2]=1-2*(x*x+y*y);
}
bool native_animation_evaluate(const NativeAnimation *a,unsigned clip,float frame,NativePose *pose) {
    if(!a||!a->header||!pose||clip>=a->header->clips||!isfinite(frame))return false;
    const NativeAnimHeader *h=a->header;const NativeClip *c=&a->clips[clip];
    frame=native_animation_frame(c,frame);unsigned f0=(unsigned)frame,f1=f0+1;float blend=frame-f0;
    if(f1>=c->frames)f1=(c->flags&1)?c->loop:f0;
    float (*pivot)[3][4]=pose->pivot,(*draw)[3][4]=pose->draw,scale[NATIVE_MAX_BONES][3];
    for(unsigned bone=0;bone<h->bones;bone++) {
        const NativeTRS *v0=&a->samples[c->first+f0*h->bones+bone],*v1=&a->samples[c->first+f1*h->bones+bone];
        float t[3],s[3],local[3][4];
        for(unsigned j=0;j<3;j++) {
            t[j]=v0->translation[j]+blend*(v1->translation[j]-v0->translation[j]);
            s[j]=v0->scale[j]+blend*(v1->scale[j]-v0->scale[j]);
        }
        interpolate_rotation(v0->rotation,v1->rotation,blend,local);
        int parent=a->parents[bone];
        for(unsigned j=0;j<3;j++) {
            float pa=parent>=0?scale[parent][j]:1;scale[bone][j]=pa*s[j];local[j][3]=t[j]*pa;
        }
        for(unsigned row=0;row<3;row++)for(unsigned col=0;col<4;col++) {
            float value=local[row][col];
            if(parent>=0){value=col==3?pivot[parent][row][3]:0;for(unsigned k=0;k<3;k++)value+=pivot[parent][row][k]*local[k][col];}
            pivot[bone][row][col]=value;draw[bone][row][col]=col<3?value*scale[bone][col]:value;
        }
    }
    return true;
}
void native_animation_apply(const NativeAnimation *a,const NativePose *pose,NativeVertex *vertices) {
    const NativeAnimHeader *h=a->header;
    for(unsigned i=0;i<h->vertices;i++) {
        const NativeSkin *v=&a->skin[i];
        for(unsigned j=0;j<3;j++) {
            const float *m=pose->draw[v->bone][j];
            vertices[i].position[j]=(m[0]*v->position[0]+m[1]*v->position[1]+m[2]*v->position[2]+m[3]-h->center[j])*h->scale;
        }
    }
}
bool native_animation_pose(const NativeAnimation *a,unsigned clip,float frame,NativeVertex *vertices) {
    NativePose pose;
    if(!vertices||!native_animation_evaluate(a,clip,frame,&pose))return false;
    native_animation_apply(a,&pose,vertices);return true;
}
