#ifndef PS2_NATIVE_SCENE_H
#define PS2_NATIVE_SCENE_H
#include <stdbool.h>
#include <stdint.h>

/* Opaque identities: the walker knows neither guest addresses nor CPU state.
 * Reads are deliberately live: callbacks can change type, handlers and links. */
typedef uint64_t NativeSceneId;
typedef struct { bool enabled; NativeSceneId callback; } NativeSceneNode;
typedef struct {
    bool (*first)(void *, NativeSceneId, NativeSceneId *);
    bool (*read)(void *, NativeSceneId, NativeSceneNode *);
    bool (*callback)(void *, NativeSceneId, NativeSceneId, unsigned);
    bool (*visit)(void *, NativeSceneId, unsigned);
    bool (*next)(void *, NativeSceneId, NativeSceneId *);
} NativeSceneOps;
typedef struct { uint32_t nodes, enabled, callbacks; } NativeSceneStats;
typedef enum {
    NATIVE_SCENE_OK, NATIVE_SCENE_ARGUMENT, NATIVE_SCENE_READ,
    NATIVE_SCENE_CALL, NATIVE_SCENE_LIMIT
} NativeSceneResult;

/* A failure may follow callbacks or visits. Never replay the original walk
 * after a failure: that would duplicate their externally visible effects.
 * The caller supplies a finite budget for malformed sibling cycles. */
NativeSceneResult native_scene_walk(const NativeSceneOps *, void *, NativeSceneId,
                                   unsigned phase, uint32_t budget, NativeSceneStats *);
#endif
