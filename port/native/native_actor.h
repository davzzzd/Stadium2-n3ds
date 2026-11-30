/* PACT owns mesh, packed samples, optional keyed curves and expression data
 * in a single allocation. Immutable, with no relocated guest pointers. */
#ifndef NATIVE_ACTOR_H
#define NATIVE_ACTOR_H
#include "native_animation.h"
#include "native_expression.h"
#include "native_joint.h"
#include "native_keyed.h"
enum { NATIVE_ACTOR_MAGIC=0x31544341u };
typedef struct {uint32_t magic,version,bytes,record,bones,vertices,batches,mesh_offset,mesh_bytes,
    animation_offset,animation_bytes,expression_offset,expression_bytes,bone_offset,normal_offset,reserved;} NativeActorHeader;
typedef struct {int32_t parent;uint32_t id,mode;int32_t channel;} NativeActorBone;
/* PACT version 2 appends a clip directory at header.reserved. Zero entries
 * retain packed samples; nonzero entries own offset-based keyed curves. */
typedef struct {uint32_t offset,bytes;} NativeActorKeyed;
typedef struct {void *storage;const NativeActorHeader *header;NativeMesh mesh;NativeAnimation animation;
    NativeExpressions expressions;NativeSkeleton skeleton;const NativeActorBone *bones;
    const uint32_t *scale_masks,*geometry;const float (*normals)[3];
    NativeKeyedClip keyed[64];} NativeActor;
bool native_actor_view(const void *data,size_t bytes,NativeActor *out,char *error,size_t cap);
bool native_actor_load(const char *path,NativeActor *out,char *error,size_t cap);
void native_actor_free(NativeActor *actor);
bool native_actor_sample(const NativeActor *actor,unsigned clip,unsigned frame,unsigned bone,NativeRounding rounding,NativeJointTrs *out);
/* Integer sample only. No clock, wrapping or transition policy is implied. */
bool native_actor_pose(const NativeActor *actor,unsigned clip,unsigned frame,NativeRounding rounding,
    const NativeJointTrig *trig,const NativeJointState *root,const NativeJointCamera *camera,NativeJointPose *out);
#endif
