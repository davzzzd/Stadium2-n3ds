/* Bounded keyed animation data. All offsets refer to the supplied byte span;
 * no RDRAM, simulated registers, relocated N64 addresses or game callbacks. */
#ifndef PS2_NATIVE_KEYED_H
#define PS2_NATIVE_KEYED_H
#include "native_tracks.h"

typedef NativeTrackClip NativeKeyedClip;

/* Storage is borrowed and must remain immutable and alive. Rejections leave
 * destinations unchanged. Validation includes all curves, not only frame 0. */
bool native_keyed_clip_view(const void *data,size_t bytes,NativeKeyedClip *out);
/* Integer frames only; no clip-clock, wrapping or transition policy here.
 * Rotation uses signed binary angles in float, as in NativeTRS/PSA1. The
 * current FP rounding mode is honored without changing it. */
bool native_keyed_clip_sample(const NativeKeyedClip *clip,unsigned channel,
                              unsigned frame,NativeTRS *out);
#endif
