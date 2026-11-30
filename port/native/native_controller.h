/* Native animation timing and immediate transitions. Resource keys are opaque
 * identities, never dereferenced. Frame arithmetic is explicit modulo 32/16. */
#ifndef NATIVE_CONTROLLER_H
#define NATIVE_CONTROLLER_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {uint16_t flags,start,loop,frames;} NativeClipTiming;
typedef struct {uint64_t resource;int16_t clip;uint16_t epoch;uint32_t frame,rate;} NativeBodyClock;
typedef struct {uint64_t resource;int16_t program,frame;uint16_t flags,epoch;} NativeAuxClock;
/* Sampling descriptors carry opaque stream identities. The compatibility
 * boundary resolves them; the core never dereferences an address. */
typedef struct {uint64_t tracks,scales,rotations,translations;} NativeBodyStreams;
typedef struct {uint64_t resource;NativeBodyStreams streams;uint16_t frame;uint8_t flags;bool active;} NativeBodySample;
typedef struct {uint64_t tracks,samples;} NativeAuxStreams;
typedef struct {uint64_t resource;NativeAuxStreams streams;uint16_t frame;bool active;} NativeAuxSample;
int32_t native_clock_signed(uint32_t bits);
int32_t native_clock_frame(uint32_t bits);
bool native_body_select(const NativeBodyClock *clock,uint64_t resource,int16_t clip,
                        const NativeClipTiming *timing,uint32_t rate,NativeBodyClock *out);
bool native_aux_select(const NativeAuxClock *clock,uint64_t resource,int16_t program,
                       const NativeClipTiming *timing,NativeAuxClock *out);
/* Peek does not commit an epoch. Update commits it only for an active resource;
 * enabled=false holds the frame; auxiliary pause is independent of enabled. */
bool native_body_next(const NativeBodyClock *clock,const NativeClipTiming *timing,uint16_t epoch,uint32_t *out);
bool native_aux_next(const NativeAuxClock *clock,const NativeClipTiming *timing,uint16_t epoch,int16_t *out);
bool native_body_update(const NativeBodyClock *clock,const NativeClipTiming *timing,uint16_t epoch,bool enabled,NativeBodyClock *out);
bool native_aux_update(const NativeAuxClock *clock,const NativeClipTiming *timing,uint16_t epoch,bool enabled,NativeAuxClock *out);
/* Prepare the updated clock and integer sample descriptor together. Inactive
 * resources need no timing or streams. Negative sample frames clamp to zero. */
bool native_body_prepare(const NativeBodyClock*,const NativeClipTiming*,const NativeBodyStreams*,uint16_t epoch,bool enabled,NativeBodyClock*,NativeBodySample*);
bool native_aux_prepare(const NativeAuxClock*,const NativeClipTiming*,const NativeAuxStreams*,uint16_t epoch,bool enabled,NativeAuxClock*,NativeAuxSample*);
/* The legacy expression track holds its last sample, including count=0's
 * offset-1 rule. Arithmetic is explicit modulo 32, also for edited frames. */
uint32_t native_aux_track_index(int16_t frame,uint16_t count,uint16_t offset);
bool native_body_crosses(const NativeBodyClock *clock,int16_t target);
void native_body_stop(NativeBodyClock *clock);
void native_aux_stop(NativeAuxClock *clock);
void native_body_seek(NativeBodyClock *clock,int16_t frame);
void native_aux_seek(NativeAuxClock *clock,int16_t frame);
#endif
