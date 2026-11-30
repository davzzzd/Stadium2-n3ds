#ifndef PSR_PROF_H
#define PSR_PROF_H
/* Triangle-path profile. One primitive in 16 is timed in
 * detail and the totals are scaled by the exact call counts; each interval
 * drops the measured cost of the tick calls taken inside it. */
#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

enum { PSR_CMD_VTX, PSR_CMD_TRI, PSR_CMD_MATRIX, PSR_CMD_DL, PSR_CMD_TEXLOAD, PSR_CMD_TLUT,
       PSR_CMD_TEXSTATE, PSR_CMD_RECT, PSR_CMD_TARGET, PSR_CMD_STATE, PSR_CMD_CULL, PSR_CMD_OTHER,
       PSR_CMD_CLASSES };

typedef struct {
    /* psr_gfx.c, per sampled primitive (G_TRI command or rect half). */
    uint64_t decode, viewport, clip, emit, gpucall;
    /* psr_gpu_triangle, per sampled call; nested inside gpucall. */
    uint64_t gbuf, gtex, gkey, gflush, gstate, gwrite;
    uint32_t prims, sampled, gpu_calls, gpu_sampled;
    uint32_t tri_cmds, rect_prims, clipped, rejected, culled;
    /* Why a triangle could not extend the open batch. */
    uint32_t key_miss, miss_closed, miss_gap, miss_tex, miss_combine, miss_mode, miss_color, miss_other;
    uint32_t drawarrays, memo_hits, memo_misses, fences;
    /* Memo returned the cached Texture*; backfaces rejected
     * before viewport and clipping. */
    uint32_t tex_fast, early_culled;
    /* TMEM loads: bytes copied, 8-byte slots copied as two words, RGBA32 loads. */
    uint32_t texload_bytes, texload_word_chunks, texload_rgba32;
    /* RGBA32 source bytes; bytes read a byte at a time (span straddles the shadow). */
    uint32_t texload_rgba32_bytes, texload_slow_bytes;
    uint32_t rgba_cache_hits, rgba_cache_misses;
    /* LoadBlocks left lazy: the source matched its copy (psr_gfx.c lazy_block). */
    uint32_t lazy_loads;
    uint32_t tile_memo_hits;   /* LoadTiles repeated in a task and skipped (load_now) */
    /* Of those, written to TMEM from the copy after all (psr_gfx_tmem_sync). */
    uint32_t lazy_writes;
    /* Texture keys taken from a lazy load's kept hash (psr_gpu.c texture_impl). */
    uint32_t lazy_keys;
    /* Rectangle triangles drawn with the previous one's textures and key. */
    uint32_t rect_reuse,tri_reuse;
    /* Perf frames: time inside rect()'s two draws, and the rects. */
    uint64_t rect_draw; uint32_t rect_calls;
    /* Display-list commands by class (psr_gfx.c command_class): exact counts,
     * one command in 16 timed. */
    uint32_t cmd_count[PSR_CMD_CLASSES], cmd_sampled[PSR_CMD_CLASSES];
    uint64_t cmd_time[PSR_CMD_CLASSES];
} PsrTriProfile;

/* Console phase sampler (psr_gpu.c, --game-prof builds): the graphics
 * thread stores where it is in psr_phase -- one byte store per transition,
 * no tick calls -- and a thread on core 1 counts the values it reads every
 * ~200 us. "GFX fases" in gfx.log every 2 s. Audio preempting the graphics
 * thread on core 2 counts as whatever phase it interrupted. */
enum { PSR_PH_OUT, PSR_PH_SETUP, PSR_PH_LOOP, PSR_PH_CMD0,
       PSR_PH_DRAW=PSR_PH_CMD0+PSR_CMD_CLASSES, PSR_PH_GPU_PRE, PSR_PH_GPU_TEX, PSR_PH_HASH, PSR_PH_UPLOAD,
       PSR_PH_GPU_KEY, PSR_PH_GPU_BATCH, PSR_PH_GPU_WRITE, PSR_PH_FENCE, PSR_PH_SYNC, PSR_PH_TASK_END,
       PSR_PH_GPU_END, PSR_PH_VI, PSR_PH_SERVICE, PSR_PH_COUNT };
extern volatile uint8_t psr_phase;
static inline uint8_t psr_phase_set(uint8_t p) { const uint8_t o = psr_phase; psr_phase = p; return o; }

extern PsrTriProfile psr_prof;
extern bool psr_prof_sample;
extern uint32_t psr_prof_ticks;
extern uint64_t psr_prof_svc_cost;

typedef struct { uint64_t t; uint32_t k; } PsrProfMark;
static inline PsrProfMark psr_prof_mark(void) {
    PsrProfMark m;
    m.k = psr_prof_ticks++;
    m.t = svcGetSystemTick();
    return m;
}
/* Ticks since the mark, less one tick call per reading taken meanwhile. */
static inline uint64_t psr_prof_lap(PsrProfMark* m) {
    const uint64_t e = svcGetSystemTick();
    const uint32_t k = psr_prof_ticks++;
    const uint64_t d = e - m->t, c = (uint64_t)(k - m->k) * psr_prof_svc_cost;
    m->t = e; m->k = k;
    return d > c ? d - c : 0;
}

/* Every 60th drawn frame (psr_gpu.c). */
bool psr_gpu_perf_due(void);
/* Also log this frame's PICA perf line. */
void psr_gpu_perf_log_request(void);
#endif
