#ifndef PS2_NATIVE_TRANSFORM_STATE_H
#define PS2_NATIVE_TRANSFORM_STATE_H
#include "native_joint.h"

/* Persistent traversal state. Resource/buffer/model identities are opaque;
 * neither the storage nor its operations depend on a guest memory layout. */
typedef uint64_t NativeTransformRef;
enum {NATIVE_TRANSFORM_LEVELS=32,NATIVE_TRANSFORM_BONES=128};
typedef struct {
    float world[NATIVE_TRANSFORM_LEVELS][16],unscaled[NATIVE_TRANSFORM_LEVELS][16];
    float scale[NATIVE_TRANSFORM_LEVELS][3];
    uint8_t separate[NATIVE_TRANSFORM_LEVELS];
    NativeTransformRef fixed[NATIVE_TRANSFORM_LEVELS],bones[NATIVE_TRANSFORM_BONES];
    NativeTransformRef model,model_scale;
    uint32_t depth,scale_depth;
    NativeTransformRef actor,camera;
    NativeJointCamera camera_view;
    bool camera_valid;
} NativeTransformState;

bool native_transform_parent(const NativeTransformState *,unsigned mode,NativeJointState *);
bool native_transform_push(NativeTransformState *,const NativeJointState *,NativeTransformRef);
/* Pop uses the live depths, including edits made at an external boundary.
 * Unsigned wrap reproduces the original malformed-depth behavior. */
void native_transform_pop(NativeTransformState *,bool separate_scale);
void native_transform_model_begin(NativeTransformState *,NativeTransformRef);
void native_transform_model_end(NativeTransformState *);
#endif
