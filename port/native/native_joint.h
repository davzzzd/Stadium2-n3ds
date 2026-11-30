/* Model-independent joint math. Inputs and outputs are native data only. */
#ifndef PS2_NATIVE_JOINT_H
#define PS2_NATIVE_JOINT_H
#include "native_pose.h"
typedef struct {float translation[3];uint16_t rotation[3];float scale[3];} NativeJointTrs;
typedef struct {const float *sine,*cosine;unsigned count;} NativeJointTrig;
typedef struct {
    float world[16],unscaled[16],inherited_scale[3];
    bool separate_scale;
} NativeJointState;
typedef struct {float matrix[16],rotation_origin[3];} NativeJointCamera;
enum {NATIVE_JOINT_INHERITED=0,NATIVE_JOINT_NORMAL=1,NATIVE_JOINT_BILLBOARD=2};

bool native_joint_root(const float matrix[16],const float inherited_scale[3],NativeJointState *out);
/* Scale the three basis rows; preserve the translation row. Atomic on error. */
bool native_joint_scale(const float matrix[16],const float scale[3],float out[16]);
/* Same addition order, table angles and binary32 precision as the game.
 * scale_axes=false scales translation only; true scales the three axes. */
bool native_joint_local(const NativeJointTrig *trig,const NativeJointTrs *trs,bool scale_axes,float out[16]);
/* Billboard bit takes precedence over the normal bit, as in the original.
 * Camera is required only for billboard mode. Rejections preserve outputs. */
bool native_joint_evaluate(const NativeJointTrig *trig,unsigned mode,const NativeJointTrs *trs,
                          const NativeJointState *parent,const NativeJointCamera *camera,NativeJointState *out);
typedef struct {
    unsigned bones;
    uint64_t valid[NATIVE_POSE_MASK_WORDS];
    NativeJointState root,joints[NATIVE_POSE_MAX_BONES];
} NativeJointPose;
bool native_joint_pose_begin(const NativeSkeleton *s,const NativeJointState *root,NativeJointPose *out);
bool native_joint_pose_step(const NativeSkeleton *s,NativeJointPose *pose,unsigned bone,unsigned mode,
                           const NativeJointTrig *trig,const NativeJointTrs *trs,const NativeJointCamera *camera);
#endif
