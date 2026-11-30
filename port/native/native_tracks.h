/* Bounded byte storage and stream offsets. byte_xor supports ordinary bytes
 * (0) and word-swapped storage (3), without addresses or runtime registers. */
#ifndef NATIVE_TRACKS_H
#define NATIVE_TRACKS_H
#include "native_animation.h"
typedef struct {uint32_t offset;size_t bytes;} NativeTrackRange;
typedef struct {
    const uint8_t *data;size_t bytes;
    uint32_t table,scales,rotations,translations;
    uint16_t flags,start,loop,channels,frames;
    unsigned byte_xor;
    /* Optional forbidden source ranges, used to keep overlapping output
     * publication on its original sequential path. Borrowed for this call. */
    const NativeTrackRange *avoid;unsigned avoid_count;
} NativeTrackClip;
static inline bool native_tracks_span(const NativeTrackClip *c,uint32_t at,size_t n){
    if(!c||!c->data||(c->byte_xor!=0&&(c->byte_xor!=3||(c->bytes&3)))||at>c->bytes||n>c->bytes-at||
       (c->avoid_count&&!c->avoid))return false;
    for(unsigned i=0;i<c->avoid_count;i++){
        const NativeTrackRange *v=&c->avoid[i];
        if((uint64_t)at+n>v->offset&&(uint64_t)v->offset+v->bytes>at)return false;
    }
    return true;
}
static inline unsigned native_tracks_u8(const NativeTrackClip *c,uint32_t at){return c->data[at^c->byte_xor];}
static inline unsigned native_tracks_u16(const NativeTrackClip *c,uint32_t at){return native_tracks_u8(c,at)*256u+native_tracks_u8(c,at+1);}
static inline int native_tracks_s16(const NativeTrackClip *c,uint32_t at){unsigned v=native_tracks_u16(c,at);return v<32768?(int)v:(int)v-65536;}
/* Read three adjacent channels. No clock advancement or wrapping policy.
 * Unsupported/malformed input preserves out; callbacks may edit storage
 * between calls, so every used track span is checked on each call. */
bool native_packed_clip_sample(const NativeTrackClip*,unsigned channel,unsigned frame,NativeTRS *out);
#endif
