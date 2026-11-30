/* PNB4: complete pose and independent skeletal/expression sample clocks.
 * Pointer-free immutable tasks, identical on host and ARM. */
#ifndef NATIVE_ACTOR_DRAW_H
#define NATIVE_ACTOR_DRAW_H
#include "native_draw.h"
#include "native_expression.h"
enum { NATIVE_ACTOR_DRAW_MAGIC=0x34424e50u };
typedef struct {uint32_t actor,clip,frame;NativeExpressionState expression;} NativeActorDrawStamp;
typedef struct {
    uint32_t magic,version,bytes,model,generation,bones,vertices,flags;
    uint32_t mask[4];NativeActorDrawStamp stamp;uint32_t reserved[3];
} NativeActorDrawHeader;
typedef struct {const NativeActorDrawHeader *header;const float (*world)[3][4];} NativeActorDrawView;
size_t native_actor_draw_packet_bytes(unsigned bones);
/* All inputs are read/validated before writing. Sources may alias storage.
 * Clip/program indices are opaque here; resource policy belongs to the adapter. */
bool native_actor_draw_packet_write(const NativeDrawBinding *binding,const NativeActorDrawStamp *stamp,
    const float (*world)[3][4],unsigned bones,void *storage,size_t capacity);
/* Borrowed immutable view. Rejections preserve out; containing spans allowed. */
bool native_actor_draw_packet_view(const void *data,size_t bytes,const NativeDrawBinding *binding,NativeActorDrawView *out);
#endif
