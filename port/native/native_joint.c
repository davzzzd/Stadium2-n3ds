#include "native_joint.h"
#include <math.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif
static bool finite_vector(const float *p,unsigned n) {
    if(!p)return false;
    for(unsigned i=0;i<n;i++)if(!isfinite(p[i]))return false;
    return true;
}
static bool affine(const float *p) {
    return finite_vector(p,16)&&p[3]==0&&p[7]==0&&p[11]==0&&p[15]==1;
}
static bool state_valid(const NativeJointState *p) {
    return p&&affine(p->world)&&affine(p->unscaled)&&finite_vector(p->inherited_scale,3);
}
bool native_joint_root(const float matrix[16],const float scale[3],NativeJointState *out) {
    if(!out||!affine(matrix)||!finite_vector(scale,3))return false;
    NativeJointState value={0};memcpy(value.world,matrix,64);memcpy(value.unscaled,matrix,64);
    memcpy(value.inherited_scale,scale,12);*out=value;return true;
}
static bool angles(const NativeJointTrig *trig,const NativeJointTrs *trs,float sn[3],float cs[3]) {
    if(!trig||!trig->sine||!trig->cosine||trig->count<4096||!trs||
       !finite_vector(trs->translation,3)||!finite_vector(trs->scale,3))return false;
    for(unsigned i=0;i<3;i++) {
        unsigned index=trs->rotation[i]>>4;sn[i]=trig->sine[index];cs[i]=trig->cosine[index];
        if(!isfinite(sn[i])||!isfinite(cs[i]))return false;
    }
    return true;
}
bool native_joint_local(const NativeJointTrig *trig,const NativeJointTrs *trs,bool scaled,float out[16]) {
    float sn[3],cs[3];if(!out||!angles(trig,trs,sn,cs))return false;
    float sx=sn[0],sy=sn[1],sz=sn[2],cx=cs[0],cy=cs[1],cz=cs[2];
    float value[16]={0};value[15]=1;
    value[0]=cy*cz;value[1]=cy*sz;value[2]=-sy;
    float x=sx*sy,y=cx*sy;
    value[4]=x*cz-cx*sz;value[5]=x*sz+cx*cz;value[6]=sx*cy;
    value[8]=y*cz+sx*sz;value[9]=y*sz-sx*cz;value[10]=cx*cy;
    for(unsigned i=0;i<3;i++) {
        if(scaled)for(unsigned j=0;j<3;j++)value[4*i+j]*=trs->scale[i];
        value[12+i]=scaled?trs->translation[i]:trs->translation[i]*trs->scale[i];
    }
    if(!finite_vector(value,16))return false;memcpy(out,value,64);return true;
}
static void scale_matrix(const float in[16],const float scale[3],float out[16]) {
    for(unsigned row=0;row<4;row++)for(unsigned col=0;col<4;col++)
        out[row*4+col]=row<3?in[row*4+col]*scale[row]:in[row*4+col];
}
bool native_joint_scale(const float matrix[16],const float scale[3],float out[16]) {
    if(!out||!finite_vector(matrix,16)||!finite_vector(scale,3))return false;
    float value[16];scale_matrix(matrix,scale,value);
    if(!finite_vector(value,16))return false;
    memcpy(out,value,64);return true;
}
static bool billboard(const NativeJointTrig *trig,const NativeJointTrs *trs,
                      const float parent[16],const NativeJointCamera *camera,float out[16]) {
    float sn[3],cs[3];
    if(!camera||!affine(camera->matrix)||!finite_vector(camera->rotation_origin,3)||!angles(trig,trs,sn,cs))return false;
    float base[16]={0},rotation[16]={0},combined[16];base[15]=rotation[15]=1;
    for(unsigned axis=0;axis<3;axis++) {
        float x=parent[4*axis],y=parent[4*axis+1],z=parent[4*axis+2];
        float length=sqrtf(z*z+(x*x+y*y))*1.f;
        for(unsigned col=0;col<3;col++)base[4*axis+col]=camera->matrix[4*col+axis]*length;
    }
    for(unsigned row=0;row<3;row++) {
        float x=parent[row]*trs->translation[0],y=parent[4+row]*trs->translation[1],z=parent[8+row]*trs->translation[2];
        base[12+row]=parent[12+row]+((x+y)+z);
        rotation[12+row]=camera->rotation_origin[row];
    }
    float sx=sn[0],sy=sn[1],sz=sn[2],cx=cs[0],cy=cs[1],cz=cs[2];
    float xy=sx*sy,xc=sx*cy;
    rotation[0]=cy*cz+xy*sz;rotation[4]=(-cy)*sz+xy*cz;rotation[8]=cx*sy;
    rotation[1]=cx*sz;rotation[5]=cx*cz;rotation[9]=-sx;
    rotation[2]=(-sy)*cz+xc*sz;rotation[6]=sy*sz+xc*cz;rotation[10]=cx*cy;
    if(!native_matrix_concat(rotation,base,combined))return false;
    scale_matrix(combined,trs->scale,out);return finite_vector(out,16);
}
bool native_joint_evaluate(const NativeJointTrig *trig,unsigned mode,const NativeJointTrs *trs,
                          const NativeJointState *parent,const NativeJointCamera *camera,NativeJointState *out) {
    if(!out||mode>3||!state_valid(parent))return false;
    NativeJointState value={0};float local[16];memcpy(value.inherited_scale,parent->inherited_scale,12);
    if(mode&NATIVE_JOINT_BILLBOARD) {
        if(!billboard(trig,trs,parent->world,camera,value.world))return false;
        memcpy(value.unscaled,value.world,64);
    } else if(mode&NATIVE_JOINT_NORMAL) {
        if(!native_joint_local(trig,trs,true,local)||!native_matrix_concat(local,parent->world,value.world))return false;
        memcpy(value.unscaled,value.world,64);
    } else {
        NativeJointTrs pivot;
        if(!trs)return false;pivot=*trs;memcpy(pivot.scale,parent->inherited_scale,12);
        if(!native_joint_local(trig,&pivot,false,local)||!native_matrix_concat(local,
            parent->separate_scale?parent->unscaled:parent->world,value.unscaled))return false;
        for(unsigned i=0;i<3;i++)value.inherited_scale[i]=parent->inherited_scale[i]*trs->scale[i];
        scale_matrix(value.unscaled,value.inherited_scale,value.world);value.separate_scale=true;
    }
    if(!state_valid(&value))return false;*out=value;return true;
}
bool native_joint_pose_begin(const NativeSkeleton *s,const NativeJointState *root,NativeJointPose *out) {
    if(!out||!s||!state_valid(root))return false;
    NativeSkeleton checked;if(!native_skeleton_init(s->parents,s->bones,&checked))return false;
    NativeJointState value=*root;out->bones=s->bones;memcpy(&out->root,&value,sizeof(value));
    memset(out->valid,0,sizeof(out->valid));return true;
}
bool native_joint_pose_step(const NativeSkeleton *s,NativeJointPose *p,unsigned bone,unsigned mode,
                           const NativeJointTrig *trig,const NativeJointTrs *trs,const NativeJointCamera *camera) {
    if(!s||!p||!s->bones||s->bones>NATIVE_POSE_MAX_BONES||p->bones!=s->bones||bone>=s->bones||
       (p->valid[bone/64]&(UINT64_C(1)<<(bone%64))))return false;
    int parent=s->parents[bone];if(parent<-1||parent>=(int)bone)return false;
    if(parent>=0&&!(p->valid[(unsigned)parent/64]&(UINT64_C(1)<<((unsigned)parent%64))))return false;
    NativeJointState value;if(!native_joint_evaluate(trig,mode,trs,parent<0?&p->root:&p->joints[parent],camera,&value))return false;
    p->joints[bone]=value;p->valid[bone/64]|=UINT64_C(1)<<(bone%64);return true;
}
