/* Host-memory skeleton and affine pose. No guest addresses or game context. */
#ifndef NATIVE_POSE_H
#define NATIVE_POSE_H
#include <stdbool.h>
#include <stdint.h>
enum { NATIVE_POSE_MAX_BONES=128,NATIVE_POSE_MASK_WORDS=2 };
typedef struct {unsigned bones;int32_t parents[NATIVE_POSE_MAX_BONES];} NativeSkeleton;
typedef struct {
    unsigned bones;
    uint64_t valid[NATIVE_POSE_MASK_WORDS];
    float root[16],world[NATIVE_POSE_MAX_BONES][16];
} NativeMatrixPose;
/* Keep the validated skeleton immutable throughout a pose's lifetime.
 * Parents precede children; -1 attaches a bone to the supplied actor root.
 * Matrices use the game's column-major affine convention and addition order. */
bool native_skeleton_init(const int32_t *parents,unsigned bones,NativeSkeleton *out);
bool native_matrix_concat(const float left[16],const float right[16],float out[16]);
bool native_matrix_pose_begin(const NativeSkeleton *s,const float root[16],NativeMatrixPose *out);
const float *native_matrix_pose_parent(const NativeSkeleton *s,const NativeMatrixPose *p,unsigned bone);
/* Reject duplicate/missing-parent/nonfinite inputs without changing the pose. */
bool native_matrix_pose_step(const NativeSkeleton *s,NativeMatrixPose *p,unsigned bone,const float local[16]);
#endif
