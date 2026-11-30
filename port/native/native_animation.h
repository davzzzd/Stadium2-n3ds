/* PSA1: native skeletal data. The PC exporter decodes the ROM's packed
 * channels into local joint TRS samples, never pre-posed vertex frames. */
#ifndef PS2_NATIVE_ANIMATION_H
#define PS2_NATIVE_ANIMATION_H
#include "native_mesh.h"
enum { NATIVE_ANIM_MAGIC=0x31415350u, NATIVE_MAX_BONES=128 };
typedef struct {
    uint32_t magic,version,bytes,bones,vertices,clips,samples;
    uint32_t bone_offset,vertex_offset,clip_offset,sample_offset,reserved;
    float center[3],scale;
} NativeAnimHeader;
typedef struct { uint32_t bone; float position[3]; } NativeSkin;
typedef struct { uint32_t first,frames,start,loop,flags,source; } NativeClip;
typedef struct { float translation[3],rotation[3],scale[3]; } NativeTRS;
typedef struct { float pivot[NATIVE_MAX_BONES][3][4],draw[NATIVE_MAX_BONES][3][4]; } NativePose;
typedef struct {
    void *storage;
    const NativeAnimHeader *header;
    const int32_t *parents;
    const NativeSkin *skin;
    const NativeClip *clips;
    const NativeTRS *samples;
} NativeAnimation;
bool native_animation_view(const void *data,size_t bytes,uint32_t vertices,
                           NativeAnimation *out,char *error,size_t cap);
bool native_animation_load(const char *path,uint32_t vertices,NativeAnimation *out,char *error,size_t cap);
void native_animation_free(NativeAnimation *animation);
float native_animation_frame(const NativeClip *clip,float frame);
/* Exact integer-frame TRS from a loaded native clip; no interpolation or
 * wrapping. Reject invalid indices without changing the destination. */
bool native_animation_sample(const NativeAnimation *animation,unsigned clip,unsigned frame,unsigned bone,NativeTRS *out);
typedef enum {NATIVE_ROUND_NEAREST,NATIVE_ROUND_ZERO,NATIVE_ROUND_UP,NATIVE_ROUND_DOWN} NativeRounding;
/* Scale tracks are integer thousandths. Explicit rounding avoids baking the
 * export machine's FP mode into runtime samples. No global FP state is set. */
bool native_animation_scale_units(int32_t units,NativeRounding rounding,float *out);
bool native_animation_sample_exact(const NativeAnimation *animation,unsigned clip,unsigned frame,unsigned bone,NativeRounding rounding,NativeTRS *out);
/* Only axes originating in packed integer-thousandth tracks are divided.
 * Unanimated fixed-point defaults must retain their exported float bits. */
bool native_animation_sample_masked(const NativeAnimation *animation,unsigned clip,unsigned frame,unsigned bone,
                                    unsigned scale_mask,NativeRounding rounding,NativeTRS *out);
/* Writes positions only: GPU UVs and captured vertex lighting stay intact. */
bool native_animation_pose(const NativeAnimation *animation,unsigned clip,float frame,NativeVertex *vertices);
bool native_animation_evaluate(const NativeAnimation *animation,unsigned clip,float frame,NativePose *pose);
void native_animation_apply(const NativeAnimation *animation,const NativePose *pose,NativeVertex *vertices);
#endif
