#ifndef PSR_GPU_CACHE_H
#define PSR_GPU_CACHE_H
#include <stdlib.h>
/* Included after Texture and cache storage are declared. Keep the first
 * texture of a two-texture draw alive while the second is loaded. Compaction
 * may relocate the protected entry even when a different entry is evicted. */
/* Decoded HD background blocks are held back from eviction (at most
 * 300 x ~5.3 KiB) while that background is on screen; psr_hdbg drops the lot
 * when the background changes. */
static bool evict_lru_texture(Texture** pinned) {
    unsigned victim=ntextures;
    for(unsigned i=0;i<ntextures;++i) {
        if(pinned && *pinned==&textures[i]) continue;
        if(textures[i].hd) continue;
        if(victim==ntextures || textures[i].last_used<textures[victim].last_used) victim=i;
    }
    /* Nothing but HD blocks left: they have to go rather than fail the draw. */
    if(victim==ntextures) for(unsigned i=0;i<ntextures;++i) {
        if(pinned && *pinned==&textures[i]) continue;
        if(victim==ntextures || textures[i].last_used<textures[victim].last_used) victim=i;
    }
    if(victim==ntextures) return false;
#ifdef PSR_GPU_CACHE_EVICT
    PSR_GPU_CACHE_EVICT(textures[victim].key);
#endif
    texture_bytes-=textures[victim].bytes;
    release_texture(&textures[victim]);
    --ntextures;
    if(victim!=ntextures) {
        textures[victim]=textures[ntextures];
        if(pinned && *pinned==&textures[ntextures]) *pinned=&textures[victim];
    }
    return true;
}
/* Everything over both limits in one pass, in evict_lru_texture's order:
 * oldest first, HD blocks only once nothing else is left. Moves entries,
 * so callers bump texture_generation and reindex. Returns how many went. */
static int trim_order(const void* a, const void* b) {
    const Texture* x = &textures[*(const uint16_t*)a];
    const Texture* y = &textures[*(const uint16_t*)b];
    if (x->hd != y->hd) return x->hd ? 1 : -1;
    return x->last_used < y->last_used ? -1 : x->last_used > y->last_used ? 1 : 0;
}
static unsigned trim_textures(unsigned keep_entries, unsigned keep_bytes) {
    static uint16_t* order;
    static uint8_t* doomed;
    static unsigned capacity;
    if (ntextures <= keep_entries && texture_bytes <= keep_bytes) return 0;
    if (capacity < ntextures) {
        uint16_t* o = (uint16_t*)realloc(order, ntextures * sizeof(*order));
        if (o) order = o;
        uint8_t* d = (uint8_t*)realloc(doomed, ntextures);
        if (d) doomed = d;
        if (!o || !d) return 0;
        capacity = ntextures;
    }
    for (unsigned i = 0; i < ntextures; ++i) { order[i] = (uint16_t)i; doomed[i] = 0; }
    qsort(order, ntextures, sizeof(*order), trim_order);
    unsigned left = ntextures, evicted = 0;
    for (unsigned k = 0; k < ntextures && (left > keep_entries || texture_bytes > keep_bytes); ++k) {
        Texture* t = &textures[order[k]];
#ifdef PSR_GPU_CACHE_EVICT
        PSR_GPU_CACHE_EVICT(t->key);
#endif
        texture_bytes -= t->bytes;
        release_texture(t);
        doomed[order[k]] = 1;
        --left; ++evicted;
    }
    unsigned kept = 0;
    for (unsigned i = 0; i < ntextures; ++i)
        if (!doomed[i]) { if (kept != i) textures[kept] = textures[i]; ++kept; }
    ntextures = kept;
    return evicted;
}
#endif
