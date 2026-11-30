/* PNB3: immutable world-space pose snapshots for a bound native mesh.
 * The wire format has no pointers and uses 32-bit words on PC and ARM. */
#ifndef PS2_NATIVE_DRAW_H
#define PS2_NATIVE_DRAW_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum {NATIVE_DRAW_MAGIC=0x33424e50u,NATIVE_DRAW_MAX_BONES=128,NATIVE_DRAW_MAX_VERTICES=196608};
typedef struct {uint32_t model,generation,bones,vertices;} NativeDrawBinding;
typedef struct {
    uint32_t magic,version,bytes,model,generation,bones,vertices,flags;
    uint32_t mask[4],actor,clip,texture;
    float frame;
} NativeDrawHeader;
typedef struct {uint32_t actor,clip,texture;float frame;} NativeDrawStamp;
typedef struct {const NativeDrawHeader *header;const float (*world)[3][4];} NativeDrawView;
size_t native_draw_packet_bytes(unsigned bones);
/* Sources may alias the destination. All validation precedes any write.
 * A slot means a node index, never the game's possibly duplicated bone ID. */
bool native_draw_packet_write(const NativeDrawBinding *binding,const NativeDrawStamp *stamp,
                              const float (*world)[3][4],unsigned bones,void *storage,size_t capacity);
/* A complete borrowed immutable packet, matched to the exact resource load.
 * Rejections leave out unchanged; larger containing spans are allowed. */
bool native_draw_packet_view(const void *data,size_t bytes,const NativeDrawBinding *binding,NativeDrawView *out);
typedef struct {float axis[2][3];} NativeDrawReflection;
/* Camera reflection directions are transformed into the mesh's local basis.
 * Inputs are native arrays; invalid math leaves the destination unchanged. */
bool native_draw_reflection_basis(const float world[3][4],const float lookat[2][3],bool has_lookat,NativeDrawReflection *);
bool native_draw_reflection_uv(const NativeDrawReflection *,const float normal[3],const float scale[2],float uv[2]);
/* Recover the signed-byte normal encoded by the resource exporter, then
 * evaluate its binary32 normalization with the live rounding mode. */
bool native_draw_resource_normal(const float source[3],float decoded[3]);
#endif
