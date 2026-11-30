#include "native_scene.h"

NativeSceneResult native_scene_walk(const NativeSceneOps *ops, void *user,
                                   NativeSceneId parent, unsigned phase,
                                   uint32_t budget, NativeSceneStats *stats) {
    NativeSceneStats local = {0, 0, 0};
    NativeSceneId first, node;
    NativeSceneResult result = NATIVE_SCENE_OK;
    if (!ops || !ops->first || !ops->read || !ops->callback || !ops->visit ||
        !ops->next || !budget) {
        result = NATIVE_SCENE_ARGUMENT;
        goto done;
    }
    if (!ops->first(user, parent, &first)) {
        result = NATIVE_SCENE_READ;
        goto done;
    }
    node = first;
    if (!first) goto done;
    do {
        NativeSceneNode value;
        if (local.nodes == budget) { result = NATIVE_SCENE_LIMIT; break; }
        if (!ops->read(user, node, &value)) { result = NATIVE_SCENE_READ; break; }
        ++local.nodes;
        if (value.enabled) {
            ++local.enabled;
            if (value.callback) ++local.callbacks;
            /* callback is invoked even for identity zero: the adapter clears
             * the callback-result slot for every enabled node. */
            if (!ops->callback(user, node, value.callback, phase) ||
                !ops->visit(user, node, phase)) {
                result = NATIVE_SCENE_CALL;
                break;
            }
        }
        if (!ops->next(user, node, &node)) { result = NATIVE_SCENE_READ; break; }
    } while (node != first);
done:
    if (stats) *stats = local;
    return result;
}
