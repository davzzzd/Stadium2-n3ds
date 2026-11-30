/* Native battle adapters. All addresses refer to the verified USA
 * engine; packets live in its frame allocator until the original DP event. */
#ifndef PS2_NATIVE_BATTLE_H
#define PS2_NATIVE_BATTLE_H
#include "../native/native_surface.h"
#include "../native/native_pose.h"
#include "../native/native_joint.h"
#include "../native/native_draw.h"
#include "../native/native_actor.h"
#include "../native/native_actor_draw.h"
#include "../native/native_source.h"
enum { PS2_NATIVE_COMMAND=0xc0505342u, PS2_NATIVE_SOURCE_COMMAND=0xc0510000u, PS2_NATIVE_PACKET=0x31424e50u,
       PS2_NATIVE_SHARED_PACKET=0x32424e50u, PS2_NATIVE_ALL_BONES=0x3fffffffu };
typedef struct {
    uint32_t magic,actor,clip,texture;
    float frame,root_scale,root[16];
} Ps2NativePacket;
/* PNB2 shares the original engine's world-space drawing matrices with the
 * native renderer. PNB1 remains readable for older captured tasks. */
typedef struct {
    Ps2NativePacket base;
    uint32_t bone_mask,bytes;
    float world[30][3][4];
} Ps2NativePosePacket;
/* Resource descriptors are borrowed from validated immutable loaders.
 * Neither PNB3 nor PNB4 carries a resource pointer. C051 adds a source-draw
 * index in its low 16 bits and references the same immutable PNB4 pose. */
typedef struct {
    NativeDrawBinding binding;
    const NativeMesh *mesh;
    const NativeAnimation *animation;
    const NativeSurface *surface;
    const float (*normals)[3];
    const NativeActor *actor; /* Typed multi-channel resource; no PNB1/2/3 alias. */
    const NativeSource *source;
} Ps2NativeDrawModel;
const Ps2NativeDrawModel *ps2_native_battle_draw_model(uint32_t model,uint32_t generation);
/* Registration requires validated immutable loader views and serialized
 * readers. Borrowed/pinned entries live until battle_free. Only the module
 * residency owner may recycle its retired entries, after draining CPU/GPU.
 * Duplicate IDs and replacement of a still-live generation are rejected. */
enum { PS2_NATIVE_MODELS=8 };
const Ps2NativeDrawModel *ps2_native_battle_register_model(uint32_t model,
    const NativeMesh *mesh,const NativeAnimation *animation,const NativeSurface *surface,
    const float (*normals)[3]);
const Ps2NativeDrawModel *ps2_native_battle_register_actor(uint32_t model,const NativeActor *actor);
const Ps2NativeDrawModel *ps2_native_battle_register_source(uint32_t model,const NativeActor *actor,const NativeSource *source);
void ps2_native_source_invalidate(uint32_t module,unsigned bytes);
/* Game-thread module lifecycle. Enable only with a callback that drains queued
 * CPU graphics readers and fences the GPU on its owner thread. Module reuse
 * follows the original loader's DP lifetime; surviving copies retain assets. */
typedef bool (*Ps2NativeQuiesce)(void *user);
bool ps2_native_residency_enable(const char *directory,Ps2NativeQuiesce quiesce,void *user);
void ps2_native_residency_module(uint32_t module,unsigned bytes,uint64_t unrelocated_hash);
typedef struct {unsigned loads,unloads,barriers,unavailable,budget_rejects,tracking_overflow,modules,reads,async_reads,cache_hits;size_t bytes;} Ps2NativeResidencyStats;
Ps2NativeResidencyStats ps2_native_residency_stats(void);
/* Optional background runner for PACT/PAB reads: it must call job(arg) once on
 * another thread. Without one, reads run synchronously on the game thread.
 * yield (optional) runs between read chunks so the game's own ROM reads from
 * the same SD card can interleave. */
typedef void (*Ps2NativeAsync)(void (*job)(void*),void *arg);
void ps2_native_residency_async(Ps2NativeAsync run,void (*yield)(void));
/* Immutable PNB4 publication, callable by a task producer after resource
 * registration and before teardown. Ownership must serialize registry changes
 * with producers/readers. Neither helper allocates or guesses actor state. */
size_t ps2_native_actor_packet_bytes(const Ps2NativeDrawModel *model);
bool ps2_native_actor_publish(const Ps2NativeDrawModel *model,const NativeActorDrawStamp *stamp,
    const float (*world)[3][4],unsigned bones,void *storage,size_t capacity);
/* Capture slots are matched by runtime node address/topology, never by a
 * possibly repeated bone ID. The old begin function retains the Bulbasaur
 * recognizer; source_capture_begin uses the selected PAB1 source contracts. */
typedef struct {
    const Ps2NativeDrawModel *model;
    NativeDrawBinding binding; /* Snapshot: descriptor slots may be reused after drain. */
    NativeActorDrawStamp stamp;
    uint32_t nodes[NATIVE_DRAW_MAX_BONES],mask[4];
    float world[NATIVE_DRAW_MAX_BONES][3][4];
} Ps2NativeActorCapture;
bool ps2_native_source_capture_begin(const uint8_t *ram,uint32_t actor,Ps2NativeActorCapture *out);
bool ps2_native_actor_capture_begin(const uint8_t *ram,const Ps2NativePacket *source,uint32_t module,Ps2NativeActorCapture *out);
bool ps2_native_actor_capture_joint(const uint8_t *ram,uint32_t node,Ps2NativeActorCapture *capture);
bool ps2_native_actor_capture_matrix(const float matrix[16],uint32_t node,Ps2NativeActorCapture *capture);
bool ps2_native_actor_capture_publish(const uint8_t *ram,const Ps2NativeActorCapture *capture,void *storage,size_t capacity);
/* On the graphics thread within the active scene, with explicit independent
 * clocks and complete shared matrices. PNB4 uses this same entry; old
 * single-eye PNB3 packets are rejected for typed actors. */
bool psr_native_actor_submit(const Ps2NativeDrawModel *model,unsigned clip,unsigned frame,
    const NativeExpressionState *expression,const float (*world)[3][4]);
typedef struct { const Ps2NativeDrawModel *model; unsigned texture; } Ps2NativeTextureSelection;
extern Ps2NativeTextureSelection ps2_native_texture_selection;
size_t ps2_native_battle_packet_bytes(void);
bool ps2_native_battle_publish(const Ps2NativePosePacket *pose,void *storage,size_t capacity);
extern NativeMesh ps2_native_mesh;
extern NativeAnimation ps2_native_animation;
extern NativeSurface ps2_native_surface;
extern const float ps2_native_normals[1944][3];
bool ps2_native_battle_init(const char *directory);
void ps2_native_battle_free(void);
bool ps2_native_battle_capture(const uint8_t *ram,uint32_t node,Ps2NativePacket *out,uint32_t *module);
bool ps2_native_battle_geometry(uint32_t address,uint32_t module);
bool ps2_native_battle_joint(const uint8_t *ram,uint32_t node,uint32_t module,Ps2NativePosePacket *packet);
int ps2_native_battle_bone_index(unsigned id);
const NativeSkeleton *ps2_native_battle_skeleton(void);
bool ps2_native_battle_matrix_joint(const float matrix[16],unsigned bone,Ps2NativePosePacket *packet);
bool ps2_native_matrix_encode(uint8_t *ram,uint32_t destination,uint32_t source);
bool ps2_native_matrix_encode_value(uint8_t *ram,uint32_t destination,const float matrix[16]);
/* Called on dispatcher/game initialization, after discarding old producers. */
void ps2_native_transform_state_reset(void);
enum { PS2_NATIVE_ROTATE=0, PS2_NATIVE_CONCAT=1, PS2_NATIVE_SCALE=2, PS2_NATIVE_LOCAL=3 };
typedef NativeJointTrs Ps2NativeTrs;
/* ROM-exported native clip sample, independent of the live N64 context. */
bool ps2_native_clip_sample(const Ps2NativePacket *packet,unsigned bone,int channel,Ps2NativeTrs *out);
/* Typed host-memory operations. Outputs are committed only on success. */
bool ps2_native_channels_decode(const uint8_t *ram,uint32_t actor,int channel,Ps2NativeTrs *out);
bool ps2_native_trs_matrix(const uint8_t *ram,unsigned operation,const Ps2NativeTrs *trs,float out[16]);
bool ps2_native_concat_matrix(const float left[16],const float right[16],float out[16]);
bool ps2_native_battle_channels(uint8_t *ram,uint32_t translation,uint32_t rotation,uint32_t scale,int channel,uint32_t actor);
bool ps2_native_battle_transform(uint8_t *ram,unsigned operation,uint32_t destination,uint32_t a,uint32_t b,uint32_t scale);
void ps2_native_battle_trace(const Ps2NativePosePacket *packet,unsigned skipped,unsigned matrices,unsigned restored,unsigned packed,unsigned channels,unsigned transforms,unsigned actor_us,bool native_math,unsigned lists,unsigned nodes,unsigned callbacks,unsigned pushes,unsigned native_bones,unsigned bone_fallbacks,unsigned host_trs,unsigned guest_scratch,unsigned pose_bones,unsigned pose_legacy,unsigned pose_captures,unsigned clip_samples,unsigned clip_legacy);
/* Renderer-only entry point: original camera, viewport, clipping and lights. */
void psr_native_battle_draw(uint32_t address);
void psr_native_source_draw(uint32_t address,unsigned draw_index);
/* Once per retrace from the host: install finished background reads (otherwise
 * every actor capture polls). */
void ps2_native_residency_frame(void);
#endif
