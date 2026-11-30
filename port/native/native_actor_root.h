#ifndef PS2_NATIVE_ACTOR_ROOT_H
#define PS2_NATIVE_ACTOR_ROOT_H
#include "native_joint.h"

/* Local TR and camera-facing placement without an extra scale operation. */
bool native_actor_transform(const NativeJointTrig *trig,const NativeJointTrs *trs,
                            const float parent[16],float out[16]);
bool native_actor_local(const NativeJointTrig *,const NativeJointTrs *,float out[16]);
bool native_actor_shadow(const NativeJointTrig *,const float parent[16],uint16_t heading,
                         int16_t width,int16_t depth,float out[16],uint8_t *alpha);
bool native_actor_billboard(const float parent[16],const NativeJointCamera *camera,
                            const float translation[3],float size,float out[16]);
enum {NATIVE_ACTOR_TR,NATIVE_ACTOR_INVERSE_TR,NATIVE_ACTOR_CAMERA,NATIVE_ACTOR_MATRIX};
/* Actor Euler order differs from skeletal local transforms. Matrix/camera
 * arguments are needed only by their corresponding modes. Atomic on error. */
bool native_actor_world(const NativeJointTrig *,unsigned mode,const NativeJointTrs *,
                        const float parent[16],const float matrix[16],const NativeJointCamera *,float out[16]);
bool native_actor_camera_depth(const float world[16],const NativeJointCamera *,int16_t *out);
#endif
