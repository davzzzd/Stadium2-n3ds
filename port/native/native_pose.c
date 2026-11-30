#include "native_pose.h"
#include <math.h>
#include <string.h>
static bool hierarchy(const int32_t *parents,unsigned bones) {
    if(!parents||!bones||bones>NATIVE_POSE_MAX_BONES)return false;
    for(unsigned i=0;i<bones;i++)if(parents[i]<-1||parents[i]>=(int32_t)i)return false;
    return true;
}
bool native_skeleton_init(const int32_t *parents,unsigned bones,NativeSkeleton *out) {
    if(!out||!hierarchy(parents,bones))return false;
    NativeSkeleton value={0};value.bones=bones;
    memcpy(value.parents,parents,bones*sizeof(*parents));*out=value;return true;
}
static bool finite_matrix(const float m[16]) {
    if(!m)return false;
    for(unsigned i=0;i<16;i++)if(!isfinite(m[i]))return false;
    return true;
}
static bool affine(const float m[16]) {
    return finite_matrix(m)&&m[3]==0&&m[7]==0&&m[11]==0&&m[15]==1;
}
bool native_matrix_concat(const float left[16],const float right[16],float out[16]) {
    if(!left||!right||!out)return false;
    float result[16]={0};result[15]=1;
    for(unsigned row=0;row<4;row++)for(unsigned col=0;col<3;col++) {
        float x=left[row*4]*right[col],y=left[row*4+1]*right[4+col],z=left[row*4+2]*right[8+col];
        float value=row==3?(x+y)+z:z+(x+y);
        result[row*4+col]=row==3?right[12+col]+value:value;
    }
    if(!finite_matrix(result))return false;
    memcpy(out,result,64);return true;
}
bool native_matrix_pose_begin(const NativeSkeleton *s,const float root[16],NativeMatrixPose *out) {
    if(!s||!out||!hierarchy(s->parents,s->bones)||!affine(root))return false;
    /* Copy before publishing so root may alias the previous pose's root. */
    float value[16];memcpy(value,root,64);
    out->bones=s->bones;memset(out->valid,0,sizeof(out->valid));memcpy(out->root,value,64);return true;
}
const float *native_matrix_pose_parent(const NativeSkeleton *s,const NativeMatrixPose *p,unsigned bone) {
    if(!s||!p||!s->bones||s->bones>NATIVE_POSE_MAX_BONES||p->bones!=s->bones||bone>=s->bones)return NULL;
    int32_t parent=s->parents[bone];
    if(parent<-1||parent>=(int32_t)bone)return NULL;
    if(parent<0)return p->root;
    return (p->valid[(unsigned)parent/64]&(UINT64_C(1)<<((unsigned)parent%64)))?p->world[parent]:NULL;
}
bool native_matrix_pose_step(const NativeSkeleton *s,NativeMatrixPose *p,unsigned bone,const float local[16]) {
    const float *parent=native_matrix_pose_parent(s,p,bone);
    if(!parent||(p->valid[bone/64]&(UINT64_C(1)<<(bone%64)))||!affine(local)||!affine(parent))return false;
    float result[16];if(!native_matrix_concat(local,parent,result))return false;
    memcpy(p->world[bone],result,64);p->valid[bone/64]|=UINT64_C(1)<<(bone%64);return true;
}
