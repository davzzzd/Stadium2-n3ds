#include "psr_platform_3ds.h"
#include "psr_gfx.h"
#include "psr_gbview.h"
#include "psr_prof.h"
#include "psr_texdecode.h"
#include "psr_framebuffer.h"
#include "psr_background.h"
#include "psr_rsp.h"
#include "psr_video.h"
#include "psr_hdbg.h"
#include "psr_interp.h"
#include "psr_diagnostic_options.h"
#include <citro3d.h>
#include <string.h>
#include <stdlib.h>
#include <malloc.h>
#include <unistd.h>
#include "psr_gpu_diag.h"
#include <math.h>
#ifdef PS2_NATIVE_BATTLE
#include "../native_battle.h"
#endif

extern const uint8_t stadium_shbin[];
extern const uint8_t stadium_shbin_end[];
/* The cache must hold a whole frame's working set (the title screen draws
 * 301 distinct tiles a frame). Menus use up to 19 colour images at once;
 * unused target slots allocate no VRAM. One MiB of the texture budget is
 * reserved up front for two complete HD menu images. */
enum { TEXTURE_BUDGET=7u*1024u*1024u };
enum { MAX_VERTICES=24576, MAX_TEXTURES=2048, MAX_TARGETS=20, PREALLOCATED_TARGETS=3,
       READBACK_MAX_PIXELS=1024*1024,
       /* Power of two, comfortably over MAX_TEXTURES so probes stay short. */
       TEXTURE_SLOTS=8192 };
typedef struct { float p[4],uv0[2],uv1[2],c[4]; } GpuVertex;
/* hd: a baked background block, larger than the original tile. */
/* composed: sampled from an image the RDP drew offscreen (composed_source). */
/* strip_task/strip_hash: eight rows of a wide image (strip_texture). */
typedef struct { C3D_Tex tex; uint64_t key; unsigned w,h,bytes,last_used; float inv_w,inv_h;
                 uint32_t source; bool hd,composed;
                 /* prescaled: uploaded at twice its size, each texel 2x2
                  * (psr_text_prescale); inv_w/inv_h stay those of the
                  * original, so the game's coordinates are unchanged. */
                 bool prescaled;
                 /* Zero for RDP entries; native identity is checked in full,
                  * independently of the 64-bit hash and array relocation. */
                 uint32_t native_model,native_generation,native_texture;
                 uint32_t strip_task; uint64_t strip_hash;
                 /* atlas: a cell of the shared texture (atlas_upload); its
                  * coordinates add u_off/v_off to the 1/512 reciprocals. */
                 bool atlas; uint8_t atlas_band; uint16_t atlas_x,atlas_w; float u_off,v_off; } Texture;
static Texture frame_hi; /* the 640x480 frame copy (frame_hi_ready) */
static bool frame_hi_draw_failed;
static unsigned frame_hi_checked;
/* For the window report (!PICA 640x480 fades): copies drawn (in_frame:
 * without leaving the frame), fade readbacks of a 640-wide screen that went
 * through the CPU instead, and rectangles drawn from frame_hi. */
static unsigned frame_hi_copies,frame_hi_inframe,frame_hi_cpu,frame_hi_draws;
/* prueba-640.txt: the three checks of the 640x480 copy on the first 640x480
 * screens (White City's menus), without waiting for a fade that samples one
 * (the congratulations after the Gym Leader Castle). testing: that copy's
 * RDRAM is converted as usual (nothing asked for it to be skipped). */
static bool frame_hi_test,frame_hi_testing;
static uint32_t frame_hi_test_task;
typedef struct {
    C3D_RenderTarget* target; uint32_t address;
    unsigned width,height,size; bool used,offscreen,drawn;
    bool seed_pending; /* fresh offscreen image may already hold CPU artwork */
    /* A triangle was drawn here: the image is a model render, not a panel
     * composed from rectangles (psr_texdecode.h, psr_composed_pixel). */
    bool modeled;
    /* The last full colour clear (RRGGBBAA) and whether it had alpha 0, and
     * whether textured artwork was then copied in with CVG_X_ALPHA: its
     * alpha-0 texels are not written, so whatever still holds the clear is
     * uncovered background (psr_composed_pixel_clear). */
    uint32_t clear_rgba; bool clear_alpha0,cvg_art;
    uint32_t depth_serial;
    uint32_t draw_serial; /* gpu_task_serial of the last task that drew here */
    unsigned last_frame;  /* frame_number the game last selected this image */
    /* Guest pixels drawn since the last readback, [dx0,dx1) x [dy0,dy1);
     * empty when dx0 >= dx1. Only this rectangle is written back. */
    unsigned dx0,dy0,dx1,dy1;
    /* Display images: a sample of the guest RDRAM behind them (rdram_signature). */
    uint32_t rdram_sig; bool rdram_zero;
    /* Display images the game samples as a texture (readback_display):
     * shown -- VI has put it on screen; display_dirty -- drawn since RDRAM
     * last got a copy; want_sync -- the next psr_gpu_readback copies it. */
    bool shown,display_dirty,want_sync;
    /* fade_sync: want_sync came from a fade sampling this image
     * (psr_gpu_sync_range). rdram_stale: that copy skipped RDRAM
     * (readback_display), which holds an older picture. */
    bool fade_sync,rdram_stale;
    /* gpu_task_serial of the last depth-tested triangle drawn here: a 3D
     * scene lies under whatever this task draws next (texture()). */
    uint32_t depth_task;
    /* draw_counter at the last primitive or clear drawn here: readbacks
     * commit older images first (psr_gpu_readback). */
    uint32_t draw_seq;
    /* draw_seq of the last clear or 2D primitive covering the whole display
     * image: where its current picture began (the 3D present guard). */
    uint32_t cover_seq,cover_serial; /* and its gpu_task_serial */
    /* draw_counter when the slot took this image: a newer image overlapping
     * an older one's memory supersedes it (display_superseded). */
    uint32_t created_seq;
    /* Offscreen images (Stadium 2 redraws the same 13 menu panels every
     * frame): color_chain identifies the pixels by what produced them -- the
     * last colour clear, then every draw with its PICA state, texture keys,
     * vertices and the depth contents it was tested against (depth_chain).
     * chain_ok is false after anything not hashed (a seed from RDRAM). A
     * readback whose chain and rectangle match an earlier one, while RDRAM
     * still holds what that one wrote (ram_hash), is skipped. */
    uint64_t color_chain,depth_chain; bool chain_ok;
    struct { uint64_t chain; uint64_t ram_hash; uint16_t x0,y0,x1,y1; } written[4];
    unsigned written_next;
    /* 16-bit offscreen images: rectangles drawn since the last readback in a
     * mode that leaves their pixels covered (CVG_DST CLAMP or FULL, no
     * CVG_X_ALPHA, no alpha compare). The RDP stores coverage, not alpha, in
     * the low bit, so those pixels read back with it set even where the texel
     * was transparent: the Pokémon Academy cells (00504240) are later drawn in
     * COPY mode with alpha compare, and an icon's clear background let the
     * board show through. psr_gpu_rect_coverage. */
    uint16_t cov[32][4]; unsigned ncov;
} Target;
static inline uint64_t chain_mix(uint64_t h,uint64_t v) {
    h=(h^v)*0x9E3779B97F4A7C15ull;
    return h^(h>>29);
}
static uint64_t chain_words(uint64_t h,const void* data,size_t bytes) {
    const uint8_t* p=data;
    for(;bytes>=8u;bytes-=8u,p+=8) { uint64_t v; memcpy(&v,p,8); h=chain_mix(h,v); }
    for(;bytes;--bytes,++p) h=chain_mix(h,*p);
    return h;
}
/* A full colour clear (or a fresh slot): the pixels no longer depend on the past. */
static void chain_color_clear(Target* t,uint32_t rgba) {
    t->color_chain=chain_mix(0xC0102C1EA4ull,rgba); t->chain_ok=true;
}
static void chain_depth_clear(Target* t) { t->depth_chain=0xDE9750C1EAull; }
static unsigned readbacks_skipped,readbacks_done; /* offscreen images, whole run */
static DVLB_s* binary;
static shaderProgram_s program;
static int projection_uniform=-1;
static int eye_uniform=-1;
/* The in-between picture's vertices, re-projected on the CPU in 32-bit
 * floats (replay_between); the PICA's 24-bit floats lose near-coplanar
 * layers. Same indices as `vertices`. Heap, psr_gpu_init. */
static GpuVertex* between_vertices;
/* Per-vertex re-projection (PsrVertex.xform), 0 for the camera's. Per
 * vertex because a skinned triangle can span two bones. */
static uint16_t* between_xform;
/* The RDP combiner's NOISE input: a random 64x64 texture on unit 2, sampled
 * at the screen position (stadium.v.pica) with a new random offset every
 * presented frame, so the static moves as it does on the N64. */
static int noise_uniform=-1;
static C3D_Tex noise_tex;
static bool noise_ready;
static float noise_offset[2];
static void set_noise_uniform(void) {
    if(noise_uniform>=0)
        C3D_FVUnifSet(GPU_VERTEX_SHADER,noise_uniform,125.0f/64.0f,200.0f/64.0f,noise_offset[0],noise_offset[1]);
}
/* Whether either cycle's RGB A input is NOISE (7). */
static bool uses_noise(uint32_t combine_h) {
    return ((combine_h>>20)&15u)==7u||((combine_h>>5)&15u)==7u;
}
static Target targets[MAX_TARGETS];
static Target* active;
/* The active image is a 640x480 screen drawn at 480x800 (psr_gpu_target):
 * one target pixel per guest pixel or finer, like a 320x240 scene. */
static inline bool ss_active(void) {
    return active&&!active->offscreen&&active->target&&active->target->frameBuf.height==800u;
}
/* VRAM holds only render targets. To save it: depth buffers only where
 * something depth-tested is drawn (ensure_depth), idle images give their
 * surfaces back (free_idle_targets), and the right eye's surface goes when
 * 3D is off. */
/* 640x480 screens' surfaces are RGB565 (display_565): 750 KiB at 480x800
 * instead of 1.5 MiB, and the guest's own framebuffers are 16-bit anyway. */
static bool display_565=true;
void psr_gpu_set_display_565(bool on) { display_565=on; }
static inline bool surface_565(const C3D_RenderTarget* rt) {
    return rt&&rt->frameBuf.colorFmt==GPU_RB_RGB565;
}
/* Citro3D fills the colour buffer with the raw clear value: a 16-bit
 * surface needs it in RGB565 (0x000000FF would fill it blue). */
static bool started;
/* Draw calls issued since the last command-list split, and splits made this
 * frame (fill_after_queued_draws). */
static unsigned draws_since_split,splits_this_frame;
static void fill_after_queued_draws(void);
static void rt_clear(C3D_RenderTarget* rt,C3D_ClearBits bits,u32 rgba,u32 depth) {
    /* The clear is a memory fill queued straight on the GX queue, while the
     * draws so far still sit in the open command list: inside a frame it ran
     * before them. The Donphan minigame's instructions draw the meadow with
     * depth, clear depth, then the Pokémon: the fence rail's depth survived
     * and cut the models' lower half. Only when draws are waiting, and four
     * times a frame at most: each split takes a GX queue entry, and a full
     * queue panics (svcBreak in gxCmdQueueAdd; a Luma crash with 3D on in the
     * Donphan minigame). */
    if(started&&draws_since_split&&splits_this_frame<4u) fill_after_queued_draws();
    if(surface_565(rt)) {
        const u32 p=((rgba>>27)<<11)|(((rgba>>18)&63u)<<5)|((rgba>>11)&31u);
        rgba=p|p<<16;
    }
    C3D_RenderTargetClear(rt,bits,rgba,depth);
}
static void target_clear_all(C3D_RenderTarget* t) {
    rt_clear(t,t->frameBuf.depthBuf?C3D_CLEAR_ALL:C3D_CLEAR_COLOR,0x000000ff,0);
}
static bool free_idle_target(unsigned min_age);
static void fence_with(void (*between)(void));
/* Out of VRAM for a depth buffer: between frames, free surfaces nothing
 * used this frame until it fits. */
static void* depth_retry;
static uint32_t depth_retry_bytes;
/* free_idle_target never frees display images. A display image already
 * shown (or backed by RDRAM) and not on screen now is redrawn before it is
 * shown again, so its surface can go too. */
static bool free_spent_display_aged(unsigned min_age);
static bool free_spent_display(void) { return free_spent_display_aged(1u); }
static void free_for_depth(void) {
    while(!(depth_retry=vramAlloc(depth_retry_bytes))&&(free_idle_target(1u)||free_spent_display())) {}
}
static void set_letterbox_scissor(const Target* t);
static bool ensure_depth(Target* t) {
    psr_gpu_phase="depth";
    if(!t||!t->target) return false;
    C3D_FrameBuf* fb=&t->target->frameBuf;
    if(fb->depthBuf) return true;
    /* 16 bits is enough, and VRAM is short. */
    const GPU_DEPTHBUF format=GPU_RB_DEPTH16;
    const uint32_t bytes=C3D_CalcDepthBufSize(fb->width,fb->height,format);
    void* depth=vramAlloc(bytes);
    if(!depth&&t==active) { /* drawing, so inside a frame */
        depth_retry_bytes=bytes; depth_retry=NULL;
        fence_with(free_for_depth);
        depth=depth_retry; depth_retry=NULL;
        fb=&t->target->frameBuf;
    }
    if(!depth) {
        static unsigned failed_logs;
        if(failed_logs++<8u) psr_log("PICA depth buffer %ux%u unavailable",fb->width,fb->height);
        return false;
    }
    C3D_FrameBufDepth(fb,depth,format);
    t->target->ownsDepth=true;
    C3D_RenderTargetClear(t->target,C3D_CLEAR_DEPTH,0,0);
    if(t==active) { C3D_FrameDrawOn(t->target); set_letterbox_scissor(t); }
    return true;
}
/* A separate display image for the experimental right eye. Offscreen images
 * are composed once and sampled by both passes. */
static Target stereo_target;
static Target* stereo_left_active;
static bool stereo_enabled,stereo_right_pass,stereo_skip_target,stereo_in_frame,stereo_output_active;
static unsigned stereo_3d_draws,stereo_rendered;
/* 2D panels (pad 3) came before any 3D this frame (team preview, results):
 * the 3D drawn over them stands in front. */
static bool stereo_overlay_3d;
static unsigned stereo_matched,stereo_unmatched,stereo_toggles,stereo_guarded;
/* Scene depth for the log: a log2(w) histogram of each frame's 3D vertices. */
static unsigned stereo_w_bins[64],stereo_w_samples;
/* Fixed zero-parallax view depth, just in front of the Pokemon. */
#define STEREO_CONVERGENCE_W 110.0f
static const float stereo_convergence=STEREO_CONVERGENCE_W;
static float stereo_scene_depth;
/* The right eye's largest shift at full slider, as a fraction of the
 * picture's half width (about 10 pixels). */
#define STEREO_SPAN 0.05f
static float stereo_slider;
static bool stereo_fanout;
static bool stretch_applied=true;
/* Heap (psr_gpu_init): 115 KiB of BSS counts against the 3DSX loader's
 * limit, which the battle engine's callbacks need. */
static Texture* textures;
static unsigned ntextures,nvertices,texture_bytes;
static unsigned texture_use_serial;
/* Readbacks in the TEX diag window (gfx.log every 2 s): how long they held
 * the graphics thread, of it waiting for transfers, events and images. */
static uint64_t readback_window_ticks,readback_window_sync,readback_window_targets,readback_window_begin,readback_window_display;
static unsigned fade_draws[7]; /* frame_sample */
static unsigned fade_skipped;   /* fade copies that skipped RDRAM */
static bool fade_rdram;         /* fundido-rdram.txt: always convert */
void psr_gpu_set_fade_rdram(bool on) { fade_rdram=on; }
/* Test switch (fundido-off.txt): the fades' previous-frame rectangles drawn
 * from frame_texture are skipped. */
static bool fade_skip;
void psr_gpu_set_fade_skip(bool on) { fade_skip=on; }
static uint64_t readback_window_dsync,readback_window_dtex,readback_window_dconv,readback_window_dfence;
/* display_convert_gpu by phase: frame open and state, command list ended,
 * transfer and polling, halfword copy; polls: 25 us sleeps taken. */
static uint64_t convert_t_begin,convert_t_end,convert_t_wait,convert_t_copy; static unsigned convert_polls; static unsigned readback_window_dcount;
static uint64_t frame_draw_ticks; static unsigned frame_draw_count,frame_draw_inframe; /* frame_texture_draw: copies the PICA drew (in_frame: without leaving the frame) */
static unsigned readback_window_events,readback_window_images;
static PsrTexDiag tex_diag;
static unsigned alloc_reclaimed,alloc_victims,alloc_attempts;
static void texture_alloc_report(bool ok,unsigned reclaimed,unsigned victims,unsigned attempts) {
    (void)ok; alloc_reclaimed=reclaimed; alloc_victims=victims; alloc_attempts=attempts;
}
#define PSR_GPU_ALLOC_REPORT texture_alloc_report
#define PSR_GPU_CACHE_EVICT(key) psr_texdiag_evict(&tex_diag,(key))
static GpuVertex* vertices;
/* Deferred frames (below) write one half of the vertex array while the PICA
 * may still read the other: nvertices runs from vertex_base to vertex_limit,
 * segment_lo is where the open command list's vertices start, and
 * inflight_lo/hi is what the submitted, possibly unfinished, frame reads. */
static unsigned vertex_base,vertex_limit=MAX_VERTICES,segment_lo;
static unsigned inflight_lo,inflight_hi;
static bool initialized,black=true;
static uint32_t vi;
static uint32_t transfer;
static unsigned target_replacements,targets_logged;
static uint32_t draw_counter;
static uint32_t gpu_task_serial;
/* The previous task's PICA work still running when this one began, waited
 * out at psr_gpu_begin (gpu_idle); and the task whose first switch from an
 * offscreen image to the screen committed its images (psr_gpu_target). */
static uint64_t t_prevgpu;
static uint32_t early_commit_task;
/* What the top screen last got from psr_gpu_end, so an unchanged image is
 * not transferred twice. Anything else that writes the top screen forgets it. */
static const C3D_RenderTarget* shown_surface;
static uint32_t shown_seq,shown_flags;
static bool shown_valid;
static unsigned presents_skipped;
static void forget_shown(void) { shown_valid=false; }
/* The newest picture shown (draw_seq) and when. An older picture right after
 * a newer one is not shown, unless 100 ms have passed. */
static uint32_t shown_newest_seq;
static uint64_t shown_newest_ms;
/* The 3D present guard (psr_gpu_end): cover_seq of the picture on screen
 * when the task that drew it also began it with a full-screen clear or
 * backdrop, else 0 (a black or CPU picture, or one never covered). */
static uint32_t shown_cover_seq;
/* The last present decisions, written next to the L+X screenshot
 * (presentaciones-NNN.txt) to see what a flicker put on the screen. */
enum { PRESENT_LOG=512 };
static struct {
    uint32_t frame,serial,vi,out,right,draw_seq,cover_seq,shown_cover; uint16_t flags;
} present_log[PRESENT_LOG];
static unsigned present_log_next;
/* Set for display tasks completed at submit (psr_rsp.c): VI already names a
 * buffer the renderer has not reached, so the image drawn now is shown. */
static bool present_latest;
static bool display_presented;
/* GB Tower: the top screen shows RDRAM written by the CPU and RSP. */
static bool gbtower_on;
static unsigned gbtower_margin_clears; /* both swap buffers need their black margins once */
static uint64_t last_gpu_present;
/* Count top-screen transfers, never internal GPU drawing passes. The GPU
 * completion hook and CPU framebuffer paths each have a single writer. */
static volatile unsigned gpu_presents;
static unsigned cpu_presents; /* Legacy render serial used by internal caches. */
static unsigned framebuffer_presents;
void psr_gpu_present_latest(bool latest) { present_latest=latest; }
/* Rendered frames left before a graphics task may be skipped again after an
 * offscreen image was drawn: the game reads those back from RDRAM. */
static unsigned offscreen_recent;
/* Phase timers are SVCs too: fence, texture hash/upload and state changes
 * run hundreds of times a frame. Only frames that print PICA perf pay. */
static bool phase_timing;
/* Profiling build (PS2_GAME_PROF): the per-phase timers (uploads, fences,
 * hashes) run on every task, so a slow one can say where its time went
 * (SLOW task in gfx.log); the per-draw ones stay on perf frames only. */
#ifdef PS2_GAME_PROF
static const bool coarse_timing=true;
#else
static const bool coarse_timing=false;
#endif
static inline uint64_t phase_tick(void) { return phase_timing||coarse_timing?svcGetSystemTick():0; }
/* Linear scratch for the display transfer out of a render target. */
static uint32_t* readback;
static unsigned readback_capacity;
static uint64_t frame_started_ms;
static unsigned frame_draws,frame_fences,frame_uploads,frame_hits,frame_number,draw_frame_number;
/* Phase timers in SYSCLOCK_ARM11 ticks, taken around whole phases, never
 * per triangle. */
#define PSR_TICKS_PER_US (SYSCLOCK_ARM11/1000000ULL)
static uint64_t frame_start_ticks,t_fence,t_upload,t_hash;
/* Exact per-frame totals on perf frames (phase_timing): C3D_DrawArrays,
 * program_batch, texture() and all of psr_gpu_triangle. */
static uint64_t t_drawcall,t_program,t_texfn,t_trifn;
static unsigned n_program,n_texfn;
/* Inside t_upload: C3D_TexInit, the texel decode, wrap + flush + index. */
static uint64_t t_upinit,t_updecode,t_upflush;
/* Inside t_updecode: the texel decode itself and the mipmap levels. */
static uint64_t t_uppure,t_upmip,t_upbleed; /* t_upbleed: bleed_edge_colors, inside t_updecode */
/* C3D_FrameBegin (waits for the previous frame) and C3D_FrameEnd. */
static uint64_t t_begin,t_end;
/* PICA perf is logged every 60th drawn frame and when psr_gfx.c asks for
 * it (a frame that took over 30 ms to execute). Per-triangle phases now
 * live in psr_prof.h. */
static bool perf_due,perf_requested;
/* A perf frame times every command and primitive: 40-54 ms against 12-16 for
 * an ordinary menu task on the console, a dropped frame each time. One in 600
 * (20 s at 30 fps) instead of one in 60. */
enum { PERF_EVERY=600 };
bool psr_gpu_perf_due(void) { return perf_due; }
void psr_gpu_perf_log_request(void) { perf_requested=true; }
static unsigned frame_batches;
/* Consecutive triangles that need identical PICA state are recorded as
 * one C3D_DrawArrays. Display lists submit whole meshes a triangle at a
 * time, so the per-draw state flush dominated frame time. */
typedef struct {
    const Texture *tex0,*tex1;
    uint32_t other_h,other_l,combine_h,combine_l;
    uint32_t primitive,environment,blend,geometry_z,prim_lod;
    uint8_t rect,texture,composed,pad;
    uint32_t fog;
    uint8_t camera; /* PsrDrawState.camera: batches split per camera */
    uint8_t intensity; /* 1 an I texture, 2 an IA one on a 2-cycle triangle: their own blend (intensity_replace, ia_replace) */
} DrawKey;
static DrawKey batch_key;
static unsigned batch_first,batch_count;
static bool batch_open;
/* The PICA combiner, depth, alpha test and blend currently programmed are
 * batch_key's (everything but its texture pointers). Cleared by anything else
 * that programs them: restore() and the FPS overlay. */
static bool state_programmed;
/* ---- Deferred frames: CPU/GPU overlap (video.cfg overlap=1) ----------------
 * A deferred task is interpreted with no frame open, so the CPU works while
 * the PICA draws the previous task. Target switches, clears, the projection
 * and each batch are recorded; psr_gpu_end opens the frame and replays them.
 * Anything that needs the PICA idle mid task (fence(), readbacks) promotes
 * the task: the record is replayed and the rest runs immediately. */
typedef enum { OP_DRAW_ON, OP_CLEAR, OP_PROJECTION, OP_BATCH, OP_SCISSOR } OpKind;
/* Everything the batch state code reads out of the draw state. */
typedef struct {
    uint32_t geometry,other_h,other_l,combine_h,combine_l,primitive,environment,blend,fog,width;
    float prim_lod; bool texture;
} BatchState;
typedef struct {
    C3D_Mtx projection; /* first: C3D_Mtx is 16-byte aligned */
    union {
        Target* target;
        struct { C3D_RenderTarget* rt; uint32_t bits,color,depth; } clear;
        struct { DrawKey key; BatchState st; Texture *tex0,*tex1; unsigned first,count; } batch;
    } u;
    uint8_t kind,rect;
} Op;
enum { MAX_OPS=1536 };
static Op* ops; /* heap, psr_gpu_init */
static unsigned nops,open_op;
static bool deferred,defer_request,overlap_enabled,ending;
static Target* record_start_active;
static unsigned stat_deferred,stat_immediate,stat_ineligible,stat_promoted,stat_ops_max;
static uint64_t t_replay,t_replay_sum;
void psr_gpu_set_overlap(bool on) { overlap_enabled=on; }
bool psr_gpu_overlap(void) { return overlap_enabled; }
void psr_gpu_defer_next(void) { defer_request=true; }
static void promote(void);
static void fence(void);
static void gpu_idle(void);
static void after_idle(void);
static void restore(void);
static bool convert_release_vram(void);
static void frame_hi_release(void);
static void program_batch(const DrawKey* k,const PsrDrawState* d,bool rect,Texture* tex0,Texture* tex1);
/* program_batch's depth offset for coplanar layers: 16 steps of the 16-bit
 * depth buffer, a quarter of a world unit at a battle Pokemon's distance
 * (w ~150 with the near plane at ~20) and two at w ~400. */
#define DEPTH_COPLANAR_BIAS (16.0f/65536.0f)
/* The next op, or NULL once the record is full -- the task has then been
 * promoted and the caller does the work itself. */
static Op* record(unsigned kind) {
    if(nops==MAX_OPS) { promote(); return NULL; }
    Op* o=&ops[nops++]; o->kind=(uint8_t)kind;
    if(nops>stat_ops_max) stat_ops_max=nops;
    return o;
}
/* ---- Re-projection (interp60=1 with overlap=1) ------------------------------
 * A deferred task is replayed twice at its end: into its display image, and
 * into between_target with each camera's batches moved by that camera's
 * matrix (psr_gfx.c) -- the in-between picture, for the CPU cost of one
 * interpretation. The in-between picture is presented at once and the tick's
 * own picture a refresh later (present_pending, from psr_gpu_service while
 * the next task is interpreted). */
static bool reproject_request,reproject_frame;
static float reproj_rowm[9][16]; /* row-vector order, psr_gfx.c */
static bool reproj_set[9];
static unsigned reproj_count;
static Target* record_display; /* the one display image a re-projected task draws */
static Target between_target;
static unsigned between_unused,between_retry;
enum { PENDING_NONE, PENDING_QUEUED, PENDING_READY };
static volatile unsigned pending_state;
static Target* pending_tick;
static uint32_t pending_flags;
static unsigned stat_reprojected,stat_tick_served,stat_tick_forced,stat_rp_promoted,stat_rp_display,stat_rp_nocam;
void psr_gpu_reproject_next(void) { reproject_request=true; }
static bool reproject_unsafe;
static unsigned stat_rp_unsafe;
void psr_gpu_reproject_unsafe(void) { if(reproject_frame) reproject_unsafe=true; }
/* The camera moved past the margin kept outside the screen (or cut without
 * being taken for a cut): the in-between picture would show what the tick
 * cut off -- Surf's uncovered strip, Dig's half-turned shot. */
static bool reproject_exposed;
static unsigned stat_rp_exposed;
void psr_gpu_reproject_exposed(void) { if(reproject_frame) reproject_exposed=true; }
void psr_gpu_set_reprojection(unsigned camera,const float m[16]) {
    if(!reproject_frame||!camera||camera>8u) return;
    memcpy(reproj_rowm[camera],m,64);
    if(!reproj_set[camera]) ++reproj_count;
    reproj_set[camera]=true;
}
static void present_pending(bool must);
void psr_gpu_service(void) { const uint8_t saved=psr_phase_set(PSR_PH_SERVICE); present_pending(false); psr_phase=saved; }
static void gpu_clear(C3D_RenderTarget* rt,C3D_ClearBits bits,u32 color,u32 depth) {
    if(deferred) {
        Op* o=record(OP_CLEAR);
        if(o) { o->u.clear.rt=rt; o->u.clear.bits=bits; o->u.clear.color=color; o->u.clear.depth=depth; return; }
    }
    rt_clear(rt,bits,color,depth);
}
/* A re-projected 4:3 frame keeps geometry past the picture's sides; the
 * scissor holds it to the middle 320 of 400 columns. Citro3D keeps the
 * scissor across surfaces, so every other one gets it switched off. */
static bool letterbox_scissor;
/* The frame was begun with that margin. Outlives reproject_frame: the
 * geometry is already past the sides. */
static bool margin_frame;
/* Overscan: a TV hid the picture's outer columns, and some screens leave
 * gaps there (the Golbat minigame's background strips meet with an empty
 * column at x 13 and stop at 312). While on, a 320-wide display image keeps
 * OVERSCAN guest columns on each side out of the 3D scene. Full-screen 2D
 * primitives still cover them (psr_gpu_full_screen): the game's own clear
 * at the start of each frame paints them its clear colour, and the white
 * fades into and out of the minigame reach the edges. main_3ds.c turns it
 * on only in that game. */
static volatile bool overscan_enabled;
void psr_gpu_set_overscan(bool on) { overscan_enabled=on; }
enum { OVERSCAN=16 };
static bool scissor_open; /* a full-screen fill is being drawn */
static bool overscan_on(const Target* t) { return overscan_enabled&&t&&!t->offscreen&&t->width==320u; }
static void set_letterbox_scissor(const Target* t) {
    const bool display=t&&!t->offscreen;
    unsigned lo=0,hi=400; /* screen columns kept on the 400 axis */
    if(margin_frame&&!stretch_applied&&display&&t->width==320u) { lo=40; hi=360; }
    if(overscan_on(t)&&!scissor_open) {
        /* FULL maps 320 guest columns onto 400, 4:3 onto the middle 320. */
        const unsigned cut=stretch_applied?OVERSCAN*5u/4u:OVERSCAN;
        lo=(stretch_applied?0u:40u)+cut; hi=(stretch_applied?400u:360u)-cut;
    }
    const bool want=lo>0u||hi<400u;
    /* Every time: C3D_FrameDrawOn resets the scissor with the viewport. */
    if(want) C3D_SetScissor(GPU_SCISSOR_NORMAL,0,lo,240,hi);
    else if(letterbox_scissor) C3D_SetScissor(GPU_SCISSOR_DISABLE,0,0,0,0);
    letterbox_scissor=want;
}
static void flush_batch(void);
/* psr_gfx.c, around a flat primitive covering the whole colour image. */
void psr_gpu_full_screen(bool on) {
    if(on==scissor_open) return;
    if(!overscan_on(active)) { scissor_open=on; return; }
    flush_batch();
    scissor_open=on;
    if(deferred) { Op* o=record(OP_SCISSOR); if(o) { o->rect=on; return; } }
    set_letterbox_scissor(active);
}
/* Selects the active image's surface. */
static void bind_active(void) {
    if(!active||!active->target) return;
    if(deferred) {
        if(reproject_frame) {
            if(active->offscreen) reproject_frame=false;
            else if(!record_display) record_display=active;
            else if(record_display!=active) reproject_frame=false;
        }
        Op* o=record(OP_DRAW_ON); if(o) { o->u.target=active; return; }
    }
    C3D_FrameDrawOn(active->target);
    set_letterbox_scissor(active);
}
static void flush_batch(void) {
    if(!batch_open) return;
    if(deferred) { batch_open=false; ops[open_op].u.batch.count=batch_count; batch_count=0; return; }
    batch_open=false;
    if(batch_count) {
        const uint64_t draw_started=phase_timing?svcGetSystemTick():0;
        C3D_DrawArrays(GPU_TRIANGLES,batch_first,batch_count); ++draws_since_split;
        if(phase_timing) t_drawcall+=svcGetSystemTick()-draw_started;
        ++frame_batches; ++psr_prof.drawarrays;
        if(stereo_fanout&&active&&!active->offscreen&&active->width==320u&&stereo_target.target) {
            /* The two eyes consume the same vertices, textures and GPU state.
             * Only the perspective batch's vertex shader shifts the right
             * eye. A single guest display-list interpretation feeds both. */
            if(stereo_target.drawn&&stereo_target.address!=active->address) {
                C3D_RenderTargetClear(stereo_target.target,C3D_CLEAR_ALL,0x000000ff,0);
                stereo_target.drawn=false;
            }
            stereo_target.address=active->address;
            stereo_target.width=active->width; stereo_target.height=active->height;
            stereo_target.size=active->size; stereo_target.used=true;
            C3D_FrameDrawOn(stereo_target.target);
            if(batch_key.pad) {
                /* K: the far-distance separation. The scene comes out of the
                 * screen by at most a fifth of it; text and panels sit just in
                 * front of that. Flat layers move by whole pixels, which keeps
                 * the left eye's triangle coverage exactly. */
                const float proj_x=(stretch_applied?-401.0f/400.0f:-0.8f);
                const float k=proj_x*STEREO_SPAN*stereo_slider;
                #define FLAT_K(factor) (roundf(k*(factor)*200.0f)/200.0f/(factor))
                if(batch_key.pad==1u)      /* the scene, by depth; pop-out capped */
                    C3D_FVUnifSet(GPU_VERTEX_SHADER,eye_uniform,0.1f,0.0f,stereo_convergence,k);
                else if(batch_key.pad==4u) /* 3D laid over 2D panels: in front of them, flat */
                    C3D_FVUnifSet(GPU_VERTEX_SHADER,eye_uniform,0.22f,0.0f,1.0e9f,FLAT_K(-0.22f));
                else if(batch_key.pad==2u) /* a full-screen 2D backdrop under the scene: far */
                    C3D_FVUnifSet(GPU_VERTEX_SHADER,eye_uniform,1.0f,0.0f,0.15f,FLAT_K(0.85f));
                else if(batch_key.pad==5u) /* 2D over the 3D scene: ~3 px out, clear of the scene's 1 px cap */
                    C3D_FVUnifSet(GPU_VERTEX_SHADER,eye_uniform,1.0f,0.0f,1.30f,FLAT_K(-0.30f));
                else                       /* text, icons and panels: just in front */
                    C3D_FVUnifSet(GPU_VERTEX_SHADER,eye_uniform,1.0f,0.0f,1.12f,FLAT_K(-0.12f));
                #undef FLAT_K
            }
            C3D_DrawArrays(GPU_TRIANGLES,batch_first,batch_count); ++draws_since_split;
            ++frame_batches; ++psr_prof.drawarrays;
            C3D_FVUnifSet(GPU_VERTEX_SHADER,eye_uniform,0.0f,0.0f,0.0f,0.0f);
            C3D_FrameDrawOn(active->target); set_letterbox_scissor(active);
            stereo_target.drawn=true; stereo_target.draw_serial=gpu_task_serial;
        }
    }
    batch_count=0;
}

/* Texture data written since the last submission, flushed as one range
 * before the command list goes to the GPU. The span is capped so it never
 * covers the ROM cache in the same linear heap. */
enum { FLUSH_SPAN_MAX=2u*1024u*1024u };
static uintptr_t flush_lo=UINTPTR_MAX,flush_hi;
static void flush_texture_writes(void) {
    if(flush_hi<=flush_lo) return;
    const uint64_t started=phase_tick();
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)flush_lo,(u32)(flush_hi-flush_lo));
    flush_lo=UINTPTR_MAX; flush_hi=0;
    t_upflush+=phase_tick()-started;
}
/* rt_clear: submit the open command list first, so the GX queue runs the
 * draws before the fill (C3D_FrameSplit), with what they read flushed. */
static void fill_after_queued_draws(void) {
    flush_texture_writes();
    if(nvertices>segment_lo)
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)(vertices+segment_lo),(nvertices-segment_lo)*sizeof(*vertices));
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    draws_since_split=0; ++splits_this_frame;
}
static void note_texture_write(const void* data,size_t size) {
    const uintptr_t lo=(uintptr_t)data,hi=lo+size;
    const uintptr_t new_lo=lo<flush_lo?lo:flush_lo,new_hi=hi>flush_hi?hi:flush_hi;
    if(flush_hi>flush_lo&&new_hi-new_lo>FLUSH_SPAN_MAX) flush_texture_writes();
    if(lo<flush_lo) flush_lo=lo;
    if(hi>flush_hi) flush_hi=hi;
}
/* fence(), with `between` run outside the frame, where render targets may
 * be deleted (ensure_depth). */
static void fence_with(void (*between)(void));
const char* volatile psr_gpu_phase="idle";
static void fence(void) { fence_with(NULL); }
static void fence_with_impl(void (*between)(void));
static void fence_with(void (*between)(void)) {
    const uint8_t saved=psr_phase_set(PSR_PH_FENCE);
    fence_with_impl(between);
    psr_phase=saved;
}
static void fence_with_impl(void (*between)(void)) {
    const char* const was=psr_gpu_phase; psr_gpu_phase="fence";
    promote();
    /* The pending batch's vertices are still live in `vertices`; record its
     * draw before the frame that owns them ends. */
    flush_batch();
    ++frame_fences; ++psr_prof.fences;
    flush_texture_writes();
    uint64_t started=phase_tick();
    if(nvertices) svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)vertices,nvertices*sizeof(*vertices));
    /* Unlink both eyes: C3D_FrameEnd presents every linked target. */
    C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_LEFT,0);
    C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_RIGHT,0);
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
    if(between) between();
    /* Textures and vertices are flushed explicitly. GX_CMDLIST_FLUSH avoids
     * flushing the entire linear heap (including the 16 MiB ROM cache).
     * FrameBegin waits for Citro3D's previous queue completion, including
     * display transfer. No caller frees/reuses DMA data before this fence. */
    C3D_FrameBegin(0);
    state_programmed=false; /* A new command list: program it from scratch. */
    t_fence+=phase_tick()-started;
    nvertices=vertex_base=segment_lo=0; vertex_limit=MAX_VERTICES;
    bind_active();
    psr_gpu_phase=was;
}
/* Open-addressed key -> slot index (slot+1; 0 is empty). Eviction compacts
 * the array, so the table is rebuilt rather than patched. */
static uint16_t* texture_slots; /* heap, psr_gpu_init */
static unsigned slot_of(uint64_t key) {
    return (unsigned)((key ^ (key>>32)) & (TEXTURE_SLOTS-1));
}
static void index_texture(unsigned entry) {
    unsigned slot=slot_of(textures[entry].key);
    while(texture_slots[slot]) slot=(slot+1)&(TEXTURE_SLOTS-1);
    texture_slots[slot]=(uint16_t)(entry+1);
}
static void reindex_textures(void) {
    if(texture_slots) memset(texture_slots,0,TEXTURE_SLOTS*sizeof(*texture_slots));
    for(unsigned i=0;i<ntextures;++i) index_texture(i);
}
static Texture* find_texture(uint64_t key) {
    unsigned slot=slot_of(key);
    for(unsigned probe=0;probe<TEXTURE_SLOTS;++probe) {
        uint16_t entry=texture_slots[(slot+probe)&(TEXTURE_SLOTS-1)];
        if(!entry) return NULL;
        if(!textures[entry-1].native_model&&textures[entry-1].key==key) return &textures[entry-1];
    }
    return NULL;
}
/* Bumped whenever cached Texture pointers can move or die (eviction compacts
 * the array, clear deletes it); a memoized pointer from another generation
 * is looked up again. */
static uint32_t texture_generation;
/* ---- Texture atlas ----------------------------------------------------------
 * Menus draw text and icons as one textured rectangle per glyph, each with its
 * own small texture: one C3D_DrawArrays and a texture switch per rectangle
 * (~5 us each on the console, ~365 a frame in the main menu). Small clamped
 * textures without mipmaps share one 512x512 texture instead, so a run of
 * rectangles drawn with the same state is one batch. Cells are tile-aligned
 * with an 8-texel border repeating the edge texels: what CLAMP_TO_EDGE did at
 * the allocation edge, also under the filter. Rows of cells of one height
 * (bands) are taken from the top as needed and filled left to right, a freed
 * cell reused by the next one of its width; a full atlas is emptied at once
 * after a fence. psr_gpu_set_atlas(false) (sin-atlas.txt) keeps every texture
 * apart. */
enum { ATLAS_W=512u, ATLAS_H=512u, ATLAS_BORDER=8u, ATLAS_BANDS=64u, ATLAS_MAX_W=128u, ATLAS_MAX_H=64u };
enum { ATLAS_FREE=32u };
typedef struct { uint16_t y,ch,next,nfree; uint16_t free_x[ATLAS_FREE],free_w[ATLAS_FREE]; } AtlasBand;
static AtlasBand atlas_bands[ATLAS_BANDS];
static unsigned atlas_nbands,atlas_top;
static C3D_Tex atlas_tex; static bool atlas_failed;
static Texture atlas_texture; /* the shared texture as batch keys and binds see it */
static volatile bool atlas_enabled=true;
void psr_gpu_set_atlas(bool on) { atlas_enabled=on; }
/* Texto nítido (psr_text_prescale); texto-suave.txt lo desactiva. */
static volatile bool prescale_enabled=true;
void psr_gpu_set_text_prescale(bool on) { prescale_enabled=on; }
static void atlas_free(const Texture* t) {
    if(t->atlas_band>=atlas_nbands) return;
    AtlasBand* band=&atlas_bands[t->atlas_band];
    /* A full list just leaves the cell unused until the atlas is emptied. */
    if(band->nfree<ATLAS_FREE) { band->free_x[band->nfree]=t->atlas_x; band->free_w[band->nfree]=t->atlas_w; ++band->nfree; }
}
static void release_texture(Texture* t) {
    if(t->atlas) atlas_free(t);
    else C3D_TexDelete(&t->tex);
}
static void clear_textures(void) {
    ++texture_generation;
    for(unsigned i=0;i<ntextures;++i) { PSR_GPU_CACHE_EVICT(textures[i].key); release_texture(&textures[i]); }
    atlas_nbands=atlas_top=0;
    ntextures=texture_bytes=0;
    if(texture_slots) memset(texture_slots,0,TEXTURE_SLOTS*sizeof(*texture_slots));
}
#include "psr_gpu_cache.h"
#include "psr_gpu_alloc.h"
static unsigned pot(unsigned v) { unsigned n=8; while(n<v) n*=2; return n; }

/* Two murmur3-style 32-bit lanes over whole words make the 64-bit key. */
static inline uint32_t rotl32(uint32_t x,unsigned r) { return (x<<r)|(x>>(32u-r)); }
static uint64_t hash(uint64_t h,const void* data,size_t n) {
    const uint8_t* p=data;
    uint32_t a=(uint32_t)h^(uint32_t)n,b=(uint32_t)(h>>32)^0x9E3779B9u;
    for(;n>=4;n-=4,p+=4) {
        uint32_t k; memcpy(&k,p,4);
        a=rotl32(a^(rotl32(k*0xcc9e2d51u,15)*0x1b873593u),13)*5u+0xe6546b64u;
        b=rotl32(b^(rotl32(k*0x85ebca6bu,17)*0xc2b2ae35u),11)*9u+0x7feb352du;
    }
    uint32_t tail=0x80u; for(size_t i=0;i<n;++i) tail=(tail<<8)|p[i];
    a^=rotl32(tail*0xcc9e2d51u,15)*0x1b873593u; b^=rotl32(tail*0x85ebca6bu,17)*0xc2b2ae35u;
    a^=a>>16; a*=0x85ebca6bu; a^=a>>13; a*=0xc2b2ae35u; a^=a>>16;
    b^=b>>15; b*=0x2c1b3c6du; b^=b>>12; b*=0x297a2d39u; b^=b>>15;
    return ((uint64_t)b<<32)|a;
}
/* hash() for texture contents: one xxHash32 round per word in two lanes,
 * then hash()'s mix. Only compared within a session. */
static inline uint32_t hash_round(uint32_t acc,uint32_t k) {
    acc+=k*0x85EBCA77u; acc=rotl32(acc,13); return acc*0x9E3779B1u;
}
static uint64_t hash_bulk(uint64_t h,const void* data,size_t n) {
    const uint8_t* p=data;
    uint32_t a=(uint32_t)h^0x165667B1u^(uint32_t)n,b=(uint32_t)(h>>32)^0x27D4EB2Fu;
    for(;n>=8;n-=8,p+=8) {
        uint32_t k0,k1; memcpy(&k0,p,4); memcpy(&k1,p+4,4);
        a=hash_round(a,k0); b=hash_round(b,k1);
    }
    return hash(((uint64_t)b<<32)|a,p,n);
}
/* Hashes a TMEM range that may wrap, the way psr_texture_pixel's & 4095
 * addressing does. */
static uint64_t hash_tmem(uint64_t h,const uint8_t* tmem,unsigned start,unsigned length) {
    if(length>=4096u) return hash_bulk(h,tmem,4096);
    start&=4095u;
    unsigned first=4096u-start; if(first>length) first=length;
    h=hash_bulk(h,tmem+start,first);
    if(length>first) h=hash_bulk(h,tmem,length-first);
    return h;
}
/* Only the bytes this tile can address: the span ends at the last row's
 * sampled bytes, rounded to a TMEM word for odd-row swapping. RGBA32 hashes
 * it in both 2 KiB halves; colour-indexed formats also hash the palette. */
typedef struct {
    PsrTile tile;
    uint64_t key;
    uint32_t content_serial,mode,hd_tag;
    /* The address the tile was loaded from when this key was taken: part of
     * its identity, not just the descriptor and TMEM page serials. */
    uint32_t source;
    bool valid;
    /* The bytes the key covers (tile_content_hash). */
    unsigned span_start,span_length; bool span_full,span_palette;
    /* RGBA32: the span is within each 2 KiB half (low and high bytes). */
    bool span_rgba32;
    /* The key of the span's TMEM bytes alone, before the palette. */
    uint64_t tmem_key;
    /* The texture that key found, while texture_generation is unchanged. */
    Texture* tex; uint32_t tex_generation;
} TileKeyMemo;
static TileKeyMemo tile_keys[8];
static uint64_t tile_content_hash(const PsrDrawState* d,const PsrTile* t,TileKeyMemo* span) {
    unsigned w,h; psr_texture_extent(t,&w,&h);
    span->span_palette=false; span->span_rgba32=false; span->span_start=0; span->span_length=4096u;
    const unsigned length=psr_texture_span_bytes(t,w,h);
    if(t->fmt==0u&&t->size==3u) {
        /* A texel's bytes 0-1 sit at (tmem*8 + row*stride + 2*x) & 2047, ^4 on
         * odd rows, and bytes 2-3 at the same offset in the high half. */
        span->span_full=length>=2048u;
        if(span->span_full) return hash_bulk(UINT64_C(14695981039346656037),d->tmem,4096);
        const unsigned start=((unsigned)t->tmem*8u)&2047u,first=2048u-start<length?2048u-start:length;
        span->span_rgba32=true; span->span_start=start; span->span_length=length;
        uint64_t key=hash_bulk(UINT64_C(14695981039346656037),d->tmem+start,first);
        if(length>first) key=hash_bulk(key,d->tmem,length-first);
        key=hash_bulk(key,d->tmem+2048u+start,first);
        if(length>first) key=hash_bulk(key,d->tmem+2048u,length-first);
        return key;
    }
    span->span_full=length>=4096u; span->span_start=((unsigned)t->tmem*8u)&4095u; span->span_length=length;
    uint64_t key=hash_tmem(UINT64_C(14695981039346656037),d->tmem,(unsigned)t->tmem*8u,length);
    span->tmem_key=key;
    if(t->fmt==2u) { span->span_palette=true; key=hash_bulk(key,d->palette,512); }
    return key;
}
/* Nothing the memoized key covers changed after the serial it was taken at. */
static bool tile_span_unchanged(const PsrDrawState* d,const TileKeyMemo* m) {
    const uint32_t since=m->content_serial;
    if(m->span_palette&&d->palette_serial>since) return false;
    unsigned first=0,pages=64;
    if(!m->span_full) { first=m->span_start>>6; pages=((m->span_start&63u)+m->span_length+63u)>>6; if(pages>64u) pages=64u; }
    if(m->span_rgba32) {
        for(unsigned i=0;i<pages&&i<32u;++i) {
            const unsigned page=(first+i)&31u;
            if(d->tmem_page_serial[page]>since||d->tmem_page_serial[page+32u]>since) return false;
        }
        return true;
    }
    for(unsigned i=0;i<pages;++i) if(d->tmem_page_serial[(first+i)&63u]>since) return false;
    return true;
}
static unsigned hd_tags,hd_copies,hd_misses,hd_textured;
/* RDP tile shift: 0-10 shift the coordinate right, 11-15 shift it left by
 * 16 - n (psr_gfx.c's shift_coord uses the same table). */
static float tile_shift_scale(unsigned shift) {
    static const float scale[16]={1.0f,0.5f,0.25f,0.125f,0.0625f,0.03125f,0.015625f,0.0078125f,
        0.00390625f,0.001953125f,0.0009765625f,32.0f,16.0f,8.0f,4.0f,2.0f};
    return scale[shift&15u];
}
/* psr_hdbg.h: a 32x32 RGBA8 region into the Morton, bottom-up upload layout. */
static void hd_fill(uint32_t* pixels,const uint8_t* rgba) {
    /* Morton order computed once per texel position, not per upload. */
    static uint16_t order[32u*32u]; static bool ready;
    if(!ready) {
        for(unsigned y=0;y<32u;++y) for(unsigned x=0;x<32u;++x) order[y*32u+x]=(uint16_t)psr_morton(x,31u-y,32u);
        ready=true;
    }
    for(unsigned i=0;i<32u*32u;++i) {
        const uint8_t* p=rgba+i*4u;
        pixels[order[i]]=((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
    }
}
/* Mipmaps, box-filtered on the CPU. 640x480 menus are shown at 400x240, and
 * without smaller levels the bilinear filter skips texels. Colours are
 * weighted by alpha, since transparent texels hold black. Opaque quads
 * average with shifts; the rest use a 16.16 reciprocal (no hardware divide).
 * plain: average colour and alpha alike, for draws that ignore texel alpha. */
static uint32_t box4(uint32_t a,uint32_t b,uint32_t c,uint32_t d,bool plain) {
    if(plain||(a&b&c&d&255u)==255u) {
        if(plain&&(a&b&c&d&255u)!=255u) {
            unsigned sum[4]={0,0,0,0};
            const uint32_t p[4]={a,b,c,d};
            for(unsigned i=0;i<4;++i) for(unsigned k=0;k<4;++k) sum[k]+=(p[i]>>(8u*k))&255u;
            return ((sum[3]+2u)>>2<<24)|((sum[2]+2u)>>2<<16)|((sum[1]+2u)>>2<<8)|((sum[0]+2u)>>2);
        }
        const uint32_t rb=((a>>8)&0x00FF00FFu)+((b>>8)&0x00FF00FFu)+((c>>8)&0x00FF00FFu)+((d>>8)&0x00FF00FFu)+0x00020002u;
        const uint32_t g=((a>>16)&255u)+((b>>16)&255u)+((c>>16)&255u)+((d>>16)&255u)+2u;
        return (((rb>>18)&255u)<<24)|((g>>2)<<16)|(((rb>>2)&255u)<<8)|255u;
    }
    static uint32_t recip[1021];
    if(!recip[1]) for(unsigned i=1;i<1021u;++i) recip[i]=(65536u+i/2u)/i;
    const uint32_t p[4]={a,b,c,d};
    unsigned wsum=0,r=0,g=0,bl=0;
    for(unsigned i=0;i<4;++i) {
        const unsigned al=p[i]&255u;
        wsum+=al; r+=(p[i]>>24)*al; g+=((p[i]>>16)&255u)*al; bl+=((p[i]>>8)&255u)*al;
    }
    if(!wsum) {
        for(unsigned i=0;i<4;++i) { r+=p[i]>>24; g+=(p[i]>>16)&255u; bl+=(p[i]>>8)&255u; }
        return ((r>>2)<<24)|((g>>2)<<16)|((bl>>2)<<8);
    }
    const uint32_t k=recip[wsum];
    uint32_t rr=(r*k)>>16,gg=(g*k)>>16,bb=(bl*k)>>16;
    if(rr>255u) rr=255u;
    if(gg>255u) gg=255u;
    if(bb>255u) bb=255u;
    return (rr<<24)|(gg<<16)|(bb<<8)|((wsum+2u)>>2);
}
/* psr_morton without its loop: the in-tile Z order from two 8-entry tables. */
static inline unsigned morton_fast(unsigned x,unsigned y,unsigned w) {
    static const uint8_t zx[8]={0,1,4,5,16,17,20,21};
    return (((y>>3)*(w>>3)+(x>>3))<<6)+zx[x&7u]+(zx[y&7u]<<1);
}
#include "psr_bleed.h"
/* Mipmaps only from 32 texels up. */
static bool wants_mipmaps(unsigned w,unsigned h) { return w>=32u&&h>=32u; }
/* Texto nítido (psr_text_prescale): una textura de pw x ph ya decodificada
 * (src, en el orden en mosaico de la PICA) a 2pw x 2ph en dst, cada texel
 * repetido en 2x2. Muestreada con filtro bilineal, la mezcla con el texel
 * vecino se reduce a la mitad del texel junto al borde. */
static uint32_t prescale_scratch[128u*64u];
/* Fuente de 640 redibujada (psr_font640.h): los glifos de 24x20 y 16x16 de los menús
 * de 640x480 se suben con el diseño hecho para la rejilla de 400x240. La
 * textura entera (con su relleno, como el recorte del decodificador). La
 * fila de almacenamiento Y es la fila ph-1-Y de la textura. */
#include "psr_font640.h"
/* Los menús de 640 con la fuente original del juego por defecto; la redibujada, con fuente-nitida.txt. */
static volatile bool font640_enabled=false;
void psr_gpu_set_font640(bool on) { font640_enabled=on; psr_gfx_set_glyph_redrawn(on); }
static void font640_fill(uint32_t* dst,unsigned pw,unsigned ph,const uint8_t* g,unsigned gw,unsigned gh) {
    for(unsigned Y=0;Y<ph;++Y) {
        const unsigned ty=ph-1u-Y<gh?ph-1u-Y:gh-1u;
        for(unsigned X=0;X<pw;++X) {
            const unsigned v=g[ty*gw+(X<gw?X:gw-1u)];
            dst[morton_fast(X,Y,pw)]=((v>>4)*17u)*0x01010100u+(v&15u)*17u;
        }
    }
}
static void prescale_expand(uint32_t* dst,const uint32_t* src,unsigned pw,unsigned ph) {
    const unsigned w2=2u*pw;
    for(unsigned y=0;y<2u*ph;++y)
        for(unsigned x=0;x<w2;++x) dst[morton_fast(x,y,w2)]=src[morton_fast(x>>1,y>>1,pw)];
}
/* Levels 1..maxLevel from level 0, in place. cx, rlast: level 0's
 * padding as psr_mip_level takes it (cx = width, rlast = -1: unknown). */
#define PSR_MIP_BOX box4
#include "psr_mip.h"
static void fill_mip_levels(C3D_Tex* tex,bool plain,unsigned cx,int rlast) {
    const unsigned w=tex->width;
    for(int level=1;level<=tex->maxLevel;++level) {
        const unsigned sw=w>>(level-1),sh=tex->height>>(level-1),dw=w>>level,dh=tex->height>>level;
        const uint32_t* src=C3D_Tex2DGetImagePtr(tex,level-1,NULL);
        uint32_t* dst=C3D_Tex2DGetImagePtr(tex,level,NULL);
        if(dw>=8u&&dh>=8u) { psr_mip_level(src,dst,sw,sh,cx,rlast,plain,&cx,&rlast); continue; }
        for(unsigned y=0;y<dh;++y) for(unsigned x=0;x<dw;++x)
            dst[morton_fast(x,y,dw)]=box4(src[morton_fast(2u*x,2u*y,sw)],src[morton_fast(2u*x+1u,2u*y,sw)],
                                          src[morton_fast(2u*x,2u*y+1u,sw)],src[morton_fast(2u*x+1u,2u*y+1u,sw)],plain);
    }
}
/* An entry allocated with levels fills them. */
static bool add_mipmaps(Texture* entry,bool plain,unsigned cx,int rlast) {
    const unsigned w=entry->tex.width,h=entry->tex.height;
    if(!wants_mipmaps(w,h)) return false;
    if(entry->tex.maxLevel>0) { fill_mip_levels(&entry->tex,plain,cx,rlast); return true; }
    C3D_Tex tex;
    if(!C3D_TexInitMipmap(&tex,w,h,GPU_RGBA8)) return false;
    memcpy(tex.data,entry->tex.data,entry->tex.size);
    tex.param=(tex.param&~(GPU_TEXTURE_WRAP_S(3)|GPU_TEXTURE_WRAP_T(3)))|
              (entry->tex.param&(GPU_TEXTURE_WRAP_S(3)|GPU_TEXTURE_WRAP_T(3)));
    fill_mip_levels(&tex,plain,cx,rlast);
    C3D_TexDelete(&entry->tex);
    entry->tex=tex;
    return true;
}
static unsigned composed_source(uint32_t address);
static uint32_t composed_clear;
static unsigned texture_total_bytes(const C3D_Tex* tex) {
    return C3D_TexCalcTotalSize(tex->size,tex->maxLevel);
}
/* Rows of a wide RGBA16 image drawn one rectangle per row (the Gallery's
 * Expand). Eight consecutive rows share one 1024x8 texture decoded from
 * RDRAM and checked once per task, grouped by floor(source / row bytes).
 * strip_row is the tile's row inside the texture. */
static unsigned strip_row;
static unsigned background_tile_tag;
static void decode_strip(uint32_t* px,const uint8_t* ram,uint32_t chunk,unsigned w,unsigned tw,unsigned composed,uint32_t clear) {
    const unsigned rb=w*2u;
    for(unsigned r=0;r<8u;++r) {
        uint32_t last=0;
        for(unsigned x=0;x<w;++x) {
            const uint32_t a=chunk+r*rb+x*2u;
            uint16_t p; memcpy(&p,ram+(a^2u),2);
            const unsigned r5=p>>11,g5=(p>>6)&31u,b5=(p>>1)&31u;
            last=((uint32_t)((r5<<3)|(r5>>2))<<24)|((uint32_t)((g5<<3)|(g5>>2))<<16)|
                 ((uint32_t)((b5<<3)|(b5>>2))<<8)|((p&1u)?255u:0u);
            if(composed!=PSR_COMPOSED_NONE) last=psr_composed_pixel_clear(last,composed==PSR_COMPOSED_MODEL,clear);
            px[morton_fast(x,7u-r,tw)]=last;
        }
        /* Clamped: the filter at the right edge reads the last texel. */
        for(unsigned x=w;x<tw;++x) px[morton_fast(x,7u-r,tw)]=last;
    }
}
static Texture* strip_texture(uint32_t source,unsigned w,unsigned composed,uint32_t clear,Texture** pinned) {
    const uint8_t* ram=psr_rdram();
    const unsigned rb=w*2u,row=(source/rb)&7u,tw=pot(w);
    const uint32_t chunk=source-row*rb;
    if(!ram||(source&1u)||chunk>PSR_RDRAM_SIZE||8u*rb>PSR_RDRAM_SIZE-chunk) return NULL;
    uint64_t key=hash(0x5354524950ull,&chunk,4); key=hash(key,&w,4); key=hash(key,&composed,4);
    if(clear) key=hash(key,&clear,4);
    Texture* e=find_texture(key);
    if(e&&e->strip_task==gpu_task_serial) {
        ++frame_hits; e->last_used=++texture_use_serial; strip_row=row; return e;
    }
    /* Validate a sample of the rows; a new picture changes nearly every word. */
    const uint64_t started=phase_tick();
    uint64_t content=0x524f5753ull;
    {
        const unsigned words=8u*rb/4u,step=words>=256u?words/256u:1u;
        for(unsigned i=0;i<words;i+=step) content=hash(content,ram+chunk+i*4u,4);
    }
    t_hash+=phase_tick()-started;
    if(e) {
        e->strip_task=gpu_task_serial;
        if(e->strip_hash!=content) {
            /* L,<chunk>,<task>: a strip whose RDRAM changed after decoding. */
            psr_rsp_timeline('L',chunk,gpu_task_serial);
            /* Draws queued earlier may still sample the old rows. Once per
             * task: a strip is rewritten on its first use in a task, so no
             * draw of this task has read it yet. The evolution scene's
             * 192-wide picture changes every frame, and a fence per strip
             * (~12 a frame) left the CPU waiting 35 ms a frame on the PICA. */
            static uint32_t fenced_task;
            if(fenced_task!=gpu_task_serial) { fence(); fenced_task=gpu_task_serial; }
            decode_strip(e->tex.data,ram,chunk,w,tw,composed,clear);
            note_texture_write(e->tex.data,texture_total_bytes(&e->tex));
            e->strip_hash=content; ++frame_uploads;
        } else ++frame_hits;
        e->last_used=++texture_use_serial; strip_row=row; return e;
    }
    const unsigned bytes=tw*8u*4u;
    if(ntextures==MAX_TEXTURES||texture_bytes+bytes>TEXTURE_BUDGET) {
        fence(); ++texture_generation;
        while(ntextures&&(ntextures>MAX_TEXTURES*3u/4u||texture_bytes+bytes>TEXTURE_BUDGET-1024u*1024u))
            if(!evict_lru_texture(pinned)) { reindex_textures(); return NULL; }
        reindex_textures();
    }
    const uint64_t upload_started=phase_tick();
    C3D_Tex allocation; bool mips=false;
    const bool allocated=init_cached_texture(&allocation,tw,8u,&mips,pinned);
    tex_diag.task=gpu_task_serial;tex_diag.frame=frame_number;tex_diag.ci=active?active->address:0u;
    psr_texdiag_alloc(&tex_diag,key,chunk,w,8u,tw,8u,0x80000000u,bytes,allocated,alloc_reclaimed,alloc_victims,alloc_attempts);
    if(!allocated) return NULL;
    Texture* entry=&textures[ntextures]; memset(entry,0,sizeof(*entry)); entry->tex=allocation;
    entry->w=w; entry->h=8u; entry->key=key; entry->bytes=bytes; entry->source=chunk;
    entry->inv_w=1.0f/(float)tw; entry->inv_h=1.0f/8.0f;
    entry->last_used=++texture_use_serial;
    entry->strip_task=gpu_task_serial; entry->strip_hash=content;
    C3D_TexSetWrap(&entry->tex,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    decode_strip(entry->tex.data,ram,chunk,w,tw,composed,clear);
    {
        static unsigned logged;
        if(logged++<8u) {
            const uint32_t* px=entry->tex.data;
            psr_log("PICA strip %08lX %ux8 row=%u texel(w/2,0)=%08lX",(unsigned long)chunk,w,row,
                    (unsigned long)px[morton_fast(w/2u,7u,tw)]);
        }
    }
    note_texture_write(entry->tex.data,texture_total_bytes(&entry->tex));
    index_texture(ntextures); ++ntextures;
    texture_bytes+=bytes; ++frame_uploads;
    t_upload+=phase_tick()-upload_started;
    strip_row=row;
    return entry;
}
/* Two stable buffers allocated before the ordinary texture cache can
 * fragment linear memory. Build the complete selected HD image before its
 * first draw. Reusing a slot fences all previous readers before overwrite. */
static Texture* background_override;
static Texture background_images[2];
static unsigned background_reserved_bytes;
static void background_reserve(void) {
    for(unsigned i=0;i<2u;++i) {
        Texture* e=&background_images[i];
        if(!C3D_TexInit(&e->tex,PSR_BG_TEX_W,PSR_BG_TEX_H,GPU_RGBA8)) {
            if(e->tex.data) C3D_TexDelete(&e->tex);
            memset(e,0,sizeof(*e)); continue;
        }
        e->w=640u; e->h=480u; e->hd=true;
        e->inv_w=1.0f/1024.0f; e->inv_h=1.0f/512.0f;
        e->bytes=texture_total_bytes(&e->tex);
        C3D_TexSetWrap(&e->tex,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
        background_reserved_bytes+=e->bytes;
    }
    psr_log("PICA HD reserve: slots=%u bytes=%u linear=%lu",
            (unsigned)(!!background_images[0].tex.data+!!background_images[1].tex.data),
            background_reserved_bytes,(unsigned long)linearSpaceFree());
}
static Texture* background_image(uint32_t tag) {
    if(!psr_bg_supported(tag)) return NULL;
    const unsigned id=(tag>>12)&0xfffu;
    const uint64_t key=UINT64_C(0x42474B4944530000)|id;
    Texture* e=NULL;
    for(unsigned i=0;i<2u;++i) {
        Texture* candidate=&background_images[i];
        if(!candidate->tex.data) continue;
        if(candidate->key==key) { candidate->last_used=++texture_use_serial; ++frame_hits; return candidate; }
        if(!e||candidate->last_used<e->last_used) e=candidate;
    }
    if(!e) return NULL;
    const uint64_t started=phase_tick();
    fence();
    e->key=0; /* Not visible until every pixel, including padding, is filled. */
    uint8_t rgba[32u*32u*4u];
    for(unsigned block=0;block<300u;++block) {
        if(!psr_hdbg_copy_baked(id,block,rgba)) return NULL;
        psr_bg_tile(e->tex.data,rgba,block);
    }
    psr_bg_pad(e->tex.data); note_texture_write(e->tex.data,e->bytes);
    e->key=key; e->last_used=++texture_use_serial; ++frame_uploads;
    t_upload+=phase_tick()-started;
    static unsigned logged;
    if(logged++<64u) psr_log("PICA HD first draw: id=%u blocks=300/300 bytes=%u ready=1 original=0",id,e->bytes);
    return e;
}
uint32_t psr_gpu_background_tag(uint32_t source) { return psr_hdbg_tag(psr_rdram(),source); }
bool psr_gpu_background_begin(uint32_t tag) {
    if(background_override||!psr_bg_supported(tag)||(tag&0xfffu)) return false;
    background_override=background_image(tag); strip_row=0;
    return background_override!=NULL;
}
void psr_gpu_background_end(void) { background_override=NULL; }
/* A 320x240 picture the game decoded into RDRAM (the minigame menus' JPEG
 * backgrounds): 300 contiguous 16x16 RGBA16 blocks, row-major 20 x 15, that
 * the list draws as 300 LoadBlocks and TexRects. One 512x256 RGBA8 texture
 * built from RDRAM, rebuilt only when the bytes change. */
static Texture rdram_background; static uint32_t rdram_background_base,rdram_background_hash; static bool rdram_background_failed;
static Texture* rdram_background_image(uint32_t base) {
    const uint8_t* ram=psr_rdram();
    if(!ram||base>PSR_RDRAM_SIZE-300u*512u||rdram_background_failed) return NULL;
    uint32_t hash=2166136261u;
    for(uint32_t o=0;o<300u*512u;o+=4u) { uint32_t w; memcpy(&w,ram+base+o,4); hash=(hash^w)*16777619u; }
    Texture* e=&rdram_background;
    if(!e->tex.data) {
        if(!C3D_TexInit(&e->tex,PSR_BG_TEX_W,PSR_BG_TEX_H,GPU_RGBA8)) { rdram_background_failed=true; return NULL; }
        e->w=320u; e->h=240u; e->inv_w=1.0f/(float)PSR_BG_TEX_W; e->inv_h=1.0f/(float)PSR_BG_TEX_H;
        e->bytes=texture_total_bytes(&e->tex);
        C3D_TexSetWrap(&e->tex,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
        rdram_background_hash=hash+1u;
    }
    if(hash!=rdram_background_hash||base!=rdram_background_base) {
        const uint64_t started=phase_tick();
        fence();
        uint32_t* pixels=(uint32_t*)e->tex.data;
        for(unsigned k=0;k<300u;++k) {
            const unsigned x0=(k%20u)*16u,y0=(k/20u)*16u;
            for(unsigned y=0;y<16u;++y) for(unsigned x=0;x<16u;++x) {
                const uint32_t a=base+k*512u+(y*16u+x)*2u;
                const uint16_t v=(uint16_t)((ram[(a^2u)+1u]<<8)|ram[a^2u]);
                const uint32_t r=((v>>11)&31u)*255u/31u,g=((v>>6)&31u)*255u/31u,b=((v>>1)&31u)*255u/31u;
                pixels[psr_bg_index(x0+x,255u-y0-y)]=(r<<24)|(g<<16)|(b<<8)|((v&1u)?255u:0u);
            }
        }
        psr_bg_pad(pixels); note_texture_write(e->tex.data,e->bytes);
        rdram_background_hash=hash; rdram_background_base=base; ++frame_uploads;
        t_upload+=phase_tick()-started;
    }
    e->last_used=++texture_use_serial;
    return e;
}
bool psr_gpu_rdram_background_begin(uint32_t base) {
    if(background_override) return false;
    background_override=rdram_background_image(base&0x1fffffffu); strip_row=0;
    return background_override!=NULL;
}

/* psr_prof.h: the phase sampler. */
volatile uint8_t psr_phase;
static const char* const phase_names[PSR_PH_COUNT]={
    "fuera","inicio","bucle","vtx","tri","matriz","dl","carga","tlut","estado_tex","rect","objetivo",
    "estado","cull","otros","draw","gpu_pre","gpu_tex","hash","subida","gpu_clave","gpu_lote",
    "gpu_vert","fence","sync","fin_tarea","gpu_end","vi","servicio"};
#ifdef PS2_GAME_PROF
static volatile uint32_t phase_counts[PSR_PH_COUNT];
static Thread phase_thread;
static void phase_worker(void* arg) {
    (void)arg;
    for(;;) {
        svcSleepThread(200000);
        const unsigned p=psr_phase;
        if(p<PSR_PH_COUNT) ++phase_counts[p];
    }
}
/* Core 1 takes threads only once main_3ds.c's prof_start has set the app's
 * time limit there, after psr_gpu_init: retried from each 2 s report. */
static void phase_start(void) {
    static unsigned tries;
    if(phase_thread||tries>=30u) return;
    ++tries;
    phase_thread=threadCreate(phase_worker,NULL,4096,0x21,1,true);
    if(phase_thread) psr_log("GFX fases: muestreo en el nucleo 1 cada 200 us (intento %u)",tries);
    else if(tries==30u) psr_log("GFX fases: muestreo no disponible");
}
/* One line per 2 s window: share of the samples per phase, largest first. */
static void phase_report(unsigned frame) {
    static uint32_t last[PSR_PH_COUNT];
    uint32_t n[PSR_PH_COUNT],total=0,busy=0;
    for(unsigned i=0;i<PSR_PH_COUNT;++i) { const uint32_t c=phase_counts[i]; n[i]=c-last[i]; last[i]=c; total+=n[i]; }
    if(!total) return;
    busy=total-n[PSR_PH_OUT];
    char line[700]; int len=snprintf(line,sizeof line,"GFX fases: frame=%u muestras=%lu ocupado=%.1f%% |",frame,(unsigned long)total,busy*100.0f/total);
    bool used[PSR_PH_COUNT]={0};
    for(unsigned k=0;k<PSR_PH_COUNT&&len>0&&(size_t)len<sizeof line;++k) {
        unsigned best=PSR_PH_COUNT;
        for(unsigned i=1;i<PSR_PH_COUNT;++i) if(!used[i]&&(best==PSR_PH_COUNT||n[i]>n[best])) best=i;
        if(best==PSR_PH_COUNT||!n[best]) break;
        used[best]=true;
        len+=snprintf(line+len,sizeof line-len," %s %.1f",phase_names[best],n[best]*100.0f/total);
    }
    psr_log("%s",line);
}
#endif
/* A read-only snapshot every two seconds. No allocation probes: free totals
 * are not the largest contiguous block, and probing would perturb the cache. */
extern u32 __ctru_heap,__ctru_heap_size,__ctru_linear_heap_size;
static void memory_texture_summary(unsigned task_us) {
    static uint64_t last_ms;
    static unsigned min_heap_free=~0u,min_linear_free=~0u,min_vram_free=~0u;
    ++tex_diag.tasks;tex_diag.sum_us+=task_us;
    if(task_us>tex_diag.max_us)tex_diag.max_us=task_us;
    if(task_us>33333u)++tex_diag.slow_tasks;
    tex_diag.uploads+=frame_uploads;tex_diag.batches+=frame_batches;tex_diag.fences+=frame_fences;
    const uint64_t now=osGetTime();
    if(last_ms&&now-last_ms<2000u)return;
    const uint64_t window_ms=last_ms?now-last_ms:0;last_ms=now;
#ifdef PS2_GAME_PROF
    phase_start();
    phase_report(frame_number);
#endif
    struct mallinfo info=mallinfo();
    const uintptr_t brk=(uintptr_t)sbrk(0);unsigned unclaimed,heap_free;
    const bool heap_valid=psr_heap_available((uintptr_t)__ctru_heap,__ctru_heap_size,brk,(unsigned)info.fordblks,&unclaimed,&heap_free);
    const unsigned linear_free=linearSpaceFree(),vram_free=vramSpaceFree();
    if(heap_valid&&heap_free<min_heap_free)min_heap_free=heap_free;
    if(linear_free<min_linear_free)min_linear_free=linear_free;
    if(vram_free<min_vram_free)min_vram_free=vram_free;
    psr_log("MEM diag: frame=%u task=%lu ci=%08lX width=%u heap_free_kib=%u heap_valid=%u linear_total_kib=%lu linear_free_kib=%u vram_free_kib=%u min_sample_heap_kib=%u min_sample_linear_kib=%u min_sample_vram_kib=%u cache_kib=%u hd_kib=%u readback_kib=%u",
        frame_number,(unsigned long)gpu_task_serial,active?(unsigned long)active->address:0ul,active?active->width:0u,
        heap_free/1024u,(unsigned)heap_valid,(unsigned long)(__ctru_linear_heap_size/1024u),linear_free/1024u,vram_free/1024u,
        min_heap_free==~0u?0u:min_heap_free/1024u,min_linear_free/1024u,min_vram_free/1024u,texture_bytes/1024u,background_reserved_bytes/1024u,readback_capacity*4u/1024u);
    psr_log("HEAP diag: frame=%u total_kib=%lu alloc_kib=%u arena_kib=%u reusable_kib=%u unclaimed_kib=%u valid=%u",
        frame_number,(unsigned long)(__ctru_heap_size/1024u),(unsigned)info.uordblks/1024u,(unsigned)info.arena/1024u,
        (unsigned)info.fordblks/1024u,unclaimed/1024u,(unsigned)heap_valid);
    psr_log("TEX diag: frame=%u window_ms=%lu tasks=%u avg_us=%lu max_us=%u over33ms=%u uploads=%u batches=%u fences=%u allocs=%u attempts=%u recovered=%u failures=%u evicted=%u reclaimed_kib=%u victims=%u history_replaced=%u",
        frame_number,(unsigned long)window_ms,tex_diag.tasks,(unsigned long)(tex_diag.sum_us/tex_diag.tasks),tex_diag.max_us,tex_diag.slow_tasks,
        tex_diag.uploads,tex_diag.batches,tex_diag.fences,tex_diag.allocs,tex_diag.attempts,tex_diag.recoveries,tex_diag.failures,tex_diag.evicts,
        tex_diag.reclaimed/1024u,tex_diag.victims,tex_diag.replacements);
    psr_log("READBACK diag: frame=%u events=%u images=%u us=%lu sync_us=%lu targets_us=%lu display_us=%lu begin_us=%lu",frame_number,readback_window_events,
        readback_window_images,(unsigned long)(readback_window_ticks/PSR_TICKS_PER_US),(unsigned long)(readback_window_sync/PSR_TICKS_PER_US),
        (unsigned long)(readback_window_targets/PSR_TICKS_PER_US),(unsigned long)(readback_window_display/PSR_TICKS_PER_US),
        (unsigned long)(readback_window_begin/PSR_TICKS_PER_US));
    psr_log("READBACK display: frame=%u copies=%u fence_us=%lu sync_us=%lu texture_us=%lu convert_us=%lu gpu_begin_us=%lu gpu_end_us=%lu gpu_wait_us=%lu gpu_copy_us=%lu polls=%u drawn=%u in_frame=%u draw_us=%lu",frame_number,readback_window_dcount,(unsigned long)(readback_window_dfence/PSR_TICKS_PER_US),
        (unsigned long)(readback_window_dsync/PSR_TICKS_PER_US),(unsigned long)(readback_window_dtex/PSR_TICKS_PER_US),
        (unsigned long)(readback_window_dconv/PSR_TICKS_PER_US),(unsigned long)(convert_t_begin/PSR_TICKS_PER_US),
        (unsigned long)(convert_t_end/PSR_TICKS_PER_US),(unsigned long)(convert_t_wait/PSR_TICKS_PER_US),
        (unsigned long)(convert_t_copy/PSR_TICKS_PER_US),convert_polls,
        frame_draw_count,frame_draw_inframe,(unsigned long)(frame_draw_ticks/PSR_TICKS_PER_US));
    convert_t_begin=convert_t_end=convert_t_wait=convert_t_copy=0; convert_polls=0; frame_draw_count=0; frame_draw_inframe=0; frame_draw_ticks=0;
    psr_log("FADE draws: frame=%u from_frame_texture=%u rdram_no_texture=%u rdram_other_image=%u rdram_redrawn=%u rdram_texel1=%u right_eye=%u copies_without_rdram=%u stale_rdram_reads=%u",
            frame_number,fade_draws[0],fade_draws[1],fade_draws[2],fade_draws[3],fade_draws[4],fade_draws[5],fade_skipped,fade_draws[6]);
    if(frame_hi_copies||frame_hi_cpu||frame_hi_draws)
        psr_log("!PICA 640x480 fades: frame=%u copies=%u in_frame=%u cpu_readbacks=%u draws=%u texture=%d failed=%d checked=%u",
                frame_number,frame_hi_copies,frame_hi_inframe,frame_hi_cpu,frame_hi_draws,frame_hi.tex.data!=NULL,
                (int)frame_hi_draw_failed,frame_hi_checked);
    frame_hi_copies=frame_hi_inframe=frame_hi_cpu=frame_hi_draws=0;
    fade_skipped=0;
    memset(fade_draws,0,sizeof(fade_draws));
    readback_window_dsync=readback_window_dtex=readback_window_dconv=readback_window_dfence=0; readback_window_dcount=0;
    readback_window_ticks=readback_window_sync=readback_window_targets=readback_window_begin=readback_window_display=0;
    readback_window_events=readback_window_images=0;
    bool shown[PSR_TEXDIAG_ITEMS]={0};
    for(unsigned n=0;n<4u;++n){
        unsigned best=PSR_TEXDIAG_ITEMS;uint32_t score=0;
        for(unsigned i=0;i<PSR_TEXDIAG_ITEMS;++i)if(!shown[i]){uint32_t s=psr_texdiag_score(&tex_diag.items[i]);if(s>score){score=s;best=i;}}
        if(best==PSR_TEXDIAG_ITEMS)break;
        shown[best]=true;const PsrTexDiagItem* e=&tex_diag.items[best];
        psr_log("TEX item: task=%u frame=%u ci=%08lX src=%08lX key=%08lX%08lX extent=%ux%u alloc=%ux%u flags=%08lX bytes=%u loads=%u reloads=%u evicts=%u recoveries=%u failures=%u reclaimed_kib=%u total_loads=%u",
            e->task,e->frame,(unsigned long)e->ci,(unsigned long)e->source,(unsigned long)(e->key>>32),(unsigned long)e->key,e->w,e->h,e->tw,e->th,(unsigned long)e->flags,e->bytes,
            e->loads,e->reloads,e->evicts,e->recoveries,e->failures,e->reclaimed/1024u,e->total_loads);
    }
    psr_texdiag_reset_window(&tex_diag);
}

/* psr_gfx.c: a LoadBlock from `source` is a block of a background with an HD
 * image, so its draw will show that image and need no TMEM (see there). */
bool psr_gpu_hd_block(uint32_t source) { return psr_hdbg_tag(psr_rdram(),source)!=0u; }
static Texture* texture_impl(const PsrDrawState* d,unsigned tile,Texture** pinned,bool rect);
static void slow_upload_note(unsigned tw,unsigned th,unsigned w,unsigned h,unsigned fmt,unsigned size,bool mips,bool composed,bool hd,uint64_t pure,uint64_t mip);
/* Stadium 2: a battle frame looks a texture up 3000-3500 times, almost every
 * time for the tile it just used; texture_impl's preamble (load scans, extent,
 * memo compare) cost ~2.7 us of it on the ARM11. The last result per tile index
 * is returned again while nothing it depends on changed: the tile, TMEM
 * contents (content_serial) and loads, the other modes, the target width,
 * rect, the texture cache generation, the task and the target. */
/* The rectangle being drawn keeps its texture coordinates within the
 * texture, give or take the atlas border (gpu_triangle_impl): it may use an
 * atlas cell. Stretched bars and banners clamp far past the edge. */
static bool atlas_uv_ok;
typedef struct {
    bool valid,rect,atlas_ok; Texture* tex; const Target* target;
    uint32_t content_serial,other_h,other_l,width,generation,task;
    unsigned strip_row,background_tag;
    PsrTile tile; struct { uint16_t dest,bytes; uint32_t source; } loads[8];
} TextureFast;
static TextureFast texture_fast[8];
#ifdef PS2_NATIVE_BATTLE
#include "psr_native_texture.inc"
#endif
static Texture* texture(const PsrDrawState* d,unsigned tile,Texture** pinned,bool rect) {
    psr_phase=PSR_PH_GPU_TEX;
#ifdef PS2_NATIVE_BATTLE
    if(ps2_native_texture_selection.model) {
        strip_row=0;background_tile_tag=0;return native_texture_cached(&ps2_native_texture_selection,pinned);
    }
#endif
    TextureFast* f=&texture_fast[tile&7u];
    /* Perf frames keep the fast path: without it they ran 24-36 ms against an
     * 11 ms average and their breakdown described no ordinary frame. */
    if(f->valid&&f->content_serial==d->content_serial&&f->generation==texture_generation&&
       f->task==gpu_task_serial&&f->target==active&&f->rect==rect&&f->atlas_ok==atlas_uv_ok&&f->other_h==d->other_h&&f->other_l==d->other_l&&
       f->width==d->width&&!memcmp(&f->tile,&d->tiles[tile&7u],sizeof(f->tile))&&!memcmp(f->loads,d->loads,sizeof(f->loads))) {
        strip_row=f->strip_row; background_tile_tag=f->background_tag;
        if(f->tex) { ++frame_hits; f->tex->last_used=++texture_use_serial; }
        return f->tex;
    }
    Texture* t;
    if(!phase_timing) t=texture_impl(d,tile,pinned,rect);
    else {
        const uint64_t started=svcGetSystemTick();
        t=texture_impl(d,tile,pinned,rect);
        t_texfn+=svcGetSystemTick()-started; ++n_texfn;
    }
    /* texture_impl may have applied deferred loads (content_serial) or evicted
     * (generation): key on the state after the call. */
    f->valid=t!=NULL; f->tex=t; f->target=active; f->rect=rect; f->atlas_ok=atlas_uv_ok;
    f->content_serial=d->content_serial; f->generation=texture_generation; f->task=gpu_task_serial;
    f->other_h=d->other_h; f->other_l=d->other_l; f->width=d->width;
    f->strip_row=strip_row; f->background_tag=background_tile_tag;
    memcpy(&f->tile,&d->tiles[tile&7u],sizeof(f->tile)); memcpy(f->loads,d->loads,sizeof(f->loads));
    return t;
}
/* A free cell of cw x ch texels (border included): its band and x, or false
 * when no band has room. */
static bool atlas_alloc(unsigned cw,unsigned ch,unsigned* band_out,unsigned* x_out) {
    for(unsigned b=0;b<atlas_nbands;++b) {
        AtlasBand* band=&atlas_bands[b];
        if(band->ch!=ch) continue;
        for(unsigned i=0;i<band->nfree;++i)
            if(band->free_w[i]==cw) {
                *band_out=b; *x_out=band->free_x[i];
                --band->nfree; band->free_x[i]=band->free_x[band->nfree]; band->free_w[i]=band->free_w[band->nfree];
                return true;
            }
        if(band->next+cw<=ATLAS_W) { *band_out=b; *x_out=band->next; band->next=(uint16_t)(band->next+cw); return true; }
    }
    if(atlas_nbands==ATLAS_BANDS||atlas_top+ch>ATLAS_H) return false;
    AtlasBand* band=&atlas_bands[atlas_nbands];
    band->y=(uint16_t)atlas_top; band->ch=(uint16_t)ch; band->next=(uint16_t)cw; band->nfree=0;
    atlas_top+=ch;
    *band_out=atlas_nbands++; *x_out=0;
    return true;
}
/* Every atlas entry out of the cache, after a fence: the atlas starts empty.
 * Compacts textures[] (pinned follows its entry). */
static void atlas_reset(Texture** pinned) {
    unsigned kept=0;
    for(unsigned i=0;i<ntextures;++i) {
        if(textures[i].atlas) {
#ifdef PSR_GPU_CACHE_EVICT
            PSR_GPU_CACHE_EVICT(textures[i].key);
#endif
            continue;
        }
        if(kept!=i) {
            textures[kept]=textures[i];
            if(pinned&&*pinned==&textures[i]) *pinned=&textures[kept];
        }
        ++kept;
    }
    ntextures=kept;
    atlas_nbands=atlas_top=0;
    ++texture_generation;
    reindex_textures();
    static unsigned logged;
    if(logged++<16u) psr_log("PICA atlas emptied (frame %u)",frame_number);
}
/* The texture as batch keys and binds see it: the atlas for its cells. */
static inline Texture* atlas_bind(Texture* t) { return t&&t->atlas?&atlas_texture:t; }
/* A small clamped texture decoded into an atlas cell; NULL to allocate it
 * apart (no room, or the atlas could not be made). */
static Texture* atlas_upload(const PsrDrawState* d,unsigned tile,uint64_t key,unsigned w,unsigned h,
                             unsigned pw,unsigned ph,uint32_t source,bool edge_bleed,bool prescale,const uint8_t* glyph,Texture** pinned) {
    if(atlas_failed) return NULL;
    { /* PS2BENCH_NOATLAS (bench): nothing into the atlas, for comparisons. */
      static int off=-1; if(off<0) off=getenv("PS2BENCH_NOATLAS")!=NULL; if(off) return NULL; }
    if(!atlas_texture.tex.data) {
        if(!C3D_TexInit(&atlas_texture.tex,ATLAS_W,ATLAS_H,GPU_RGBA8)) {
            atlas_failed=true; psr_log("PICA atlas: no memory for %ux%u",ATLAS_W,ATLAS_H); return NULL;
        }
        C3D_TexSetWrap(&atlas_texture.tex,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
        atlas_texture.w=ATLAS_W; atlas_texture.h=ATLAS_H;
        atlas_texture.inv_w=1.0f/(float)ATLAS_W; atlas_texture.inv_h=1.0f/(float)ATLAS_H;
    }
    /* A prescaled texture takes a cell of twice its size (k). */
    const unsigned k=prescale?2u:1u;
    const unsigned cw=k*pw+2u*ATLAS_BORDER,ch=k*ph+2u*ATLAS_BORDER;
    unsigned band,cx;
    if(!atlas_alloc(cw,ch,&band,&cx)) {
        /* Emptied at most once every 120 frames: a screen whose textures do
         * not fit ("Please Select") emptied it several times a frame, a fence
         * each. Until then new textures are allocated apart. */
        static uint32_t last_reset; static bool reset_once;
        if(reset_once&&frame_number-last_reset<120u) return NULL;
        /* The first texture of a two-texture draw stays put. */
        if(pinned&&*pinned&&(*pinned)->atlas) return NULL;
        fence(); atlas_reset(pinned);
        last_reset=frame_number; reset_once=true;
        if(!atlas_alloc(cw,ch,&band,&cx)) return NULL;
    }
    const uint64_t started=phase_tick();
    static uint32_t scratch[ATLAS_MAX_W*ATLAS_MAX_H];
    psr_decode_texture(d,tile,scratch,w,h,pw,ph,true,true,false,false);
    if(glyph) font640_fill(scratch,pw,ph,glyph,w,h);
    if(edge_bleed) { const uint64_t b0=phase_tick(); bleed_edge_colors(scratch,pw,ph); t_upbleed+=phase_tick()-b0; }
    const unsigned cy=atlas_bands[band].y;
    uint32_t* dst=atlas_texture.tex.data;
    for(unsigned y=0;y<ch;++y) {
        const unsigned ys=y<ATLAS_BORDER?0u:y-ATLAS_BORDER>=k*ph?ph-1u:(y-ATLAS_BORDER)/k;
        for(unsigned x=0;x<cw;++x) {
            const unsigned xs=x<ATLAS_BORDER?0u:x-ATLAS_BORDER>=k*pw?pw-1u:(x-ATLAS_BORDER)/k;
            dst[morton_fast(cx+x,cy+y,ATLAS_W)]=scratch[morton_fast(xs,ys,pw)];
        }
    }
    note_texture_write(dst+(size_t)(cy/8u)*(ATLAS_W/8u)*64u,(size_t)ch*ATLAS_W*4u);
    Texture* entry=&textures[ntextures]; memset(entry,0,sizeof(*entry));
    entry->tex=atlas_texture.tex; entry->key=key; entry->w=w; entry->h=h; entry->source=source;
    entry->atlas=true; entry->atlas_band=(uint8_t)band; entry->atlas_x=(uint16_t)cx; entry->atlas_w=(uint16_t)cw;
    entry->prescaled=prescale;
    /* Storage row Y holds t = 1 - Y/512 (texture row 0 is the top one). */
    entry->inv_w=(float)k/(float)ATLAS_W; entry->inv_h=(float)k/(float)ATLAS_H;
    entry->u_off=(float)(cx+ATLAS_BORDER)/(float)ATLAS_W;
    entry->v_off=(float)(ATLAS_H-cy-ATLAS_BORDER-k*ph)/(float)ATLAS_H;
    entry->last_used=++texture_use_serial;
    index_texture(ntextures); ++ntextures; ++frame_uploads;
    t_upload+=phase_tick()-started;
    {   /* PS2BENCH_ATLAS_CHECK (bench): every texel's centre, through the
         * cell's coordinates, reads the texel the texture alone held there. */
        static int check=-1; if(check<0) check=getenv("PS2BENCH_ATLAS_CHECK")!=NULL;
        static unsigned checked,bad;
        if(check) {
            for(unsigned y=0;y<ph;++y) for(unsigned x=0;x<pw;++x) {
                const float sc=((float)x+0.5f)*entry->inv_w+entry->u_off,tc=((float)y+0.5f)*entry->inv_h+entry->v_off;
                const unsigned X=(unsigned)(sc*(float)ATLAS_W),Y=(unsigned)((1.0f-tc)*(float)ATLAS_H);
                if(dst[morton_fast(X,Y,ATLAS_W)]!=scratch[morton_fast(x,ph-1u-y,pw)]) ++bad;
                ++checked;
            }
            fprintf(stderr,"atlas check: %u texels, %u wrong\n",checked,bad);
        }
    }
    return entry;
}
static Texture* texture_impl(const PsrDrawState* d,unsigned tile,Texture** pinned,bool rect) {
    const PsrTile* t=&d->tiles[tile];
    strip_row=0; background_tile_tag=0;
    /* Sampled from an image the RDP composed offscreen (see the alpha test in
     * psr_gpu_triangle); bit 0 of the key's mode. */
    unsigned composed=PSR_COMPOSED_NONE;
    if(psr_uses_composed_coverage(t)) {
        const unsigned dest=((unsigned)t->tmem*8u)&4095u;
        for(unsigned i=0;i<8u;++i)
            if(d->loads[i].bytes&&d->loads[i].dest==dest) { composed=composed_source(d->loads[i].source); break; }
        /* With CVG_X_ALPHA|ALPHA_CVG_SEL and IN*A_IN + MEM*A_MEM, a panel's
         * clear (0x0000) shows memory times memory coverage. Our targets
         * hold no coverage, so a depth-tested scene drawn in this task
         * stands in for it. */
        if(composed==PSR_COMPOSED_PANEL&&active&&gpu_task_serial&&active->depth_task==gpu_task_serial&&
           (d->other_l&0x3000u)==0x3000u&&(d->other_l>>16)==0x0055u)
            composed=PSR_COMPOSED_MODEL;
    }
    /* The image's non-black alpha-0 clear, if any (psr_composed_pixel_clear). */
    const uint32_t comp_clear=composed!=PSR_COMPOSED_NONE?composed_clear:0u;
    TileKeyMemo* memo=&tile_keys[tile&7u];
    uint64_t key;
    /* An RGBA16 block of a decoded background (psr_hdbg.h) has its own key,
     * so equal low-resolution blocks at different places stay apart. */
    uint32_t hd_tag=0;
    /* A 16x16 block with an HD image: drawn from the baked image, keyed by its
     * tag, and its TMEM -- possibly still a deferred load -- never read. */
    bool hd_block=false;
    if(t->fmt==0u&&t->size==2u) {
        ++hd_textured;
        const unsigned dest=((unsigned)t->tmem*8u)&4095u;
        for(unsigned i=0;i<8u;++i)
            if(d->loads[i].bytes&&d->loads[i].dest==dest) { hd_tag=psr_hdbg_tag(psr_rdram(),d->loads[i].source); break; }
        unsigned sw,sh; psr_texture_extent(t,&sw,&sh);
        /* Partial/transition lists sample the same ready HD image, so they
         * never expose the original while the full-run recognizer declines. */
        if(psr_bg_supported(hd_tag)&&sw==16u&&sh==16u&&t->cms==2u&&t->cmt==2u&&
           !t->masks&&!t->maskt) {
            Texture* image=background_image(hd_tag);
            if(image) { background_tile_tag=hd_tag; return image; }
        }
        hd_block=hd_tag&&sw==16u&&sh==16u;
        /* From 128 texels: the trade's evolution scene copies its 192-wide
         * model picture, composed offscreen, to the screen one row at a time
         * -- 158 rows uploaded one by one every frame, 11-15 fps. Narrower
         * rows only when the tile neither wraps nor starts inside the row
         * (a short gradient may repeat). */
        if(!hd_tag&&sh==1u&&sw<=1024u&&(sw>=256u||(sw>=128u&&!t->masks&&!t->maskt&&t->uls==0u)))
            for(unsigned i=0;i<8u;++i)
                if(d->loads[i].dest==dest&&d->loads[i].bytes==sw*2u) {
                    Texture* strip=strip_texture(d->loads[i].source,sw,composed,comp_clear,pinned);
                    if(strip) return strip;
                    break;
                }
    }
    /* Flat 640x480 menu rectangles need no mipmaps: the reduction to 400x240
     * already filters them. Triangle textures keep them. */
    /* A tile whose bytes a deferred lazy load holds keeps them deferred: its
     * key comes from the hash psr_gfx.c kept for that load. */
    bool lazy=false; uint64_t lazy_content=0;
    if(!hd_block) {
        if(t->size!=3u) {
            unsigned lw,lh; psr_texture_extent(t,&lw,&lh);
            const unsigned length=psr_texture_span_bytes(t,lw,lh);
            /* A span of all of TMEM is hashed whole, from byte 0. */
            lazy=length>=4096u?psr_gfx_lazy_content(0u,4096u,&lazy_content):
                 psr_gfx_lazy_content(((unsigned)t->tmem*8u)&4095u,length,&lazy_content);
            /* Colour-indexed: the palette as tile_content_hash adds it. */
            if(lazy&&t->fmt==2u) lazy_content=hash_bulk(lazy_content,d->palette,512);
        }
        if(!lazy) psr_gfx_tmem_sync();
    }
    const bool menu_ui=rect&&d->width>=640u&&!hd_tag;
    /* Ekans's floor declares 384x384 atlases that the RDP masks to a 64x64
     * repeat: decode one period and let the PICA repeat it. */
    const bool repeated_floor=t->fmt==0u&&t->size==2u&&d->width==320u&&
        t->masks==5u&&t->maskt==6u&&t->line==8u&&t->lrs>=t->uls&&t->lrt>=t->ult&&
        (t->lrs-t->uls)/4u+1u==384u&&(t->lrt-t->ult)/4u+1u==384u;
    /* Small textures clamped on both axes (faces, eyes, markings) are decals
     * the N64 samples at full detail: no mipmaps. Stadium 2 draws whole eyes
     * as 64x32 decals whose UVs run far past the edge; a mip level would blur
     * the highlight into the edge row and the clamp would stretch it into a
     * streak over the eye. Delibird's eyes are 128x32 (mirrored in s, clamped
     * on both axes): with mipmaps the black outline smeared under each eye. */
    unsigned tex_w,tex_h; psr_texture_extent(t,&tex_w,&tex_h);
    const bool clamped_decal=!rect&&tex_w<=128u&&tex_h<=128u&&
        ((t->cms&2)||!t->masks)&&((t->cmt&2)||!t->maskt);
    /* Texto nítido: solo con el estirado (x1,25) y si el RDP filtra, así el
     * filtro de la PICA es el mismo (bilineal) con o sin la textura x2 y un
     * lote del atlas nunca mezcla los dos. Sin mipmaps: un rectángulo de 320
     * nunca se dibuja reducido en la pantalla superior. */
    const bool prescale=stretch_applied&&prescale_enabled&&((d->other_h>>12)&3u)&&!hd_tag&&!repeated_floor&&
                        psr_text_prescale(d,t,rect);
    const bool no_mips=menu_ui||repeated_floor||clamped_decal||prescale;
    /* Texel alpha unused: no alpha compare, and coverage rather than alpha
     * reaches the blender (ALPHA_CVG_SEL without CVG_X_ALPHA). Its mipmaps
     * average plainly (box4). */
    const bool alpha_unused=!(d->other_l&3u)&&(d->other_l&0x2000u)&&!(d->other_l&0x1000u);
    /* Texture edges cut by alpha (CVG_X_ALPHA, no alpha compare) under a
     * filter: alpha-0 texels are never drawn, so their colour only reaches
     * the screen through the filter at the edge (bleed_edge_colors). */
    /* Not for an IA triangle texture in 2-cycle mode under IN*0 + IN*1: it
     * is drawn whole, its alpha-0 texels in their own colour (ia_replace in
     * the draw state). */
    const unsigned bl_cycle=((d->other_h>>20)&3u)==1u?1u:0u;
    const bool ia_replace=!rect&&bl_cycle==1u&&t->fmt==3u&&((d->other_l>>(30-2*bl_cycle))&3u)==0u&&((d->other_l>>(26-2*bl_cycle))&3u)==3u&&
                          ((d->other_l>>(22-2*bl_cycle))&3u)==0u&&((d->other_l>>(18-2*bl_cycle))&3u)==2u;
    const bool edge_bleed=!ia_replace&&composed==PSR_COMPOSED_NONE&&((d->other_h>>20)&3u)<2u&&(d->other_l&0x1000u)&&!(d->other_l&3u)&&((d->other_h>>12)&3u);
    /* Rectangles only may take an atlas cell: a model's UVs run far past a
     * clamped edge (eyes, markings), beyond the cell's border. Their own key,
     * so a texture shared with a model is allocated apart for it. */
    const bool atlas_rect=rect&&atlas_enabled&&atlas_uv_ok;
    uint32_t mode=(d->other_h&0xc000)|composed|(no_mips?0x10000u:0u)|(alpha_unused?0x20000u:0u)|(edge_bleed?0x40000u:0u)|
                  (prescale&&composed==PSR_COMPOSED_NONE?0x100u:0u)|
                  (atlas_rect?0x80000u:0u)|
                  (comp_clear?((((comp_clear>>8)*2654435761u)>>20)|1u)<<20:0u);
    uint32_t source=0;
    {
        const unsigned dest=((unsigned)t->tmem*8u)&4095u;
        for(unsigned i=0;i<8u;++i)
            if(d->loads[i].bytes&&d->loads[i].dest==dest) { source=d->loads[i].source; break; }
    }
    const bool same_tile=!lazy&&memo->valid&&memo->mode==mode&&memo->hd_tag==hd_tag&&
                         memo->source==source&&!memcmp(&memo->tile,t,sizeof(*t));
    if(same_tile&&memo->content_serial!=d->content_serial&&(hd_block||tile_span_unchanged(d,memo)))
        memo->content_serial=d->content_serial;
    if(lazy) {
        /* The same key as below, with TMEM's hash taken from the load. The
         * memo describes TMEM as written, which this tile does not read. */
        key=hash(lazy_content,t,sizeof(*t));
        key=hash(key,&mode,4);
        if(hd_tag) key=hash(key,&hd_tag,4);
        else key=hash(key,&source,4);
        memo->valid=false; ++psr_prof.lazy_keys;
    } else if(same_tile&&memo->content_serial==d->content_serial) {
        key=memo->key; ++psr_prof.memo_hits;
        if(memo->tex&&memo->tex_generation==texture_generation) {
            ++frame_hits; ++psr_prof.tex_fast;
            memo->tex->last_used=++texture_use_serial;
            return memo->tex;
        }
    } else {
        ++psr_prof.memo_misses;
        uint64_t started=phase_tick(); const uint8_t hash_was=psr_phase_set(PSR_PH_HASH);
        if(hd_block) {
            memo->span_full=true; memo->span_palette=false; memo->span_rgba32=false;
            memo->span_start=0; memo->span_length=4096u;
            key=hash(UINT64_C(0x48444B4559),t,sizeof(*t));
        } else {
            const uint64_t content=tile_content_hash(d,t,memo);
            if(!memo->span_rgba32&&!(memo->span_full&&t->size==3u))
                psr_gfx_lazy_note(memo->span_full?0u:memo->span_start,memo->span_full?4096u:memo->span_length,memo->tmem_key);
            key=hash(content,t,sizeof(*t));
        }
        key=hash(key,&mode,4);
        /* Key on the load address. HD background blocks use their tag: the
         * game re-registers a background at new addresses. */
        if(hd_tag) key=hash(key,&hd_tag,4);
        else key=hash(key,&source,4);
        t_hash+=phase_tick()-started; psr_phase=hash_was;
        memo->tile=*t; memo->key=key; memo->content_serial=d->content_serial;
        memo->mode=mode; memo->hd_tag=hd_tag; memo->source=source; memo->valid=true; memo->tex=NULL;
    }
    Texture* found=find_texture(key);
    if(found) {
        /* Log key collisions: an entry served for another source or extent. */
        unsigned hw,hh; psr_texture_extent(t,&hw,&hh);
        uint32_t hsrc=0;
        {
            const unsigned dest=((unsigned)t->tmem*8u)&4095u;
            for(unsigned i=0;i<8u;++i)
                if(d->loads[i].bytes&&d->loads[i].dest==dest) { hsrc=d->loads[i].source; break; }
        }
        /* HD background blocks are shared across addresses on purpose. */
        if(!found->hd&&(found->source!=hsrc||found->w!=hw||found->h!=hh)) {
            static unsigned collisions;
            if(collisions++<32u)
                psr_log("PICA texture key collision: %08lX %ux%u served for %08lX %ux%u (fmt %u/%u)",
                        (unsigned long)found->source,found->w,found->h,
                        (unsigned long)hsrc,hw,hh,t->fmt,t->size);
        }
        ++frame_hits;
        found->last_used=++texture_use_serial;
        memo->tex=found; memo->tex_generation=texture_generation;
        return found;
    }
    /* One allocation attempt per key per task. */
    static uint64_t failed_key[32];
    static uint32_t failed_task[32];
    static unsigned failed_next;
    for(unsigned i=0;i<32u;++i)
        if(failed_task[i]==gpu_task_serial&&failed_key[i]==key) return NULL;
    unsigned w,h; psr_texture_extent(t,&w,&h);
    const unsigned decoded_w=repeated_floor?64u:w,decoded_h=repeated_floor?64u:h;
    unsigned pw=pot(decoded_w),ph=pot(decoded_h);
    /* An HD block uploads at 32x32; inv_w/inv_h stay 1/16, so the game's
     * texture coordinates cover the whole larger image unchanged. */
    static uint8_t hd_rgba[32u*32u*4u];
    /* If reserved images are unavailable, upload HD tiles directly. There
     * is no quota that substitutes the original picture in selected menus. */
    const bool hd=hd_tag&&w==16u&&h==16u&&psr_hdbg_copy(hd_tag,hd_rgba);
    if(!hd) psr_gfx_tmem_sync(); /* decoded from TMEM after all */
    /* Why an enabled HD background can still show the game's own picture:
     * no tile was tagged, or the tag did not become a copy. */
    if(hd_tag) { ++hd_tags; if(hd) ++hd_copies; else ++hd_misses; }
    const bool prescaled=prescale&&composed==PSR_COMPOSED_NONE&&!hd&&pw<=128u&&ph<=64u;
    /* Un glifo de la fuente de 640 (solo al subirlo: la clave ya lo separa,
     * los rectángulos de 640 no llevan mipmaps y los de 320 sí). */
    unsigned glyph_w=0,glyph_h=0;
    const uint8_t* glyph=font640_enabled&&menu_ui&&!hd&&composed==PSR_COMPOSED_NONE&&!repeated_floor?psr_font640_find(d,tile,&glyph_w,&glyph_h):NULL;
    if(glyph) { static unsigned glyph_logs; if(glyph_logs++<1u) psr_log("!Fuente de 640 redibujada: activa (%ux%u)",glyph_w,glyph_h); }
    const unsigned tw=hd?32u:prescaled?2u*pw:pw,th=hd?32u:prescaled?2u*ph:ph;
    if(pw*ph>262144) {
        /* Once per key per task, like a failed allocation, and logged a few
         * times: a minigame looks up ten 640x640 tiles per task, and a
         * flushed gfx.log line per lookup cost the console ~70 ms a task. */
        const unsigned slot=failed_next++&31u;
        failed_key[slot]=key; failed_task[slot]=gpu_task_serial;
        static unsigned extent_logs;
        if(extent_logs++<16u) psr_log("texture extent rejected: %ux%u (fmt %u/%u)",w,h,t->fmt,t->size);
        return NULL;
    }
    unsigned bytes=tw*th*4;
    if(ntextures==MAX_TEXTURES || texture_bytes+bytes>TEXTURE_BUDGET) {
        /* Fence so no queued draw still uses an LRU entry, then evict down
         * to useful headroom rather than one entry per new tile. */
        fence();
        ++texture_generation;
        while(ntextures && (ntextures>MAX_TEXTURES*3u/4u ||
                            texture_bytes+bytes>TEXTURE_BUDGET-1024u*1024u))
            if(!evict_lru_texture(pinned)) { reindex_textures(); return NULL; }
        reindex_textures();
    }
    {
        /* Small, clamped on both axes, one level: into the atlas. */
        const bool clamps=((t->cms&2)||!t->masks)&&((t->cmt&2)||!t->maskt);
        if(atlas_rect&&!hd&&composed==PSR_COMPOSED_NONE&&!repeated_floor&&clamps&&
           (no_mips||!wants_mipmaps(tw,th))&&tw<=ATLAS_MAX_W&&th<=ATLAS_MAX_H&&ntextures<MAX_TEXTURES) {
            Texture* a=atlas_upload(d,tile,key,w,h,pw,ph,source,edge_bleed,prescaled,glyph,pinned);
            if(a) { memo->tex=a; memo->tex_generation=texture_generation; return a; }
        }
    }
    uint64_t upload_started=phase_tick(); const uint8_t phase_was=psr_phase_set(PSR_PH_UPLOAD);
    Texture* entry=&textures[ntextures]; memset(entry,0,sizeof(*entry));
    bool use_mips=!no_mips&&wants_mipmaps(tw,th);
    C3D_Tex allocation;
    const bool allocated=init_cached_texture(&allocation,tw,th,&use_mips,pinned);
    uint32_t diag_source=0;
    { const unsigned dest=((unsigned)t->tmem*8u)&4095u;
      for(unsigned i=0;i<8u;++i) if(d->loads[i].bytes&&d->loads[i].dest==dest){diag_source=d->loads[i].source;break;} }
    const uint32_t diag_flags=t->fmt|((unsigned)t->size<<3)|((unsigned)t->cms<<5)|((unsigned)t->cmt<<7)|
        ((unsigned)t->masks<<9)|((unsigned)t->maskt<<13)|((unsigned)t->line<<17)|(use_mips?0x40000000u:0u);
    tex_diag.task=gpu_task_serial;tex_diag.frame=frame_number;tex_diag.ci=active?active->address:0u;
    psr_texdiag_alloc(&tex_diag,key,diag_source,w,h,tw,th,diag_flags,
        allocated?texture_total_bytes(&allocation):bytes,allocated,alloc_reclaimed,alloc_victims,alloc_attempts);
    /* Recovery can move the cache entries, including the first texture of
     * a two-texture draw. Publish the new texture only after it finishes. */
    entry=&textures[ntextures]; memset(entry,0,sizeof(*entry));
    entry->tex=allocation;
    if(!allocated) {
        if(entry->tex.data) C3D_TexDelete(&entry->tex);
        const unsigned slot=failed_next++&31u;
        failed_key[slot]=key; failed_task[slot]=gpu_task_serial;
        static unsigned failed_logs;
        if(failed_logs++<16u) psr_log("texture allocation failed %ux%u cache=%u KiB entries=%u linear=%lu",
            tw,th,texture_bytes/1024u,ntextures,(unsigned long)linearSpaceFree());
        return NULL;
    }
    const uint64_t init_done=phase_tick(); t_upinit+=init_done-upload_started;
    entry->w=w; entry->h=h; entry->key=key; entry->bytes=bytes; entry->composed=composed!=PSR_COMPOSED_NONE;
    entry->hd=hd; entry->prescaled=prescaled;
    entry->source=diag_source;
    entry->inv_w=1.0f/(float)pw; entry->inv_h=1.0f/(float)ph; /* no divisions per vertex */
    entry->last_used=++texture_use_serial;
    /* An RDP axis with mask 0 never wraps, whatever its clamp bit. With mask
     * set and clamp clear the extent is 1<<mask, so plain repeat is exact. */
    bool clamp_s=!repeated_floor&&((t->cms&2)||!t->masks);
    bool clamp_t=!repeated_floor&&((t->cmt&2)||!t->maskt);
    /* PICA mirrors at the allocation edge, the RDP at 2*w. They agree only
     * when the allocation is the tile; below the 8-texel minimum, bake the
     * mirror into the padding and repeat it instead (pw is a multiple of
     * 2*w for every w under 8). */
    bool mirror_s=!repeated_floor&&!clamp_s&&(t->cms&1);
    bool mirror_t=!repeated_floor&&!clamp_t&&(t->cmt&1);
    bool baked_s=mirror_s&&pw!=w,baked_t=mirror_t&&ph!=h;
    if(hd) hd_fill(entry->tex.data,hd_rgba);
    else if(prescaled) {
        psr_decode_texture(d,tile,prescale_scratch,decoded_w,decoded_h,pw,ph,clamp_s,clamp_t,baked_s,baked_t);
        if(edge_bleed) { const uint64_t b0=phase_tick(); bleed_edge_colors(prescale_scratch,pw,ph); t_upbleed+=phase_tick()-b0; }
        prescale_expand(entry->tex.data,prescale_scratch,pw,ph);
    }
    else {
        psr_decode_texture(d,tile,entry->tex.data,decoded_w,decoded_h,pw,ph,clamp_s,clamp_t,baked_s,baked_t);
        if(glyph) font640_fill(entry->tex.data,pw,ph,glyph,glyph_w,glyph_h);
    }
    if(composed!=PSR_COMPOSED_NONE&&!hd) {
        /* An RDP-composed image: alpha is coverage bookkeeping, so it is
         * drawn opaque and CVG_X_ALPHA cuts by the draw's own alpha. In model
         * images a zero clear texel stays uncovered (versus portraits). */
        uint32_t* px=entry->tex.data;
        const bool zero_clear=composed==PSR_COMPOSED_MODEL;
        for(unsigned i=0;i<pw*ph;++i) px[i]=psr_composed_pixel_clear(px[i],zero_clear,comp_clear);
    }
    if(edge_bleed&&!hd&&!prescaled) { const uint64_t b0=phase_tick(); bleed_edge_colors(entry->tex.data,pw,ph); t_upbleed+=phase_tick()-b0; }
    const uint64_t pure_done=phase_tick(); t_uppure+=pure_done-init_done;
    C3D_TexSetWrap(&entry->tex,
        clamp_s?GPU_CLAMP_TO_EDGE:(mirror_s&&!baked_s)?GPU_MIRRORED_REPEAT:GPU_REPEAT,
        clamp_t?GPU_CLAMP_TO_EDGE:(mirror_t&&!baked_t)?GPU_MIRRORED_REPEAT:GPU_REPEAT);
    /* The decode's clamped padding, for the mip levels (psr_mip.h): not
     * after the edge bleed (it treats the texture's outer rows and columns
     * apart) nor for HD blocks. */
    const bool mip_pad=!hd&&!edge_bleed;
    if(use_mips&&add_mipmaps(entry,(mode&0x20000u)!=0,mip_pad?psr_decode_pad_x:pw,mip_pad?(int)(ph-psr_decode_pad_y):-1)) { bytes=texture_total_bytes(&entry->tex); entry->bytes=bytes; }
    const uint64_t decode_done=phase_tick(); t_updecode+=decode_done-init_done; t_upmip+=decode_done-pure_done;
    slow_upload_note(tw,th,w,h,t->fmt,t->size,use_mips,composed!=PSR_COMPOSED_NONE,hd,pure_done-init_done,decode_done-pure_done);
    /* Flushed in one SVC at the next fence (C3D_TexFlush is a GSP IPC). */
    note_texture_write(entry->tex.data,texture_total_bytes(&entry->tex));
    index_texture(ntextures); ++ntextures;
    texture_bytes+=bytes; ++frame_uploads;
    const uint64_t upload_done=phase_tick();
    (void)decode_done;
    t_upload+=upload_done-upload_started; psr_phase=phase_was;
    { memo->tex=entry; memo->tex_generation=texture_generation; }
    return entry;
}
#include "psr_combiner.h"

/* Display targets keep the screen rotation and the 320-in-400 letterbox.
 * Offscreen color images use their declared axes and dimensions. Citro3D's
 * linear transfer is rotated relative to guest row-major order; the readback
 * conversion below restores both axes after rendering. */
/* psr_video.h. stretch_applied follows stretch_enabled at a frame start, so a
 * frame never mixes the two mappings. Stretched is the default. */
static volatile bool stretch_enabled=true;
/* FULL 3D (psr_video.h): a widened frustum instead of a stretched raster.
 * A separate setting from the stretch. */
static bool wide_enabled;
void psr_gpu_set_stretch(bool on) { stretch_enabled=on; psr_gfx_set_wide(wide_enabled&&on); }
void psr_gpu_set_wide(bool on) { wide_enabled=on; psr_gfx_set_wide(on&&stretch_enabled); }
bool psr_gpu_wide(void) { return wide_enabled; }
bool psr_gpu_stretch(void) { return stretch_enabled; }
void psr_gpu_set_stereo(bool on) {
    stereo_enabled=on;
    if(on) psr_gpu_set_stretch(true);
    if(!on&&stereo_output_active) { gfxSet3D(false); stereo_output_active=false; }
}
bool psr_gpu_stereo(void) { return stereo_enabled; }
/* The VI's vertical window (osViSetMode): NTSC 320x240 modes show 237 of
 * 240 lines (vStart 0x002501FF), and games leave the rest unfinished. The
 * 320-wide screens show just those lines. */
static unsigned vi_lines;
void psr_gpu_set_vi_window(uint32_t v_start,uint32_t y_scale) {
    const unsigned start=(v_start>>16)&0x3FFu,end=v_start&0x3FFu,scale=y_scale&0xFFFu;
    unsigned lines=end>start?(end-start)/2u:0u;
    if(scale&&scale!=0x400u) lines=lines*scale/0x400u;
    if(lines!=vi_lines) psr_log("VI window: vStart=%08lX yScale=%08lX -> %u lines",(unsigned long)v_start,(unsigned long)y_scale,lines);
    vi_lines=lines;
    psr_gfx_set_vi_rows(lines);
}
/* Guest rows shown on a 320-wide screen: the scale of guest y onto it. */
static float vi_row_scale(const Target* t) {
    if(!t||t->offscreen||t->width!=320u||vi_lines<200u||vi_lines>=240u) return 1.0f;
    return 240.0f/(float)vi_lines;
}
static void set_projection(const Target* target) {
    C3D_Mtx projection={0};
    if(target&&target->offscreen) {
        /* The interpreter normalizes Y by width * 3/4, independently
         * of the scissor height. Undo that normalization without stretching. */
        float sx=(float)target->width/target->target->frameBuf.width;
        float sy=(target->width*0.75f)/target->target->frameBuf.height;
        projection.r[0].x=sx;  projection.r[0].w=sx-1.0f;
        projection.r[1].y=-sy; projection.r[1].w=sy-1.0f;
    } else {
        /* Guest x in [-1,1] onto the screen's 400-pixel axis: 0.8 covers the
         * middle 320 (4:3 letterbox), 1.0 all of it. */
        projection.r[0].y=1.0f;
        /* FULL extends half a pixel past each edge so the last column's
         * centre is covered. 4:3 keeps an exact 2:1 mapping. */
        projection.r[1].x=(stretch_applied?-401.0f/400.0f:-0.8f);
        /* Guest row 0 stays at the top; row vi_lines lands on the bottom.
         * The shifted top edge sits at 6/16 of a row (not psr_gfx.c's 7/16),
         * so full-screen fills cover row 0 despite the PICA's sub-pixel step.
         * Applies to the 640x480 menus too. */
        const bool hires=target&&target->width>=640u;
        const float rows=hires?480.0f:240.0f;
        const float a=vi_row_scale(target),d=(7.0f/16.0f)*(2.0f/rows),d2=(6.0f/16.0f)*(2.0f/rows);
        projection.r[0].y=a; projection.r[0].w=(a!=1.0f||hires)?(1.0f-d2)-a*(1.0f-d):0.0f;
    }
    projection.r[2].z=0.5f; projection.r[2].w=-0.5f;
    projection.r[3].w=1.0f;
    if(deferred) { Op* o=record(OP_PROJECTION); if(o) { o->projection=projection; return; } }
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,projection_uniform,&projection);
}
static void restore(void) {
    state_programmed=false;
    C3D_BindProgram(&program);
    set_projection(active);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,eye_uniform,0.0f,0.0f,0.0f,0.0f);
    set_noise_uniform();
    C3D_AttrInfo* a=C3D_GetAttrInfo(); AttrInfo_Init(a);
    AttrInfo_AddLoader(a,0,GPU_FLOAT,4); AttrInfo_AddLoader(a,1,GPU_FLOAT,2);
    AttrInfo_AddLoader(a,2,GPU_FLOAT,2); AttrInfo_AddLoader(a,3,GPU_FLOAT,4);
    C3D_BufInfo* b=C3D_GetBufInfo(); BufInfo_Init(b); BufInfo_Add(b,vertices,sizeof(*vertices),4,0x3210);
    C3D_CullFace(GPU_CULL_NONE); C3D_DepthMap(true,-1,0);
}
static void on_frame_end(void* unused);
bool psr_gpu_init(void) {
    if(!textures) textures=calloc(MAX_TEXTURES,sizeof(*textures));
    if(!ops) ops=memalign(16,MAX_OPS*sizeof(*ops));
    if(!texture_slots) texture_slots=calloc(TEXTURE_SLOTS,sizeof(*texture_slots));
    if(!textures||!texture_slots) return false;
    if(!C3D_Init(0x100000)) return false;
    initialized=true;
    C3D_FrameEndHook(on_frame_end,NULL);
    {
        /* Cost of one svcGetSystemTick reading, subtracted by psr_prof_lap. */
        uint64_t best=~0ull;
        for(unsigned i=0;i<512u;++i) {
            const uint64_t a=svcGetSystemTick(),b=svcGetSystemTick();
            if(b-a<best) best=b-a;
        }
        psr_prof_svc_cost=best;
        psr_log("profile: one svcGetSystemTick = %llu ticks (%llu ns)",(unsigned long long)best,
                (unsigned long long)(best*1000000000ull/SYSCLOCK_ARM11));
    }
    {
        /* How long 300 16x16 RGBA16 decodes take on this console, into heap
         * memory and into linear memory (where textures live): compares with
         * us_uppure to tell a slow decode from a slow upload path. */
        static PsrDrawState probe;
        for(unsigned i=0;i<4096u;++i) probe.tmem[i]=(uint8_t)(i*37u);
        probe.tiles[0].fmt=0; probe.tiles[0].size=2; probe.tiles[0].line=4;
        probe.tiles[0].cms=2; probe.tiles[0].cmt=2; probe.tiles[0].lrs=60; probe.tiles[0].lrt=60;
        uint32_t* heap=malloc(16u*16u*4u);
        uint32_t* lin=linearAlloc(16u*16u*4u);
        if(heap&&lin) {
            uint64_t a=svcGetSystemTick();
            for(unsigned k=0;k<300u;++k) psr_decode_texture(&probe,0,heap,16,16,16,16,true,true,false,false);
            uint64_t b=svcGetSystemTick();
            for(unsigned k=0;k<300u;++k) psr_decode_texture(&probe,0,lin,16,16,16,16,true,true,false,false);
            uint64_t c=svcGetSystemTick();
            psr_log("profile: 300 16x16 decodes: heap %lu us, linear %lu us",
                    (unsigned long)((b-a)/PSR_TICKS_PER_US),(unsigned long)((c-b)/PSR_TICKS_PER_US));
        }
        free(heap); if(lin) linearFree(lin);
    }
    transfer=GX_TRANSFER_FLIP_VERT(0)|GX_TRANSFER_OUT_TILED(0)|GX_TRANSFER_RAW_COPY(0)|
        GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8)|GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8)|GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);
    binary=DVLB_ParseFile((uint32_t*)stadium_shbin,(uint32_t)(stadium_shbin_end-stadium_shbin));
    if(!binary) return false;
    shaderProgramInit(&program); shaderProgramSetVsh(&program,&binary->DVLE[0]);
    projection_uniform=shaderInstanceGetUniformLocation(program.vertexShader,"projection");
    if(projection_uniform<0) { psr_log("PICA shader projection uniform missing"); return false; }
    between_vertices=linearAlloc(MAX_VERTICES*sizeof(*between_vertices));
    between_xform=calloc(MAX_VERTICES,sizeof(*between_xform));
    if(!between_xform&&between_vertices) { linearFree(between_vertices); between_vertices=NULL; }
    if(!between_vertices) psr_log("re-projection: no linear memory for the in-between vertices");
    eye_uniform=shaderInstanceGetUniformLocation(program.vertexShader,"eyeShift");
    if(eye_uniform<0) { psr_log("PICA shader eye uniform missing"); return false; }
    noise_uniform=shaderInstanceGetUniformLocation(program.vertexShader,"noiseXform");
    if(C3D_TexInit(&noise_tex,64,64,GPU_L8)) {
        uint8_t* px=(uint8_t*)noise_tex.data;
        uint32_t seed=0x9e3779b9u;
        for(unsigned i=0;i<64u*64u;++i) { seed=seed*1664525u+1013904223u; px[i]=(uint8_t)(seed>>24); }
        C3D_TexFlush(&noise_tex);
        C3D_TexSetFilter(&noise_tex,GPU_NEAREST,GPU_NEAREST);
        C3D_TexSetWrap(&noise_tex,GPU_REPEAT,GPU_REPEAT);
        noise_ready=true;
    } else psr_log("PICA noise texture unavailable");
    vertices=linearAlloc(MAX_VERTICES*sizeof(*vertices));
    if(!vertices) return false;
    /* Gallery Expand reads a 640x480 offscreen image back into RDRAM. Reserve
     * its scratch before the texture cache fragments linear memory. */
    readback_capacity=480u*800u; /* a supersampled display target, too */
    readback=linearAlloc(readback_capacity*sizeof(*readback));
    if(!readback) {
        readback_capacity=0;
        psr_log("PICA readback reserve failed; deferred allocation");
    } else {
        GSPGPU_FlushDataCache(readback,readback_capacity*sizeof(*readback));
    }
    /* The display buffers up front; the rest when a screen needs them. */
    for(unsigned i=0;i<PREALLOCATED_TARGETS;++i) {
        targets[i].target=C3D_RenderTargetCreate(240,400,GPU_RB_RGBA8,-1);
        if(!targets[i].target) return false;
        target_clear_all(targets[i].target);
    }
    background_reserve();
    active=&targets[0];
    psr_log("PICA ready: 3 guest framebuffer slots, 320x240 letterbox, linear free=%lu",(unsigned long)linearSpaceFree());
    {
        /* The sampled timers are SVCs; their own cost is needed to read the
         * per-triangle split. FPSCR shows whether VFP runs in RunFast mode
         * (bits 24-25): outside it, denormals trap to support code. */
        const uint64_t calibration_start=svcGetSystemTick();
        for(unsigned i=0;i<1000u;++i) (void)svcGetSystemTick();
        const uint64_t calibration_ticks=svcGetSystemTick()-calibration_start;
        psr_log("timer cost: %lu ns per svcGetSystemTick; FPSCR=%08lX",
            (unsigned long)(calibration_ticks*1000000ULL/SYSCLOCK_ARM11),
            (unsigned long)__builtin_arm_get_fpscr());
    }
#ifdef PS2_NATIVE_BATTLE
    ps2_native_battle_init("sdmc:/3ds/PokemonStadium2JP/native-viewer");
#endif
    {
        FILE* f=fopen("sdmc:/3ds/PokemonStadium2JP/prueba-640.txt","rb");
        if(f) { fclose(f); frame_hi_test=true; psr_log("!PICA 640x480 frame texture: test on the first 640x480 screens (prueba-640.txt)"); }
    }
    return true;
}
/* 3D is for battles and minigames, chosen by gCurrentGameState; their
 * 640-wide menus stay flat anyway (flush_batch). psr_runtime_3ds.c blocks
 * the pre-battle team screen (module 59 before a battle, not after). */
static bool stereo_blocked;
void psr_gpu_set_stereo_blocked(bool blocked) { stereo_blocked=blocked; }
/* Stadium 1's port read gCurrentGameState (0x80076F48); in Stadium 2 that
 * address holds code, so no scene ever matched and the right eye was never
 * drawn. 3D
 * scenes are told by what is drawn instead: perspective triangles on a
 * 320-wide screen (battles, minigames, the Oak lab map). The 640-wide menus
 * stay flat. On after one such frame, off after a second without. */
static unsigned scene_3d_tris,scene_3d_hold;
static bool stereo_scene(void) { return !stereo_blocked&&scene_3d_hold!=0u; }
/* CPU/GPU overlap (psr_gpu_defer_next) and in-between frames come from the
 * Stadium 1 port; nothing in this one turns them on. Should they be, a 3D
 * scene is the nearest thing to a battle that can be told here. */
bool psr_gpu_overlap_scene(void) {
#if PSR_INTERP60
    if(psr_interp_enabled()&&psr_intro_interp_scene()) return true;
#endif
    return scene_3d_hold!=0u;
}
#if PSR_INTERP60
/* In-between frames: the intro, battles and minigames, flat only (3D
 * already draws every scene twice). */
bool psr_gpu_interp_scene(void) {
    return psr_intro_interp_scene()||(scene_3d_hold!=0u&&!(stereo_enabled&&osGet3DSliderState()>0.1f));
}
/* The next frame waits for one more refresh than the frame before it was
 * shown on (psr_gpu_begin records which), so a tick never replaces its
 * in-between frame within the same refresh. */
static bool pace_next,pace_active;
static uint32_t pace_vblank;
static uint64_t t_vblank;
static PsrFrameTiming last_timing;
void psr_gpu_pace_next_frame(void) { pace_next=true; }
void psr_gpu_frame_timing(PsrFrameTiming* out) { *out=last_timing; }
#endif
/* Deletes the oldest surface unselected for min_age frames that nothing is
 * drawing, showing or waiting to read back. */
static bool free_idle_target(unsigned min_age) {
    const uint32_t shown=vi&0x1fffffffu;
    Target* oldest=NULL;
    for(unsigned i=0;i<MAX_TARGETS;++i) {
        Target* t=&targets[i];
        if(!t->target||t==active||t->target->linked) continue;
        if(t->used&&(t->drawn||t->want_sync||(!t->offscreen&&t->address==shown))) continue;
        if(frame_number-t->last_frame<min_age) continue;
        if(!oldest||t->last_frame<oldest->last_frame) oldest=t;
    }
    if(!oldest) return false;
    C3D_RenderTargetDelete(oldest->target);
    oldest->target=NULL; oldest->used=false; oldest->drawn=false; oldest->display_dirty=false;
    return true;
}
static bool free_spent_display_aged(unsigned min_age) {
    const uint32_t shown=vi&0x1fffffffu;
    Target* oldest=NULL;
    for(unsigned i=0;i<MAX_TARGETS;++i) {
        Target* t=&targets[i];
        if(!t->target||t==active||t->target->linked||!t->used||t->offscreen||t->want_sync) continue;
        if(t->address==shown||frame_number-t->last_frame<min_age) continue;
        if(!t->shown&&t->display_dirty) continue;
        if(!oldest||t->last_frame<oldest->last_frame) oldest=t;
    }
    if(!oldest) return false;
    C3D_RenderTargetDelete(oldest->target);
    oldest->target=NULL; oldest->used=false; oldest->drawn=false; oldest->display_dirty=false;
    psr_log("PICA display %08lX surface given up for a depth buffer",(unsigned long)oldest->address);
    return true;
}
static void free_idle_targets(void) {
    /* Three seconds unselected (180 frames), used or spare. */
    for(unsigned freed=0;freed<2u&&free_idle_target(180u);++freed) {}
    if(!stereo_enabled&&stereo_target.target&&!stereo_target.target->linked) {
        C3D_RenderTargetDelete(stereo_target.target);
        stereo_target.target=NULL; stereo_target.drawn=false; stereo_target.used=false;
    }
}
static void watch_composed(void);
/* Citro3D's own wait for its GX queue: the command lists and transfers of
 * the last frame submitted. */
void C3Di_RenderQueueWaitDone(void);
/* One picture per screen refresh: two presents inside one refresh tear.
 * swap_vblank is the VBlank count when the last swap was queued (citro3d's
 * frame-end hook); a present before it advances waits for the next VBlank. */
static volatile bool swap_queued;
static volatile uint32_t swap_vblank;
static volatile bool swap_vblank_valid;
static void on_frame_end(void* unused) {
    (void)unused;
    if(swap_queued) { swap_vblank=C3D_FrameCounter(0); swap_vblank_valid=true; swap_queued=false; ++gpu_presents; }
}
static void gpu_idle(void) {
    const uint64_t started=svcGetSystemTick();
    C3Di_RenderQueueWaitDone();
    t_prevgpu=svcGetSystemTick()-started;
}
/* The PICA finished everything submitted. */
static void after_idle(void) {
    inflight_lo=inflight_hi=0;
#if PSR_INTERP60
    /* The previous frame's transfer is done: it is shown from the next
     * refresh, and this one may be shown no sooner than the one after. */
    t_vblank=0; pace_active=pace_next; pace_next=false;
    if(pace_active) pace_vblank=C3D_FrameCounter(0)+1u;
#endif
}
/* Tasks over 50 ms (the minigame entries' 125 ms ones): where the time went,
 * from the window counters at the start of the task. At most 64 lines. */
static struct { uint64_t rb,rb_sync,rb_targets,rb_display,rb_dsync,rb_dtex; unsigned rb_events,rb_images,rb_dcount,evicts,allocs,readbacks; } slow0;
static unsigned slow_logs;
/* Uploads of the current task grouped by allocation, extent, format and
 * mipmaps: count, decode and mipmap time (SLOW uploads, with SLOW task). */
typedef struct { uint16_t tw,th,w,h; uint8_t fmt,size,mips,kind; unsigned n; uint64_t pure,mip; } SlowUpload;
static SlowUpload slow_up[48]; static unsigned slow_nup,slow_up_other; static uint64_t slow_up_other_ticks;
static void slow_upload_note(unsigned tw,unsigned th,unsigned w,unsigned h,unsigned fmt,unsigned size,bool mips,bool composed,bool hd,uint64_t pure,uint64_t mip) {
    const uint8_t kind=(uint8_t)(hd?2u:composed?1u:0u);
    for(unsigned i=0;i<slow_nup;++i) {
        SlowUpload* u=&slow_up[i];
        if(u->tw==tw&&u->th==th&&u->w==w&&u->h==h&&u->fmt==fmt&&u->size==size&&u->mips==mips&&u->kind==kind) { ++u->n; u->pure+=pure; u->mip+=mip; return; }
    }
    if(slow_nup<48u) { slow_up[slow_nup++]=(SlowUpload){(uint16_t)tw,(uint16_t)th,(uint16_t)w,(uint16_t)h,(uint8_t)fmt,(uint8_t)size,(uint8_t)mips,kind,1u,pure,mip}; return; }
    ++slow_up_other; slow_up_other_ticks+=pure+mip;
}
static void slow_snapshot(void) {
    slow0.rb=readback_window_ticks; slow0.rb_sync=readback_window_sync; slow0.rb_targets=readback_window_targets;
    slow0.rb_display=readback_window_display; slow0.rb_dsync=readback_window_dsync; slow0.rb_dtex=readback_window_dtex;
    slow0.rb_events=readback_window_events; slow0.rb_images=readback_window_images; slow0.rb_dcount=readback_window_dcount;
    slow0.evicts=tex_diag.evicts; slow0.allocs=tex_diag.allocs; slow0.readbacks=readbacks_done;
    slow_nup=0; slow_up_other=0; slow_up_other_ticks=0;
}
#define SLOW_US(x) ((unsigned long)((x)/PSR_TICKS_PER_US))
static void slow_report(uint64_t total) {
    if(total/PSR_TICKS_PER_US<50000u||slow_logs>=64u) return;
    ++slow_logs;
    psr_log("SLOW task: frame=%u us=%lu draws=%u uploads=%u allocs=%u evicted=%u fences=%u | us upload=%lu (init %lu decode %lu bleed %lu flush %lu) fence=%lu hash=%lu begin=%lu end=%lu prevgpu=%lu"
            " | readback us=%lu sync=%lu targets=%lu display=%lu (copies %u sync %lu tex %lu) events=%u images=%u offscreen=%u | cache_kib=%u entries=%u",
            frame_number,SLOW_US(total),frame_draws,frame_uploads,tex_diag.allocs-slow0.allocs,tex_diag.evicts-slow0.evicts,frame_fences,
            SLOW_US(t_upload),SLOW_US(t_upinit),SLOW_US(t_updecode),SLOW_US(t_upbleed),SLOW_US(t_upflush),SLOW_US(t_fence),SLOW_US(t_hash),SLOW_US(t_begin),SLOW_US(t_end),SLOW_US(t_prevgpu),
            SLOW_US(readback_window_ticks-slow0.rb),SLOW_US(readback_window_sync-slow0.rb_sync),SLOW_US(readback_window_targets-slow0.rb_targets),
            SLOW_US(readback_window_display-slow0.rb_display),readback_window_dcount-slow0.rb_dcount,SLOW_US(readback_window_dsync-slow0.rb_dsync),
            SLOW_US(readback_window_dtex-slow0.rb_dtex),readback_window_events-slow0.rb_events,readback_window_images-slow0.rb_images,
            readbacks_done-slow0.readbacks,texture_bytes/1024u,ntextures);
    /* Heaviest groups first. */
    for(unsigned k=0;k<12u&&k<slow_nup;++k) {
        unsigned best=k;
        for(unsigned i=k+1u;i<slow_nup;++i) if(slow_up[i].pure+slow_up[i].mip>slow_up[best].pure+slow_up[best].mip) best=i;
        const SlowUpload u=slow_up[best]; slow_up[best]=slow_up[k]; slow_up[k]=u;
        psr_log("  SLOW uploads: %u x %ux%u in %ux%u fmt %u/%u mips=%u %s | decode us=%lu mip us=%lu",
                u.n,u.w,u.h,u.tw,u.th,u.fmt,u.size,u.mips,u.kind==2u?"hd":u.kind==1u?"composed":"tmem",SLOW_US(u.pure),SLOW_US(u.mip));
    }
    if(slow_up_other) psr_log("  SLOW uploads: %u more, us=%lu",slow_up_other,SLOW_US(slow_up_other_ticks));
}
void psr_gpu_begin(void) {
    psr_gpu_phase="begin";
    /* A task ends by queueing its frame without waiting (psr_gpu_end): the
     * PICA may still be drawing it. Nothing below may free, recreate or
     * rewrite what it reads -- render targets, textures, the vertex array --
     * before it is done. A deferred task leaves all of that alone and
     * writes the other half of the vertex array. */
    const bool want_defer=defer_request&&overlap_enabled&&ops;
    defer_request=false;
    const bool want_reproject=reproject_request&&want_defer&&between_vertices;
    reproject_request=false;
    if(!want_defer) present_pending(true);
    static unsigned stereo_idle,stereo_retry;
    stereo_slider=stereo_enabled?osGet3DSliderState():0.0f;
    const bool scene3d=stereo_enabled&&stereo_slider>0.1f&&stereo_scene();
    const bool trim_due=ntextures>MAX_TEXTURES*3u/4u||texture_bytes>TEXTURE_BUDGET-1024u*1024u;
    const unsigned half=MAX_VERTICES/2u;
    bool defer=false;
    unsigned base=0,limit=MAX_VERTICES;
    if(want_defer) {
        if(inflight_hi<=half) { base=half; defer=true; }
        else if(inflight_lo>=half) { limit=half; defer=true; }
        /* Whatever deletes textures or render targets needs the PICA idle. */
        if(trim_due||(scene3d&&!stereo_target.target)||(!scene3d&&stereo_target.target&&stereo_idle+1u>180u)||
           (!stereo_enabled&&stereo_target.target)) defer=false;
        if(defer) ++stat_deferred; else ++stat_ineligible;
    } else ++stat_immediate;
    if(defer) t_prevgpu=0;
    else { gpu_idle(); after_idle(); }
    /* Make texture room here, with the PICA idle, instead of fencing when an
     * upload overflows the budget mid-task. */
    if(!defer&&trim_due) {
        const uint64_t trim_started=svcGetSystemTick();
        ++texture_generation;
        const unsigned evicted=trim_textures(MAX_TEXTURES*5u/8u,TEXTURE_BUDGET-2u*1024u*1024u);
        reindex_textures();
        /* 'X': a = entries evicted, b = microseconds the trim took. */
        psr_rsp_timeline('X',evicted,(uint32_t)((svcGetSystemTick()-trim_started)/PSR_TICKS_PER_US));
    }
    if(!defer) free_idle_targets();
    if(!(frame_number%30u)) watch_composed();
    /* Citro3D render targets must be created outside a frame. The right eye
     * is allocated only after the user enables 3D and opens the slider. */
    /* The right eye as wide as the left one's 320x240 scenes. */
    const unsigned stereo_w=240u;
    /* Only a 3D scene holds the right eye (the menus need that VRAM). It goes
     * after three seconds out of 3D scenes; without room, retry in a second. */
    if(stereo_target.target&&!scene3d&&++stereo_idle>180u&&!stereo_target.target->linked) {
        C3D_RenderTargetDelete(stereo_target.target);
        stereo_target.target=NULL; stereo_target.drawn=false; stereo_target.used=false;
    }
    if(scene3d) stereo_idle=0;
    if(scene3d&&!stereo_target.target&&frame_number>=stereo_retry) {
        /* Surfaces the menus left behind give way first. */
        while(!(stereo_target.target=C3D_RenderTargetCreate(stereo_w,400,GPU_RB_RGBA8,GPU_RB_DEPTH16))&&
              (free_spent_display_aged(60u)||free_idle_target(30u))) {}
        static unsigned stereo_logs;
        if(stereo_target.target) {
            if(stereo_logs++<16u) psr_log("stereo right target: %ux%u",stereo_target.target->frameBuf.width,
                                          stereo_target.target->frameBuf.height);
        } else {
            if(stereo_logs++<16u) psr_log("stereo right target unavailable; retrying in a second");
            stereo_retry=frame_number+60u;
        }
    }
    frame_started_ms=osGetTime();
    frame_start_ticks=svcGetSystemTick();
    slow_snapshot();
    perf_due=draw_frame_number+1u<=3u||!((draw_frame_number+1u)%PERF_EVERY);
    phase_timing=perf_due;
    perf_requested=false;
    ++gpu_task_serial;
    scissor_open=false;
    t_fence=t_upload=t_hash=0;
    t_drawcall=t_program=t_texfn=t_trifn=0; n_program=n_texfn=0;
    t_upinit=t_updecode=t_upflush=0; t_uppure=t_upmip=t_upbleed=0;
    frame_draws=frame_fences=frame_uploads=frame_hits=frame_batches=0;
    stereo_3d_draws=stereo_w_samples=0; stereo_overlay_3d=false;
    memset(stereo_w_bins,0,sizeof(stereo_w_bins));
    stereo_in_frame=false; stereo_right_pass=false; stereo_skip_target=false;
    stereo_fanout=stereo_enabled&&stereo_slider>0.1f&&stereo_target.target&&stereo_scene();
    /* Only in FULL: in 4:3 the extra scenery would land in the letterbox. */
    psr_gfx_set_stereo_margin(stereo_fanout&&stretch_enabled?STEREO_SPAN*stereo_slider*1.02f:0.0f);
    psr_gfx_set_edge_slack(stretch_enabled);
    vertex_base=segment_lo=base; vertex_limit=limit;
    /* Re-projection draws a second display-sized picture: its surface comes
     * and goes outside frames, and only while idle. */
    if(want_reproject&&defer) between_unused=0;
    else if(between_target.target&&!defer&&pending_state==PENDING_NONE&&++between_unused>600u&&
            !between_target.target->linked) {
        C3D_RenderTargetDelete(between_target.target); between_target.target=NULL;
    }
    if(want_reproject&&defer&&!between_target.target&&frame_number>=between_retry) {
        between_target.target=C3D_RenderTargetCreate(240,400,GPU_RB_RGBA8,GPU_RB_DEPTH16);
        if(!between_target.target) { psr_log("re-projection: no VRAM for the in-between picture"); between_retry=frame_number+600u; }
    }
    reproject_frame=want_reproject&&defer&&between_target.target;
    reproj_count=0; memset(reproj_set,0,sizeof(reproj_set)); record_display=NULL; reproject_unsafe=false; reproject_exposed=false;
    psr_gfx_set_reproject_margin(reproject_frame?0.15f:0.0f);
    margin_frame=reproject_frame;
    if(defer) { deferred=true; nops=0; record_start_active=active; }
    else C3D_FrameBegin(0);
    started=true; nvertices=base; batch_open=false; batch_count=0; draws_since_split=0; splits_this_frame=0;
    if(stereo_fanout) {
        stereo_target.drawn=false;
        gpu_clear(stereo_target.target,C3D_CLEAR_ALL,0x000000ff,0);
    }
    t_begin=svcGetSystemTick()-frame_start_ticks;
    /* 'S': a task (or a VI flip's present) starts drawing; a = microseconds
     * it waited for the previous frame's PICA work. */
    psr_rsp_timeline('S',(uint32_t)(t_prevgpu/PSR_TICKS_PER_US),gpu_task_serial);
    {
        if(!(draw_frame_number%120u)) {
            psr_log("HD blocks: rgba16_tiles=%u tagged=%u replaced=%u not_copied=%u",
                    hd_textured,hd_tags,hd_copies,hd_misses);
            hd_textured=hd_tags=hd_copies=hd_misses=0;
        }
    }
    if(stretch_applied!=stretch_enabled) {
        /* Guest draws never touch the letterbox columns; clear what the
         * stretched image left there. */
        stretch_applied=stretch_enabled;
        psr_gfx_set_glyph_grid(stretch_applied?401.0f/640.0f:0.5f,stretch_applied?-0.5f:40.0f);
        for(unsigned i=0;i<MAX_TARGETS;++i)
            if(targets[i].used&&!targets[i].offscreen) gpu_clear(targets[i].target,C3D_CLEAR_COLOR,0x000000ff,0);
    }
    /* A deferred task binds and restores when it is replayed (promote). */
    if(!deferred) { bind_active(); restore(); }
}
/* Opens the frame and replays a deferred task's record; from here on the
 * task runs immediately. */
static void promote(void) {
    if(!deferred) return;
    const uint64_t started_ticks=svcGetSystemTick();
    /* The last re-projected tick's own picture goes out before this frame
     * (while still deferred: no frame of ours is open yet). */
    present_pending(true);
    flush_batch();
    deferred=false;
    if(!ending) { ++stat_promoted; if(reproject_frame) { reproject_frame=false; ++stat_rp_promoted; } }
    gpu_idle(); after_idle();
    Target* const last=active;
    const unsigned total=nvertices;
    active=record_start_active;
    C3D_FrameBegin(0);
    restore();
    bind_active();
    static PsrDrawState rd; /* only the fields BatchState holds are read */
    for(unsigned i=0;i<nops;++i) {
        const Op* o=&ops[i];
        u32 cmd_size,cmd_offset;
        GPUCMD_GetBuffer(NULL,&cmd_size,&cmd_offset);
        if(cmd_offset+4096>cmd_size) { fence(); if(nvertices<total) nvertices=total; }
        switch(o->kind) {
        case OP_DRAW_ON:
            flush_batch(); active=o->u.target;
            if(active&&active->target) { C3D_FrameDrawOn(active->target); set_letterbox_scissor(active); }
            break;
        case OP_CLEAR:
            flush_batch();
            rt_clear(o->u.clear.rt,(C3D_ClearBits)o->u.clear.bits,o->u.clear.color,o->u.clear.depth);
            break;
        case OP_PROJECTION:
            flush_batch();
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,projection_uniform,&o->projection);
            break;
        case OP_SCISSOR:
            flush_batch(); scissor_open=o->rect!=0; set_letterbox_scissor(active);
            break;
        case OP_BATCH: {
            const BatchState* st=&o->u.batch.st;
            rd.geometry=st->geometry; rd.other_h=st->other_h; rd.other_l=st->other_l;
            rd.combine_h=st->combine_h; rd.combine_l=st->combine_l; rd.primitive=st->primitive;
            rd.environment=st->environment; rd.blend=st->blend; rd.fog=st->fog; rd.width=st->width;
            rd.prim_lod=st->prim_lod; rd.texture=st->texture;
            flush_batch();
            program_batch(&o->u.batch.key,&rd,o->rect!=0,o->u.batch.tex0,o->u.batch.tex1);
            batch_key=o->u.batch.key; batch_first=o->u.batch.first; batch_count=o->u.batch.count; batch_open=true;
            break;
        }
        }
    }
    /* A fence inside the replay restarted the array, but the batches after
     * it still read their recorded vertices. */
    if(nvertices<total) nvertices=total;
    active=last;
    t_replay=svcGetSystemTick()-started_ticks;
}
/* The record once more, into between_target, each camera's batches through
 * its re-projection. */
static void replay_between(void) {
    flush_batch();
    Target* const last=active;
    Target* const display=record_display;
    const unsigned total=nvertices;
    between_target.address=display->address; between_target.width=display->width;
    between_target.height=display->height; between_target.size=display->size;
    between_target.offscreen=false; between_target.used=true;
    active=&between_target;
    C3D_FrameDrawOn(between_target.target);
    C3D_RenderTargetClear(between_target.target,C3D_CLEAR_ALL,0x000000ff,0);
    set_letterbox_scissor(display);
    /* The moved vertices, batch by batch with each one's camera. */
    unsigned lo=~0u,hi=0;
    for(unsigned i=0;i<nops;++i) {
        const Op* o=&ops[i];
        if(o->kind!=OP_BATCH||!o->u.batch.count) continue;
        const unsigned first=o->u.batch.first,end=first+o->u.batch.count,camera=o->u.batch.key.camera;
        const float* camera_m=camera&&camera<9u&&reproj_set[camera]?reproj_rowm[camera]:NULL;
        for(unsigned k=first;k<end;++k) {
            GpuVertex* out=&between_vertices[k];
            *out=vertices[k];
            const float* m=camera_m;
            if(between_xform[k]) { const float* object=psr_gfx_load_reprojection(between_xform[k]); if(object) m=object; }
            if(!m) continue;
            const float x=out->p[0],y=out->p[1],z=out->p[2],w=out->p[3];
            for(unsigned j=0;j<4;++j) out->p[j]=x*m[j]+y*m[4+j]+z*m[8+j]+w*m[12+j];
        }
        if(first<lo) lo=first;
        if(end>hi) hi=end;
    }
    if(hi>lo) svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)(between_vertices+lo),(hi-lo)*sizeof(*between_vertices));
    C3D_BufInfo* buffers=C3D_GetBufInfo(); BufInfo_Init(buffers);
    BufInfo_Add(buffers,between_vertices,sizeof(*between_vertices),4,0x3210);
    set_projection(display);
    state_programmed=false;
    static PsrDrawState rd;
    for(unsigned i=0;i<nops;++i) {
        const Op* o=&ops[i];
        u32 cmd_size,cmd_offset;
        GPUCMD_GetBuffer(NULL,&cmd_size,&cmd_offset);
        if(cmd_offset+4096>cmd_size) { fence(); if(nvertices<total) nvertices=total; }
        switch(o->kind) {
        case OP_DRAW_ON: flush_batch(); break; /* always the one display image */
        case OP_CLEAR:
            flush_batch();
            if(o->u.clear.rt==display->target)
                C3D_RenderTargetClear(between_target.target,(C3D_ClearBits)o->u.clear.bits,o->u.clear.color,o->u.clear.depth);
            break;
        case OP_PROJECTION:
            flush_batch();
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,projection_uniform,&o->projection);
            break;
        case OP_SCISSOR:
            flush_batch(); scissor_open=o->rect!=0; set_letterbox_scissor(display);
            break;
        case OP_BATCH: {
            flush_batch();
            const BatchState* st=&o->u.batch.st;
            rd.geometry=st->geometry; rd.other_h=st->other_h; rd.other_l=st->other_l;
            rd.combine_h=st->combine_h; rd.combine_l=st->combine_l; rd.primitive=st->primitive;
            rd.environment=st->environment; rd.blend=st->blend; rd.fog=st->fog; rd.width=st->width;
            rd.prim_lod=st->prim_lod; rd.texture=st->texture;
            program_batch(&o->u.batch.key,&rd,o->rect!=0,o->u.batch.tex0,o->u.batch.tex1);
            batch_key=o->u.batch.key; batch_first=o->u.batch.first; batch_count=o->u.batch.count; batch_open=true;
            break;
        }
        }
    }
    flush_batch();
    buffers=C3D_GetBufInfo(); BufInfo_Init(buffers);
    BufInfo_Add(buffers,vertices,sizeof(*vertices),4,0x3210);
    if(nvertices<total) nvertices=total;
    between_target.drawn=true; between_target.draw_serial=gpu_task_serial; between_target.draw_seq=++draw_counter;
    active=last;
    if(active&&active->target) { C3D_FrameDrawOn(active->target); set_letterbox_scissor(active); }
    state_programmed=false;
}
/* The tick's own picture, a refresh after its in-between one: a frame with
 * nothing drawn, only the transfer. Once the in-between frame's queue is
 * done its picture is shown from the next refresh (pending_vblank); the
 * tick's may go out only after that refresh. `must` waits for it; otherwise
 * each step happens on a later call. Not while a frame of ours is open. */
static uint32_t pending_vblank;
static void present_pending(bool must) {
    if(pending_state==PENDING_NONE||(started&&!deferred)) return;
    if(pending_state==PENDING_QUEUED) {
        if(must) C3D_FrameBegin(0);
        else if(!C3D_FrameBegin(C3D_FRAME_NONBLOCK)) return; /* still drawing */
        pending_vblank=C3D_FrameCounter(0)+1u; pending_state=PENDING_READY;
        if(!must) { C3D_FrameEnd(GX_CMDLIST_FLUSH); return; } /* nothing drawn or linked */
    } else {
        if(!must&&(int32_t)(C3D_FrameCounter(0)-pending_vblank)<0) return;
        C3D_FrameBegin(0);
    }
    if(must) ++stat_tick_forced; else ++stat_tick_served;
    /* At most ~50 ms, in case refreshes stop (e.g. the Rosalina menu). */
    const uint64_t wait_started=svcGetSystemTick();
    while((int32_t)(C3D_FrameCounter(0)-pending_vblank)<0&&
          svcGetSystemTick()-wait_started<SYSCLOCK_ARM11/20u) {
        svcSleepThread(1000000LL);
    }
    Target* const t=pending_tick;
    pending_state=PENDING_NONE; pending_tick=NULL;
    if(t&&t->target) {
        swap_queued=true;
        C3D_FrameDrawOn(t->target);
        C3D_RenderTargetSetOutput(t->target,GFX_TOP,GFX_LEFT,pending_flags);
        shown_valid=true; shown_surface=t->target; shown_seq=t->draw_seq; shown_flags=pending_flags;
        shown_newest_seq=t->draw_seq; shown_newest_ms=osGetTime();
        /* 'P' b bit 11: the tick picture of a re-projected frame. */
        psr_rsp_timeline('P',t->address,0x800u);
        display_presented=true; last_gpu_present=osGetTime();
        ++cpu_presents;
    }
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
}
void psr_gpu_pause_present_finish(void) {
    present_pending(true);
    C3Di_RenderQueueWaitDone();
    C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_LEFT,0);
    C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_RIGHT,0);
    forget_shown();
}
/* ZR diagnostics: the top screen as a 400x240 BMP next to boot.log.  The
 * display target is the rotated 240x400 screen buffer and the linear RGBA8
 * transfer keeps that layout, so screen column X is transfer row X and screen
 * row Y is column 239-Y -- the mapping psr_gpu_cpu_framebuffer writes with. */
static bool screenshot_requested;
static unsigned screenshot_index;
void psr_gpu_request_screenshot(void) { screenshot_requested=true; }
/* A 480-column display image goes to the screen through the transfer's
 * 2:1 average along that axis. */
/* An RGB565 surface goes to an RGB565 screen: the transfer engine does not
 * widen 16-bit pixels (3dbrew: RGB565 -> RGB8 raises no interrupt, and the
 * queue would wait on it forever). */
static uint32_t display_transfer(const Target* t) {
    const C3D_FrameBuf* fb=&t->target->frameBuf;
    uint32_t flags=transfer;
    if(surface_565(t->target))
        flags=(flags&~(GX_TRANSFER_IN_FORMAT(7u)|GX_TRANSFER_OUT_FORMAT(7u)))|
              GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB565)|GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565);
    if(fb->width!=480u) return flags;
    return flags|GX_TRANSFER_SCALING(fb->height==800u?GX_TRANSFER_SCALE_XY:GX_TRANSFER_SCALE_X);
}
/* The top screen's format follows the surface shown: RGB565 for a 640x480
 * screen, BGR8 for the rest and for the CPU's own pictures. libctru keeps
 * the BGR8-sized framebuffers, so switching allocates nothing. The queue
 * must be done first: a frame still in flight was transferred for the old
 * format. */
static GSPGPU_FramebufferFormat top_wanted;
static void top_format_between(void) {
    C3Di_RenderQueueWaitDone();
    gfxSetScreenFormat(GFX_TOP,top_wanted);
}
static void top_format(bool rgb565) {
    const GSPGPU_FramebufferFormat f=rgb565?GSP_RGB565_OES:GSP_BGR8_OES;
    if(gfxGetScreenFormat(GFX_TOP)==f) return;
    top_wanted=f;
    forget_shown();
    if(started) { fence_with(top_format_between); inflight_lo=inflight_hi=0; }
    else top_format_between();
    static unsigned logged;
    if(logged++<16u) psr_log("PICA top screen %s",rgb565?"RGB565":"BGR8");
}
static bool ensure_readback(unsigned pixels);
/* A target's pixels into the readback buffer, linear, whole and finished.
 * The transfer engine's completion event is latched and can be stale, so
 * marker words on the last line (written last) are polled until overwritten. */
static uint64_t t_readback_sync; /* this readback's sync_readback time ('k') */
/* A transfer this readback pass whose width is not a multiple of 16 (the
 * 100-wide "Checking Pokemon" panels, 104 columns): the fade copy's DMA
 * after one never finished (frame_texture_dma). */
static bool odd_transfer;
static void sync_readback(const Target* t,unsigned stride,unsigned rows) {
    psr_gpu_phase="readback";
    if(stride&15u) odd_transfer=true;
    const uint64_t sync_started=svcGetSystemTick();
    /* An RGB565 surface comes back as RGB565 (the transfer does not widen
     * it) in the first half of the buffer, and is widened below. */
    const bool half=surface_565(t->target);
    const GX_TRANSFER_FORMAT fmt=half?GX_TRANSFER_FMT_RGB565:GX_TRANSFER_FMT_RGBA8;
    const unsigned line_words=half?stride/2u:stride;
    const size_t image_bytes=(size_t)stride*rows*(half?2u:4u);
    const uint32_t mark=0x5A17C3E1u; /* alpha E1: no target writes it */
    uint32_t* last=readback+(size_t)(rows-1u)*line_words;
    last[0]=mark; last[line_words/2u]=mark; last[line_words-1u]=mark;
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)last,line_words*sizeof(*readback));
    C3D_SyncDisplayTransfer((u32*)t->target->frameBuf.colorBuf,GX_BUFFER_DIM(stride,rows),
        readback,GX_BUFFER_DIM(stride,rows),
        GX_TRANSFER_OUT_TILED(0)|GX_TRANSFER_RAW_COPY(0)|GX_TRANSFER_FLIP_VERT(0)|
        GX_TRANSFER_IN_FORMAT(fmt)|GX_TRANSFER_OUT_FORMAT(fmt)|
        GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    svcInvalidateProcessDataCache(CUR_PROCESS_HANDLE,(u32)readback,image_bytes);
    /* Cache maintenance by system call, not GSPGPU_*DataCache: those are
     * requests to the GSP service, ~360 us a poll on the console (5.9 of the
     * GPU fade conversion's 7.2 ms). Bounded by time, 50 ms (and by 2000
     * polls, for the PC bench whose sleeps and transfers do nothing). */
    unsigned waits=0;
    const uint64_t poll_started=svcGetSystemTick();
    bool gave_up=false;
    while(last[0]==mark||last[stride/2u]==mark||last[stride-1u]==mark) {
        if(svcGetSystemTick()-poll_started>SYSCLOCK_ARM11/20u||waits>=2000u) { gave_up=true; break; }
        svcSleepThread(25000);
        svcInvalidateProcessDataCache(CUR_PROCESS_HANDLE,(u32)last,line_words*sizeof(*readback));
        ++waits;
    }
    /* The last line was written last, but not every earlier cache line
     * need have been re-read after it: take the whole image again. */
    if(waits) svcInvalidateProcessDataCache(CUR_PROCESS_HANDLE,(u32)readback,image_bytes);
    if(half) {
        /* RGB565 -> RRGGBBAA in place, from the end: pixel i's word covers
         * halfwords 2i and 2i+1, both already read. */
        const uint16_t* src=(const uint16_t*)readback;
        for(size_t i=(size_t)stride*rows;i--;) {
            const uint32_t p=src[i],r=p>>11,g=(p>>5)&63u,b=p&31u;
            readback[i]=((r<<3|r>>2)<<24)|((g<<2|g>>4)<<16)|((b<<3|b>>2)<<8)|0xFFu;
        }
        /* Clean again before the GPU next writes this buffer (ensure_readback). */
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)readback,(size_t)stride*rows*sizeof(*readback));
    }
    t_readback_sync+=svcGetSystemTick()-sync_started;
    static unsigned logged;
    if(waits&&logged++<16u)
        psr_log("PICA readback %08lX waited %u x 25 us for its transfer%s",(unsigned long)t->address,waits,
                gave_up?" (gave up)":"");
}
/* present_log, oldest first, as presentaciones-NNN.txt beside the screenshot. */
static void save_present_log(unsigned index) {
    char path[256];
    snprintf(path,sizeof(path),"%s/presentaciones-%03u.txt",psr_dump_directory(),index);
    FILE* f=fopen(path,"w");
    if(!f) return;
    fprintf(f,"# frame serial vi out right draw_seq cover_seq shown_cover flags\n"
              "# flags: 1 VI black, 2 3D scene, 4 right eye drawn, 8 3D pair, 16 held, 32 held by the guard,\n"
              "#        64 drew a screen, 128 presented, 256 3D on after, 512 image covered this task\n");
    const unsigned n=present_log_next<PRESENT_LOG?present_log_next:PRESENT_LOG;
    for(unsigned k=0;k<n;++k) {
        const typeof(present_log[0])* e=&present_log[(present_log_next-n+k)%PRESENT_LOG];
        fprintf(f,"%u %u %08lX %08lX %08lX %lu %lu %lu %03X\n",e->frame,e->serial,(unsigned long)e->vi,(unsigned long)e->out,
                (unsigned long)e->right,(unsigned long)e->draw_seq,(unsigned long)e->cover_seq,(unsigned long)e->shown_cover,
                (unsigned)e->flags);
    }
    fclose(f);
}
/* suffix: "" for the picture, "-right" for the right eye in 3D. */
static void save_screenshot(const Target* t,const char* suffix) {
    unsigned stride=t->target->frameBuf.width, rows=t->target->frameBuf.height;
    if((stride!=240u&&stride!=480u)||(rows!=400u&&!(rows==800u&&stride==480u))) {
        psr_log("screenshot skipped: display target %ux%u",stride,rows); return;
    }
    if(!ensure_readback(stride*rows)) return;
    /* A 480-column image comes back whole and is averaged here (a scaled
     * transfer into a linear buffer does not work). */
    uint32_t* raw=readback;
    sync_readback(t,stride,rows);
    if(stride==480u&&rows==800u) {
        /* 2x2 blocks, compacted in place as below. */
        for(unsigned x=0;x<400u;++x) for(unsigned r=0;r<240u;++r) {
            const uint32_t* q=raw+(2u*x)*480u+2u*r;
            const uint32_t a=q[0],b=q[1],c=q[480],d=q[481];
            readback[x*240u+r]=(((((a>>2)&0x3F3F3F3Fu)+((b>>2)&0x3F3F3F3Fu)+
                                 ((c>>2)&0x3F3F3F3Fu)+((d>>2)&0x3F3F3F3Fu))));
        }
        GSPGPU_FlushDataCache(readback,240u*400u*sizeof(*readback));
    } else if(stride==480u) {
        /* Compact in place: each output index is behind the source pair,
         * so later pairs are never overwritten. This avoids a late linear
         * allocation after the Gallery and VS texture caches fill memory. */
        for(unsigned x=0;x<400u;++x) for(unsigned r=0;r<240u;++r) {
            const uint32_t a=raw[x*480u+2u*r],b=raw[x*480u+2u*r+1u];
            readback[x*240u+r]=(((a>>1)&0x7F7F7F7Fu)+((b>>1)&0x7F7F7F7Fu));
        }
        /* CPU writes must be clean before the GPU next reuses this buffer. */
        GSPGPU_FlushDataCache(readback,240u*400u*sizeof(*readback));
    }
    char path[192];
    snprintf(path,sizeof(path),"%s/screenshot-%03u%s.bmp",psr_dump_directory(),screenshot_index,suffix);
    FILE* f=fopen(path,"wb");
    if(!f) { psr_log("screenshot open failed: %s",path); return; }
    static const uint8_t header[54]={'B','M',0x36,0x65,0x04,0x00,0,0,0,0,54,0,0,0,40,0,0,0,
        0x90,0x01,0,0,0xF0,0,0,0,1,0,24,0,0,0,0,0,0x00,0x65,0x04,0x00,
        0x13,0x0B,0,0,0x13,0x0B,0,0,0,0,0,0,0,0,0,0};
    fwrite(header,1,sizeof(header),f);
    static uint8_t line[1200];
    for(unsigned r=0;r<240u;++r) { /* BMP rows run bottom-up: r=0 is screen row 239. */
        for(unsigned x=0;x<400u;++x) {
            uint32_t pixel=readback[x*240u+r];
            line[x*3u]=(uint8_t)(pixel>>8); line[x*3u+1u]=(uint8_t)(pixel>>16); line[x*3u+2u]=(uint8_t)(pixel>>24);
        }
        fwrite(line,1,sizeof(line),f);
    }
    fclose(f);
    psr_log("screenshot written: %s",path);
}
/* psr_video.h: the frame-rate readout, "game/present" (graphics tasks
 * submitted / frames presented), drawn on the bottom screen by the port
 * menu (psr_tpak_view.h). */
static bool fps_overlay_enabled;
static unsigned fps_game_tenths,fps_present_tenths;
void psr_gpu_set_fps_overlay(bool on) { fps_overlay_enabled=on; }
bool psr_gpu_fps_overlay(void) { return fps_overlay_enabled; }
static unsigned short fps_history[PSR_FPS_HISTORY];
static unsigned fps_history_count,fps_history_next;
static PsrPerfStats perf_stats;
void psr_gpu_set_fps(unsigned game_tenths,unsigned present_tenths) {
    fps_game_tenths=game_tenths; fps_present_tenths=present_tenths;
    fps_history[fps_history_next]=(unsigned short)(game_tenths>65535u?65535u:game_tenths);
    fps_history_next=(fps_history_next+1u)%PSR_FPS_HISTORY;
    if(fps_history_count<PSR_FPS_HISTORY) ++fps_history_count;
}
unsigned psr_gpu_fps_history(unsigned short* out) {
    const unsigned first=(fps_history_next+PSR_FPS_HISTORY-fps_history_count)%PSR_FPS_HISTORY;
    for(unsigned i=0;i<fps_history_count;++i) out[i]=fps_history[(first+i)%PSR_FPS_HISTORY];
    return fps_history_count;
}
void psr_gpu_set_perf(const PsrPerfStats* s) { const unsigned serial=perf_stats.serial+1u; perf_stats=*s; perf_stats.serial=serial; }
void psr_gpu_perf(PsrPerfStats* s) { *s=perf_stats; }
void psr_gpu_fps(unsigned* game_tenths,unsigned* present_tenths) {
    *game_tenths=fps_game_tenths; *present_tenths=fps_present_tenths;
}
/* CPU time from psr_gpu_begin to the end of a frame that drew something,
 * smoothed over about eight frames (developer overlay). */
static unsigned dev_frame_us;
void psr_gpu_dev_stats(PsrGpuDevStats* s) {
    s->frame_us=dev_frame_us; s->tex_kib=(texture_bytes+background_reserved_bytes)/1024u; s->tex_budget_kib=(TEXTURE_BUDGET+background_reserved_bytes)/1024u;
    s->tex_entries=ntextures; s->targets=0;
    for(unsigned i=0;i<MAX_TARGETS;++i) s->targets+=targets[i].target!=NULL;
    s->targets+=stereo_target.target!=NULL;
}
static void stereo_update_convergence(void) {
    if(stereo_w_samples<24u) return;
    const unsigned target=stereo_w_samples*3u/10u;
    unsigned sum=0,bin=0;
    for(;bin<64u;++bin) { sum+=stereo_w_bins[bin]; if(sum>target) break; }
    /* Smoothed scene depth (log only). */
    const float depth=exp2f(((float)bin+0.5f)*0.25f)*1.1f;
    if(stereo_scene_depth<=0.0f) stereo_scene_depth=depth;
    else stereo_scene_depth=exp2f(log2f(stereo_scene_depth)*0.9f+log2f(depth)*0.1f);
}
static void psr_gpu_end_impl(void);
void psr_gpu_end(void) { psr_phase=PSR_PH_GPU_END; psr_gpu_end_impl(); psr_phase=PSR_PH_OUT; }
static void psr_gpu_end_impl(void) {
    psr_gpu_phase="end";
    if(!started) return;
    t_replay=0;
    if(deferred) { ending=true; promote(); ending=false; t_replay_sum+=t_replay; }
    bool between_ready=false;
    if(reproject_frame) {
        flush_batch();
        if(reproject_unsafe) ++stat_rp_unsafe;
        else if(reproject_exposed) ++stat_rp_exposed;
        else if(!record_display) ++stat_rp_display;
        else if(!reproj_count) ++stat_rp_nocam;
        else { replay_between(); between_ready=true; ++stat_reprojected; }
        reproject_frame=false;
    }
    if(letterbox_scissor) { flush_batch(); set_letterbox_scissor(NULL); }
    psr_gfx_set_reproject_margin(0.0f);
    margin_frame=false;
    if(offscreen_recent) --offscreen_recent;
    flush_batch();
    /* Frames without a 3D model stay in 3D too, as long as the right eye
     * was drawn in this 3D mode (stereo_scene). */
    stereo_in_frame=stereo_fanout&&stereo_target.drawn&&!black;
    if(stereo_in_frame) ++stereo_rendered;
    stereo_update_convergence();
    /* The frame is submitted without waiting; the next psr_gpu_begin waits
     * instead. The GPU reads only the vertex array and textures flushed here.
     * No surface but the one shown below stays linked to the screen. */
    flush_texture_writes();
    if(nvertices>segment_lo)
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)(vertices+segment_lo),(nvertices-segment_lo)*sizeof(*vertices));
    /* What the PICA reads after this frame end, while the next task may
     * already be written (psr_gpu_begin). */
    inflight_lo=segment_lo; inflight_hi=nvertices;
    C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_LEFT,0);
    C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_RIGHT,0);
    Target* output=NULL;
    if(!black) {
        for(unsigned i=0;i<MAX_TARGETS;++i) if(targets[i].used&&targets[i].address==(vi&0x1fffffff)) output=&targets[i];
        if(output&&present_latest)
            for(unsigned i=0;i<MAX_TARGETS;++i)
                if(targets[i].used&&!targets[i].offscreen&&targets[i].draw_serial==gpu_task_serial) output=&targets[i];
    }
    if(stereo_in_frame) {
        /* VI may still name the previous framebuffer; pair the eyes by
         * address and task so both show the same moment. */
        Target* matching_left=NULL;
        for(unsigned i=0;i<MAX_TARGETS;++i)
            if(targets[i].used&&!targets[i].offscreen&&
               targets[i].address==stereo_target.address&&
               targets[i].draw_serial==gpu_task_serial)
                matching_left=&targets[i];
        if(matching_left) { output=matching_left; ++stereo_matched; }
        else { stereo_in_frame=false; ++stereo_unmatched; }
    }
    if(!output) stereo_in_frame=false;
    /* An RGB565 screen has an RGB565 framebuffer; the right eye is RGBA8. */
    if(output&&surface_565(output->target)) stereo_in_frame=false;
    /* A task with no new screen picture (or a black VI frame) keeps the last
     * 3D pair. Only a new picture without a right eye, or 90 frames without
     * one, turns 3D off. */
    static unsigned stereo_hold;
    bool drew_display=false;
    for(unsigned i=0;i<MAX_TARGETS;++i)
        if(targets[i].used&&!targets[i].offscreen&&targets[i].draw_serial==gpu_task_serial) drew_display=true;
    /* 3D shows the image drawn in this task, not the VI's (2D follows the VI
     * and never goes back to an older picture). Held instead, for a few
     * frames at most: a 3D pair whose image this task only drew over, begun
     * before the picture on screen, which this task's own frame began with a
     * full clear -- an old buffer touched up during a transition, which the
     * game does not show. */
    enum { GUARD_FRAMES=6 };
    static unsigned guard_skips;
    const bool guard_hold=stereo_in_frame&&stereo_output_active&&output&&shown_cover_seq&&
                          output->cover_serial!=gpu_task_serial&&
                          (int32_t)(output->cover_seq-shown_cover_seq)<0&&guard_skips<GUARD_FRAMES;
    if(guard_hold) { ++guard_skips; ++stereo_guarded; }
    else if(stereo_in_frame) guard_skips=0;
    const bool hold3d=guard_hold||(!stereo_in_frame&&stereo_output_active&&stereo_enabled&&stereo_slider>0.1f&&
                      (black||!drew_display)&&stereo_hold<90u);
    if(hold3d&&!guard_hold) ++stereo_hold; else if(stereo_in_frame) stereo_hold=0;
    const Target* const decided=output; /* for the present log */
    if(!hold3d&&stereo_output_active!=stereo_in_frame) {
        gfxSet3D(stereo_in_frame); stereo_output_active=stereo_in_frame; forget_shown();
        ++stereo_toggles;
    }
    if(hold3d) output=NULL; /* neither eye changes: nothing is linked */
    bool presented=false;
    if(!stereo_in_frame&&stereo_target.target)
        C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_RIGHT,0);
    if(black) C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_LEFT,0);
    else {
        /* Only a surface shaped for the screen (240 or 480 columns, 400 or
         * 800 rows) may be transferred to it: anything larger overruns the
         * top framebuffer into the bottom one. */
        if(output&&output->target) {
            const unsigned fw=output->target->frameBuf.width,fh=output->target->frameBuf.height;
            if(!((fw==240u||fw==480u)&&(fh==400u||(fh==800u&&fw==480u)))) {
                static unsigned refused;
                if(refused++<8u) psr_log("PICA present refused: %08lX has a %ux%u surface",
                                         (unsigned long)output->address,fw,fh);
                output=NULL;
            }
        }
        uint32_t flags=output?display_transfer(output):0u;
        const uint64_t present_ms=osGetTime();
        bool older=output&&!stereo_in_frame&&shown_newest_ms&&
                   present_ms-shown_newest_ms<100u&&(int32_t)(output->draw_seq-shown_newest_seq)<0;
        if(older) {
            /* VI is behind the screen: show the newest image this task drew. */
            Target* newest=NULL;
            for(unsigned i=0;i<MAX_TARGETS;++i) {
                Target* t=&targets[i];
                if(!t->used||t->offscreen||!t->target||t->draw_serial!=gpu_task_serial) continue;
                const unsigned fw=t->target->frameBuf.width,fh=t->target->frameBuf.height;
                if(!((fw==240u||fw==480u)&&(fh==400u||(fh==800u&&fw==480u)))) continue;
                if((int32_t)(t->draw_seq-shown_newest_seq)<=0) continue;
                if(!newest||(int32_t)(t->draw_seq-newest->draw_seq)>0) newest=t;
            }
            if(newest) {
                psr_rsp_timeline('b',output->address,shown_newest_seq-output->draw_seq);
                output=newest; older=false; flags=display_transfer(output);
            }
        }
        if(between_ready&&output!=record_display) between_ready=false;
        if(!between_ready&&output&&shown_valid&&!stereo_in_frame&&shown_surface==output->target&&
           shown_seq==output->draw_seq&&shown_flags==flags) {
            ++presents_skipped; /* nothing linked: the screen keeps showing it */
        } else if(older) {
            /* 'b': an older picture not put back; a = its image, b = how many
             * draws older than the one on screen. */
            psr_rsp_timeline('b',output->address,shown_newest_seq-output->draw_seq);
            ++presents_skipped;
        } else if(output) {
            /* b: present_latest | 3D picture << 8 | 3D scene << 10. */
            psr_rsp_timeline('P',output->address,(uint32_t)present_latest|(stereo_in_frame?0x100u:0u)|(stereo_fanout?0x400u:0u));
            shown_valid=!stereo_in_frame; shown_surface=output->target;
            shown_seq=output->draw_seq; shown_flags=flags;
            shown_newest_seq=output->draw_seq; shown_newest_ms=present_ms;
            shown_cover_seq=output->cover_serial==output->draw_serial?output->cover_seq:0u;
            presented=true;
            /* The next frame's static. */
            static uint32_t noise_seed=0x2545f491u;
            noise_seed=noise_seed*1664525u+1013904223u;
            noise_offset[0]=(float)(noise_seed>>16&255u)/256.0f;
            noise_offset[1]=(float)(noise_seed>>24)/256.0f;
            set_noise_uniform();
            /* citro3d transfers only the linked targets drawn on since the
             * last frame ended (fence() leaves none): mark the ones shown. */
#if PSR_INTERP60
            if(pace_active) {
                /* 'u': a tick waited for its in-between frame's refresh. */
                const uint64_t wait_started=svcGetSystemTick();
                while((int32_t)(C3D_FrameCounter(0)-pace_vblank)<0) C3D_FrameSync();
                const uint64_t waited=svcGetSystemTick()-wait_started;
                t_vblank+=waited;
                psr_rsp_timeline('u',(uint32_t)(waited/PSR_TICKS_PER_US),output->address);
            }
#endif
            if(swap_vblank_valid&&C3D_FrameCounter(0)==swap_vblank) {
                /* 'U': this present waited for a VBlank; a = microseconds. */
                const uint64_t wait_started=svcGetSystemTick();
                C3D_FrameSync();
                const uint64_t waited=svcGetSystemTick()-wait_started;
#if PSR_INTERP60
                t_vblank+=waited;
#endif
                psr_rsp_timeline('U',(uint32_t)(waited/PSR_TICKS_PER_US),output->address);
            }
            swap_queued=true;
            top_format(!between_ready&&surface_565(output->target));
            if(between_ready) {
                /* The in-between picture now; the tick's own one a refresh
                 * later (present_pending). */
                pending_tick=output; pending_flags=flags; pending_state=PENDING_QUEUED; shown_valid=false;
                C3D_FrameDrawOn(between_target.target);
                C3D_RenderTargetSetOutput(between_target.target,GFX_TOP,GFX_LEFT,flags);
            } else {
                C3D_FrameDrawOn(output->target);
                C3D_RenderTargetSetOutput(output->target,GFX_TOP,GFX_LEFT,flags);
            }
            if(stereo_in_frame) {
                /* citro3d transfers only targets drawn on this frame. */
                C3D_FrameDrawOn(stereo_target.target);
                C3D_RenderTargetSetOutput(stereo_target.target,GFX_TOP,GFX_RIGHT,display_transfer(&stereo_target));
            }
            display_presented=true; last_gpu_present=osGetTime();
        }
    }
    {
        /* flags: 1 black, 2 3D scene (fanout), 4 right eye drawn, 8 3D pair,
         * 16 held (no new picture), 32 held by the guard, 64 drew a screen,
         * 128 presented, 256 3D on after, 512 image covered this task. */
        const Target* const d=decided;
        typeof(present_log[0])* e=&present_log[present_log_next++%PRESENT_LOG];
        e->frame=frame_number; e->serial=gpu_task_serial; e->vi=vi; e->out=d?d->address:0u;
        e->right=stereo_target.drawn?stereo_target.address:0u;
        e->draw_seq=d?d->draw_seq:0u; e->cover_seq=d?d->cover_seq:0u; e->shown_cover=shown_cover_seq;
        e->flags=(uint16_t)((black?1u:0u)|(stereo_fanout?2u:0u)|(stereo_target.drawn?4u:0u)|(stereo_in_frame?8u:0u)|
                            (hold3d&&!guard_hold?16u:0u)|(guard_hold?32u:0u)|(drew_display?64u:0u)|(presented?128u:0u)|
                            (stereo_output_active?256u:0u)|(d&&d->cover_serial==gpu_task_serial?512u:0u));
    }
    const uint64_t end_started=svcGetSystemTick();
    C3D_FrameEnd(GX_CMDLIST_FLUSH); started=false;
    t_end=svcGetSystemTick()-end_started;
    if(screenshot_requested&&output) {
        screenshot_requested=false; ++screenshot_index;
        save_screenshot(output,"");
        save_present_log(screenshot_index);
        if(stereo_in_frame&&stereo_target.target) save_screenshot(&stereo_target,"-right");
        /* A re-projected frame: its in-between picture too. */
        if(between_ready&&between_target.target) save_screenshot(&between_target,"-between");
    }
    else if(screenshot_requested) {
        static unsigned pending_logged;
        if(pending_logged!=screenshot_index+1u) {
            pending_logged=screenshot_index+1u;
            save_present_log(screenshot_index+1u);
            psr_log("screenshot pending: screen shows no guest image (VI black=%u fb=%08lX)",(unsigned)black,(unsigned long)vi);
        }
    }
    uint64_t total=svcGetSystemTick()-frame_start_ticks;
    slow_report(total);
    memory_texture_summary((unsigned)(total/PSR_TICKS_PER_US));
    /* 'E': it ends; a = microseconds from its start, b = draws. */
    psr_rsp_timeline('E',(uint32_t)(total/PSR_TICKS_PER_US),frame_draws);
    const uint64_t accounted=t_fence+t_upload+t_hash+t_begin+t_end;
    uint64_t rest=accounted>total?0:total-accounted;
#if PSR_INTERP60
    {
        pace_active=false;
        const uint64_t wait=t_prevgpu+t_begin+t_fence+t_vblank,all=total+t_prevgpu;
        last_timing.total_us=(uint32_t)(all/PSR_TICKS_PER_US);
        last_timing.submit_us=(uint32_t)(t_end/PSR_TICKS_PER_US);
        last_timing.wait_us=(uint32_t)(wait/PSR_TICKS_PER_US);
        last_timing.vblank_us=(uint32_t)(t_vblank/PSR_TICKS_PER_US);
        const uint64_t busy=wait+t_end;
        last_timing.prep_us=(uint32_t)((all>busy?all-busy:0)/PSR_TICKS_PER_US);
        last_timing.gpu_draw_us=(uint32_t)(C3D_GetDrawingTime()*1000.0f);
    }
#endif
    if(frame_draws) {
        const unsigned us=(unsigned)(total/PSR_TICKS_PER_US);
        dev_frame_us=dev_frame_us?(dev_frame_us*7u+us)/8u:us;
    }
    ++frame_number;
    if(frame_draws) {
        ++draw_frame_number;
        if(scene_3d_tris>=16u) scene_3d_hold=60u;
        else if(scene_3d_hold) --scene_3d_hold;
        scene_3d_tris=0;
    }
    if(stereo_enabled&&frame_draws&&draw_frame_number&&!(draw_frame_number%120u)) {
        psr_log("stereo: right=%u paired=%u unpaired=%u toggles=%u guarded=%u convergence_w=%u scene_w=%u slider=%u/100",
                stereo_rendered,stereo_matched,stereo_unmatched,stereo_toggles,stereo_guarded,(unsigned)stereo_convergence,
                (unsigned)stereo_scene_depth,
                (unsigned)(osGet3DSliderState()*100.0f));
        stereo_rendered=stereo_matched=stereo_unmatched=stereo_toggles=stereo_guarded=0;
    }
    if(frame_draws && (draw_frame_number<=3 || !(draw_frame_number%PERF_EVERY) || perf_requested))
        psr_log("PICA perf: frame=%u submit_ms=%llu draws=%u batches=%u fences=%u uploads=%u hits=%u cache_kib=%u entries=%u"
                " us_total=%lu us_gpuwait=%lu us_upload=%lu us_tmemhash=%lu us_rest=%lu us_beginwait=%lu us_frameend=%lu"
                " us_upinit=%lu us_updecode=%lu us_upflush=%lu us_uppure=%lu us_upmip=%lu us_prevgpu=%lu presents_skipped=%u"
                " gpu_draw_ms=%.1f stereo=%u us_replay=%lu us_trifn=%lu us_texfn=%lu/%u us_program=%lu/%u us_drawcall=%lu",
            frame_number,(unsigned long long)(osGetTime()-frame_started_ms),frame_draws,
            frame_batches,frame_fences,frame_uploads,frame_hits,texture_bytes/1024,ntextures,
            (unsigned long)(total/PSR_TICKS_PER_US),(unsigned long)(t_fence/PSR_TICKS_PER_US),
            (unsigned long)(t_upload/PSR_TICKS_PER_US),(unsigned long)(t_hash/PSR_TICKS_PER_US),
            (unsigned long)(rest/PSR_TICKS_PER_US),
            (unsigned long)(t_begin/PSR_TICKS_PER_US),(unsigned long)(t_end/PSR_TICKS_PER_US),
            (unsigned long)(t_upinit/PSR_TICKS_PER_US),(unsigned long)(t_updecode/PSR_TICKS_PER_US),
            (unsigned long)(t_upflush/PSR_TICKS_PER_US),(unsigned long)(t_uppure/PSR_TICKS_PER_US),
            (unsigned long)(t_upmip/PSR_TICKS_PER_US),(unsigned long)(t_prevgpu/PSR_TICKS_PER_US),presents_skipped,
            (double)C3D_GetDrawingTime(),(unsigned)stereo_fanout,(unsigned long)(t_replay/PSR_TICKS_PER_US),
            (unsigned long)(t_trifn/PSR_TICKS_PER_US),(unsigned long)(t_texfn/PSR_TICKS_PER_US),n_texfn,
            (unsigned long)(t_program/PSR_TICKS_PER_US),n_program,(unsigned long)(t_drawcall/PSR_TICKS_PER_US));
    if(frame_draws && (draw_frame_number<=3 || !(draw_frame_number%PERF_EVERY) || perf_requested))
        psr_log("PICA readbacks: done=%u skipped=%u (redundant)",readbacks_done,readbacks_skipped);
    if(overlap_enabled&&frame_draws&&!(draw_frame_number%120u)) {
        /* Deferred frames record while the PICA draws; promoted ones were
         * replayed mid task; ineligible ones asked to defer but needed the
         * PICA idle first (texture trim, 3D eye, vertex room). */
        const unsigned n=stat_deferred?stat_deferred:1u;
        psr_log("overlap: deferred=%u promoted=%u ineligible=%u immediate=%u ops_max=%u us_replay_avg=%lu",
                stat_deferred,stat_promoted,stat_ineligible,stat_immediate,stat_ops_max,
                (unsigned long)(t_replay_sum/n/PSR_TICKS_PER_US));
        stat_deferred=stat_promoted=stat_ineligible=stat_immediate=stat_ops_max=0; t_replay_sum=0;
        /* tick pictures presented on time from psr_gpu_service, or forced
         * (waited for) at the next frame; skipped: promoted mid task, more
         * than one display image, no camera moved. */
        psr_log("reproject: frames=%u tick_served=%u tick_forced=%u skipped promoted/display/nocam/unsafe/exposed=%u/%u/%u/%u/%u",
                stat_reprojected,stat_tick_served,stat_tick_forced,stat_rp_promoted,stat_rp_display,stat_rp_nocam,stat_rp_unsafe,stat_rp_exposed);
        stat_rp_exposed=0;
        stat_reprojected=stat_tick_served=stat_tick_forced=stat_rp_promoted=stat_rp_display=stat_rp_nocam=stat_rp_unsafe=0;
    }
    perf_requested=false;
}
/* The N64 has one z-buffer, cleared before rendering into whichever colour
 * image comes next. Each clear is numbered, and a target takes it the first
 * time it is drawn on afterwards. */
static uint32_t depth_clear_serial=1;
/* 256 words spread over a guest colour image; *zero when all are 0. */
static uint32_t rdram_signature(uint32_t address,unsigned width,unsigned height,unsigned size,bool* zero) {
    const uint8_t* ram=psr_rdram();
    const uint32_t base=address&0x1fffffffu,bytes=width*height*(size==3u?4u:2u);
    *zero=false;
    if(!ram||!bytes||base>PSR_RDRAM_SIZE||bytes>PSR_RDRAM_SIZE-base) return 0;
    /* Nearly all zero counts as cleared. */
    uint32_t h=2166136261u; unsigned zeros=0;
    for(unsigned i=0;i<256u;++i) {
        const uint32_t off=(uint32_t)(((uint64_t)bytes*i/256u)&~3ull);
        uint32_t w; memcpy(&w,ram+base+off,4);
        zeros+=!w;
        h=(h^w)*16777619u;
    }
    *zero=zeros>=230u;
    return h;
}
/* The slot to give up for a new colour image, or NULL. Never the image being
 * drawn, `keep`, or the display buffer on screen. Free slots first, then
 * images the game has not selected this frame, then one whose render target
 * already has the wanted size (no VRAM churn), then the least recently used. */
/* A 640x480 screen had to drop to 480x400 (no VRAM for 480x800): the rest of
 * that mode's screens follow, so the game's double buffers match. */
static bool display_rows_400;
/* keep_hd: never another 640x480 screen (see the 480x800 allocation). */
static Target* spare_target(unsigned rw,unsigned rh,GPU_COLORBUF fmt,const Target* keep,bool with_target,bool keep_hd) {
    const uint32_t shown=vi&0x1fffffffu;
    Target* best=NULL; unsigned best_rank=~0u;
    for(unsigned i=0;i<MAX_TARGETS;++i) {
        Target* t=&targets[i];
        if(t==keep||t==active||(with_target&&!t->target)) continue;
        if(t->used&&!t->offscreen&&t->address==shown) continue;
        /* A 640x480 screen of the current mode (drawn in the last two frames:
         * the other half of the double buffer) stays. One of the previous
         * menu, idle since and not holding an unshown picture, goes: the
         * Pokédex brings two new screens while the menu's two still held
         * 1.5 MiB, and its second screen fell to 400 rows. */
        if(keep_hd&&t->used&&!t->offscreen&&t->width>=640u&&
           (frame_number-t->last_frame<3u||(!t->shown&&t->display_dirty))) continue;
        const bool fit=t->target&&t->target->frameBuf.width==rw&&t->target->frameBuf.height==rh&&
                       t->target->frameBuf.colorFmt==fmt;
        const unsigned rank=(t->used?4u:0u)|(t->used&&t->last_frame==frame_number?2u:0u)|(fit?0u:1u);
        if(!best||rank<best_rank||(rank==best_rank&&t->last_frame<best->last_frame)) { best=t; best_rank=rank; }
    }
    return best;
}
/* If the game assigns a new color image over pixels still waiting in an
 * offscreen target, the older image must reach RDRAM before the new GPU
 * target is cleared or drawn. Sorting readbacks by each target's most recent
 * draw is insufficient: the two targets may have interleaved draws, while
 * each target only tracks one accumulated dirty rectangle. */
static bool dirty_target_overlaps(const Target* t,uint32_t base,uint32_t end,
                                 unsigned width,unsigned height,unsigned size) {
    if(!t->used||!t->offscreen||!t->drawn||t->dx0>=t->dx1||t->dy0>=t->dy1) return false;
    /* Re-selecting the same image continues the existing GPU surface; it
     * does not overwrite the RDRAM image until this target is read back. */
    if((t->address&0x1fffffffu)==base&&t->width==width&&t->height==height&&t->size==size) return false;
    const unsigned bpp=t->size==3u?4u:2u;
    const uint32_t image=t->address&0x1fffffffu;
    if(!t->width||!t->height||image>PSR_RDRAM_SIZE||t->width>PSR_RDRAM_SIZE/bpp/t->height) return false;
    const uint32_t stride=t->width*bpp;
    const unsigned x0=t->dx0<t->width?t->dx0:t->width;
    const unsigned x1=t->dx1<t->width?t->dx1:t->width;
    const unsigned y0=t->dy0<t->height?t->dy0:t->height;
    const unsigned y1=t->dy1<t->height?t->dy1:t->height;
    for(unsigned y=y0;y<y1;++y) {
        const uint32_t row=image+y*stride+x0*bpp;
        const uint32_t row_end=image+y*stride+x1*bpp;
        if(row<end&&base<row_end) return true;
    }
    return false;
}
/* A new screen surface starts with the picture shown (psr_gpu_target), drawn
 * by the PICA: the shown surface sampled in place as bands of eight rows
 * (one tile row each, as frame_copy_record), nearest texels, alpha kept.
 * Not C3D_SyncTextureCopy: a transfer the GSP drops never raises its
 * interrupt and C3Di_RenderQueueWaitDone waits forever (frame_texture_dma).
 * Entering the Pokédex (two new 640x480 screens with VRAM nearly full) hung
 * the console that way: the next psr_gpu_begin waited on the queue. Inside
 * the open frame, after a fence; false (the caller clears) without room. */
static C3D_Tex seed_bands[100];
static bool seed_from_shown(Target* dst,const Target* src) {
    const C3D_FrameBuf* sf=&src->target->frameBuf;
    const C3D_FrameBuf* df=&dst->target->frameBuf;
    const unsigned sw=df->width,sh=df->height,nb=sh/8u;
    if(sf->width!=sw||sf->height!=sh||sf->colorFmt!=df->colorFmt||(sh&7u)||nb>100u||(sw!=240u&&sw!=480u)) return false;
    if(df->colorFmt!=GPU_RB_RGBA8&&df->colorFmt!=GPU_RB_RGB565) return false;
    u32* cmd_buf=NULL; u32 cmd_size=0,cmd_offset=0;
    GPUCMD_GetBuffer(&cmd_buf,&cmd_size,&cmd_offset);
    if(!cmd_buf||cmd_offset+8192u>cmd_size||nvertices+nb*4u>vertex_limit) return false;
    const bool half=df->colorFmt==GPU_RB_RGB565;
    const unsigned bpp=half?2u:4u,tw=sw<=256u?256u:512u;
    const char* const was=psr_gpu_phase; psr_gpu_phase="seed draw";
    flush_batch();
    restore();
    C3D_FrameDrawOn(dst->target);
    C3D_SetScissor(GPU_SCISSOR_DISABLE,0,0,0,0);
    C3D_Mtx m={0};
    m.r[0].x=1.0f; m.r[1].y=1.0f; m.r[2].z=0.5f; m.r[2].w=-0.5f; m.r[3].w=1.0f;
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,projection_uniform,&m);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,eye_uniform,0.0f,0.0f,0.0f,0.0f);
    for(unsigned i=0;i<6;++i) C3D_TexEnvInit(C3D_GetTexEnv(i));
    C3D_TexEnv* e=C3D_GetTexEnv(0);
    C3D_TexEnvSrc(e,C3D_Both,GPU_TEXTURE0,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(e,C3D_Both,GPU_REPLACE);
    C3D_TexEnvBufUpdate(C3D_Both,0);
    C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
    uint8_t* const pixels=(uint8_t*)sf->colorBuf;
    const float s1=(float)sw/(float)tw;
    const unsigned first=nvertices;
    for(unsigned b=0;b<nb;++b) {
        C3D_Tex* tex=&seed_bands[b];
        memset(tex,0,sizeof(*tex));
        tex->data=pixels+b*sw*8u*bpp;
        tex->fmt=half?GPU_RGB565:GPU_RGBA8;
        tex->width=(u16)tw; tex->height=8;
        tex->size=tw*8u*bpp;
        tex->param=GPU_TEXTURE_MAG_FILTER(GPU_NEAREST)|GPU_TEXTURE_MIN_FILTER(GPU_NEAREST)|
                   GPU_TEXTURE_WRAP_S(GPU_CLAMP_TO_EDGE)|GPU_TEXTURE_WRAP_T(GPU_CLAMP_TO_EDGE);
        const float y0=1.0f-(float)(b*8u)*(2.0f/(float)sh),y1=1.0f-(float)(b*8u+8u)*(2.0f/(float)sh);
        GpuVertex* v=&vertices[first+b*4u];
        const float px[4]={-1.0f,1.0f,-1.0f,1.0f},py[4]={y1,y1,y0,y0},ps[4]={0.0f,s1,0.0f,s1},pt[4]={0.0f,0.0f,1.0f,1.0f};
        for(unsigned i=0;i<4u;++i) {
            v[i].p[0]=px[i]; v[i].p[1]=py[i]; v[i].p[2]=0.0f; v[i].p[3]=1.0f;
            v[i].uv0[0]=ps[i]; v[i].uv0[1]=pt[i]; v[i].uv1[0]=v[i].uv1[1]=0.0f;
            v[i].c[0]=v[i].c[1]=v[i].c[2]=v[i].c[3]=1.0f;
        }
    }
    nvertices=first+nb*4u;
    flush_texture_writes();
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)(vertices+segment_lo),(nvertices-segment_lo)*sizeof(*vertices));
    for(unsigned b=0;b<nb;++b) {
        C3D_TexBind(0,&seed_bands[b]);
        C3D_DrawArrays(GPU_TRIANGLE_STRIP,(int)(first+b*4u),4);
    }
    /* Submitted now: a clear of this surface (a GX fill, rt_clear) queued
     * later runs after the copy, not before it. */
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    draws_since_split=0;
    restore();
    bind_active();
    static unsigned logged;
    if(logged++<16u) psr_log("PICA screen %08lX seeded from %08lX by the PICA (%ux%u)",
                             (unsigned long)dst->address,(unsigned long)src->address,sw,sh);
    psr_gpu_phase=was;
    return true;
}
static bool retain_composed_model(uint32_t base,uint32_t bytes);
static void note_composed(uint32_t base,uint32_t bytes,bool modeled,uint32_t clear);
void psr_gpu_target(uint32_t a,unsigned width,unsigned size,unsigned height) {
    psr_gpu_phase="target";
    flush_batch();
    bool offscreen=!psr_gfx_is_display_address(a,width);
    /* The first time a task leaves an offscreen image for the screen, commit
     * its images while the PICA has only them to draw. Once per task. */
    if(!stereo_right_pass&&!offscreen&&active&&active->offscreen&&active->drawn&&
       early_commit_task!=gpu_task_serial) {
        early_commit_task=gpu_task_serial;
        psr_gpu_readback(psr_rdram());
    }
    if(stereo_right_pass) {
        /* The first pass already composed every sampled image in RDRAM.
         * Replaying their draw commands would alter the guest and double the
         * expensive readbacks; only the final display image needs an eye. */
        stereo_skip_target=offscreen;
        if(offscreen) { active=NULL; return; }
        /* A single task can switch between display images. The right target
         * is reused, so do not let the previous image bleed into the one we
         * will pair with the left eye at presentation. */
        if(stereo_target.drawn&&stereo_target.address!=a) {
            C3D_RenderTargetClear(stereo_target.target,C3D_CLEAR_ALL,0x000000ff,0);
            stereo_target.drawn=false;
        }
        stereo_target.address=a; stereo_target.width=width; stereo_target.height=height;
        stereo_target.size=size; stereo_target.used=true; stereo_target.offscreen=false;
        active=&stereo_target;
        C3D_FrameDrawOn(stereo_target.target);
        set_projection(active);
        state_programmed=false;
        return;
    }
    /* A later color image can alias only part of an earlier image. Commit
     * precisely when its declared storage intersects pixels already drawn;
     * this keeps ordinary menu rendering asynchronous while preserving the
     * guest's write order at reused buffers. */
    if(width&&height&&(size==2u||size==3u)) {
        const uint32_t base=a&0x1fffffffu;
        const unsigned bpp=size==3u?4u:2u;
        if(base<=PSR_RDRAM_SIZE&&width<=PSR_RDRAM_SIZE/bpp/height) {
            const uint32_t end=base+width*height*bpp;
            bool overlap=false;
            for(unsigned i=0;i<MAX_TARGETS&&!overlap;++i)
                overlap=dirty_target_overlaps(&targets[i],base,end,width,height,size);
            if(overlap) {
                static unsigned overlap_syncs;
                if(overlap_syncs++<24u)
                    psr_log("PICA overlapping color image %08lX committed before reuse",(unsigned long)base);
                psr_gpu_readback(psr_rdram());
            }
        }
    }
    /* 640x480 screens render at 480x800 and the display transfer averages
     * 2:1 on both axes (display_transfer), so one-pixel lines survive.
     * Without the VRAM, 240x400. Offscreen surfaces are at least 64x64:
     * smaller ones never came back through the display transfer. */
    unsigned rw=offscreen?((width+7u)&~7u):(width>=640u?480u:240u);
    unsigned rh=offscreen?((height+7u)&~7u):(width>=640u&&!display_rows_400?800u:400u);
    if(offscreen&&rw<64u) rw=64u;
    if(offscreen&&rh<64u) rh=64u;
    /* Offscreen images stay RGBA8: their readback and the textures sampled
     * from them expect it. */
    const GPU_COLORBUF fmt=!offscreen&&width>=640u&&display_565?GPU_RB_RGB565:GPU_RB_RGBA8;
    Target* next=NULL;
    for(unsigned i=0;i<MAX_TARGETS;++i) if(targets[i].used&&targets[i].address==a) next=&targets[i];
    if(!next) next=spare_target(rw,rh,fmt,NULL,false,false);
    if(!next) next=&targets[target_replacements++%MAX_TARGETS];
    if(!width||!height||rw>1024u||rh>1024u) {
        psr_log("PICA invalid target dimensions: %ux%u",width,height);
        g_psr_running=false; return;
    }
    /* A display image's surface does not depend on its height. An image that
     * turns from offscreen to shown (or back) needs the other kind of surface. */
    bool fresh=!next->used||next->address!=a||next->width!=width||(offscreen&&next->height!=height)||
               next->size!=size||next->offscreen!=offscreen||
               /* A 640x480 screen still at 480x800 after the others dropped
                * to 480x400 (display_rows_400): it moves down too, but not
                * while on screen -- deleting the surface VI was showing hung
                * the PICA (back from the 3D map in Oak's lab). Not by
                * `shown`: it stays set once a buffer has been on screen, so
                * of a double-buffered menu one buffer kept 800 rows and the
                * other 400, and its text flickered (leaving Oak's lab). */
               (!offscreen&&next->target&&next->target->frameBuf.height!=rh&&
                (next->address&0x1fffffffu)!=(vi&0x1fffffffu));
    /* Back on 320x240 screens: the next 640x480 ones try 480x800 again. */
    if(fresh&&!offscreen&&width<640u) display_rows_400=false;
    const bool release_frame_hi=fresh&&!offscreen&&width<640u&&frame_hi.tex.data;
    if(fresh) {
        /* Commit a victim before its storage is cleared/reused. Other
         * offscreen images stay on the GPU until the game samples them
         * (psr_gpu_sync_range) or the task ends. */
        if(next->used&&!next->offscreen&&!next->shown&&next->display_dirty) next->want_sync=true;
        if(next->used&&((next->offscreen&&next->drawn)||next->want_sync)) psr_gpu_readback(psr_rdram());
        fence();
        /* Back on 320x240 screens: the queue is done (fence), so the 640x480
         * frame copy's memory goes back. */
        if(release_frame_hi) frame_hi_release();
        if(!next->target||next->target->frameBuf.width!=rw||next->target->frameBuf.height!=rh||
           next->target->frameBuf.colorFmt!=fmt) {
            /* Citro3D forbids deleting render targets inside a frame; and
             * the queue may still present or transfer it: wait for the PICA. */
            C3D_FrameEnd(GX_CMDLIST_FLUSH);
            if(next->target) { C3Di_RenderQueueWaitDone(); C3D_RenderTargetDelete(next->target); }
            /* Its surface is gone: nothing may draw on or read it back until
             * the new one exists. */
            next->target=NULL; next->used=false; next->drawn=false; next->want_sync=false;
            if(active==next) active=NULL;
            next->target=C3D_RenderTargetCreate(rw,rh,fmt,-1);
            /* The fade conversion's VRAM surface goes before any slot. */
            if(!next->target&&convert_release_vram()) next->target=C3D_RenderTargetCreate(rw,rh,fmt,-1);
            if(!next->target) {
                /* Out of VRAM for another slot: give up other slots' render
                 * targets instead of ending the session. */
                /* We may have deferred other panels' readbacks.  A failed
                 * allocation leaves us outside a frame, so enter one to
                 * commit them before choosing a different victim. */
                C3D_FrameBegin(0);
                psr_gpu_readback(psr_rdram());
                fence();
                C3D_FrameEnd(GX_CMDLIST_FLUSH);
                /* VRAM is a heap: keep freeing until the new one fits. A
                 * display image drops to a smaller surface only when nothing
                 * is left to free. */
                unsigned freed=0;
                for(;;) {
                    while(!next->target) {
                        /* Not another 640x480 screen's surface for a
                         * supersampled one: the Pokédex's two screens (1.5 MiB
                         * each at 480x800) gave up each other's at every swap,
                         * and after one such swap the PICA never finished its
                         * queue. 480x400 first (the fallback below). The last
                         * mode's 320x240 screens and idle offscreen images may
                         * go: stopping at the first screen found kept those
                         * (~750 KiB) and the menu after Oak's lab fell to 400
                         * rows with 1 MiB free in pieces. */
                        Target* spare=spare_target(rw,rh,fmt,next,true,!offscreen&&rh==800u);
                        if(!spare) break;
                        if(spare->target->frameBuf.width==rw&&spare->target->frameBuf.height==rh&&spare->target->frameBuf.colorFmt==fmt) next->target=spare->target;
                        else {
                            C3D_RenderTargetDelete(spare->target);
                            next->target=C3D_RenderTargetCreate(rw,rh,fmt,-1);
                        }
                        spare->target=NULL; spare->used=false; spare->drawn=false;
                        ++freed;
                    }
                    if(next->target||offscreen) break;
                    static unsigned fallbacks;
                    if(rh==800u) {
                        rh=400u;
                        /* All of this mode's screens at 400 rows: alternating
                         * 800 and 400 made text flicker frame by frame. */
                        display_rows_400=true;
                        if(fallbacks++<8u) psr_log("PICA display %08lX at 400 rows: no VRAM for 800",(unsigned long)a);
                    } else if(rw==480u) {
                        rw=240u;
                        if(fallbacks++<8u) psr_log("PICA display %08lX at 240 columns: no VRAM for 480",(unsigned long)a);
                    } else break;
                    next->target=C3D_RenderTargetCreate(rw,rh,fmt,-1);
                }
                if(!next->target) {
                    psr_log("PICA target allocation failed: %ux%u",rw,rh);
                    g_psr_running=false; active=NULL; started=false; return;
                }
                if(targets_logged<96) psr_log("PICA target VRAM full, %u slot(s) given up for %ux%u",freed,rw,rh);
            }
            C3D_FrameBegin(0);
        }
        /* A recycled GPU slot does not erase the guest's RDRAM image: keep
         * its model classification while those bytes are unchanged. */
        const uint32_t image_base=a&0x1fffffffu;
        const uint32_t image_bytes=width*height*(size==3u?4u:2u);
        const bool keep_model=offscreen&&retain_composed_model(image_base,image_bytes);
        next->address=a; next->used=true; next->drawn=false; next->modeled=keep_model; next->clear_rgba=0; next->clear_alpha0=false; next->cvg_art=false; next->ncov=0;
        next->created_seq=++draw_counter;
        next->shown=!black&&a==(vi&0x1fffffffu); next->display_dirty=false; next->want_sync=false; next->depth_task=0;
        next->offscreen=offscreen; next->width=width; next->height=height; next->size=size;
        next->seed_pending=offscreen&&(size==2u||size==3u);
        next->dx0=width; next->dy0=height; next->dx1=0; next->dy1=0;
        if(offscreen) {
            psr_gpu_forget_composed(a,image_bytes);
            if(keep_model) note_composed(image_base,image_bytes,true,0u);
        }
        /* Una imagen de pantalla nueva (o una superficie recuperada por falta
         * de VRAM) empieza con lo que se está mostrando, no en negro: el
         * framebuffer de la N64 conserva su contenido y los fundidos a blanco
         * al entrar o salir de un modo se pintan encima. En negro dejaban
         * franjas grises y negras unos cuadros. */
        Target* shown_src=NULL;
        if(!offscreen) for(unsigned i=0;i<MAX_TARGETS;++i) {
            Target* t=&targets[i];
            if(t!=next&&t->target&&t->used&&!t->offscreen&&t->address==(vi&0x1fffffffu)&&
               t->target->frameBuf.width==next->target->frameBuf.width&&t->target->frameBuf.height==next->target->frameBuf.height&&
               t->target->frameBuf.colorFmt==next->target->frameBuf.colorFmt) shown_src=t;
        }
        if(shown_src&&started) fence();   /* la imagen mostrada, terminada */
        if(shown_src&&started&&seed_from_shown(next,shown_src)) {
            if(next->target->frameBuf.depthBuf) C3D_RenderTargetClear(next->target,C3D_CLEAR_DEPTH,0,0);
            next->chain_ok=false; chain_depth_clear(next);
        } else {
            target_clear_all(next->target);
            chain_color_clear(next,0x000000ffu); chain_depth_clear(next);
        }
        memset(next->written,0,sizeof(next->written)); next->written_next=0;
        next->draw_seq=++draw_counter; /* cleared: not the image last shown */
        next->cover_seq=next->draw_seq; next->cover_serial=gpu_task_serial;
        if(stereo_fanout&&stereo_target.target&&stereo_target.drawn&&stereo_target.address==a) {
            C3D_RenderTargetClear(stereo_target.target,C3D_CLEAR_ALL,0x000000ff,0);
            stereo_target.drawn=false;
        }
        /* 'T': a new image took a GPU slot; b = width << 16 | height. */
        psr_rsp_timeline('T',a,((uint32_t)width<<16)|height);
        if(targets_logged++<96)
            psr_log("PICA framebuffer %08lX width=%u height=%u size=%u offscreen=%u",
                    (unsigned long)a,width,height,size,(unsigned)offscreen);
    }
    const unsigned prev_height=next->height;
    next->height=height;
    if(!next->offscreen) {
        /* Display images are never written back, so an RDRAM change came
         * from the CPU. A new all-black sample means the CPU cleared the
         * buffer: clear ours too. */
        bool zero=false;
        const uint32_t sig=rdram_signature(a,width,height,size,&zero);
        /* Only against the same height: the samples of a 387-row and a
         * 480-row view of one buffer differ without the CPU touching it. */
        if(!fresh&&prev_height==height&&sig!=next->rdram_sig&&zero) {
            gpu_clear(next->target,C3D_CLEAR_COLOR,0x000000ff,0);
            if(stereo_fanout&&stereo_target.target&&stereo_target.drawn&&stereo_target.address==a)
                gpu_clear(stereo_target.target,C3D_CLEAR_COLOR,0x000000ff,0);
            if(targets_logged++<96) psr_log("PICA framebuffer %08lX cleared by the CPU",(unsigned long)a);
        }
        next->rdram_sig=sig; next->rdram_zero=zero;
    }
    active=next;
    active->last_frame=frame_number;
    if(active->offscreen) offscreen_recent=90u;
    bind_active();
    set_projection(active);
    if(active->depth_serial!=depth_clear_serial) {
        if(active->target->frameBuf.depthBuf) gpu_clear(active->target,C3D_CLEAR_DEPTH,0,0);
        chain_depth_clear(active);
        if(stereo_fanout&&!active->offscreen&&active->width==320u&&stereo_target.target&&
           stereo_target.drawn&&stereo_target.address==active->address)
            gpu_clear(stereo_target.target,C3D_CLEAR_DEPTH,0,0);
        active->depth_serial=depth_clear_serial;
    }
    /* prueba-640.txt: the other buffer of this 640x480 screen, as a fade
     * would sample it (frame_hi_test). */
    if(frame_hi_test&&!stereo_right_pass&&!active->offscreen&&active->width==640u&&
       !frame_hi_draw_failed&&frame_hi_checked<3u&&frame_hi_test_task!=gpu_task_serial) {
        for(unsigned i=0;i<MAX_TARGETS;++i) {
            Target* u=&targets[i];
            if(u==active||!u->used||u->offscreen||u->width!=640u||!u->drawn||!u->display_dirty) continue;
            frame_hi_test_task=gpu_task_serial;
            frame_hi_testing=true;
            psr_gpu_sync_range(psr_rdram(),u->address&0x1fffffffu,2u);
            frame_hi_testing=false;
            break;
        }
    }
}

/* Grows an offscreen target's drawn rectangle by one primitive. The offscreen
 * projection maps guest clip x in [-1,1] onto the image width and y onto
 * width * 3/4 rows (set_projection), so the same mapping gives guest pixels
 * here. Rounded outward: the rasterizer and the linear filter touch the edge. */
static void note_drawn_area(Target* t,const PsrVertex v[3]) {
    const float rows=(float)t->width*0.75f;
    for(unsigned i=0;i<3;++i) {
        const float w=v[i].p[3];
        if(!(w>1e-6f||w<-1e-6f)) { t->dx0=0; t->dy0=0; t->dx1=t->width; t->dy1=t->height; return; }
        const float fx=(v[i].p[0]/w+1.0f)*0.5f*(float)t->width;
        const float fy=(1.0f-v[i].p[1]/w)*0.5f*rows;
        /* Out of any sane range (NaN included): fall back to the whole image. */
        if(!(fx>-100000.0f&&fx<100000.0f&&fy>-100000.0f&&fy<100000.0f)) {
            t->dx0=0; t->dy0=0; t->dx1=t->width; t->dy1=t->height; return;
        }
        int x0=(int)fx-1,y0=(int)fy-1,x1=(int)fx+2,y1=(int)fy+2;
        if(x0<0) x0=0;
        if(y0<0) y0=0;
        if(x1<0) x1=0;
        if(y1<0) y1=0;
        if((unsigned)x0<t->dx0) t->dx0=(unsigned)x0;
        if((unsigned)y0<t->dy0) t->dy0=(unsigned)y0;
        if((unsigned)x1>t->dx1) t->dx1=(unsigned)x1;
        if((unsigned)y1>t->dy1) t->dy1=(unsigned)y1;
    }
}
static unsigned readbacks_logged;
/* Reads one offscreen target back into guest RDRAM in the color-image format
 * the game declared for it. psr_framebuffer_copy restores transfer orientation. */
/* RDRAM ranges of the offscreen images read back so far (newest last). */
enum { COMPOSED_RANGES=48 };
static struct { uint32_t base,end,sig,checked_task,watch_sig,clear; bool modeled; } composed_ranges[COMPOSED_RANGES];
/* composed_clear (declared above): the matching range's clear, set by
 * composed_source with its result. */
static unsigned composed_next;
static uint32_t composed_generation;
/* A sampled signature missed small CPU edits to reused panel storage.  Check
 * every word when a task first uses the image; subsequent draws in that task
 * use the memo below.  The largest menu panel is only about 106 KiB. */
static uint32_t range_signature(uint32_t base,uint32_t bytes) {
    const uint8_t* ram=psr_rdram();
    if(!ram||!bytes||base>PSR_RDRAM_SIZE||bytes>PSR_RDRAM_SIZE-base) return 0;
    uint32_t h=2166136261u;
    for(uint32_t off=0;off+4u<=bytes;off+=4u) {
        uint32_t w; memcpy(&w,ram+base+off,4);
        h=(h^w)*16777619u;
    }
    for(uint32_t off=bytes&~3u;off<bytes;++off) h=(h^ram[base+off])*16777619u;
    h=(h^bytes)*16777619u;
    return h;
}
static bool retain_composed_model(uint32_t base,uint32_t bytes) {
    if(!bytes) return false;
    for(unsigned i=0;i<COMPOSED_RANGES;++i)
        if(composed_ranges[i].base==base&&composed_ranges[i].end==base+bytes&&
           composed_ranges[i].modeled&&
           range_signature(base,bytes)==composed_ranges[i].sig)
            return true;
    return false;
}
/* The clear a sampled copy treats as background: the image's alpha-0 clear
 * when its artwork was copied in with CVG_X_ALPHA, tagged in the alpha byte so
 * that a black clear is not 0 (none). The Mini-Game Park panels (FFFE) and the
 * minigame title banner (0000) compose this way. */
static uint32_t background_clear(const Target* t) {
    return t->clear_alpha0&&t->cvg_art?(t->clear_rgba&0xFFFFFF00u)|1u:0u;
}
static void note_composed(uint32_t base,uint32_t bytes,bool modeled,uint32_t clear) {
    ++composed_generation;
    const uint32_t sig=range_signature(base,bytes);
    for(unsigned i=0;i<COMPOSED_RANGES;++i)
        if(composed_ranges[i].base==base) {
            const bool replaced=composed_ranges[i].end<=base;
            composed_ranges[i].end=base+bytes;
            /* Once a model has been drawn into this image its clear is
             * background, whatever a later partial pass put there. */
            composed_ranges[i].modeled=replaced?modeled:(composed_ranges[i].modeled||modeled);
            composed_ranges[i].sig=sig; composed_ranges[i].checked_task=gpu_task_serial;
            composed_ranges[i].watch_sig=sig; composed_ranges[i].clear=clear;
            return;
        }
    composed_ranges[composed_next].base=base; composed_ranges[composed_next].end=base+bytes;
    composed_ranges[composed_next].modeled=modeled;
    composed_ranges[composed_next].sig=sig; composed_ranges[composed_next].checked_task=gpu_task_serial;
    composed_ranges[composed_next].watch_sig=sig; composed_ranges[composed_next].clear=clear;
    composed_next=(composed_next+1u)%COMPOSED_RANGES;
}
/* Another writer over a range: it holds no composed image any more. Logs who. */
void psr_gpu_note_write(const char* who,uint32_t base,uint32_t bytes) {
    ++composed_generation;
    base&=0x1fffffffu;
    for(unsigned i=0;i<COMPOSED_RANGES;++i)
        if(composed_ranges[i].base<base+bytes&&base<composed_ranges[i].end) {
            static unsigned logged;
            if(logged++<24u)
                psr_log("composed image %08lX-%08lX overwritten by %s %08lX+%lX",
                        (unsigned long)composed_ranges[i].base,(unsigned long)composed_ranges[i].end,
                        who,(unsigned long)base,(unsigned long)bytes);
            composed_ranges[i].end=composed_ranges[i].base;
        }
}
void psr_gpu_forget_composed(uint32_t base,uint32_t bytes) { psr_gpu_note_write("DMA",base,bytes); }
/* Composed images changed by none of the writers above: the CPU or the
 * audio microcode. Checked every half second, each image once per change. */
static void watch_composed(void) {
    static unsigned logged,next;
    if(logged>=24u) return;
    uint32_t budget=0x40000u; /* 256 KiB hashed per check, in turn */
    for(unsigned n=0;n<COMPOSED_RANGES&&budget;++n) {
        const unsigned i=next; next=(next+1u)%COMPOSED_RANGES;
        const uint32_t base=composed_ranges[i].base,end=composed_ranges[i].end;
        if(end<=base||end-base>0x20000u) continue;
        if(end-base>budget) { next=i; break; }
        budget-=end-base;
        const uint32_t sig=range_signature(base,end-base);
        if(sig==composed_ranges[i].watch_sig) continue;
        composed_ranges[i].watch_sig=sig;
        uint8_t* ram=psr_rdram();
        psr_log("composed image %08lX-%08lX changed by the CPU or audio (first word now %02X%02X%02X%02X)",
                (unsigned long)base,(unsigned long)end,ram[base^3u],ram[(base+1u)^3u],ram[(base+2u)^3u],ram[(base+3u)^3u]);
        psr_rsp_timeline('W',base,end);
        if(++logged>=24u) return;
    }
}
/* PSR_COMPOSED_NONE, _PANEL (rectangles: the clear is artwork) or _MODEL
 * (triangles: the clear is uncovered background). */
static unsigned composed_source(uint32_t address) {
    static struct { uint32_t address,generation,task,clear; bool valid; unsigned result; } memo[8];
    address&=0x1fffffffu;
    const unsigned slot=(address>>3)&7u;
    if(memo[slot].valid&&memo[slot].address==address&&memo[slot].generation==composed_generation&&
       memo[slot].task==gpu_task_serial) {
        composed_clear=memo[slot].clear; return memo[slot].result;
    }
    /* Menus sample ~300 background blocks a task, all outside every image:
     * the ranges' span answers them without the walk (every change to a
     * range bumps composed_generation). */
    static uint32_t span_lo,span_hi,span_generation; static bool span_valid;
    if(!span_valid||span_generation!=composed_generation) {
        span_lo=UINT32_MAX; span_hi=0;
        for(unsigned i=0;i<COMPOSED_RANGES;++i)
            if(composed_ranges[i].end>composed_ranges[i].base) {
                if(composed_ranges[i].base<span_lo) span_lo=composed_ranges[i].base;
                if(composed_ranges[i].end>span_hi) span_hi=composed_ranges[i].end;
            }
        span_generation=composed_generation; span_valid=true;
    }
    composed_clear=0;
    if(address<span_lo||address>=span_hi) return PSR_COMPOSED_NONE;
    unsigned result=PSR_COMPOSED_NONE;
    for(unsigned i=0;i<COMPOSED_RANGES;++i)
        if(composed_ranges[i].end>composed_ranges[i].base&&address>=composed_ranges[i].base&&address<composed_ranges[i].end) {
            /* Guest writes can happen between graphics tasks in the same
             * displayed frame.  A cache hit must not bypass this check for
             * the rest of the session after the guest reuses the address. */
            if(composed_ranges[i].checked_task!=gpu_task_serial) {
                composed_ranges[i].checked_task=gpu_task_serial;
                const uint32_t base=composed_ranges[i].base;
                if(range_signature(base,composed_ranges[i].end-base)!=composed_ranges[i].sig) {
                    composed_ranges[i].end=base;
                    ++composed_generation;
                    if(readbacks_logged++<96u)
                        psr_log("PICA composed %08lX overwritten by the game",(unsigned long)base);
                    continue;
                }
            }
            result=composed_ranges[i].modeled?PSR_COMPOSED_MODEL:PSR_COMPOSED_PANEL;
            composed_clear=composed_ranges[i].clear; break;
        }
    memo[slot].address=address; memo[slot].generation=composed_generation;
    memo[slot].task=gpu_task_serial; memo[slot].valid=true; memo[slot].result=result; memo[slot].clear=composed_clear;
    return result;
}
static bool ensure_readback(unsigned pixels) {
    if(pixels<=readback_capacity) return true;
    if(readback) linearFree(readback);
    readback=linearAlloc(pixels*sizeof(*readback));
    readback_capacity=readback?pixels:0;
    if(!readback) { psr_log("PICA readback allocation failed"); g_psr_running=false; return false; }
    /* linearAlloc can recycle CPU-written texture storage. Clean those
     * dirty cache lines before the GPU owns the destination; otherwise
     * an eviction during transfer can overwrite newly transferred pixels.
     * Invalidating only after the transfer cannot undo such a writeback.
     * Subsequent transfers only reuse CPU-read (clean) storage. */
    GSPGPU_FlushDataCache(readback,pixels*sizeof(*readback));
    return true;
}
/* Run outside the frame, after all earlier commands (including the new
 * surface's clear) finish. Reuse readback scratch and join the copy's queue
 * before scratch can serve a readback or another image. A PPF event alone
 * can be left over from an earlier transfer. */
static void seed_offscreen_between(void) {
    Target* t=active;
    C3Di_RenderQueueWaitDone();
    if(!t||!t->target||!t->seed_pending) return;
    const unsigned stride=t->target->frameBuf.width,rows=t->target->frameBuf.height;
    if(!ensure_readback(stride*rows)) return;
    if(!psr_framebuffer_load_tiled(psr_rdram(),PSR_RDRAM_SIZE,t->address&0x1fffffffu,
                                 t->width,t->height,t->size,readback,stride,rows)) {
        psr_log("PICA seed bounds rejected: %08lX %ux%u",(unsigned long)t->address,t->width,t->height);
        g_psr_running=false; return;
    }
    const unsigned bytes=stride*rows*sizeof(*readback);
    GSPGPU_FlushDataCache(readback,bytes);
    C3D_SyncTextureCopy(readback,0,(u32*)t->target->frameBuf.colorBuf,0,bytes,8);
    C3Di_RenderQueueWaitDone();
    t->seed_pending=false;
    t->chain_ok=false; /* pixels from RDRAM: not hashed */
    static unsigned logged;
    if(logged++<32u)
        psr_log("PICA seed RDRAM %08lX %ux%u size=%u",(unsigned long)t->address,t->width,t->height,t->size);
}
/* A display-sized image the game samples without showing it (the Gallery
 * photo at 001CA000, used by Expand). The target holds it rotated and
 * reduced to the 3DS screen, so each guest pixel takes its nearest screen
 * pixel. Opaque: it is a final picture, not a composed layer. */
/* The guard of the task being drawn (psr_gpu_set_task_guard). */
static PsrTaskGuard* task_guard;
static void guard_written(const uint8_t* ram,uint32_t lo,uint32_t hi);
/* The last 320x240 screen, as the PICA drew it (400 rows of 240 columns,
 * not reduced to the guest's 320), in the screen's own layout: texel
 * (column, row), 8x8 tiles 32 to a texture row where the screen has 30.
 * Stadium 2 fades that previous frame over the next one; drawn from here
 * through the screen's own projection, each pixel reads back exactly itself
 * -- the RDRAM copy went 400 -> 320 -> 400 and blurred and shifted the still
 * parts while the fade lasted. Valid while the image is undrawn since.
 * Drawn by the PICA straight from the screen (frame_texture_draw): a
 * transfer to linear memory and an 8x8 reorder on the CPU (the fallback)
 * took ~7.5 ms of each fade copy. */
static Texture frame_texture;
static uint32_t frame_texture_address,frame_texture_seq;
/* The DMA is off unless asked for (con-dma.txt): on "Checking Pokemon" the
 * copy entered the queue and never finished, and the PICA queue waited
 * forever -- not a source across the VRAM banks, not only after a transfer
 * of odd width. Cause unknown. */
static bool frame_texture_failed,frame_dma_failed=true;
static bool frame_texture_ready(void) {
    Texture* e=&frame_texture;
    if(e->tex.data) return true;
    if(frame_texture_failed) return false;
    if(!C3D_TexInit(&e->tex,256,512,GPU_RGBA8)) { frame_texture_failed=true; psr_log("PICA frame texture: no memory"); return false; }
    e->w=320u; e->h=240u; e->inv_w=1.0f/256.0f; e->inv_h=1.0f/512.0f;
    e->bytes=texture_total_bytes(&e->tex);
    C3D_TexSetWrap(&e->tex,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    C3D_TexSetFilter(&e->tex,GPU_LINEAR,GPU_LINEAR);
    /* Clean before the DMA owns it (as ensure_readback). */
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)e->tex.data,e->bytes);
    return true;
}
/* Row 400 repeats 399: a full-width picture's last guest column samples a
 * little past row 399 (display_convert_gpu). */
static void frame_texture_pad(uint32_t* px) {
    for(unsigned c=0;c<240u;++c) px[morton_fast(c,400u,256u)]=px[morton_fast(c,399u,256u)];
}
/* The last 640x480 screen, as the PICA drew it (its 480x800 or 480x400
 * surface whole, in the surface's own format), for the same use as
 * frame_texture: the congratulations screen after the Gym Leader Castle
 * draws the previous frame back every frame as 160 strips of 640x3. Through
 * RDRAM that was a CPU readback (~48 ms) and 171 uploads a frame: ~130 ms a
 * task, 7 fps. Linear memory (1 MiB at 480x800 RGB565), allocated at the
 * first such copy and freed when a 320x240 screen comes back
 * (frame_hi_release). frame_cur: whichever holds frame_texture_address. */
static Texture* frame_cur=&frame_texture;
static C3D_RenderTarget frame_rt_hi;
/* A 640-wide screen's surface the copy handles. */
static bool frame_hi_surface(const Target* t) {
    if(!t->target||t->width!=640u||t->size!=2u) return false;
    const C3D_FrameBuf* fb=&t->target->frameBuf;
    return (fb->width==240u||fb->width==480u)&&(fb->height==400u||fb->height==800u)&&
           (fb->colorFmt==GPU_RB_RGBA8||fb->colorFmt==GPU_RB_RGB565);
}
/* Only after the queue is done with it (a fence, C3Di_RenderQueueWaitDone). */
static void frame_hi_release(void) {
    if(!frame_hi.tex.data) return;
    if(frame_cur==&frame_hi) { frame_texture_address=0; frame_cur=&frame_texture; }
    C3D_TexDelete(&frame_hi.tex);
    memset(&frame_hi,0,sizeof(frame_hi)); memset(&frame_rt_hi,0,sizeof(frame_rt_hi));
}
/* frame_hi sized for t's surface; may_alloc: outside a frame, where a
 * texture of another size can be replaced. */
static bool frame_hi_ready(const Target* t,bool may_alloc) {
    const unsigned sw=t->target->frameBuf.width,sh=t->target->frameBuf.height;
    const unsigned tw=sw<=256u?256u:512u,th=sh<512u?512u:1024u;
    const GPU_TEXCOLOR fmt=surface_565(t->target)?GPU_RGB565:GPU_RGBA8;
    Texture* e=&frame_hi;
    if(e->tex.data&&e->tex.width==tw&&e->tex.height==th&&e->tex.fmt==fmt) return true;
    if(!may_alloc) return false;
    if(e->tex.data) { C3Di_RenderQueueWaitDone(); frame_hi_release(); }
    if(!C3D_TexInit(&e->tex,tw,th,fmt)) {
        static unsigned logged;
        if(logged++<4u) psr_log("!PICA 640x480 frame texture: no memory for %ux%u",tw,th);
        memset(e,0,sizeof(*e)); return false;
    }
    e->w=640u; e->h=480u; e->inv_w=1.0f/(float)tw; e->inv_h=1.0f/(float)th;
    e->bytes=texture_total_bytes(&e->tex);
    C3D_TexSetWrap(&e->tex,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    C3D_TexSetFilter(&e->tex,GPU_LINEAR,GPU_LINEAR);
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)e->tex.data,e->bytes);
    memset(&frame_rt_hi,0,sizeof(frame_rt_hi));
    static unsigned logged;
    if(logged++<8u) psr_log("!PICA 640x480 frame texture: %ux%u %s for a %ux%u surface",tw,th,fmt==GPU_RGB565?"RGB565":"RGBA8",sw,sh);
    return true;
}
static void frame_texture_done(const Target* t) {
    frame_texture_address=t->address&0x1fffffffu; frame_texture_seq=t->draw_seq;
    frame_cur=t->width==640u?&frame_hi:&frame_texture;
    frame_cur->key=UINT64_C(0x4652414D45000000)|frame_texture_address; frame_cur->source=frame_texture_address;
    static unsigned logged;
    if(logged++<8u) psr_log("PICA frame texture from %08lX",(unsigned long)frame_texture_address);
}
/* From the readback buffer (the CPU path). */
static void frame_texture_build(const Target* t,unsigned stride,unsigned rows) {
    frame_texture_address=0;
    if(stride!=240u||rows!=400u||t->width!=320u||!frame_texture_ready()) return;
    const uint64_t fence_started=svcGetSystemTick();
    fence(); /* no queued draw still samples the previous frame's copy */
    readback_window_dfence+=svcGetSystemTick()-fence_started;
    uint32_t* px=(uint32_t*)frame_texture.tex.data;
    /* One 8x8 tile at a time: 64 consecutive words from eight runs of eight
     * readback words, at the tile's fixed Morton offsets (morton_fast per
     * texel was ~2.8 ms of each fade copy on the console). */
    static const uint8_t zrow[8]={0,2,8,10,32,34,40,42};
    for(unsigned r0=0;r0<rows;r0+=8u)
        for(unsigned c0=0;c0<stride;c0+=8u) {
            uint32_t* tile=px+(((r0>>3)*(256u>>3)+(c0>>3))<<6);
            for(unsigned dr=0;dr<8u;++dr) {
                const uint32_t* src=readback+(r0+dr)*stride+c0;
                uint32_t* o=tile+zrow[dr];
                o[0]=src[0]|255u; o[1]=src[1]|255u; o[4]=src[2]|255u; o[5]=src[3]|255u;
                o[16]=src[4]|255u; o[17]=src[5]|255u; o[20]=src[6]|255u; o[21]=src[7]|255u;
            }
        }
    frame_texture_pad(px);
    note_texture_write(px,frame_texture.bytes);
    frame_texture_done(t);
}
/* Straight from the screen: each 30-tile row of the 240x400 surface lands
 * in a 32-tile texture row. Runs outside a frame, after the screen's
 * commands (the transfer queue keeps their order). The completion event can
 * be stale (sync_readback): marker words on the last row, written last. */
static uint64_t frame_dma_ticks;
/* con-dma.txt (main_3ds.c): fade copies by DMA, a test that can hang. */
void psr_gpu_set_frame_dma(bool on) { frame_dma_failed=!on; }
static bool frame_texture_dma(const Target* t) {
    frame_texture_address=0;
    if(frame_dma_failed||t->target->frameBuf.width!=240u||t->target->frameBuf.height!=400u||t->width!=320u||!frame_texture_ready()) return false;
    /* A source across the two VRAM banks (0x1F300000): the copy never
     * finished there ("Checking Pokemon", VRAM nearly full) and the queue
     * waited forever. Such a screen goes through the readback. */
    const uint32_t src=(uint32_t)t->target->frameBuf.colorBuf,bank=0x1F300000u;
    {
        static uint32_t last_src; static unsigned logged;
        if(src!=last_src&&logged++<24u) psr_log("PICA frame texture DMA from %08lX%s",(unsigned long)src,
                                                src<bank&&src+384000u>bank?" (across the VRAM banks: readback)":"");
        last_src=src;
    }
    if(src<bank&&src+384000u>bank) return false;
    if(odd_transfer) {
        static unsigned logged;
        if(logged++<8u) psr_log("PICA frame texture: readback, a transfer of odd width came first");
        return false;
    }
    const uint64_t started=svcGetSystemTick();
    /* As seed_offscreen_between: the PICA idle before the copy reads the
     * screen, and the queue drained after it. */
    psr_gpu_phase="frame dma: idle before";
    C3Di_RenderQueueWaitDone();
    flush_texture_writes();
    uint32_t* px=(uint32_t*)frame_texture.tex.data;
    uint32_t* last=px+49u*2048u; /* tile row 49: rows 392..399 */
    const uint32_t mark=0x5A17C3E1u; /* alpha E1: no target writes it */
    last[0]=mark; last[960]=mark; last[1919]=mark;
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)last,8192u);
    psr_gpu_phase="frame dma: copy";
    C3D_SyncTextureCopy((u32*)t->target->frameBuf.colorBuf,GX_BUFFER_DIM(7680u>>4,0),
                        (u32*)px,GX_BUFFER_DIM(7680u>>4,512u>>4),7680u*50u,8);
    /* The copy joins Citro3D's queue behind the screen's own commands: wait
     * for the whole queue, as seed_offscreen_between does. Polling with a
     * deadline gave up behind a heavy frame ("Checking Pokemon") while the
     * copy was still queued, and the readback that followed waited forever. */
    psr_gpu_phase="frame dma: idle after";
    C3Di_RenderQueueWaitDone();
    svcInvalidateProcessDataCache(CUR_PROCESS_HANDLE,(u32)last,8192u);
    if(last[0]==mark||last[960]==mark||last[1919]==mark) {
        psr_log("PICA frame texture DMA left the markers: from the readback from now on");
        frame_dma_failed=true; return false;
    }
    /* Row 400 is in tile row 50, not copied: written here and cleaned. */
    frame_texture_pad(px);
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)(px+50u*2048u),8192u);
    frame_dma_ticks+=svcGetSystemTick()-started;
    psr_gpu_phase="frame dma: done";
    frame_texture_done(t);
    return true;
}
/* The copy drawn by the PICA itself, no transfer engine: frame_texture as a
 * render target (in linear memory, as convert_rt), and the screen sampled
 * in place as fifty 256x8 textures, one per tile row. A texture row holds
 * 32 tiles where the screen has 30, so one texture over the whole surface
 * would drift two tiles a row; a band of eight rows starts on its own tile
 * row (7680 bytes apart, 128-aligned) and its 30 tiles line up. Nearest
 * texels at pixel centres: a plain copy, alpha forced to 1 as the CPU
 * build does. Storage row Y of either side is at the top for Y=0 (frame_uv,
 * display_convert_gpu), so each band is an upright quad.
 *
 * Why not the DMA: Citro3D's C3D_SyncTextureCopy returns on a PPF event
 * that is sticky (any earlier transfer's satisfies it) and libctru's queue
 * counts completion interrupts without matching them to commands; a copy
 * that never raises its interrupt (GSP drops a command it rejects, and
 * gxCmdQueueDoCommands ignores the error) leaves C3Di_RenderQueueWaitDone
 * waiting forever, with no deadline available. Drawn, the copy is part of
 * the ordinary command list, as every frame is.
 *
 * The first FRAME_DRAW_CHECKS copies are compared with the CPU build; any
 * difference turns this path off for the session (logged). Off with
 * fundido-cpu.txt, as the rest of the GPU fade path. */
enum { FRAME_DRAW_CHECKS=3 };
static bool frame_draw_failed;
static unsigned frame_draw_checked;
static C3D_RenderTarget frame_rt;
static C3D_Tex frame_bands[100];
static bool frame_texture_check(const Target* t);
/* The copy's commands into the open frame: frame_texture (frame_hi for a
 * 640-wide screen) as the target, the surface's bands of eight rows and one
 * more row, with vertices[first..first+frame_copy_vertices(t)). Leaves the
 * copy's target bound and the state the port's own (restore after). */
static unsigned frame_copy_vertices(const Target* t) { return (t->target->frameBuf.height/8u+1u)*4u; }
static void frame_copy_record(const Target* t,unsigned first) {
    const bool hi=t->width==640u;
    Texture* const dst=hi?&frame_hi:&frame_texture;
    C3D_RenderTarget* const rt=hi?&frame_rt_hi:&frame_rt;
    const unsigned tw=dst->tex.width,th=dst->tex.height;
    const unsigned sw=t->target->frameBuf.width,sh=t->target->frameBuf.height,nb=sh/8u;
    const unsigned bpp=surface_565(t->target)?2u:4u;
    /* The copy's target covers only the rows it writes (and the pad) when the
     * texture is 1024 rows: drawn to a 1024-row target, the band at its top
     * edge (window y 1016-1024) was never written on the console -- 12 of
     * its 3840 texels, the rest left as they were (prueba-640.txt, magenta).
     * The rows of either layout are the texture's rows from 0 down. */
    const unsigned rh=th>512u?sh+8u:th;
    if(!rt->frameBuf.colorBuf) {
        memset(rt,0,sizeof(*rt));
        C3D_FrameBufAttrib(&rt->frameBuf,tw,rh,false);
        C3D_FrameBufColor(&rt->frameBuf,dst->tex.data,bpp==2u?GPU_RB_RGB565:GPU_RB_RGBA8);
    }
    restore();
    C3D_FrameDrawOn(rt);
    C3D_SetScissor(GPU_SCISSOR_DISABLE,0,0,0,0);
    C3D_Mtx m={0};
    m.r[0].x=1.0f; m.r[1].y=1.0f; m.r[2].z=0.5f; m.r[2].w=-0.5f; m.r[3].w=1.0f;
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,projection_uniform,&m);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,eye_uniform,0.0f,0.0f,0.0f,0.0f);
    for(unsigned i=0;i<6;++i) C3D_TexEnvInit(C3D_GetTexEnv(i));
    C3D_TexEnv* e=C3D_GetTexEnv(0);
    C3D_TexEnvSrc(e,C3D_RGB,GPU_TEXTURE0,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);
    C3D_TexEnvSrc(e,C3D_Alpha,GPU_CONSTANT,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(e,C3D_Both,GPU_REPLACE);
    C3D_TexEnvColor(e,0xFFFFFFFFu);
    C3D_TexEnvBufUpdate(C3D_Both,0);
    C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
    uint8_t* const src=(uint8_t*)t->target->frameBuf.colorBuf;
    const float x0=-1.0f,x1=-1.0f+2.0f*(float)sw/(float)tw,s1=(float)sw/(float)tw;
    /* Band nb is texture rows sh..sh+7: row sh repeats sh-1 (frame_texture_pad). */
    for(unsigned b=0;b<=nb;++b) {
        const unsigned band=b<nb?b:nb-1u;
        C3D_Tex* tex=&frame_bands[band];
        if(b<nb) {
            *tex=dst->tex;
            tex->data=src+band*sw*8u*bpp;
            tex->width=(u16)tw; tex->height=8;
            tex->size=tw*8u*bpp;
            tex->lodParam=0; tex->border=0;
            tex->param=GPU_TEXTURE_MAG_FILTER(GPU_NEAREST)|GPU_TEXTURE_MIN_FILTER(GPU_NEAREST)|
                       GPU_TEXTURE_WRAP_S(GPU_CLAMP_TO_EDGE)|GPU_TEXTURE_WRAP_T(GPU_CLAMP_TO_EDGE);
        }
        const float y0=1.0f-(float)(b*8u)*(2.0f/(float)rh),y1=1.0f-(float)(b*8u+8u)*(2.0f/(float)rh);
        const float t0=b<nb?1.0f:0.0625f,t1=b<nb?0.0f:0.0625f;
        GpuVertex* v=&vertices[first+b*4u];
        const float px[4]={x0,x1,x0,x1},py[4]={y1,y1,y0,y0},ps[4]={0.0f,s1,0.0f,s1},pt[4]={t1,t1,t0,t0};
        for(unsigned i=0;i<4u;++i) {
            v[i].p[0]=px[i]; v[i].p[1]=py[i]; v[i].p[2]=0.0f; v[i].p[3]=1.0f;
            v[i].uv0[0]=ps[i]; v[i].uv0[1]=pt[i]; v[i].uv1[0]=v[i].uv1[1]=0.0f;
            v[i].c[0]=v[i].c[1]=v[i].c[2]=v[i].c[3]=1.0f;
        }
    }
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)(vertices+first),frame_copy_vertices(t)*sizeof(*vertices));
    for(unsigned b=0;b<=nb;++b) {
        C3D_TexBind(0,&frame_bands[b<nb?b:nb-1u]);
        C3D_DrawArrays(GPU_TRIANGLE_STRIP,(int)(first+b*4u),4);
    }
}
static bool frame_texture_draw(Target* t,uint64_t* wait_ticks) {
    frame_texture_address=0;
    const bool hi=t->width==640u;
    if(hi) {
        if(frame_hi_draw_failed||!frame_hi_surface(t)||!frame_hi_ready(t,true)) return false;
    } else if(frame_draw_failed||t->target->frameBuf.width!=240u||t->target->frameBuf.height!=400u||
       t->target->frameBuf.colorFmt!=GPU_RB_RGBA8||t->width!=320u||!frame_texture_ready()) return false;
    /* A checked copy lands on a known colour (magenta): a band the PICA
     * never wrote shows it, whatever the memory held before (a fresh
     * allocation is often zero, and a black screen then matched). */
    if((hi?frame_hi_checked:frame_draw_checked)<FRAME_DRAW_CHECKS) {
        Texture* const ft=hi?&frame_hi:&frame_texture;
        if(ft->tex.fmt==GPU_RGB565) { uint16_t* p=(uint16_t*)ft->tex.data; for(unsigned i=0;i<ft->bytes/2u;++i) p[i]=0xF81Fu; }
        else { uint32_t* p=(uint32_t*)ft->tex.data; for(unsigned i=0;i<ft->bytes/4u;++i) p[i]=0xFF00FFFFu; }
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)ft->tex.data,ft->bytes);
    }
    const uint64_t started=svcGetSystemTick();
    psr_gpu_phase="frame draw: begin";
    /* Waits for the queue: the screen finished, no queued draw still samples
     * the previous copy, and `vertices` is free (readback_impl ended the
     * frame that used it). */
    if(!C3D_FrameBegin(0)) { C3D_FrameEnd(GX_CMDLIST_FLUSH); C3D_FrameBegin(0); } /* a frame left open (fence) */
    const uint64_t begun=svcGetSystemTick();
    *wait_ticks=begun-started;
    flush_texture_writes(); /* no dirty CPU line over what the PICA writes */
    frame_copy_record(t,0);
    psr_gpu_phase="frame draw: end";
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
    restore();
    frame_draw_ticks+=svcGetSystemTick()-begun; ++frame_draw_count;
    /* No wait here: whatever samples the copy next (display_convert_gpu,
     * the next frame) begins a frame, which waits for this one. */
    psr_gpu_phase="frame draw: done";
    frame_texture_done(t);
    if(hi) ++frame_hi_copies;
    unsigned* const checked=hi?&frame_hi_checked:&frame_draw_checked;
    if(*checked<FRAME_DRAW_CHECKS) {
        ++*checked;
        if(!frame_texture_check(t)) return false;
    }
    return true;
}
/* A fade's copy without leaving the frame: the only readback a fade asks
 * for (readback_impl), once the drawn copy has passed its checks. The fade
 * skips RDRAM (readback_display), so nothing waits for the PICA: the copy is
 * recorded behind what the frame has drawn and the task goes on. The split
 * before it flushes the screen's colour cache to memory and submits the
 * vertices so far (flushed here first, as fence does); the split after it
 * flushes frame_texture before later draws sample it (binding a texture
 * clears the texture cache). Ending and beginning the frame for this waited
 * ~3.5-4 ms for the PICA on every copy of a fade. Off with
 * fundido-cpu.txt, or until the checks pass. */
static bool convert_cpu; /* fundido-cpu.txt (display_convert_gpu, below) */
static bool frame_copy_in_frame(Target* t) {
    if(!started||convert_cpu||!frame_dma_failed||fade_rdram||(stereo_enabled&&stereo_slider>0.1f)) return false;
    if(!t->want_sync||!t->fade_sync||!t->used||t->offscreen||!t->target||t->size!=2u) return false;
    const bool hi=t->width==640u;
    if(hi) {
        if(frame_hi_draw_failed||frame_hi_checked<FRAME_DRAW_CHECKS||!frame_hi_surface(t)) return false;
    } else if(frame_draw_failed||frame_draw_checked<FRAME_DRAW_CHECKS||t->width!=320u||
       t->target->frameBuf.width!=240u||t->target->frameBuf.height!=400u||t->target->frameBuf.colorFmt!=GPU_RB_RGBA8) return false;
    const unsigned w=t->width,h=t->height<w*3u/4u?t->height:w*3u/4u;
    const uint32_t base=t->address&0x1fffffffu;
    if(!h||base>PSR_RDRAM_SIZE||w*h*2u>PSR_RDRAM_SIZE-base||(base&1u)||!(hi?frame_hi_ready(t,false):frame_texture_ready())) return false;
    promote(); flush_batch();
    u32* cmd_buf=NULL; u32 cmd_size=0,cmd_offset=0;
    GPUCMD_GetBuffer(&cmd_buf,&cmd_size,&cmd_offset);
    /* No open frame, or no room for the copy in it: the ordinary readback. */
    const unsigned copy_vertices=frame_copy_vertices(t);
    if(!cmd_buf||cmd_offset+8192u>cmd_size||nvertices+copy_vertices>vertex_limit) return false;
    const uint64_t started_ticks=svcGetSystemTick();
    psr_gpu_phase="frame draw: in frame";
    flush_texture_writes();
    if(nvertices>segment_lo)
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)(vertices+segment_lo),(nvertices-segment_lo)*sizeof(*vertices));
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    const unsigned first=nvertices;
    frame_copy_record(t,first);
    nvertices=first+copy_vertices;
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    restore();
    bind_active();
    /* As readback_display for a fade: RDRAM keeps its old picture. */
    t->want_sync=false; t->fade_sync=false;
    t->display_dirty=false; t->rdram_stale=true; ++fade_skipped;
    frame_texture_done(t);
    const uint64_t spent=svcGetSystemTick()-started_ticks;
    frame_draw_ticks+=spent; ++frame_draw_count; ++frame_draw_inframe;
    if(hi) { ++frame_hi_copies; ++frame_hi_inframe; }
    readback_window_dtex+=spent; ++readback_window_dcount;
    psr_gpu_phase="frame draw: in frame done";
    return true;
}
/* The drawn copy against the readback of the same screen, texel by texel.
 * A difference: logged, the CPU build from now on (this copy included). */
static bool frame_texture_check(const Target* t) {
    psr_gpu_phase="frame draw: check";
    const bool hi=t->width==640u;
    const Texture* const ft=hi?&frame_hi:&frame_texture;
    bool* const failed=hi?&frame_hi_draw_failed:&frame_draw_failed;
    const unsigned checked=hi?frame_hi_checked:frame_draw_checked;
    const unsigned sw=hi?t->target->frameBuf.width:240u,sh=hi?t->target->frameBuf.height:400u,tw=ft->tex.width;
    const bool half=ft->tex.fmt==GPU_RGB565;
    C3Di_RenderQueueWaitDone();
    if(!ensure_readback(sw*sh)) { *failed=true; frame_texture_address=0; return false; }
    sync_readback(t,sw,sh); /* RGB565 comes back widened, as below */
    const void* px=ft->tex.data;
    svcInvalidateProcessDataCache(CUR_PROCESS_HANDLE,(u32)px,ft->bytes);
    unsigned bad=0,first_c=0,first_r=0; uint32_t got=0,want=0;
    /* Per band of eight rows (the copy's quads): how many differ, and the first. */
    static unsigned band_bad[101]; static uint16_t band_c[101],band_r[101]; static uint32_t band_got[101],band_want[101];
    memset(band_bad,0,sizeof(band_bad));
    for(unsigned r=0;r<=sh;++r)
        for(unsigned c=0;c<sw;++c) {
            uint32_t g;
            if(half) {
                const uint32_t p=((const uint16_t*)px)[morton_fast(c,r,tw)],pr=p>>11,pg=(p>>5)&63u,pb=p&31u;
                g=((pr<<3|pr>>2)<<24)|((pg<<2|pg>>4)<<16)|((pb<<3|pb>>2)<<8)|0xFFu;
            } else g=((const uint32_t*)px)[morton_fast(c,r,tw)];
            const uint32_t w=readback[(r<sh?r:sh-1u)*sw+c]|255u;
            if(g!=w) {
                if(!bad++) { first_c=c; first_r=r; got=g; want=w; }
                const unsigned b=r>>3;
                if(b<101u&&!band_bad[b]++) { band_c[b]=(uint16_t)c; band_r[b]=(uint16_t)r; band_got[b]=g; band_want[b]=w; }
            }
        }
    if(bad) {
        unsigned shown_bands=0;
        for(unsigned b=0;b<101u&&shown_bands<12u;++b)
            if(band_bad[b]) {
                ++shown_bands;
                psr_log("!PICA %s frame texture band %u (rows %u-%u): %u differ, first (%u,%u) %08lX != %08lX",hi?"640x480":"320x240",
                        b,b*8u,b*8u+7u,band_bad[b],band_c[b],band_r[b],(unsigned long)band_got[b],(unsigned long)band_want[b]);
            }
        psr_log("!PICA %s frame texture: surface %08lX %ux%u, texture %08lX %ux%u fmt %u",hi?"640x480":"320x240",
                (unsigned long)(uintptr_t)t->target->frameBuf.colorBuf,sw,sh,(unsigned long)(uintptr_t)ft->tex.data,
                (unsigned)ft->tex.width,(unsigned)ft->tex.height,(unsigned)ft->tex.fmt);
    }
    if(!bad) {
        psr_log("!PICA %s frame texture drawn by the PICA: check %u/%u matches the readback",hi?"640x480":"320x240",checked,(unsigned)FRAME_DRAW_CHECKS);
        return true;
    }
    psr_log("!PICA %s frame texture drawn by the PICA differs from the readback: %u texels, first (%u,%u) %08lX != %08lX; the CPU builds it from now on",
            hi?"640x480":"320x240",bad,first_c,first_r,(unsigned long)got,(unsigned long)want);
    *failed=true; frame_texture_address=0;
    return false;
}
/* A display copy reduced on the PICA: frame_texture drawn as one quad onto
 * a 320x240 guest-oriented RGBA5551 surface (texels blended by the texture
 * unit, through the screen's own inverse mapping, frame_uv). The CPU only
 * untiles it into RDRAM: the reduction on the CPU read the whole 384 KB
 * readback and cost ~9 ms of the ~16 of every fade copy. The surface is in
 * linear memory (VRAM is down to ~200 KB free in places) and in the guest's
 * own format: an RGBA8 surface plus a display transfer to RGBA5551 kept the
 * PICA busy ~4 ms in linear memory. Drawn there it still took ~2.3 ms, and
 * untiling it from linear memory ~1.5: while VRAM allows, the quad goes to a
 * VRAM surface (150 KB) and a display transfer untiles it into the linear
 * one. That surface is the first thing given up when a render target does
 * not fit (convert_release_vram). Off with fundido-cpu.txt. */
static void frame_uv(const Target* src,float gx,float gy,float* s,float* t);
static bool convert_cpu,convert_failed;
static C3D_RenderTarget convert_rt,convert_rt_vram,*convert_target;
static uint16_t* convert_fb;   /* 320x240 RGBA5551 in linear memory: tiled, or the transfer's rows */
static uint16_t* convert_vram; /* the VRAM surface, or NULL */
enum { CONVERT_BYTES=320u*240u*2u, CONVERT_VRAM_MARGIN=256u*1024u };
/* Frees the VRAM surface for a render target that does not fit. */
static bool convert_release_vram(void) {
    if(!convert_vram) return false;
    C3Di_RenderQueueWaitDone();
    vramFree(convert_vram); convert_vram=NULL;
    psr_log("PICA display convert: VRAM surface given up for a render target");
    return true;
}
void psr_gpu_set_display_convert_cpu(bool on) { convert_cpu=on; }
static bool convert_ready(void) {
    if(convert_target) return true;
    if(convert_failed) return false;
    convert_failed=true;
    convert_fb=linearAlloc(320u*240u*2u);
    if(!convert_fb) { psr_log("PICA display convert: no memory"); return false; }
    /* Clean before the PICA owns it (as ensure_readback). */
    memset(convert_fb,0,320u*240u*2u);
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)convert_fb,320u*240u*2u);
    /* Built by hand: Citro3D makes render targets in VRAM only, the PICA
     * draws to linear memory too. Not in Citro3D's target list: never
     * linked to a screen or deleted. */
    memset(&convert_rt,0,sizeof(convert_rt));
    C3D_FrameBufAttrib(&convert_rt.frameBuf,320,240,false);
    C3D_FrameBufColor(&convert_rt.frameBuf,convert_fb,GPU_RB_RGBA5551);
    convert_target=&convert_rt;
    convert_failed=false;
    if(vramSpaceFree()>=CONVERT_BYTES+CONVERT_VRAM_MARGIN) convert_vram=vramAlloc(CONVERT_BYTES);
    if(convert_vram) {
        memset(&convert_rt_vram,0,sizeof(convert_rt_vram));
        C3D_FrameBufAttrib(&convert_rt_vram.frameBuf,320,240,false);
        C3D_FrameBufColor(&convert_rt_vram.frameBuf,convert_vram,GPU_RB_RGBA5551);
    }
    psr_log("PICA display convert on the GPU, %s",convert_vram?"VRAM surface":"linear surface");
    return true;
}
/* Rows [0,h) of the 320-wide image src (just read back into frame_texture)
 * into RDRAM at base. Runs outside a frame (readback_impl); false leaves the
 * copy to the CPU. */
static bool display_convert_gpu(const Target* src,uint8_t* ram,uint32_t base,unsigned h) {
    if(convert_cpu||!frame_texture_address||frame_texture_address!=base||src->width!=320u||h>240u||!convert_ready()) return false;
    const uint64_t t0=svcGetSystemTick();
    psr_gpu_phase="convert: draw";
    C3D_FrameBegin(0);
    restore();
    const bool in_vram=convert_vram!=NULL;
    C3D_FrameDrawOn(in_vram?&convert_rt_vram:convert_target);
    C3D_Mtx m={0};
    m.r[0].x=1.0f; m.r[1].y=1.0f; m.r[2].z=0.5f; m.r[2].w=-0.5f; m.r[3].w=1.0f;
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,projection_uniform,&m);
    for(unsigned i=0;i<6;++i) C3D_TexEnvInit(C3D_GetTexEnv(i));
    C3D_TexEnv* e=C3D_GetTexEnv(0);
    /* Alpha 1 whatever the screen held: the DMA copies its alpha as is. */
    C3D_TexEnvSrc(e,C3D_RGB,GPU_TEXTURE0,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);
    C3D_TexEnvSrc(e,C3D_Alpha,GPU_CONSTANT,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(e,C3D_Both,GPU_REPLACE);
    C3D_TexEnvColor(e,0xFFFFFFFFu);
    C3D_TexEnvBufUpdate(C3D_Both,0);
    C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
    C3D_TexSetFilter(&frame_texture.tex,GPU_LINEAR,GPU_LINEAR);
    C3D_TexBind(0,&frame_texture.tex);
    /* Guest x along the surface's 320 columns, guest row y at surface row
     * 239 - y (the offscreen targets' convention, psr_framebuffer.h). */
    static const float corner[4][2]={{0.0f,0.0f},{320.0f,0.0f},{0.0f,240.0f},{320.0f,240.0f}};
    for(unsigned i=0;i<4u;++i) {
        GpuVertex* v=&vertices[i];
        const float gx=corner[i][0],gy=corner[i][1];
        v->p[0]=gx*(2.0f/320.0f)-1.0f; v->p[1]=gy*(2.0f/240.0f)-1.0f; v->p[2]=0.0f; v->p[3]=1.0f;
        frame_uv(src,gx,gy,&v->uv0[0],&v->uv0[1]);
        /* Half a readback column further, as the CPU reduction (half_row):
         * measured on the console for the copy the game samples. */
        v->uv0[0]+=0.5f/256.0f;
        v->uv1[0]=v->uv1[1]=0.0f;
        v->c[0]=v->c[1]=v->c[2]=v->c[3]=1.0f;
    }
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)vertices,4u*sizeof(*vertices));
    flush_texture_writes();
    C3D_DrawArrays(GPU_TRIANGLE_STRIP,0,4);
    const uint64_t t1=svcGetSystemTick();
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
    const uint64_t t2=svcGetSystemTick();
    /* The render queue's own completion (gpu_idle), not a transfer event. */
    psr_gpu_phase=in_vram?"convert: drawn (VRAM)":"convert: drawn (linear)";
    C3Di_RenderQueueWaitDone();
    bool rows=false;
    if(in_vram) {
        /* Untiled by the transfer into linear rows. Its completion event can
         * be stale (sync_readback): drawn pixels have the alpha bit set, so
         * zero words on the last row (written last) mark it unfinished. */
        uint32_t* last=(uint32_t*)convert_fb+239u*160u;
        last[0]=0u; last[80]=0u; last[159]=0u;
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)last,160u*4u);
        psr_gpu_phase="convert: transfer";
        C3D_SyncDisplayTransfer((u32*)convert_vram,GX_BUFFER_DIM(320,240),(u32*)convert_fb,GX_BUFFER_DIM(320,240),
            GX_TRANSFER_OUT_TILED(0)|GX_TRANSFER_RAW_COPY(0)|GX_TRANSFER_FLIP_VERT(0)|
            GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB5A1)|GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB5A1)|
            GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
        svcInvalidateProcessDataCache(CUR_PROCESS_HANDLE,(u32)last,160u*4u);
        const uint64_t poll_started=svcGetSystemTick();
        unsigned polls=0;
        while(!last[0]||!last[80]||!last[159]) {
            if(svcGetSystemTick()-poll_started>SYSCLOCK_ARM11/20u||polls>=200000u) break;
            svcInvalidateProcessDataCache(CUR_PROCESS_HANDLE,(u32)last,160u*4u);
            ++polls;
        }
        convert_polls+=polls;
        rows=last[0]&&last[80]&&last[159];
        if(!rows) {
            psr_log("PICA display convert: transfer never finished, the CPU reduces from now on");
            restore(); convert_cpu=true; convert_release_vram(); return false;
        }
    }
    svcInvalidateProcessDataCache(CUR_PROCESS_HANDLE,(u32)convert_fb,CONVERT_BYTES);
    restore();
    psr_gpu_phase="convert: copy";
    const uint64_t t3=svcGetSystemTick();
    convert_t_begin+=t1-t0; convert_t_end+=t2-t1; convert_t_wait+=t3-t2;
    {
        static unsigned logged;
        if(logged++<12u) psr_log("PICA display convert: drawn%s in %lu us",rows?" and untiled":"",(unsigned long)((t3-t2)/PSR_TICKS_PER_US));
    }
    /* Surface row r is tile row r/8; in a tile, pixels x and x+1 (x even)
     * are adjacent (Morton), one linear word with x in the low half. RDRAM's
     * native word has the lower address in the high half. */
    static const uint8_t zbits[8]={0,1,4,5,16,17,20,21};
    const uint32_t* fb=(const uint32_t*)convert_fb;
    for(unsigned y=0;y<h;++y) {
        const unsigned r=239u-y;
        const uint32_t* tiles=fb+(r>>3)*(320u/8u)*32u+zbits[r&7u];
        const uint32_t a=base+y*640u;
        uint32_t tiled_row[160];
        const uint32_t* row=tiled_row;
        if(rows) row=fb+r*160u;
        else for(unsigned tx=0;tx<40u;++tx) {
            const uint32_t* q=tiles+tx*32u;
            uint32_t* o=tiled_row+tx*4u;
            o[0]=q[0]; o[1]=q[2]; o[2]=q[8]; o[3]=q[10];
        }
        if(!(a&3u)) {
            uint32_t* out=(uint32_t*)(ram+a);
            for(unsigned i=0;i<160u;++i) { const uint32_t v=row[i]; out[i]=(v<<16)|(v>>16); }
        } else for(unsigned i=0;i<160u;++i) {
            const uint32_t v=row[i],b=a+i*4u;
            ram[b^3u]=(uint8_t)(v>>8); ram[(b+1u)^3u]=(uint8_t)v;
            ram[(b+2u)^3u]=(uint8_t)(v>>24); ram[(b+3u)^3u]=(uint8_t)(v>>16);
        }
    }
    convert_t_copy+=svcGetSystemTick()-t3;
    return true;
}
/* Per-byte floor((a+b)/2): UHADD8 on the console's ARMv6. */
static inline uint32_t halve_add8(uint32_t a,uint32_t b) {
#if defined(__arm__)
    uint32_t r; __asm__("uhadd8 %0,%1,%2":"=r"(r):"r"(a),"r"(b)); return r;
#else
    return (a&b)+(((a^b)>>1)&0x7f7f7f7fu);
#endif
}
/* One guest RGBA5551 pixel of a display copy: readback column q (averaged
 * with q+1 when c2), blended with the next readback row by m/256. The two
 * columns are averaged first, all four channels in one instruction: at most
 * one 5-bit step from blending each column on its own (3.6 % of pixels),
 * for about half the work of the ~14 ms each fade copy took. */
static inline uint32_t display_pixel(const uint32_t* q,unsigned c2,uint32_t m,unsigned stride) {
    uint32_t a=q[0];
    if(c2) a=halve_add8(a,q[1]);
    /* 8-bit R and B lanes 16 bits apart: a weighted sum of two fits. */
    uint32_t rb=(a>>8)&0x00ff00ffu,g=(a>>16)&0xffu;
    if(m) {
        uint32_t b=q[stride];
        if(c2) b=halve_add8(b,q[stride+1u]);
        const uint32_t n=256u-m;
        rb=((rb*n+((b>>8)&0x00ff00ffu)*m)>>8)&0x00ff00ffu;
        g=(g*n+((b>>16)&0xffu)*m)>>8;
    }
    return ((rb>>19)<<11)|((g>>3)<<6)|(((rb&0xffu)>>3)<<1)|1u;
}
static void readback_display(Target* t,uint8_t* ram) {
    t->want_sync=false;
    if(!t->used||t->offscreen||!t->target||t->size!=2u) return;
    const unsigned w=t->width,rows_n=w*3u/4u,h=t->height<rows_n?t->height:rows_n;
    const unsigned stride=t->target->frameBuf.width,rows=t->target->frameBuf.height;
    const uint32_t base=t->address&0x1fffffffu;
    if(!w||!h||w>1024u||base>PSR_RDRAM_SIZE||w*h*2u>PSR_RDRAM_SIZE-base||(base&1u)) return;
    const uint64_t display_started=svcGetSystemTick();
    /* The GPU path: the screen by DMA into frame_texture, reduced from there
     * (display_convert_gpu). The readback buffer only when the CPU reduces. */
    bool synced=false;
    uint64_t draw_wait=0;
    if(!convert_cpu&&frame_texture_dma(t)) readback_window_dsync+=svcGetSystemTick()-display_started;
    /* A 640-wide screen only for a fade: its copy serves nothing else. */
    else if(!convert_cpu&&(w==320u||t->fade_sync)&&frame_texture_draw(t,&draw_wait)) {
        /* sync: the wait for the screen; texture: recording the copy. */
        readback_window_dsync+=draw_wait; readback_window_dtex+=svcGetSystemTick()-display_started-draw_wait;
    } else {
        if(!ensure_readback(stride*rows)) return;
        sync_readback(t,stride,rows); synced=true;
        const uint64_t display_synced=svcGetSystemTick();
        frame_texture_build(t,stride,rows);
        readback_window_dsync+=display_synced-display_started; readback_window_dtex+=svcGetSystemTick()-display_synced;
    }
    ++readback_window_dcount;
    /* Readback row r is NDC y = 1 - 2(r+.5)/rows and column c is NDC x, as
     * for offscreen targets (psr_framebuffer.h). A display target maps guest
     * clip y onto NDC x and guest clip x onto NDC y scaled by -k. */
    const float k=(stretch_applied?401.0f/400.0f:0.8f);
    /* Each guest column's centre lies between two screen rows (320 -> 400):
     * blend them there. The nearest row alone was up to 0.4 guest pixel off,
     * differently per column, and Stadium 2 fades the previous frame over the
     * next (24-49 %, the text bubbles' transitions): the still portraits
     * appeared to shift while the fade lasted. */
    static uint16_t row_of[1024]; static uint8_t row_mix[1024];
    for(unsigned x=0;x<w;++x) {
        const float cx=((float)x+0.5f)*2.0f/(float)w-1.0f;
        const float u=(1.0f+k*cx)*0.5f*(float)rows-0.5f;
        int r=(int)floorf(u); float f=u-(float)r;
        if(r<0) { r=0; f=0.0f; }
        if(r>=(int)rows-1) { r=(int)rows-1; f=0.0f; }
        row_of[x]=(uint16_t)r; row_mix[x]=(uint8_t)(f*256.0f>255.0f?255.0f:f*256.0f);
    }
    const float row_scale=vi_row_scale(t);
    /* Measured on the console (the fade's copy of a frame against the PC's
     * picture of that same frame): a 320x240 screen's guest row y lies half a
     * column past the centre formula, between columns c and c+1. Both are
     * averaged; one alone put the copy half a row off, and the still portraits
     * jumped while the game faded the copy over the next frame. */
    const bool half_row=stride==240u;
    static uint16_t col_of[1024]; static uint8_t col_pair[1024];
    for(unsigned y=0;y<h;++y) {
        int c=(int)((float)stride-row_scale*((float)y+0.5f)*(float)stride/(float)rows_n);
        if(c<0) c=0;
        if(c>=(int)stride) c=(int)stride-1;
        col_of[y]=(uint16_t)c; col_pair[y]=half_row&&c+1<(int)stride?1u:0u;
    }
    /* Eight guest rows at a time: the pixels go to a row-major band, two per
     * native word (RDRAM is word-swapped: the high half is the lower
     * address), and each band row then lands with sequential word stores.
     * Row by row read a different readback row per pixel (~20 ms per copy
     * on the console). */
    static uint32_t band[8][512];
    const bool words=!(base&3u)&&!(w&1u);
    const uint64_t convert_started=svcGetSystemTick();
    /* A fade's copy: Stadium 2's fades draw the previous frame from
     * frame_texture (frame_sample: every strip of every session so far), so
     * RDRAM's copy went unread and cost ~5 ms of each ~11 ms copy. Kept for
     * any other copy (a recycled screen slot), while the 3D slider is up
     * (the right eye samples RDRAM) and with fundido-rdram.txt. fade_draws[6] counts draws
     * that would have read the skipped picture. */
    const bool fade=t->fade_sync; t->fade_sync=false;
    if(fade&&!fade_rdram&&!(stereo_enabled&&stereo_slider>0.1f)&&frame_texture_address==base&&(w==320u||(w==640u&&!frame_hi_testing))) {
        t->display_dirty=false; t->rdram_stale=true; ++fade_skipped;
        readback_window_dconv+=svcGetSystemTick()-convert_started;
        return;
    }
    t->rdram_stale=false;
    if(fade&&w==640u) ++frame_hi_cpu;
    const bool on_gpu=display_convert_gpu(t,ram,base,h);
    if(!on_gpu&&!synced) {
        if(!ensure_readback(stride*rows)) return;
        sync_readback(t,stride,rows); synced=true;
    }
    for(unsigned y0=0;y0<h&&!on_gpu;y0+=8u) {
        const unsigned n=h-y0<8u?h-y0:8u;
        for(unsigned x=0;x<w;x+=2u) {
            const unsigned x1=x+1u<w?x+1u:x;
            const uint32_t *r0=&readback[(unsigned)row_of[x]*stride],*r1=&readback[(unsigned)row_of[x1]*stride];
            const uint32_t m0=row_mix[x],m1=row_mix[x1];
            for(unsigned i=0;i<n;++i) {
                const unsigned y=y0+i,c2=col_pair[y],c=col_of[y];
                band[i][x>>1]=(display_pixel(r0+c,c2,m0,stride)<<16)|display_pixel(r1+c,c2,m1,stride);
            }
        }
        for(unsigned i=0;i<n;++i) {
            const uint32_t a=base+(y0+i)*w*2u;
            if(words) { memcpy(ram+a,band[i],w*2u); continue; }
            for(unsigned x=0;x<w;++x) {
                const uint32_t v=x&1u?band[i][x>>1]&0xffffu:band[i][x>>1]>>16,b=a+x*2u;
                ram[b^3u]=(uint8_t)(v>>8); ram[(b+1u)^3u]=(uint8_t)v;
            }
        }
    }
    readback_window_dconv+=svcGetSystemTick()-convert_started;
    /* The Gallery photo can leave the rightmost render tile empty in the
     * first/last 16 rows. Fill exact-black pixels there from the adjacent
     * complete row, only when that row has none (genuine dark photos stay). */
    if(base==0x001CA000u&&w==640u&&h==480u) {
        unsigned repaired[2]={0,0};
        for(unsigned side=0;side<2u;++side) {
            const unsigned edge_y=side?479u:0u,source_y=side?463u:16u;
            unsigned dark_edge=0,dark_source=0;
            for(unsigned x=512u;x<640u;++x) {
                const uint32_t ea=base+(edge_y*w+x)*2u,sa=base+(source_y*w+x)*2u;
                dark_edge+=ram[ea^3u]==0u&&ram[(ea+1u)^3u]==1u;
                dark_source+=ram[sa^3u]==0u&&ram[(sa+1u)^3u]==1u;
            }
            if(dark_edge<16u||dark_source) continue;
            for(unsigned y=side?464u:0u;y<(side?480u:16u);++y)
                for(unsigned x=512u;x<640u;++x) {
                    const uint32_t a=base+(y*w+x)*2u,src=base+(source_y*w+x)*2u;
                    if(ram[a^3u]||ram[(a+1u)^3u]!=1u) continue;
                    ram[a^3u]=ram[src^3u]; ram[(a+1u)^3u]=ram[(src+1u)^3u];
                    ++repaired[side];
                }
        }
        if(repaired[0]||repaired[1])
            psr_log("Gallery photo edge pixels repaired: top=%u bottom=%u",repaired[0],repaired[1]);
    }
    t->display_dirty=false;
    guard_written(ram,base,base+w*h*2u);
    /* O,<base>,<task>: a display image copied to RDRAM. */
    psr_rsp_timeline('O',base,gpu_task_serial);
    static unsigned logged;
    if(synced&&(logged++<16u||base==0x001CA000u)) {
        /* Log how much of the target is lit, to tell black from a bad mapping. */
        unsigned lit=0;
        for(unsigned i=0;i<stride*rows;++i) lit+=(readback[i]>>8)!=0u;
        psr_log("PICA display readback %08lX %ux%u lit=%u/%u centre=%08lX",(unsigned long)base,w,h,
                lit,stride*rows,(unsigned long)readback[(rows/2u)*stride+stride/2u]);
    }
}
/* The RDRAM bytes of rows [y0,y1), columns [x0,x1) of an image, by whole words. */
static uint64_t rdram_rect_hash(const uint8_t* ram,uint32_t base,unsigned w,unsigned bpp,
                                unsigned x0,unsigned y0,unsigned x1,unsigned y1) {
    uint64_t h=0x5EADBAC4ull;
    for(unsigned y=y0;y<y1;++y) {
        const uint32_t a=(base+(y*w+x0)*bpp)&~3u,e=(base+(y*w+x1)*bpp+3u)&~3u;
        h=chain_words(h,ram+a,e-a);
    }
    return h;
}
/* The rectangle a readback of t would write, or false if it writes nothing. */
static bool readback_rect(const Target* t,unsigned* x1,unsigned* y1) {
    *x1=t->dx1>t->width?t->width:t->dx1; *y1=t->dy1>t->height?t->height:t->dy1;
    return t->dx0<*x1&&t->dy0<*y1;
}
/* An offscreen readback that would write exactly what RDRAM already holds. */
static bool readback_redundant(const Target* t,const uint8_t* ram) {
    if(!t->used||!t->offscreen||!t->drawn||!t->chain_ok||t->want_sync) return false;
    if(t->size!=2u&&t->size!=3u) return false;
    unsigned x1,y1;
    if(!readback_rect(t,&x1,&y1)) return true;
    const uint32_t base=t->address&0x1fffffffu;
    const unsigned bpp=t->size==3u?4u:2u;
    if(base>PSR_RDRAM_SIZE||t->width*t->height*bpp>PSR_RDRAM_SIZE-base) return false;
    for(unsigned i=0;i<4u;++i) {
        const typeof(t->written[0])* e=&t->written[i];
        if(e->chain!=t->color_chain||e->x0!=t->dx0||e->y0!=t->dy0||e->x1!=x1||e->y1!=y1) continue;
        return e->ram_hash==rdram_rect_hash(ram,base,t->width,bpp,t->dx0,t->dy0,x1,y1);
    }
    return false;
}
/* A redundant readback: RDRAM keeps its copy, the image is committed again. */
static void skip_readback(Target* t) {
    const uint32_t base=t->address&0x1fffffffu;
    note_composed(base,t->width*t->height*(t->size==3u?4u:2u),t->modeled,background_clear(t));
    ++readbacks_skipped;
    t->drawn=false; t->ncov=0;
    t->dx0=t->width; t->dy0=t->height; t->dx1=0; t->dy1=0;
}
void psr_gpu_set_task_guard(PsrTaskGuard* g) { task_guard=g; }
/* main_3ds.c: our own write also refreshes the guards of the tasks queued
 * behind this one, sampled before it landed. */
void psr_gpu_rdram_written(const uint8_t* ram,uint32_t lo,uint32_t hi) __attribute__((weak));
static void guard_written(const uint8_t* ram,uint32_t lo,uint32_t hi) {
    if(psr_gpu_rdram_written) psr_gpu_rdram_written(ram,lo,hi);
    else psr_gfx_guard_refresh(ram,task_guard,lo,hi);
}
static unsigned guard_drops;
static void readback_target(Target* t,uint8_t* ram) {
    if(t->want_sync) { readback_display(t,ram); return; }
    if(readback_redundant(t,ram)) { skip_readback(t); return; }
    if(!t->used||!t->offscreen||!t->drawn) return;
    unsigned w=t->width,h=t->height;
    if(!w||!h||w*h>READBACK_MAX_PIXELS) return;
    if(t->size!=2u&&t->size!=3u) return;
    /* Only the part this task drew: the rest of the guest buffer is content
     * from earlier tasks (or from the CPU) that the target no longer holds. */
    unsigned x1=t->dx1>w?w:t->dx1,y1=t->dy1>h?h:t->dy1;
    if(t->dx0>=x1||t->dy0>=y1) { t->drawn=false; return; }
    unsigned stride=t->target->frameBuf.width, rows=t->target->frameBuf.height;
    unsigned pixels=stride*rows;
    if(w>stride||h>rows||pixels>READBACK_MAX_PIXELS) return;
    if(!ensure_readback(pixels)) return;
    uint32_t base=t->address&0x1fffffffu;
    unsigned bytes=w*h*(t->size==3u?4u:2u);
    if(base>PSR_RDRAM_SIZE||bytes>PSR_RDRAM_SIZE-base) return;
    /* The CPU has written these rows since the game submitted the task: the
     * game is done with the image and reuses the memory (the minigame menus'
     * difficulty buttons, then the "Ready" panel's texture and a model's
     * display list there). On the N64 the RDP wrote first; keep the CPU's. */
    if(!psr_gfx_guard_intact(ram,task_guard,base,t->dy0,y1)) {
        if(guard_drops++<16u) psr_log("PICA readback %08lX %ux%u dropped: RDRAM rewritten by the CPU since the task was submitted",
                                     (unsigned long)base,w,h);
        psr_rsp_timeline('G',base,gpu_task_serial);
        t->ncov=0;
        t->drawn=false; t->dx0=w; t->dy0=h; t->dx1=0; t->dy1=0;
        return;
    }
    /* RGBA8 words use RRGGBBAA, just like the texture upload path, not
     * AABBGGRR (TEV constants). */
    sync_readback(t,stride,rows);
    if(!psr_framebuffer_copy_rect(ram,PSR_RDRAM_SIZE,base,w,h,t->size,readback,stride,rows,
                                  t->dx0,t->dy0,x1,y1)) {
        psr_log("PICA readback bounds rejected: %08lX %ux%u",(unsigned long)base,w,h);
        g_psr_running=false; return;
    }
    if(t->size==2u) {
        for(unsigned i=0;i<t->ncov;++i) {
            const unsigned cx0=t->cov[i][0]>t->dx0?t->cov[i][0]:t->dx0,cy0=t->cov[i][1]>t->dy0?t->cov[i][1]:t->dy0;
            const unsigned cx1=t->cov[i][2]<x1?t->cov[i][2]:x1,cy1=t->cov[i][3]<y1?t->cov[i][3]:y1;
            for(unsigned y=cy0;y<cy1;++y) for(unsigned x=cx0;x<cx1;++x) ram[(base+(y*w+x)*2u+1u)^3u]|=1u;
        }
    }
    t->ncov=0;
    guard_written(ram,base,base+bytes);
    note_composed(base,bytes,t->modeled,background_clear(t));
    ++readbacks_done;
    if(t->chain_ok) {
        const unsigned slot=t->written_next++&3u;
        t->written[slot].chain=t->color_chain;
        t->written[slot].x0=(uint16_t)t->dx0; t->written[slot].y0=(uint16_t)t->dy0;
        t->written[slot].x1=(uint16_t)x1; t->written[slot].y1=(uint16_t)y1;
        t->written[slot].ram_hash=rdram_rect_hash(ram,base,w,t->size==3u?4u:2u,t->dx0,t->dy0,x1,y1);
    }
    /* 'K': an offscreen image reached RDRAM.
     * b = first row << 20 | end row << 10 | end column. */
    psr_rsp_timeline('K',base,((uint32_t)t->dy0<<20)|((uint32_t)y1<<10)|(uint32_t)x1);
    /* The first four readbacks of each image, not the first 96 overall: the
     * menus' panel images are composed long after the boot's. */
    static uint32_t logged_base[64]; static uint8_t logged_n[64];
    unsigned slot=0;
    while(slot<64u&&logged_base[slot]&&logged_base[slot]!=base) ++slot;
    if(slot<64u&&!logged_base[slot]) logged_base[slot]=base;
    (void)readbacks_logged;
    if(slot<64u&&logged_n[slot]++<4u)
        psr_log("PICA readback %08lX %ux%u rect=%u,%u-%u,%u",(unsigned long)base,w,h,
                t->dx0,t->dy0,x1,y1);
    /* `modeled` describes the image, not this readback: later passes may draw
     * only rectangles. A new image in the slot resets it. */
    t->drawn=false;
    t->dx0=w; t->dy0=h; t->dx1=0; t->dy1=0;
}

/* The RDP is about to read [address, address+bytes) of RDRAM (a texture or
 * palette load): commit any offscreen image drawn over it first. */
/* Another image created or drawn after t occupies part of t's memory: the
 * game has moved on (640x480 White City -> 320x240 minigame framebuffers
 * inside the old image) and t's surface must never be read back over it. */
static void readback_impl(uint8_t* ram,bool only_wanted);
static bool display_superseded(const Target* t) {
#ifdef PSR_BENCH_NO_SUPERSEDE
    (void)t; return false;   /* banco: comprobar que la secuencia reproduce el fallo */
#endif
    const uint32_t b=t->address&0x1fffffffu,n=t->width*t->height*(t->size==3u?4u:2u);
    for(unsigned i=0;i<MAX_TARGETS;++i) {
        const Target* u=&targets[i];
        if(u==t||!u->used) continue;
        const uint32_t ub=u->address&0x1fffffffu,un=u->width*u->height*(u->size==3u?4u:2u);
        if(ub<b+n&&b<ub+un&&(u->created_seq>t->draw_seq||u->draw_seq>t->draw_seq)) return true;
    }
    return false;
}
static void psr_gpu_sync_range_impl(uint8_t* ram,uint32_t address,uint32_t bytes);
void psr_gpu_sync_range(uint8_t* ram,uint32_t address,uint32_t bytes) {
    const uint8_t saved=psr_phase_set(PSR_PH_SYNC);
    psr_gpu_sync_range_impl(ram,address,bytes);
    psr_phase=saved;
}
static void psr_gpu_sync_range_impl(uint8_t* ram,uint32_t address,uint32_t bytes) {
    if(stereo_right_pass) return;
    address&=0x1fffffffu;
    bool need=false,need_offscreen=false;
    for(unsigned i=0;i<MAX_TARGETS;++i) {
        Target* t=&targets[i];
        if(!t->used||!t->drawn) continue;
        /* A display image only when the PICA holds newer content than RDRAM
         * (display_dirty). Shown buffers are synced too: Stadium 2's
         * transitions fade from the previous frame, sampled from its RDRAM
         * image (0x807DA280 drawn in 6-row strips), and RDRAM still held an
         * old CPU clear with stray bytes in the last rows -- the noise strip
         * at the bottom. An image last written by the CPU (not dirty) stays,
         * and so does a shown image not drawn in the last few tasks (6 serials:
         * VI presents take serials too): after a
         * mode change (640x480 White City -> 320x240 minigames) the game
         * reuses an old image's memory for the new framebuffers and data, and
         * reading the stale 640x480 surface back over it broke the game. */
        /* And only the other buffer of the screen being drawn: same width and
         * height as the current colour image (a fade samples the previous
         * frame). A 640x480 image sampled while drawing 320x240 is memory the
         * game has reused -- reading it back corrupted a message queue at
         * 0x806E7F00 before a battle. */
        const bool same_screen=active&&!active->offscreen&&active!=t&&
                               active->width==t->width&&active->height==t->height;
        if(!t->offscreen&&(!t->display_dirty||!same_screen||(t->shown&&gpu_task_serial-t->draw_serial>6u)||display_superseded(t))) {
            /* H,<base>,<shown<<1|dirty>: the Gallery photo sampled while the
             * port keeps RDRAM's copy. */
            const uint32_t b=t->address&0x1fffffffu,n=t->width*t->height*(t->size==3u?4u:2u);
            static uint32_t h_task;
            if(t->display_dirty&&address<b+n&&b<address+bytes&&h_task!=gpu_task_serial) {
                h_task=gpu_task_serial;
                psr_rsp_timeline('H',b,(t->shown?2u:0u)|1u);
            }
            continue;
        }
        const uint32_t base=t->address&0x1fffffffu,size=t->width*t->height*(t->size==3u?4u:2u);
        if(address<base+size&&base<address+bytes) {
            if(!t->offscreen) { t->want_sync=true; t->fade_sync=true; }
            else need_offscreen=true;
            need=true;
        }
    }
    if(need) readback_impl(ram,!need_offscreen);
}
/* only_wanted: just the display images asked for (want_sync), not every
 * drawn offscreen image. A fade samples the previous frame in the next task,
 * when the game may already have reused the memory of the last screen's
 * panels; committing those late wrote pixels over its data (a jump to
 * 0xFFFFDD33 backing out of the minigame menu). */
static void readback_impl(uint8_t* ram,bool only_wanted);
void psr_gpu_readback(uint8_t* ram) { readback_impl(ram,false); }
static bool readback_pending(const Target* t,bool only_wanted) {
    return t->used&&(only_wanted?t->want_sync:((t->offscreen&&t->drawn)||t->want_sync));
}
static void readback_impl(uint8_t* ram,bool only_wanted) {
    psr_gpu_phase=only_wanted?"readback display":"readback all";
    if(stereo_right_pass) return;
    flush_batch();
    bool any=false;
    for(unsigned i=0;i<MAX_TARGETS;++i)
        if(readback_pending(&targets[i],only_wanted)) any=true;
    if(!any) return;
    /* Every pending image redundant: no need to stop the PICA at all. */
    bool redundant=!only_wanted;
    for(unsigned i=0;i<MAX_TARGETS&&redundant;++i) {
        const Target* t=&targets[i];
        if(readback_pending(t,false)) redundant=readback_redundant(t,ram);
    }
    if(redundant) {
        for(unsigned i=0;i<MAX_TARGETS;++i)
            if(targets[i].used&&targets[i].offscreen&&targets[i].drawn) skip_readback(&targets[i]);
        return;
    }
    /* A fade's copy alone: drawn inside the open frame, no wait. */
    {
        Target* only=NULL; unsigned pending=0;
        for(unsigned i=0;i<MAX_TARGETS;++i)
            if(readback_pending(&targets[i],only_wanted)) { only=&targets[i]; ++pending; }
        if(pending==1u&&frame_copy_in_frame(only)) return;
    }
    promote(); flush_batch();
    odd_transfer=false;
    const uint64_t readback_started=svcGetSystemTick();
    t_readback_sync=0;
    /* "Sync" display transfer only queues work when called inside a frame.
     * Leave the frame first so it waits for rendering AND the transfer before
     * the CPU reads the result. Flush only our CPU-written vertex range. */
    flush_texture_writes();
    if(nvertices) svcFlushProcessDataCache(CUR_PROCESS_HANDLE,(u32)vertices,nvertices*sizeof(*vertices));
    C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_LEFT,0);
    C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_RIGHT,0); /* see fence() */
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
    nvertices=vertex_base=segment_lo=0; vertex_limit=MAX_VERTICES;
    /* Oldest drawing first, so where two images share memory the newer one
     * lands last, in the order the RDP wrote them. */
    unsigned order[MAX_TARGETS],n=0;
    for(unsigned i=0;i<MAX_TARGETS;++i) {
        const Target* t=&targets[i];
        if(!readback_pending(t,only_wanted)) continue;
        unsigned j=n++;
        while(j>0&&targets[order[j-1]].draw_seq>t->draw_seq) { order[j]=order[j-1]; --j; }
        order[j]=i;
    }
    const uint64_t targets_started=svcGetSystemTick();
    for(unsigned k=0;k<n;++k) {
        const bool display=targets[order[k]].want_sync;
        const uint64_t one=svcGetSystemTick();
        readback_target(&targets[order[k]],ram);
        if(display) readback_window_display+=svcGetSystemTick()-one;
    }
    const uint64_t begin_started=svcGetSystemTick();
    readback_window_targets+=begin_started-targets_started;
    psr_gpu_phase="readback: frame begin";
    C3D_FrameBegin(0);
    readback_window_begin+=svcGetSystemTick()-begin_started;
    state_programmed=false;
    if(active&&active->target) { bind_active(); set_projection(active); }
    /* 'k': a = microseconds this readback held the task, b = of which waiting
     * for the PICA to finish and transfer (sync_readback). */
    psr_rsp_timeline('k',(uint32_t)((svcGetSystemTick()-readback_started)/PSR_TICKS_PER_US),
                     (uint32_t)(t_readback_sync/PSR_TICKS_PER_US));
    readback_window_ticks+=svcGetSystemTick()-readback_started; readback_window_sync+=t_readback_sync;
    ++readback_window_events; readback_window_images+=n;
}
/* Everything psr_gpu_triangle and combiner() read out of the draw state.
 * Two triangles with equal keys need byte-identical PICA state, so the
 * second can extend the first's draw instead of reconfiguring. Compared
 * whole rather than hashed: a hash collision here would silently draw with
 * another material's state. */
/* uses_tex1 decodes the combiner every triangle; it depends only on these. */
static bool uses_tex1_cached(const PsrDrawState* d,bool rect) {
    static uint32_t combine_h,combine_l,other_h;
    static bool valid,cached_rect,cached_texture,result;
    if(valid&&d->combine_h==combine_h&&d->combine_l==combine_l&&d->other_h==other_h&&
       rect==cached_rect&&d->texture==cached_texture) return result;
    combine_h=d->combine_h; combine_l=d->combine_l; other_h=d->other_h;
    cached_rect=rect; cached_texture=d->texture;
    result=uses_tex1(d,rect); valid=true;
    return result;
}
static void draw_key(DrawKey* key,const PsrDrawState* d,bool rect,
                     const Texture* tex0,const Texture* tex1) {
    memset(key,0,sizeof(*key));
    key->tex0=tex0; key->tex1=tex1;
    key->other_h=d->other_h; key->other_l=d->other_l;
    key->combine_h=d->combine_h; key->combine_l=d->combine_l;
    key->primitive=d->primitive; key->environment=d->environment; key->blend=d->blend;
    key->fog=d->fog;
    key->geometry_z=d->geometry&1;
    memcpy(&key->prim_lod,&d->prim_lod,sizeof(key->prim_lod));
    key->rect=rect; key->texture=d->texture; key->composed=tex0&&tex0->composed;
    key->camera=rect?0u:d->camera;
    /* Free Battle's brick panel (I8) follows its IA frame with the same
     * modes: without this it kept the frame's blend and came out see-through. */
    /* An IA texture on a 2-cycle triangle (2): its own alpha test (ia_replace).
     * Only there, so IA rectangles still batch with the rest. */
    const unsigned key_fmt=d->texture?d->tiles[d->tile&7u].fmt:0u;
    key->intensity=!d->texture?0u:key_fmt==4u?1u:(key_fmt==3u&&!rect&&((d->other_h>>20)&3u)==1u)?2u:0u;
    /* ENV carried in the vertex colour (combiner_environment_in_shade). */
    if(rect&&combiner_environment_in_shade(d,true)) key->environment=0;
}
/* Binds a batch's textures and programs its PICA state (combiner, depth,
 * alpha test, blend) -- when it opens, or when a deferred task is replayed. */
/* The RDP's filter for this draw, or a texture's filter kept: Stadium 2's
 * transitions draw the minigame menu's portrait (and others) point-sampled
 * where every other frame filters it. At 1:1 on the N64 both look the same;
 * stretched 320 -> 400 here, point sampling doubles every fourth column,
 * and the portrait turned jagged and "moved" for as long as a transition
 * lasted. A texture loaded from an address drawn filtered in the last 120
 * frames stays filtered. By address: the two modes are separate cache
 * entries (edge_bleed is part of the key). */
static struct { uint32_t source; unsigned frame; } filtered_sources[256]; /* 4-way sets */
static unsigned filtered_set(uint32_t source) { return ((source*2654435761u)>>26)*4u; }
static void note_filtered(const Texture* t) {
    if(!t||!t->source) return;
    const unsigned set=filtered_set(t->source);
    unsigned victim=set;
    for(unsigned i=set;i<set+4u;++i) {
        if(filtered_sources[i].source==t->source) { victim=i; break; }
        if(filtered_sources[i].frame<filtered_sources[victim].frame) victim=i;
    }
    filtered_sources[victim].source=t->source; filtered_sources[victim].frame=frame_number+1u;
}
static bool filtered_draw(const PsrDrawState* d,const Texture* t) {
    if((d->other_h>>12)&3u) return true;
    if(!t||t==&frame_texture||t==&frame_hi) return false;
    /* Point sampling with noise dither (RGB_DITHER 2): the transitions' own
     * mode, for things filtered the rest of the time -- including the first
     * transition into a screen, before anything there was drawn filtered. */
    if((d->other_h&0xC0u)==0x80u&&d->width==320u) return true;
    if(!t->source) return false;
    const unsigned set=filtered_set(t->source);
    for(unsigned i=set;i<set+4u;++i)
        if(filtered_sources[i].source==t->source) return frame_number+1u-filtered_sources[i].frame<120u;
    return false;
}
static void program_batch_impl(const DrawKey* k,const PsrDrawState* d,bool rect,Texture* tex0,Texture* tex1);
static void program_batch(const DrawKey* k,const PsrDrawState* d,bool rect,Texture* tex0,Texture* tex1) {
    if(!phase_timing) { program_batch_impl(k,d,rect,tex0,tex1); return; }
    const uint64_t started=svcGetSystemTick();
    program_batch_impl(k,d,rect,tex0,tex1);
    t_program+=svcGetSystemTick()-started; ++n_program;
}
static void program_batch_impl(const DrawKey* k,const PsrDrawState* d,bool rect,Texture* tex0,Texture* tex1) {
    const DrawKey key=*k;
    /* The RDP filter mode covers both texture units. Minification is always
     * filtered, mip levels included. Magnification keeps the RDP's mode,
     * except for 640-wide images not supersampled: they never reach the
     * screen one texel to one pixel, so they are filtered. */
    const bool downscaled=d->width>=640u&&!ss_active();
    GPU_TEXTURE_FILTER_PARAM filter=(downscaled||filtered_draw(d,tex0))?GPU_LINEAR:GPU_NEAREST;
    /* A point-sampled rectangle at 1:1 counts as minified for the PICA: with
     * a linear minification filter, the "Play again" box's white border row
     * came out half blended with the transparent row next to it (grey). The
     * RDP filters neither way in point mode. */
    const GPU_TEXTURE_FILTER_PARAM min_filter=rect&&filter==GPU_NEAREST?GPU_NEAREST:GPU_LINEAR;
    if(tex0) {
        C3D_TexSetFilter(&tex0->tex,tex0->hd?GPU_LINEAR:filter,tex0->hd?GPU_LINEAR:min_filter); C3D_TexSetFilterMipmap(&tex0->tex,GPU_LINEAR);
        C3D_TexBind(0,&tex0->tex);
    }
    if(tex1) {
        C3D_TexSetFilter(&tex1->tex,tex1->hd?GPU_LINEAR:filter,tex1->hd?GPU_LINEAR:min_filter); C3D_TexSetFilterMipmap(&tex1->tex,GPU_LINEAR);
        C3D_TexBind(1,&tex1->tex);
    }
    if(noise_ready&&uses_noise(d->combine_h)) C3D_TexBind(2,&noise_tex);
    /* Only the textures changed: skip reprogramming the combiner and
     * fragment state. Texture presence still counts (it changes sources). */
    DrawKey same=key; same.tex0=batch_key.tex0; same.tex1=batch_key.tex1;
    const bool textures_only=state_programmed&&(key.tex0!=NULL)==(batch_key.tex0!=NULL)&&
        (key.tex1!=NULL)==(batch_key.tex1!=NULL)&&!memcmp(&same,&batch_key,sizeof(same));
    if(!textures_only) {
    combiner(d,rect);
    bool z=(d->geometry&1)&&!rect,write=z&&(d->other_l&0x20),compare=z&&(d->other_l&0x10);
    if((write||compare)&&!ensure_depth(active)) write=compare=false;
    /* A blender whose last cycle is IN*0 + MEM*1 leaves the colour buffer
     * as it was: the draw only lays down depth. */
    const unsigned blend_cycle=((d->other_h>>20)&3)==1?1u:0u,ol=d->other_l;
    const unsigned p=(ol>>(30-2*blend_cycle))&3u;
    const unsigned a=(ol>>(26-2*blend_cycle))&3u;
    const unsigned m=(ol>>(22-2*blend_cycle))&3u;
    const unsigned b=(ol>>(18-2*blend_cycle))&3u;
    /* Both blender colour inputs MEM (e.g. 5F505240) also keep the colour. */
    const bool keep_color=(p==1u&&m==1u) || (a==3u&&m==1u&&b==2u);
    C3D_DepthTest(compare,GPU_GEQUAL,keep_color?(write?GPU_WRITE_DEPTH:0):(write?GPU_WRITE_ALL:GPU_WRITE_COLOR));
    /* Decals and translucent layers that leave depth alone (Z_MODE DEC, or
     * XLU without Z_UPD) lie on what they cover. The RDP passes them within
     * the primitive's dz; the PICA gets a small depth bias instead. */
    const unsigned zmode=(ol>>10)&3u;
    const bool coplanar=compare&&(zmode==3u||(zmode==2u&&!write));
    C3D_DepthMap(true,-1.0f,coplanar?DEPTH_COPLANAR_BIAS:0.0f);
    /* CVG_X_ALPHA (othermode_l bit 12) multiplies coverage by alpha, so an
     * alpha-0 texel is never written. ALPHA_CVG_SEL (bit 13) feeds coverage
     * into the blender's alpha instead and must not cut anything: Stadium 2's
     * arena floors (0C192048) have combiner alpha 0 in both cycles. */
    /* FORCE_BL is not always alpha blending: IN*0 + IN*1 (e.g. 0F0A4000)
     * replaces the framebuffer whatever the texel alpha. */
    const bool replace_color=((ol>>(30-2*blend_cycle))&3u)==0u&&
                             ((ol>>(26-2*blend_cycle))&3u)==3u&&
                             ((ol>>(22-2*blend_cycle))&3u)==0u&&
                             ((ol>>(18-2*blend_cycle))&3u)==2u;
    const bool blend=!replace_color&&((ol&0x4000)!=0 || ((ol>>16)&3)==0);
    /* Only unblended draws: a blended alpha-0 texel is already invisible,
     * and menu text and icons blend. */
    /* G_RM_AA_ZB_TEX_EDGE writing depth: drop edge texels below half alpha
     * so they do not lay down depth (on the RDP they are mostly uncovered). */
    /* An IA texture on a triangle in 2-cycle mode under the blender that
     * replaces the colour (IN*0 + IN*1) is drawn whole, its alpha-0 texels
     * included: Slowking's pupils in the Stadium menu are 4x5 IA8 quads in
     * 0F0A7008, mostly black texels with alpha 0 and a white highlight; on
     * the console the black dot shows, and cutting by alpha left only the
     * highlight (white eyes). Not the 1-cycle IA rectangles in the same
     * blender (menu icons, marquee text, the brick panel): those keep the
     * cut. 336 saved dumps: only the pupils match. */
    const bool ia_replace=replace_color&&blend_cycle==1u&&!rect&&d->texture&&d->tiles[d->tile&7u].fmt==3u;
    const bool edge_depth=write&&!blend&&!ia_replace&&(ol&0x3000u)==0x3000u&&(ol&3u)==0;
    if((d->other_l&3)!=0) C3D_AlphaTest(true,GPU_GREATER,d->blend&255);
    else if(edge_depth) C3D_AlphaTest(true,GPU_GEQUAL,128);
    else C3D_AlphaTest((d->other_l&0x1000)!=0&&!blend&&!ia_replace,GPU_GREATER,0);
    /* G_RM_AA_TEX_EDGE (CVG_X_ALPHA with ALPHA_CVG_SEL): the RDP mixes a
     * partly covered pixel with memory, which is blending by alpha here.
     * Opaque texels are unchanged. Not for an intensity texture under a
     * blender that replaces the colour (IN*0 + IN*1): its alpha is the
     * brightness all over, not an edge's coverage, and the RDP writes the
     * pixels whole (alpha 0 still drops them, above); the VI's edge filter
     * only blends them with their like neighbours. Free Battle's brick panel
     * (0F0A7008, an I8 texture) came out see-through. IA text keeps its soft
     * edges. */
    const bool intensity_replace=replace_color&&d->texture&&d->tiles[d->tile&7u].fmt==4u;
    const bool coverage_blend=!blend&&!intensity_replace&&!ia_replace&&(d->other_l&0x3000)==0x3000&&(d->other_l&3)==0;
    /* The low bit of a 16-bit N64 colour image is coverage, not alpha: a
     * drawn pixel stays covered, so keep the larger of the two alphas.
     * FILL and COPY write their raw texel or fill colour, alpha included. */
    const bool raw_alpha=((d->other_h>>20)&3)>=2;
    /* A FILL rect writes its packed colour directly, including alpha 0. */
    const bool raw_fill=((d->other_h>>20)&3)==3&&rect&&!d->texture;
    const bool mix=!raw_fill&&(blend||(coverage_blend&&!raw_alpha));
    C3D_AlphaBlend(GPU_BLEND_ADD,raw_alpha?GPU_BLEND_ADD:GPU_BLEND_MAX,mix?GPU_SRC_ALPHA:GPU_ONE,
                   mix?GPU_ONE_MINUS_SRC_ALPHA:GPU_ZERO,GPU_ONE,GPU_ZERO);
    state_programmed=true;
    }
}
static void gpu_triangle_impl(const PsrVertex v[3],const PsrDrawState* d,bool rect);
#if PSR_ENABLE_MASK_ORDER_DIAG
/* Temporary bounded tracing of GPU input. Does not change vertices or state. */
static void trace_mask_order(const PsrVertex v[3],const PsrDrawState* d,bool rect) {
    static uint32_t task=UINT32_MAX;
    static unsigned ordinal,lines,tasks;
    static bool perspective_seen,tracing;
    if(stereo_right_pass||!active||active->offscreen||d->width!=320u)return;
    if(task!=gpu_task_serial) {
        task=gpu_task_serial;ordinal=lines=0;perspective_seen=tracing=false;
    }
    ++ordinal;
    bool flat=!rect,black=true;
    for(unsigned i=0;i<3;++i) {
        flat=flat&&fabsf(v[i].p[3]-1.0f)<0.001f;
        black=black&&v[i].color[0]<=0.001f&&v[i].color[1]<=0.001f&&
                     v[i].color[2]<=0.001f&&v[i].color[3]>=0.99f;
        if(!rect&&v[i].p[3]>1.01f)perspective_seen=true;
    }
    const bool mask=flat&&black&&!d->texture&&d->combine_h==0x00FFFFFFu&&
                    d->combine_l==0xFFFE793Cu;
    if(!tracing&&mask&&perspective_seen&&tasks<12u) {tracing=true;++tasks;}
    if(!tracing||lines>=48u)return;
    ++lines;
    psr_log("MASKGPU task=%lu draw=%u sample=%u mask=%u rect=%u ci=%08lX mode=%08lX/%08lX comb=%08lX/%08lX geom=%08lX tex=%u full=%u stereo=%u fanout=%u slider=%.4f vi_scale=%.7f camera=%u "
            "p0=%.7f,%.7f,%.7f,%.7f p1=%.7f,%.7f,%.7f,%.7f p2=%.7f,%.7f,%.7f,%.7f",
            (unsigned long)task,ordinal,lines,(unsigned)mask,(unsigned)rect,
            (unsigned long)active->address,(unsigned long)d->other_h,(unsigned long)d->other_l,
            (unsigned long)d->combine_h,(unsigned long)d->combine_l,(unsigned long)d->geometry,
            (unsigned)d->texture,(unsigned)stretch_applied,(unsigned)stereo_enabled,
            (unsigned)stereo_fanout,stereo_slider,vi_row_scale(active),(unsigned)d->camera,
            v[0].p[0],v[0].p[1],v[0].p[2],v[0].p[3],v[1].p[0],v[1].p[1],v[1].p[2],v[1].p[3],
            v[2].p[0],v[2].p[1],v[2].p[2],v[2].p[3]);
}
#endif

/* A rectangle's triangles share everything psr_gfx.c's state decides: the
 * first one's textures and batch key serve the second (psr_gpu_rect_done
 * ends the rectangle). Texture keys stay as long as texture_generation. */
static struct {
    bool valid; uint32_t generation,task; const Texture* background;
    Texture* tex0; Texture* tex1; float row0,row1; uint32_t bg0,bg1; DrawKey key;
} rect_memo;
void psr_gpu_rect_done(void) { rect_memo.valid=false; }
/* psr_gfx.c rect(): a rectangle just drawn, clipped to the scissor, in guest
 * pixels [x0,x1) x [y0,y1). See Target.cov. COPY and FILL write the texel or
 * fill colour's own low bit: rectangles they cover entirely are dropped. */
void psr_gpu_rect_coverage(unsigned x0,unsigned y0,unsigned x1,unsigned y1,const PsrDrawState* d) {
    Target* t=active;
    if(stereo_right_pass||!t||!t->offscreen||t->size!=2u) return;
    if(x1>t->width) x1=t->width;
    if(y1>t->height) y1=t->height;
    if(x0>=x1||y0>=y1) return;
    const unsigned ol=d->other_l;
    if(((d->other_h>>20)&3u)>=2u) {
        for(unsigned i=0;i<t->ncov;)
            if(t->cov[i][0]>=x0&&t->cov[i][1]>=y0&&t->cov[i][2]<=x1&&t->cov[i][3]<=y1) memcpy(t->cov[i],t->cov[--t->ncov],sizeof(t->cov[i]));
            else ++i;
        return;
    }
    const unsigned cvg_dest=(ol>>8)&3u;
    if((ol&3u)||(ol&0x1000u)||(cvg_dest!=0u&&cvg_dest!=2u)||t->ncov>=32u) return;
    t->cov[t->ncov][0]=(uint16_t)x0; t->cov[t->ncov][1]=(uint16_t)y0;
    t->cov[t->ncov][2]=(uint16_t)x1; t->cov[t->ncov][3]=(uint16_t)y1;
    ++t->ncov;
}
void psr_gpu_triangle(const PsrVertex v[3],const PsrDrawState* d,bool rect) {
    if(!phase_timing) { gpu_triangle_impl(v,d,rect); return; }
    const uint64_t started=svcGetSystemTick();
    gpu_triangle_impl(v,d,rect);
    t_trifn+=svcGetSystemTick()-started;
}
/* What gpu_draw_impl derives per draw from the state and its textures alone
 * (texture coordinate bias, TEXEL1's tile transform, ENV in the shade). */
typedef struct {
    float texel_bias,u1_scale,v1_scale,u1_offset,v1_offset,env_color[4];
    bool env_shade;
} DrawParams;
/* gpu_triangle_impl's reuse of the previous triangle's lookups. */
static struct {
    bool valid; uint32_t state_serial,content_serial,generation,task;
    const Target* target; const Texture* background;
    Texture* tex0; Texture* tex1; float row0,row1; uint32_t bg0,bg1; DrawKey key;
    DrawParams params;
} tri_memo;
/* A rectangle sampling the other 320x240 screen (the fades' previous frame)
 * while frame_texture holds it as last drawn: drawn from there. lx, ly: the
 * image pixel TMEM's first texel came from. */
/* Rectangles sampling a 320-wide screen image (fades) by how they were
 * drawn: [0] from frame_texture, else from RDRAM's copy because [1] no frame
 * texture, [2] another image, [3] the image drawn since, [4] TEXEL1 used,
 * [5] the right eye. Logged with READBACK display. */
static bool frame_sample_from(const PsrDrawState* d,bool rect,float* lx,float* ly,uint32_t source);
static bool frame_sample(const PsrDrawState* d,bool rect,float* lx,float* ly) {
    if(!rect||!d->texture||!active||active->offscreen||(active->width!=320u&&active->width!=640u)) return false;
    const unsigned sw=active->width,sh=sw*3u/4u;
    const PsrTile* t=&d->tiles[d->tile];
    if(t->fmt!=0u||t->size!=2u||t->masks||t->maskt||t->line*8u!=sw*2u) return false;
    const unsigned dest=((unsigned)t->tmem*8u)&4095u;
    uint32_t source=0;
    for(unsigned i=0;i<8u;++i) if(d->loads[i].bytes&&d->loads[i].dest==dest) { source=d->loads[i].source; break; }
    /* Only images of a screen: a fade's source. */
    bool screen=false,stale=false;
    for(unsigned i=0;i<MAX_TARGETS&&!screen;++i) {
        const Target* u=&targets[i];
        const uint32_t b=u->address&0x1fffffffu;
        screen=u->used&&!u->offscreen&&u!=active&&u->width==sw&&source>=b&&source<b+sw*sh*2u;
        if(screen) stale=u->rdram_stale;
    }
    if(!screen) return false;
    const unsigned before=fade_draws[0];
    const bool r=frame_sample_from(d,rect,lx,ly,source);
    if(!r&&stale&&fade_draws[0]==before) ++fade_draws[6];
    return r;
}
static bool frame_sample_from(const PsrDrawState* d,bool rect,float* lx,float* ly,uint32_t source) {
    if(stereo_right_pass) { ++fade_draws[5]; return false; }
    const unsigned sw=active->width,sh=sw*3u/4u;
    if(!frame_texture_address||frame_cur!=(sw==640u?&frame_hi:&frame_texture)) { ++fade_draws[1]; return false; }
    if((active->address&0x1fffffffu)==frame_texture_address||
       source<frame_texture_address||source>=frame_texture_address+sw*sh*2u) { ++fade_draws[2]; return false; }
    const Target* src=NULL;
    for(unsigned i=0;i<MAX_TARGETS;++i)
        if(targets[i].used&&!targets[i].offscreen&&(targets[i].address&0x1fffffffu)==frame_texture_address) src=&targets[i];
    if(!src||src->draw_seq!=frame_texture_seq) { ++fade_draws[3]; return false; }
    if(uses_tex1_cached(d,rect)) { ++fade_draws[4]; return false; }
    ++fade_draws[0];
    const uint32_t off=source-frame_texture_address;
    *lx=(float)((off%(sw*2u))/2u); *ly=(float)(off/(sw*2u));
    if(sw==640u) ++frame_hi_draws;
    return true;
}
/* Where frame_texture holds guest point (gx, gy) of that screen: the inverse
 * of set_projection's display mapping, readback row r and column c. */
static void frame_uv(const Target* src,float gx,float gy,float* s,float* t) {
    const float k=(stretch_applied?401.0f/400.0f:0.8f);
    /* A 640x480 screen (frame_hi): set_projection's hires rows, and the
     * surface's own size (480x800, or 480x400 without the VRAM). */
    const bool hires=src&&src->width>=640u;
    const float gw=hires?640.0f:320.0f,gh=hires?480.0f:240.0f;
    const float a=vi_row_scale(src),d=(7.0f/16.0f)*(2.0f/gh),d2=(6.0f/16.0f)*(2.0f/gh);
    const float w0=(a!=1.0f||hires)?(1.0f-d2)-a*(1.0f-d):0.0f;
    const float cx=gx*(2.0f/gw)-1.0f,gy_ndc=1.0f-gy*(2.0f/gh);
    const float rows=hires&&src->target?(float)src->target->frameBuf.height:400.0f;
    const float cols=hires&&src->target?(float)src->target->frameBuf.width:240.0f;
    const float r=(1.0f+k*cx)*rows*0.5f,c=(a*gy_ndc+w0+1.0f)*cols*0.5f;
    /* frame_texture: texel (column, row); storage row Y holds t = 1 - Y/height. */
    const Texture* ft=hires?&frame_hi:&frame_texture;
    *s=c*ft->inv_w; *t=1.0f-r*ft->inv_h;
}
/* Sandstorm's second layer (00772C60 F00FF3FF): NOISE in the first cycle,
 * (PRIM - COMBINED) * COMBINED in the second, which is near black, over the
 * whole screen. Its mode blends without FORCE_BL and writes colour only on
 * coverage overflow (CLR_ON_CVG), and on the console it leaves no grain:
 * the arena stays bright under a light haze. Drawn as alpha here it darkened
 * the screen into static. The first layer (the sand) is still drawn. */
static bool coverage_only_noise(const PsrDrawState* d) {
    return ((d->combine_h>>20)&15u)==7u&&((d->other_h>>20)&3u)==1u&&
           (d->other_l&0x4080u)==0x0080u;
}
/* frame_sample's tests before any side effect: false means it returns false
 * without touching its counters. */
static bool frame_candidate(const PsrDrawState* d) {
    if(!d->texture||!active||active->offscreen||(active->width!=320u&&active->width!=640u)) return false;
    const PsrTile* t=&d->tiles[d->tile];
    return !(t->fmt!=0u||t->size!=2u||t->masks||t->maskt||t->line*8u!=active->width*2u);
}
/* Room for n more vertices without the fence a draw would take first. */
static bool draw_room(unsigned n) {
    if(nvertices+n>vertex_limit) return false;
    if(deferred) return true;
    u32 cmd_size,cmd_offset;
    GPUCMD_GetBuffer(NULL,&cmd_size,&cmd_offset);
    return cmd_offset+4096<=cmd_size;
}
/* The batch key's pad for these vertices, with its stereo_overlay_3d side effect. */
static uint8_t batch_pad(const PsrVertex v[3],const PsrDrawState* d,bool rect) {
    /* pad: how the right eye shifts this batch (flush_batch). 1: perspective
     * geometry, by view depth (with or without the depth buffer). 2: a 2D
     * backdrop spanning most of the screen before any 3D model: far. 3: every
     * other 2D piece (text, icons, panels): out of the screen. 4: perspective
     * drawn over 2D panels. 5: 2D drawn over the 3D scene (names, HUD):
     * further out than 3, past the scene's own pop-out cap. Layers across
     * the whole width after the scene (fades, bars) stay 3: shifted further
     * they would leave a strip at the edge. */
    const bool perspective=!rect&&v[0].p[3]>1.01f&&v[1].p[3]>1.01f&&v[2].p[3]>1.01f;
    if(!perspective&&stereo_3d_draws&&active&&!active->offscreen) {
        /* Across the whole width (the eyes differ horizontally): 3. */
        float x0=v[0].p[0],x1=x0;
        for(unsigned i=1;i<3;++i) {
            if(v[i].p[0]<x0) x0=v[i].p[0];
            if(v[i].p[0]>x1) x1=v[i].p[0];
        }
        return x1-x0>=1.6f?3u:5u;
    }
    bool backdrop=false;
    if(!perspective&&!stereo_3d_draws) {
        float x0=v[0].p[0],x1=x0,y0=v[0].p[1],y1=y0;
        for(unsigned i=1;i<3;++i) {
            if(v[i].p[0]<x0) x0=v[i].p[0];
            if(v[i].p[0]>x1) x1=v[i].p[0];
            if(v[i].p[1]<y0) y0=v[i].p[1];
            if(v[i].p[1]>y1) y1=v[i].p[1];
        }
        backdrop=x1-x0>=1.6f&&y1-y0>=1.6f;
        /* Or an opaque tile of one: a textured rect that replaces the
         * framebuffer (IN*0 + IN*1, no alpha compare, no CVG_X_ALPHA). */
        const unsigned ol=d->other_l,bc=((d->other_h>>20)&3)==1?1u:0u;
        const bool replace=((ol>>(30-2*bc))&3u)==0u&&((ol>>(26-2*bc))&3u)==3u&&
                           ((ol>>(22-2*bc))&3u)==0u&&((ol>>(18-2*bc))&3u)==2u;
        if(rect&&d->texture&&replace&&(ol&3u)==0u&&!(ol&0x1000u)) backdrop=true;
    }
    const uint8_t pad=perspective?(stereo_overlay_3d?4u:1u):backdrop?2u:3u;
    if(pad==3u&&!stereo_3d_draws&&active&&!active->offscreen) stereo_overlay_3d=true;
    return pad;
}
static void gpu_draw_impl(const PsrVertex* v,const PsrDrawState* d,bool rect,unsigned ntri);
static void gpu_triangle_impl(const PsrVertex v[3],const PsrDrawState* d,bool rect) { gpu_draw_impl(v,d,rect,1u); }
/* psr_gfx.c rect(): both triangles of a rectangle (v[0..2], v[3..5]), exactly
 * as two psr_gpu_triangle calls. */
void psr_gpu_rect_pair(const PsrVertex v[6],const PsrDrawState* d) {
    const uint64_t started=phase_timing?svcGetSystemTick():0;
    /* Together only where the second call would take the first's lookups
     * (rect_memo) with nothing in between: no fade sample, no surface to
     * seed, no fence for room. */
    if(frame_candidate(d)||(active&&active->seed_pending)||!draw_room(6u)) {
        gpu_draw_impl(v,d,true,1u); gpu_draw_impl(v+3,d,true,1u);
    } else gpu_draw_impl(v,d,true,2u);
    if(phase_timing) t_trifn+=svcGetSystemTick()-started;
}
static void gpu_draw_impl(const PsrVertex* v,const PsrDrawState* d,bool rect,unsigned ntri) {
    psr_phase=PSR_PH_GPU_PRE;
    if(stereo_right_pass&&stereo_skip_target) return;
    if(coverage_only_noise(d)) return;
    float frame_lx=0.0f,frame_ly=0.0f;
    const bool frame=frame_sample(d,rect,&frame_lx,&frame_ly);
    if(frame&&fade_skip) return;
    if(frame) rect_memo.valid=false;
#if PSR_ENABLE_MASK_ORDER_DIAG
    trace_mask_order(v,d,rect);
#endif
    /* SetColorImage does not erase RDRAM: seed a fresh offscreen surface
     * with what the CPU left there. */
    if(active&&active->seed_pending) {
        fence_with(seed_offscreen_between);
        if(!g_psr_running) return;
    }
    /* Any perspective triangle counts as the scene being drawn; only
     * depth-writing ones vote in the depth histogram. */
    if(!stereo_right_pass&&stereo_enabled&&active&&!active->offscreen&&!rect&&
       v[0].p[3]>1.01f&&v[1].p[3]>1.01f&&v[2].p[3]>1.01f) {
        ++stereo_3d_draws;
        if(d->width<=320u) ++scene_3d_tris;
    }
    if(!stereo_right_pass&&stereo_enabled&&active&&!active->offscreen&&!rect&&(d->geometry&1u)&&(d->other_l&0x20u)) {
        for(unsigned i=0;i<3;++i) if(v[i].p[3]>1.01f) {
            int bin=(int)(log2f(v[i].p[3])*4.0f);
            if(bin<0) bin=0;
            if(bin>63) bin=63;
            ++stereo_w_bins[bin]; ++stereo_w_samples;
        }
    }
    ++frame_draws; ++psr_prof.gpu_calls;
    PsrProfMark mark,*m=NULL;
    if(psr_prof_sample) { ++psr_prof.gpu_sampled; mark=psr_prof_mark(); m=&mark; }
    if(deferred) { if(nvertices+3>vertex_limit) fence(); } /* no command buffer yet */
    else {
        u32 cmd_size,cmd_offset;
        GPUCMD_GetBuffer(NULL,&cmd_size,&cmd_offset);
        if(nvertices+3>vertex_limit || cmd_offset+4096>cmd_size) fence();
    }
    if(m) psr_prof.gbuf+=psr_prof_lap(m);
    /* Keep both entries resident across frames; texture() fences and evicts
     * only if a new allocation actually exceeds the bounded cache. */
    /* us_tex is the lookup alone: uploads, hashes and fences are timed
     * exactly in PICA perf. */
    const uint64_t side_before=m?t_upload+t_hash+t_fence:0;
    Texture* tex0; Texture* tex1; float row0,row1; uint32_t bg0,bg1; DrawKey key;
    DrawParams params; bool have_params=false;
    psr_phase=PSR_PH_GPU_TEX;
    /* A triangle drawn with the state of the one before (no command but
     * vertices and triangles in between, psr_gfx.c state_serial): its texture
     * lookup, tile-1 test and batch key are the previous ones. A 3D minigame
     * sends ~1000 triangles a task, nearly all in runs like that. */
    bool tri_reuse=!rect&&!frame&&tri_memo.valid&&tri_memo.state_serial==d->state_serial&&
                   tri_memo.content_serial==d->content_serial&&tri_memo.generation==texture_generation&&
                   tri_memo.task==gpu_task_serial&&tri_memo.target==active&&tri_memo.background==background_override;
#ifdef PS2_NATIVE_BATTLE
    if(ps2_native_texture_selection.model) tri_reuse=false;
#endif
    if(tri_reuse) {
        tex0=tri_memo.tex0; tex1=tri_memo.tex1; row0=tri_memo.row0; row1=tri_memo.row1;
        bg0=tri_memo.bg0; bg1=tri_memo.bg1; key=tri_memo.key; key.camera=d->camera;
        params=tri_memo.params; have_params=true;
        if(tex0) tex0->last_used=++texture_use_serial;
        if(tex1) tex1->last_used=++texture_use_serial;
        frame_hits+=(tex0!=NULL)+(tex1!=NULL); ++psr_prof.tri_reuse;
    } else if(!frame&&rect&&rect_memo.valid&&rect_memo.generation==texture_generation&&rect_memo.task==gpu_task_serial&&
       rect_memo.background==background_override) {
        /* The rectangle's other triangle: nothing it was drawn with changed. */
        tex0=rect_memo.tex0; tex1=rect_memo.tex1; row0=rect_memo.row0; row1=rect_memo.row1;
        bg0=rect_memo.bg0; bg1=rect_memo.bg1; key=rect_memo.key;
        if(tex0) tex0->last_used=++texture_use_serial;
        if(tex1) tex1->last_used=++texture_use_serial;
        frame_hits+=(tex0!=NULL)+(tex1!=NULL); ++psr_prof.rect_reuse;
    } else {
    atlas_uv_ok=false;
    if(rect&&d->texture&&!frame&&!background_override) {
        unsigned ew,eh; psr_texture_extent(&d->tiles[d->tile&7u],&ew,&eh);
        float u0=v[0].uv[0],u1=u0,t0=v[0].uv[1],t1=t0;
        for(unsigned i=1;i<3;++i) {
            if(v[i].uv[0]<u0) u0=v[i].uv[0]; if(v[i].uv[0]>u1) u1=v[i].uv[0];
            if(v[i].uv[1]<t0) t0=v[i].uv[1]; if(v[i].uv[1]>t1) t1=v[i].uv[1];
        }
        /* Texel units from the tile's origin; 2 of the 8 border texels spare
         * for the half-texel shifts and the filter. */
        atlas_uv_ok=u0>=-2.0f&&t0>=-2.0f&&u1<=(float)ew+2.0f&&t1<=(float)eh+2.0f;
    }
    tex0=frame?frame_cur:background_override?background_override:(d->texture?texture(d,d->tile,NULL,rect):NULL);
    if(!frame&&((d->other_h>>12)&3u)) note_filtered(tex0);
    atlas_uv_ok=false; /* the second texture keeps its own allocation */
    if(frame) frame_cur->last_used=++texture_use_serial;
    row0=(float)strip_row;
    bg0=background_override?0u:background_tile_tag;
    /* Log each distinct COPY-mode rectangle's texture. */
    if(rect&&((d->other_h>>20)&3)==2u) {
        static uint32_t seen[24]; static unsigned nseen;
        const uint32_t src=tex0?tex0->source:0;
        bool known=false;
        for(unsigned i=0;i<nseen;++i) known|=seen[i]==src;
        if(!known&&nseen<24u) {
            seen[nseen++]=src;
            const uint32_t* px=tex0?(const uint32_t*)tex0->tex.data:NULL;
            psr_log("PICA copy rect: src=%08lX tex=%ux%u (%ux%u) composed=%u blend=%08lX ol=%08lX "
                    "texel0=%08lX texel_mid=%08lX target=%08lX",
                    (unsigned long)src,tex0?tex0->w:0u,tex0?tex0->h:0u,
                    tex0?tex0->tex.width:0u,tex0?tex0->tex.height:0u,tex0?(unsigned)tex0->composed:0u,
                    (unsigned long)d->blend,(unsigned long)d->other_l,
                    px?(unsigned long)px[0]:0ul,
                    px?(unsigned long)px[(tex0->tex.width*tex0->tex.height)/2u]:0ul,
                    active?(unsigned long)active->address:0ul);
        }
    }
    tex1=(!frame&&d->texture&&uses_tex1_cached(d,rect))?texture(d,(d->tile+1)&7,&tex0,rect):NULL;
#ifdef PS2_NATIVE_BATTLE
    /* Allocation failure must never substitute TMEM, a previous model's bank
     * or an untextured white primitive. A later frame can retry the upload. */
    if(ps2_native_texture_selection.model&&(!tex0||(uses_tex1_cached(d,rect)&&!tex1)))return;
#endif
    row1=(float)strip_row;
    bg1=tex1?background_tile_tag:0u;
    /* texture() may have fenced (and so flushed the batch) above. */
    if(m) {
        const uint64_t lap=psr_prof_lap(m),side=t_upload+t_hash+t_fence-side_before;
        psr_prof.gtex+=lap>side?lap-side:0;
    }
    draw_key(&key,d,rect,atlas_bind(tex0),atlas_bind(tex1));
    if(!rect&&!frame) {
        tri_memo.valid=true; tri_memo.state_serial=d->state_serial; tri_memo.content_serial=d->content_serial;
        tri_memo.generation=texture_generation; tri_memo.task=gpu_task_serial; tri_memo.target=active;
        tri_memo.background=background_override;
        tri_memo.tex0=tex0; tri_memo.tex1=tex1; tri_memo.row0=row0; tri_memo.row1=row1;
        tri_memo.bg0=bg0; tri_memo.bg1=bg1; tri_memo.key=key;
    }
    if(rect&&!frame) {
        rect_memo.valid=true; rect_memo.generation=texture_generation; rect_memo.task=gpu_task_serial;
        rect_memo.background=background_override;
        rect_memo.tex0=tex0; rect_memo.tex1=tex1; rect_memo.row0=row0; rect_memo.row1=row1;
        rect_memo.bg0=bg0; rect_memo.bg1=bg1; rect_memo.key=key;
    }
    }
    psr_phase=PSR_PH_GPU_KEY;
    key.pad=batch_pad(v,d,rect);
    const bool extend=batch_open && batch_first+batch_count==nvertices && !memcmp(&key,&batch_key,sizeof(key));
    if(m) psr_prof.gkey+=psr_prof_lap(m);
    if(extend) {
        /* State already programmed by the draw that opened this batch. */
    } else {
        psr_phase=PSR_PH_GPU_BATCH;
        ++psr_prof.key_miss;
        if(!batch_open) ++psr_prof.miss_closed;
        else if(batch_first+batch_count!=nvertices) ++psr_prof.miss_gap;
        else if(key.tex0!=batch_key.tex0||key.tex1!=batch_key.tex1) ++psr_prof.miss_tex;
        else if(key.combine_h!=batch_key.combine_h||key.combine_l!=batch_key.combine_l) ++psr_prof.miss_combine;
        else if(key.other_h!=batch_key.other_h||key.other_l!=batch_key.other_l) ++psr_prof.miss_mode;
        else if(key.primitive!=batch_key.primitive||key.environment!=batch_key.environment||
                key.blend!=batch_key.blend||key.fog!=batch_key.fog||key.prim_lod!=batch_key.prim_lod) ++psr_prof.miss_color;
        else ++psr_prof.miss_other;
        flush_batch();
        if(m) psr_prof.gflush+=psr_prof_lap(m);
        if(deferred) {
            Op* o=record(OP_BATCH);
            if(o) {
                o->rect=rect; o->u.batch.key=key; o->u.batch.tex0=atlas_bind(tex0); o->u.batch.tex1=atlas_bind(tex1);
                BatchState* st=&o->u.batch.st;
                st->geometry=d->geometry; st->other_h=d->other_h; st->other_l=d->other_l;
                st->combine_h=d->combine_h; st->combine_l=d->combine_l; st->primitive=d->primitive;
                st->environment=d->environment; st->blend=d->blend; st->fog=d->fog; st->width=d->width;
                st->prim_lod=d->prim_lod; st->texture=d->texture;
                o->u.batch.first=nvertices; o->u.batch.count=0;
                open_op=nops-1u;
            } else { flush_batch(); program_batch(&key,d,rect,atlas_bind(tex0),atlas_bind(tex1)); } /* promoted */
        } else program_batch(&key,d,rect,atlas_bind(tex0),atlas_bind(tex1));
        batch_key=key; batch_first=nvertices; batch_count=0; batch_open=true;
        if(m) psr_prof.gstate+=psr_prof_lap(m);
    }
    psr_phase=PSR_PH_GPU_WRITE;
    if(!have_params) {
        /* psr_gfx.c bakes the active tile's shift and origin into the texture
         * coordinates, but TEXEL1 comes from the next tile, which has its own.
         * Both transforms are affine, so undo one and apply the other. */
        /* The RDP samples texel n at coordinate n; the PICA puts texel centres
         * half a texel in. Filtered draws (and 640-wide menus, always filtered)
         * take a half-texel bias. Point sampling lands on a texel edge at 1:1,
         * so a sixteenth keeps it off the texel before. */
        const bool hd0=tex0&&tex0->hd;
        /* A filtered rectangle stepping one texel per pixel from a half-texel
         * start puts every sample exactly between two texels. The PICA's two
         * triangles round that differently: MY ROOM's frame (13,200)-(307,204),
         * a 16x4 IA8 border whose rows 1 and 2 are black and clear, came out as
         * dots on row 202 left of the diagonal only. A 32nd of a texel takes the
         * samples off the boundary, the same way in both triangles. */
        /* A rectangle with one s,t on every corner (a FILLRECT read through
         * the texture unit at texel (0,0), psr_gfx.c rect()) never steps: its
         * sample must be the texel's centre. With the 32nd, the bilinear
         * filter took ~3 % of each neighbour per axis: the battle info boxes'
         * transparent shadow rectangles (right of and under the box) came out
         * as a second, faint shadow. */
        const bool flat_uv=rect&&v[0].uv[0]==v[1].uv[0]&&v[0].uv[0]==v[2].uv[0]&&
                           v[0].uv[1]==v[1].uv[1]&&v[0].uv[1]==v[2].uv[1];
        params.texel_bias=(filtered_draw(d,tex0)||(d->width>=640u&&!hd0&&!ss_active()))?(rect&&!flat_uv?0.5f+1.0f/32.0f:0.5f):hd0?0.0f:1.0f/16.0f;
        params.u1_scale=1.0f; params.v1_scale=1.0f; params.u1_offset=0.0f; params.v1_offset=0.0f;
        if(tex1) {
            const PsrTile* a=&d->tiles[d->tile];
            const PsrTile* b=&d->tiles[(d->tile+1)&7];
            params.u1_scale=tile_shift_scale(b->shifts)/tile_shift_scale(a->shifts);
            params.v1_scale=tile_shift_scale(b->shiftt)/tile_shift_scale(a->shiftt);
            params.u1_offset=a->uls/4.0f*params.u1_scale-b->uls/4.0f;
            params.v1_offset=a->ult/4.0f*params.v1_scale-b->ult/4.0f;
        }
        params.env_shade=combiner_environment_in_shade(d,rect);
        if(params.env_shade)
            for(unsigned ch=0;ch<4u;++ch) params.env_color[ch]=((d->environment>>(24u-8u*ch))&255u)/255.0f;
        /* The next triangles drawn with this state reuse them (tri_memo):
         * nothing they depend on changes without a new state serial. */
        if(!rect&&!frame) tri_memo.params=params;
    }
    const float texel_bias=params.texel_bias,u1_scale=params.u1_scale,v1_scale=params.v1_scale;
    const float u1_offset=params.u1_offset,v1_offset=params.v1_offset;
    const bool env_shade=params.env_shade;
    for(unsigned t=0;t<ntri;++t) {
    const PsrVertex* const tv=v+3u*t;
    if(t) {
        /* psr_gpu_rect_pair: the rectangle's second triangle, as its own call
         * would draw it -- rect_memo's lookups, appended to the same batch.
         * Anything else (the memo gone, a fence for room, another batch)
         * takes that call itself. */
        if(!(rect_memo.valid&&rect_memo.generation==texture_generation&&rect_memo.task==gpu_task_serial&&
             rect_memo.background==background_override)||!draw_room(3u)||
           !(batch_open&&batch_first+batch_count==nvertices)||batch_pad(tv,d,rect)!=key.pad) {
            gpu_draw_impl(tv,d,rect,1u);
            break;
        }
        if(tex0) tex0->last_used=++texture_use_serial;
        if(tex1) tex1->last_used=++texture_use_serial;
        frame_hits+=(tex0!=NULL)+(tex1!=NULL); ++psr_prof.rect_reuse;
        ++frame_draws; ++psr_prof.gpu_calls;
        if(psr_prof_sample) ++psr_prof.gpu_sampled;
    }
    if(active) {
        active->drawn=true; active->draw_serial=gpu_task_serial; active->draw_seq=++draw_counter;
        if(active->offscreen) {
            note_drawn_area(active,tv); if(!rect) active->modeled=true;
            if(d->texture&&(d->other_l&0x1000u)) active->cvg_art=true;
        }
        else {
            active->display_dirty=true;
            /* A flat primitive over the whole screen (the frame's clear or
             * backdrop) starts a new picture. */
            if(tv[0].p[3]<=1.01f&&tv[1].p[3]<=1.01f&&tv[2].p[3]<=1.01f) {
                float x0=tv[0].p[0],x1=x0,y0=tv[0].p[1],y1=y0;
                for(unsigned i=1;i<3;++i) {
                    if(tv[i].p[0]<x0) x0=tv[i].p[0];
                    if(tv[i].p[0]>x1) x1=tv[i].p[0];
                    if(tv[i].p[1]<y0) y0=tv[i].p[1];
                    if(tv[i].p[1]>y1) y1=tv[i].p[1];
                }
                if(x0<=-0.99f&&x1>=0.99f&&y0<=-0.99f&&y1>=0.99f) { active->cover_seq=active->draw_seq; active->cover_serial=gpu_task_serial; }
            }
        }
        if(!rect&&(d->other_l&0x30u)) active->depth_task=gpu_task_serial;
    }
    for(unsigned i=0;i<3;++i) {
        if(reproject_frame) between_xform[nvertices]=rect?0u:tv[i].xform;
        GpuVertex* out=&vertices[nvertices++]; memcpy(out->p,tv[i].p,16); memcpy(out->c,tv[i].color,16);
        /* The combiner can use the otherwise unused shade input for ENV,
         * leaving its final interpolation in one TEV stage. A constant on
         * all three vertices stays constant under perspective interpolation. */
        if(env_shade) memcpy(out->c,params.env_color,sizeof(params.env_color));
        out->uv0[0]=tex0?(bg0?psr_bg_u(tv[i].uv[0]+texel_bias,bg0):(tv[i].uv[0]+texel_bias)*tex0->inv_w):0;
        out->uv0[1]=tex0?(bg0?psr_bg_v(tv[i].uv[1]+texel_bias,bg0):(tv[i].uv[1]+texel_bias+row0)*tex0->inv_h):0;
        out->uv1[0]=tex1?(bg1?psr_bg_u(tv[i].uv[0]*u1_scale+u1_offset+texel_bias,bg1):(tv[i].uv[0]*u1_scale+u1_offset+texel_bias)*tex1->inv_w):0;
        out->uv1[1]=tex1?(bg1?psr_bg_v(tv[i].uv[1]*v1_scale+v1_offset+texel_bias,bg1):(tv[i].uv[1]*v1_scale+v1_offset+texel_bias+row1)*tex1->inv_h):0;
        /* A strip texture holds eight rows of the image, but the tile is one
         * row: sample its centre, or the filter blends in the row below (past
         * the "Ready" panel's last row: a black line under it). */
        if(tex0&&!bg0&&tex0->strip_task) out->uv0[1]=(row0+0.5f)*tex0->inv_h;
        if(tex1&&!bg1&&tex1->strip_task) out->uv1[1]=(row1+0.5f)*tex1->inv_h;
        if(tex0&&!bg0&&tex0->atlas) { out->uv0[0]+=tex0->u_off; out->uv0[1]+=tex0->v_off; }
        if(tex1&&!bg1&&tex1->atlas) { out->uv1[0]+=tex1->u_off; out->uv1[1]+=tex1->v_off; }
        /* A rectangle's coordinates are half a texel back (psr_gfx.c rect()):
         * +0.5 is the guest position its texel edge sits at. */
        if(frame) {
            const Target* src=NULL;
            for(unsigned j=0;j<MAX_TARGETS;++j)
                if(targets[j].used&&!targets[j].offscreen&&(targets[j].address&0x1fffffffu)==frame_texture_address) src=&targets[j];
            frame_uv(src,tv[i].uv[0]+0.5f+frame_lx,tv[i].uv[1]+0.5f+frame_ly,&out->uv0[0],&out->uv0[1]);
        }
    }
    batch_count+=3;
    if(active&&active->offscreen&&active->chain_ok) {
        /* What this draw does to the image: the batch key (textures by their
         * content key, not their slot), the vertices as sent, and the depth
         * it was tested against. */
        DrawKey k=key; k.tex0=NULL; k.tex1=NULL;
        uint64_t h=chain_words(active->depth_chain,&k,sizeof(k));
        h=chain_mix(h,tex0?tex0->key:0u); h=chain_mix(h,tex1?tex1->key:0u);
        h=chain_words(h,&vertices[nvertices-3u],3u*sizeof(*vertices));
        active->color_chain=chain_mix(active->color_chain,h);
        if(!rect&&(d->other_l&0x20u)&&(d->geometry&1u)) active->depth_chain=chain_mix(active->depth_chain,h);
    }
    }
    if(m) psr_prof.gwrite+=psr_prof_lap(m);
}
void psr_gpu_depth_clear(void) {
    if(stereo_right_pass&&stereo_skip_target) return;
    flush_batch();
    ++depth_clear_serial;
    if(active) {
        if(active->target->frameBuf.depthBuf) gpu_clear(active->target,C3D_CLEAR_DEPTH,0,0);
        chain_depth_clear(active);
        active->depth_serial=depth_clear_serial;
    }
    if(stereo_fanout&&active&&!active->offscreen&&active->width==320u&&stereo_target.target)
        gpu_clear(stereo_target.target,C3D_CLEAR_DEPTH,0,0);
}
/* The guest cleared the whole offscreen image with a fill rectangle. Clearing
 * the render target covers its padding rows too, so the readback cannot pick
 * up whatever the previous composition left there. */
void psr_gpu_clear_color(uint32_t rgba) {
    if(stereo_right_pass&&stereo_skip_target) return;
    flush_batch();
    if(!active||!active->offscreen||!active->target) return;
    active->seed_pending=false; /* a full guest clear replaces the old image */
    gpu_clear(active->target,C3D_CLEAR_COLOR,rgba,0);
    chain_color_clear(active,rgba);
    /* A full clear starts a new image, so the former model's transparent
     * background classification must not survive into a panel at this base. */
    active->modeled=false;
    active->clear_rgba=rgba; active->clear_alpha0=!(rgba&255u); active->cvg_art=false; active->ncov=0;
    psr_gpu_forget_composed(active->address,active->width*active->height*(active->size==3u?4u:2u));
    active->drawn=true; active->draw_serial=gpu_task_serial; active->draw_seq=++draw_counter;
    active->dx0=0; active->dy0=0; active->dx1=active->width; active->dy1=active->height;
}
static void psr_gpu_vi_impl(uint32_t a,bool b);
void psr_gpu_vi(uint32_t a,bool b) { psr_phase=PSR_PH_VI; psr_gpu_vi_impl(a,b); psr_phase=PSR_PH_OUT; }
static void psr_gpu_vi_impl(uint32_t a,bool b) {
    bool changed=vi!=a||black!=b;
    vi=a; black=b;
    if(!b) for(unsigned i=0;i<MAX_TARGETS;++i)
        if(targets[i].used&&!targets[i].offscreen&&targets[i].address==(a&0x1fffffffu)) targets[i].shown=true;
    if(!changed) return;
    {
        /* What the top screen shows during a transition. Only kind changes
         * are logged, not every buffer flip. */
        static unsigned vi_logged,last_kind=~0u;
        const Target* shown=NULL;
        for(unsigned i=0;i<MAX_TARGETS;++i) if(targets[i].used&&targets[i].address==(a&0x1fffffff)) shown=&targets[i];
        const unsigned kind=b?1u:!shown?2u:shown->width;
        if(kind!=last_kind) psr_rsp_timeline('V',kind,a);
        if(kind!=last_kind&&vi_logged++<64)
            psr_log("VI: fb=%08lX black=%u target=%ux%u drawn=%u frame=%u",(unsigned long)a,(unsigned)b,
                shown?shown->width:0u,shown?shown->height:0u,shown?(unsigned)shown->drawn:0u,frame_number);
        last_kind=kind;
    }
    if(b) {
        C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_LEFT,0);
        forget_shown();
        top_format(false);
        uint16_t w,h; uint8_t* fb=gfxGetFramebuffer(GFX_TOP,GFX_LEFT,&w,&h);
        memset(fb,0,400*240*3);GSPGPU_FlushDataCache(fb,400*240*3);
        shown_cover_seq=0; /* black: any picture may follow */
        gfxScreenSwapBuffers(GFX_TOP,false);
        ++framebuffer_presents;
    } else {
        /* VI can flip after the last GFX completion; present it even if the
         * guest has not submitted another display list yet. */
        if(!present_latest&&!gbtower_on) for(unsigned i=0;i<MAX_TARGETS;++i) if(targets[i].used&&targets[i].address==(a&0x1fffffff)) {
            psr_gpu_begin(); C3D_FrameDrawOn(targets[i].target); psr_gpu_end(); break;
        }
    }
}
/* Presentaciones de la CPU (transiciones de un color, GB Tower): escriben el
 * framebuffer de la pantalla directamente. Como las de la GPU, una por
 * refresco: con la cola de la PICA vacía y, si ya se cambió de buffer en este
 * refresco, esperando al siguiente; si no, la CPU podía escribir en el buffer
 * que se está viendo (manchas negras y franjas del cuadro anterior en los
 * fundidos a blanco). */
static void cpu_present_begin(void) {
    if(started) return;
    C3Di_RenderQueueWaitDone();
    if(swap_vblank_valid&&C3D_FrameCounter(0)==swap_vblank) C3D_FrameSync();
}
static void cpu_present_end(void) { swap_vblank=C3D_FrameCounter(0); swap_vblank_valid=true; }
void psr_gpu_cpu_framebuffer(uint8_t* ram,uint32_t framebuffer,unsigned width,bool repeat_line) {
    /* Direct CPU-written boot framebuffers need a VI path before the first DL.
     * Once a GPU image has been presented, an unknown VI address means the
     * next display target has not been drawn yet. */
    static uint64_t last;
    uint32_t a=framebuffer&0x1fffffff;
    /* The one-line spare image is still used for intentional black/white
     * transitions after 3D rendering starts. Other missing targets at that
     * point are pending GPU frames, not CPU artwork. */
    if(display_presented&&!repeat_line) return;
    for(unsigned i=0;i<MAX_TARGETS;++i) if(targets[i].used&&targets[i].address==a) return;
    /* With repeat-line only the first row has to exist (Stadium 2: 0x807FFAC0). */
    if(!a || (width!=320&&width!=640) || a>0x800000-width*(repeat_line?1u:width*3/4)*2) return;
    uint64_t now=osGetTime(); if(now-last<33) return; last=now;
    cpu_present_begin(); /* a queued GPU present first */
    forget_shown();
    top_format(false);
    uint16_t fw,fh; uint8_t* dest=gfxGetFramebuffer(GFX_TOP,GFX_LEFT,&fw,&fh);
    memset(dest,0,400*240*3);
    shown_cover_seq=0;
    const unsigned out_w=stretch_enabled?400u:320u,margin=stretch_enabled?0u:40u;
    for(unsigned y=0;y<240;++y) for(unsigned ox=0;ox<out_w;++ox) {
        const unsigned x=ox*320u/out_w;
        /* Repeat-line mode: the 0x805FFAC0 spare buffer only has its first
         * rows set; the rest is unrelated game data. */
        unsigned row=repeat_line?0u:y*width/320;
        unsigned src=a+(row*width+x*width/320)*2;
        uint16_t p; memcpy(&p,ram+(src^2),2);
        unsigned out=((ox+margin)*240+(239-y))*3;
        dest[out]=((p>>1)&31)*255/31; dest[out+1]=((p>>6)&31)*255/31; dest[out+2]=(p>>11)*255/31;
    }
    GSPGPU_FlushDataCache(dest,400*240*3); gfxScreenSwapBuffers(GFX_TOP,false);
    cpu_present_end();
    ++framebuffer_presents;
}
/* The GB Tower's two views, both on the top screen (Y switches): the tower's
 * picture 1:1 (its 256x224 frame at (14,8) around the 160x144 Game Boy screen
 * at (62,48)), or the Game Boy screen alone at full height, 267x240, scaled by
 * area as in Stadium 1's port (psr_gbview.c: each output pixel averages the
 * source pixels it covers, so the pixels keep one size and only their edges
 * blend), with the top screen in RGB565 like the bottom one. Before, Y also
 * moved the frame and the screen to the bottom screen (three views); the
 * bottom screen stays the port's now. Y fades the picture out, switches at
 * the middle and fades it in (GBTOWER_FADE_MS). */
enum { GBVIEW_TOP, GBVIEW_SCREEN_TOP, GBVIEW_COUNT };
enum { GBVIEW_SCREEN_X = (400 - PSR_GBVIEW_SCREEN_TOP_W) / 2 };
enum { GBTOWER_FADE_MS = 250u };
static volatile unsigned gbview_requests; /* Y presses, main thread */
static unsigned gbview_applied,gbtower_view,gbtower_top_clears;
static int gbtower_fade_to=-1;            /* the view being faded to, -1 when none */
static uint64_t gbtower_fade_start;
void psr_gpu_gbtower_next_view(void) { ++gbview_requests; }
bool psr_gpu_gbtower_bottom(void) { return false; }   /* both views are on the top screen */
/* Each screen shows one of two buffers and swaps at its next refresh. A
 * picture written before that swap lands in the buffer on screen, which
 * refreshes by columns: it tore. Wait for the swap, 2 ms at most; false:
 * still pending, skip this picture. (Stadium 1 waited 20 ms on a thread of
 * its own; here it is the graphics thread, which the game waits on.) */
static bool gbview_screen_ready(gfxScreen_t screen) {
    for(unsigned i=0;i<4u&&gspIsPresentPending((unsigned)screen);++i) svcSleepThread(500000);
    return !gspIsPresentPending((unsigned)screen);
}
static void gbview_set(unsigned view) {
    if(view==gbtower_view) return;
    /* Each view draws only its own columns: both top buffers are cleared once. */
    psr_gbview_invalidate();
    gbtower_margin_clears=2u;
    gbtower_top_clears=view==GBVIEW_SCREEN_TOP?2u:0u;
    gbtower_view=view;
    psr_log("GB Tower picture: %s",view==GBVIEW_TOP?"frame":"Game Boy screen");
}
/* The bottom buffers hold a dimmed picture (a fade): scaled whole next time. */
static bool gbview_dimmed;
/* The picture as the tower showed it (psr_gpu_gbtower_framebuffer), asked
 * for on the tower's first picture and given back when it ends. */
enum { GBVIEW_SNAPSHOT_BYTES=320u*240u*2u };
static uint8_t* gbview_snapshot;
static bool gbview_snapshot_linear;
void psr_gpu_set_gbtower(bool on) {
    if(on==gbtower_on) return;
    gbtower_on=on;
    gbtower_fade_to=-1;
    /* Out of the tower: its picture goes back up with the game's, and its
     * buffers (~640 KiB) go back to the heap for the rest of the game. */
    if(!on) {
        gbview_set(GBVIEW_TOP); gbview_applied=gbview_requests;
        psr_big_free(gbview_snapshot,gbview_snapshot_linear); gbview_snapshot=NULL;
        psr_gbview_release();
    }
    gbtower_margin_clears=2u;
    forget_shown();
    psr_log("GB Tower display: %s",on?"RDRAM framebuffer":"GPU");
    /* No GPU surface stays linked to the top screen, or a frame ending
     * would transfer it over the Game Boy image. */
    if(on) {
        C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_LEFT,0);
        C3D_RenderTargetSetOutput(NULL,GFX_TOP,GFX_RIGHT,0);
    }
}
/* ZR/X: the Game Boy image as it is on the top screen (the GPU path's
 * screenshot never runs here): BGR8 or RGB565 columns, bottom row first, so
 * the BMP's bottom-up rows are the columns' first entries. */
static void gbtower_screenshot(const uint8_t* dest,bool rgb565) {
    if(!screenshot_requested) return;
    screenshot_requested=false; ++screenshot_index;
    char path[192];
    snprintf(path,sizeof(path),"%s/screenshot-%03u.bmp",psr_dump_directory(),screenshot_index);
    FILE* f=fopen(path,"wb");
    if(!f) { psr_log("screenshot open failed: %s",path); return; }
    static const uint8_t header[54]={'B','M',0x36,0x65,0x04,0x00,0,0,0,0,54,0,0,0,40,0,0,0,
        0x90,0x01,0,0,0xF0,0,0,0,1,0,24,0,0,0,0,0,0x00,0x65,0x04,0x00,
        0x13,0x0B,0,0,0x13,0x0B,0,0,0,0,0,0,0,0,0,0};
    fwrite(header,1,sizeof(header),f);
    static uint8_t line[1200];
    for(unsigned r=0;r<240u;++r) {
        for(unsigned x=0;x<400u;++x) {
            if(!rgb565) { memcpy(line+x*3u,dest+(x*240u+r)*3u,3); continue; }
            uint16_t p; memcpy(&p,dest+(x*240u+r)*2u,2);
            line[x*3u]=(uint8_t)((p&31u)*255u/31u); line[x*3u+1]=(uint8_t)(((p>>5)&63u)*255u/63u); line[x*3u+2]=(uint8_t)((p>>11)*255u/31u);
        }
        fwrite(line,1,sizeof(line),f);
    }
    fclose(f);
    psr_log("screenshot written: %s",path);
}
/* X in the GB Tower: the colour filter's name for GBTOWER_LABEL_MS, rotated
 * (read bottom to top) and centred in the top screen's left margin, in a 5x7
 * pixel font at 2x, fading out over its last GBTOWER_LABEL_FADE_MS. Both
 * views leave that margin black, so the text is drawn on it and wiped there
 * (both buffers) when it ends. Only the letters of the filter names exist. */
enum { GBTOWER_LABEL_MS = 2000u, GBTOWER_LABEL_FADE_MS = 300u, GBTOWER_LABEL_SCALE = 2u };
static char gbtower_label_text[24];
static volatile unsigned gbtower_label_seq;
static unsigned gbtower_label_seen, gbtower_label_wipes;
static uint64_t gbtower_label_start;
static bool gbtower_label_on;
void psr_gpu_gbtower_label(const char* text) {
    snprintf(gbtower_label_text,sizeof(gbtower_label_text),"%s",text?text:"");
    __sync_synchronize(); ++gbtower_label_seq;
}
static const uint8_t* label_glyph(char c) {
    static const struct { char c; uint8_t rows[7]; } font[] = {
        {'O',{14,17,17,17,17,17,14}}, {'r',{0,0,22,25,16,16,16}}, {'i',{4,0,12,4,4,4,14}},
        {'g',{0,15,17,17,15,1,14}},   {'n',{0,0,22,25,17,17,17}}, {'a',{0,0,14,1,15,17,15}},
        {'l',{12,4,4,4,4,4,14}},      {'V',{17,17,17,17,17,10,4}}, {'e',{0,0,14,17,31,16,14}},
        {'d',{1,1,13,19,17,17,15}},   {'G',{14,17,16,23,17,17,15}}, {'B',{30,17,17,30,17,17,30}},
        {'C',{14,17,16,16,16,17,14}}, {'o',{0,0,14,17,17,17,14}}, {'P',{30,17,17,30,16,16,16}},
        {'c',{0,0,14,16,16,17,14}},   {'k',{16,16,18,20,24,20,18}}, {'t',{8,8,28,8,8,9,6}},
    };
    for(unsigned i=0;i<sizeof(font)/sizeof(font[0]);++i) if(font[i].c==c) return font[i].rows;
    return NULL; /* space and anything else: blank */
}
/* margin: the black columns left of the picture; rgb565: the top screen's
 * format (240-entry columns, bottom row first, as both views write it). */
static void gbtower_label_draw(uint8_t* dest,bool rgb565,unsigned margin,uint64_t now) {
    if(gbtower_label_seq!=gbtower_label_seen) {
        gbtower_label_seen=gbtower_label_seq; __sync_synchronize();
        gbtower_label_start=now; gbtower_label_on=true; gbtower_label_wipes=2u;
    }
    if(!gbtower_label_on&&!gbtower_label_wipes) return;
    const uint64_t t=now-gbtower_label_start;
    if(gbtower_label_on&&t>=GBTOWER_LABEL_MS) { gbtower_label_on=false; gbtower_label_wipes=2u; }
    /* Black over the whole margin first: the previous text, or what is left of it. */
    for(unsigned x=0;x<margin;++x) memset(dest+x*240u*(rgb565?2u:3u),0,240u*(rgb565?2u:3u));
    if(!gbtower_label_on) { --gbtower_label_wipes; return; }
    const unsigned level=t+GBTOWER_LABEL_FADE_MS>GBTOWER_LABEL_MS?(unsigned)((GBTOWER_LABEL_MS-t)*224u/GBTOWER_LABEL_FADE_MS):224u;
    const unsigned n=(unsigned)strlen(gbtower_label_text),S=GBTOWER_LABEL_SCALE,adv=6u*S;
    const unsigned length=n?n*adv-S:0u,h=7u*S;
    if(!n||length>240u||margin<h) return;
    const unsigned x0=(margin-h)/2u,y_bottom=120u+length/2u;   /* screen rows, top = 0 */
    const uint16_t c565=(uint16_t)((level>>3)<<11|(level>>2)<<5|(level>>3));
    for(unsigned i=0;i<n;++i) {
        const uint8_t* rows=label_glyph(gbtower_label_text[i]);
        if(!rows) continue;
        for(unsigned gy=0;gy<7u;++gy) for(unsigned gx=0;gx<5u;++gx) {
            if(!(rows[gy]>>(4u-gx)&1u)) continue;
            /* Rotated a quarter turn left: the glyph's top faces the screen's
             * left edge and the text runs up from y_bottom. */
            for(unsigned sy=0;sy<S;++sy) for(unsigned sx=0;sx<S;++sx) {
                const unsigned x=x0+gy*S+sy,y=y_bottom-(i*adv+gx*S+sx);
                const unsigned entry=x*240u+(239u-y);
                if(rgb565) memcpy(dest+entry*2u,&c565,2);
                else { dest[entry*3u]=(uint8_t)level; dest[entry*3u+1]=(uint8_t)level; dest[entry*3u+2]=(uint8_t)level; }
            }
        }
    }
}
static bool gbtower_label_busy(void) { return gbtower_label_on||gbtower_label_wipes||gbtower_label_seq!=gbtower_label_seen; }
void psr_gpu_gbtower_framebuffer(uint8_t* ram,uint32_t framebuffer,unsigned width) {
    static uint64_t last;
    static uint32_t last_fb;
    /* The picture as the tower showed it, copied before converting: the
     * emulator draws its next frame into the same RDRAM buffer, and reading
     * it live showed parts of a half-drawn one (Stadium 1's gbview_snapshot). */
    const uint32_t a=framebuffer&0x1fffffffu;
    if(width!=320u||!a||(a&3u)||a>0x800000u-320u*240u*2u) return;
    const uint64_t now=osGetTime();
    /* A display list drew the screen lately: the game after leaving the
     * tower, whose GPU frames take over again. */
    if(now-last_gpu_present<250u) return;
    /* Y: a fade to the next view (presses during a fade are dropped). The
     * picture darkens where it is, changes screen at the middle, and comes
     * up on the other one. */
    if(gbview_applied!=gbview_requests) {
        gbview_applied=gbview_requests;
        if(gbtower_fade_to<0) { gbtower_fade_to=(int)((gbtower_view+1u)%GBVIEW_COUNT); gbtower_fade_start=now; }
    }
    unsigned level=255u;
    bool fade_end=false;
    if(gbtower_fade_to>=0) {
        const uint64_t t=now-gbtower_fade_start;
        const unsigned half=GBTOWER_FADE_MS/2u;
        if(t>=GBTOWER_FADE_MS) {
            if(gbtower_view!=(unsigned)gbtower_fade_to) gbview_set((unsigned)gbtower_fade_to);
            gbtower_fade_to=-1; fade_end=true;
        } else {
            if(t>=half&&gbtower_view!=(unsigned)gbtower_fade_to) gbview_set((unsigned)gbtower_fade_to);
            level=t<half?(unsigned)((half-t)*255u/half):(unsigned)((t-half)*255u/half);
        }
    }
    /* Show each swapped framebuffer once, up to 60 a second; an unchanged
     * one again every 100 ms for a paused tower's overlays (8 ms while
     * fading). */
    const bool fading=gbtower_fade_to>=0||gbtower_label_busy();   /* also the filter name and its fade */
    if(!fade_end&&(a==last_fb&&!fading?now-last<100u:now-last<8u)) return;
    /* The screen the picture goes to must have swapped first; else this
     * picture is skipped and the next call tries again. */
    if(!gbview_screen_ready(GFX_TOP)) return;
    /* psr_big_alloc: the ROM cache gives heap back, else the linear heap. */
    if(!gbview_snapshot&&!(gbview_snapshot=(uint8_t*)psr_big_alloc(GBVIEW_SNAPSHOT_BYTES,&gbview_snapshot_linear))) return;
    uint8_t* const snapshot=gbview_snapshot;
    memcpy(snapshot,ram+a,GBVIEW_SNAPSHOT_BYTES);
    last=now; last_fb=a;
    /* No memory for the scaler: the frame view rather than a still picture. */
    const bool screen_view=gbtower_view==GBVIEW_SCREEN_TOP&&psr_gbview_ready();
    if(gbtower_view==GBVIEW_SCREEN_TOP&&!screen_view) {
        static bool logged;
        if(!logged) { logged=true; psr_log("GB Tower screen view: sin memoria para escalar, se muestra el marco"); }
    }
    cpu_present_begin(); /* a queued GPU present first */
    forget_shown();
    uint8_t lut[32];
    for(unsigned i=0;i<32u;++i) lut[i]=(uint8_t)(i*255u/31u*level/255u);
    top_format(screen_view);
    uint16_t fw,fh; uint8_t* dest=gfxGetFramebuffer(GFX_TOP,GFX_LEFT,&fw,&fh);
    if(screen_view) {
        /* The Game Boy screen alone, centred, the top screen in RGB565 (400
         * columns of 240 entries, bottom row first); its sides black once per
         * buffer (gbtower_top_clears). */
        uint16_t* fb=(uint16_t*)dest;
        if(gbtower_top_clears) { --gbtower_top_clears; memset(fb,0,400u*240u*2u); psr_gbview_invalidate(); }
        const uint64_t t0=svcGetSystemTick();
        /* Only what changed is scaled (psr_gbview.c); while fading, all of
         * it each time, and once more after the fade. */
        uint16_t* image=fb+GBVIEW_SCREEN_X*240u;
        /* The filter's name changes the margin: this picture is presented
         * even if the Game Boy screen did not change. */
        if(level<255u||gbview_dimmed||gbtower_label_busy()) psr_gbview_invalidate();
        if(psr_gbview_scale(snapshot,0,PSR_GBVIEW_SCREEN_TOP,image)) {
            if(level<255u) {
                uint16_t l5[32],l6[64];
                for(unsigned i=0;i<32u;++i) l5[i]=(uint16_t)(i*level/255u);
                for(unsigned i=0;i<64u;++i) l6[i]=(uint16_t)(i*level/255u);
                for(unsigned i=0;i<PSR_GBVIEW_SCREEN_TOP_W*240u;++i) { const uint16_t p=image[i]; image[i]=(uint16_t)(l5[p>>11]<<11|l6[(p>>5)&63u]<<5|l5[p&31u]); }
            }
            gbview_dimmed=level<255u;
            gbtower_label_draw(dest,true,GBVIEW_SCREEN_X,now);
            gbtower_screenshot(dest,true);
            GSPGPU_FlushDataCache(fb,400u*240u*2u);
            gfxScreenSwapBuffers(GFX_TOP,false);
            cpu_present_end();
        }
        static uint64_t ticks; static unsigned n;
        ticks+=svcGetSystemTick()-t0;
        if(++n==300u) {
            psr_log("GB Tower screen view: %lu us por imagen",(unsigned long)(ticks/n/(SYSCLOCK_ARM11/1000000u)));
            ticks=0; n=0;
        }
        ++cpu_presents;
        ++framebuffer_presents;
        return;
    }
    /* 1:1 in every screen mode, so Game Boy pixels stay even. The tower's
     * 256x224 picture sits 18 pixels left of centre (N64 overscan); shift it
     * to centre it on the 400-pixel screen. The top framebuffer is 240-pixel
     * columns, bottom row first. */
    enum { GBT_LEFT=40u+18u };
    if(gbtower_margin_clears) {
        --gbtower_margin_clears;
        memset(dest,0,GBT_LEFT*240u*3u);
        memset(dest+(GBT_LEFT+320u)*240u*3u,0,(400u-GBT_LEFT-320u)*240u*3u);
    }
    /* Blocks of 16 columns (one 32-byte RDRAM cache line per row) by 4 rows:
     * every source line is read once, and the 4 pixels of a screen column are
     * 12 contiguous, word-aligned bytes, stored as 3 words instead of 12 bytes.
     * RDRAM keeps each 32-bit word native-endian, so one aligned load holds
     * pixel x in its high half and x+1 in its low. */
    const uint64_t t0=svcGetSystemTick();
#define GBT_BGR(p) ((uint32_t)lut[(p)>>1&31u] | (uint32_t)lut[(p)>>6&31u]<<8 | (uint32_t)lut[(p)>>11&31u]<<16)
    for(unsigned x=0;x<320u;x+=16u) {
        uint32_t* col0=(uint32_t*)(dest+(x+GBT_LEFT)*240u*3u);
        for(unsigned y=0;y<240u;y+=4u) {
            /* Screen column entries run bottom-up: rows y+3..y land at
             * entries 236-y..239-y, 12 bytes from word (236-y)*3/4. */
            const uint8_t* src=snapshot+x*2u+y*640u;
            uint32_t r0[8],r1[8],r2[8],r3[8];
            memcpy(r3,src,32); memcpy(r2,src+640,32); memcpy(r1,src+1280,32); memcpy(r0,src+1920,32);
            uint32_t* o=col0+(236u-y)*3u/4u;
            for(unsigned k=0;k<8u;++k,o+=2u*180u) {
                /* Pixel 2k (high half) in this column, 2k+1 (low half) in the next. */
                uint32_t a0=GBT_BGR(r0[k]>>16),a1=GBT_BGR(r1[k]>>16),a2=GBT_BGR(r2[k]>>16),a3=GBT_BGR(r3[k]>>16);
                o[0]=a0|a1<<24; o[1]=a1>>8|a2<<16; o[2]=a2>>16|a3<<8;
                uint32_t b0=GBT_BGR(r0[k]&0xFFFFu),b1=GBT_BGR(r1[k]&0xFFFFu),b2=GBT_BGR(r2[k]&0xFFFFu),b3=GBT_BGR(r3[k]&0xFFFFu);
                o[180]=b0|b1<<24; o[181]=b1>>8|b2<<16; o[182]=b2>>16|b3<<8;
            }
        }
    }
#undef GBT_BGR
    static uint64_t convert_ticks; static unsigned converts;
    convert_ticks+=svcGetSystemTick()-t0;
    if(++converts==300u) {
        psr_log("GB Tower display: %lu us por imagen (conversion)",(unsigned long)(convert_ticks/converts/(SYSCLOCK_ARM11/1000000u)));
        convert_ticks=0; converts=0;
    }
    gbtower_label_draw(dest,false,GBT_LEFT,now);
    gbtower_screenshot(dest,false);
    GSPGPU_FlushDataCache(dest,400u*240u*3u);
    gfxScreenSwapBuffers(GFX_TOP,false);
    cpu_present_end();
    ++cpu_presents;
    ++framebuffer_presents;
}
void psr_gpu_shutdown(void) {
    if(!initialized) return;
    if(started) psr_gpu_end();
    /* A failed target allocation can leave a frame open with `started`
     * clear, and citro3d panics deleting a target inside a frame. No-op when
     * no frame is open. */
    C3D_FrameEnd(0);
    C3Di_RenderQueueWaitDone(); /* the last frame, queued without a wait */
#ifdef PS2_NATIVE_BATTLE
    ps2_native_battle_free();
#endif
    clear_textures(); linearFree(vertices); vertices=NULL;
    if(readback) { linearFree(readback); readback=NULL; }
    for(unsigned i=0;i<MAX_TARGETS;++i) if(targets[i].target) C3D_RenderTargetDelete(targets[i].target);
    if(stereo_target.target) { C3D_RenderTargetDelete(stereo_target.target); stereo_target.target=NULL; }
    if(binary) { shaderProgramFree(&program); DVLB_Free(binary); }
    if(between_vertices) { linearFree(between_vertices); between_vertices=NULL; }
    free(between_xform); between_xform=NULL;
    C3D_Fini(); initialized=false;
}
#ifdef PS2_NATIVE_BATTLE
/* Called only on the graphics owner thread, after queued CPU tasks drain.
 * A cache hit owns its uploaded texels, never a borrowed actor pointer. */
void psr_gpu_native_drain(void) {
    if(!initialized)return;
    if(started)fence();else C3Di_RenderQueueWaitDone();
}
#endif
unsigned psr_gpu_frame_count(void) { return frame_number+cpu_presents; }
unsigned psr_gpu_present_count(void) { return gpu_presents+framebuffer_presents; }
bool psr_gpu_can_skip_frame(void) { return offscreen_recent==0u; }
