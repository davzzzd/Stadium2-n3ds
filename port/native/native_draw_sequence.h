/* PNB5: indexed draw transforms, independent of skeletal bone IDs. This
 * supports intermediate scene transforms and vertex ownership across draws.
 * The resource/scene adapters decide which transform slots are active. */
#ifndef NATIVE_DRAW_SEQUENCE_H
#define NATIVE_DRAW_SEQUENCE_H
#include "native_actor_draw.h"
enum {NATIVE_DRAW_SEQUENCE_MAGIC=0x35424e50u,NATIVE_DRAW_SEQUENCE_MAX=1024};
typedef struct {uint32_t model,generation,transforms,vertices;} NativeDrawSequenceBinding;
typedef struct {
    uint32_t magic,version,bytes,model,generation,transforms,vertices,flags;
    NativeActorDrawStamp stamp;uint32_t mask_words,reserved[6];
} NativeDrawSequenceHeader;
typedef struct {
    const NativeDrawSequenceHeader *header;const uint32_t *active;
    const float (*world)[3][4];
} NativeDrawSequenceView;
size_t native_draw_sequence_bytes(unsigned transforms);
/* A full allocated world span is required, including inactive slots. Their
 * values are ignored and serialized as zero; active values must be finite.
 * Sources may alias the destination. Failed admission makes no writes. */
bool native_draw_sequence_write(const NativeDrawSequenceBinding *,const NativeActorDrawStamp *,
    const uint32_t *active,const float (*world)[3][4],void *storage,size_t capacity);
bool native_draw_sequence_view(const void *,size_t bytes,const NativeDrawSequenceBinding *,NativeDrawSequenceView *);
const float (*native_draw_sequence_transform(const NativeDrawSequenceView *,unsigned index))[4];
/* Decode an affine fixed-point matrix into the exact world values seen by
 * the renderer. No guest pointers, register state or command interpretation. */
bool native_draw_sequence_matrix(const uint32_t words[16],float world[3][4]);
#endif
