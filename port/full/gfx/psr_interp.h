#ifndef PSR_INTERP_H
#define PSR_INTERP_H
/* Experimental 60 fps presentation for 3D scenes (video.cfg interp60=1).
 *
 * The game keeps simulating at its own 30 Hz: nothing here calls guest code
 * or changes its timing. Each display task the game completes early
 * (psr_rsp.c) is drawn twice from its frozen DYN snapshot -- first an
 * in-between frame whose interpolated items sit between the previous tick
 * and this one (alpha 0.5), then the tick itself one refresh later.
 *
 * Cameras match by their order in the display task. Stable model loads
 * match by address, count and camera; duplicate or DYN-built meshes are
 * excluded. Reprojection blends model rotation, scale and translation,
 * including movement under a stationary camera. Unsafe frames retain the
 * original picture. */
#include <stdbool.h>
#include <stdint.h>

#ifndef PSR_INTERP60
#define PSR_INTERP60 1 /* 0 compiles the mode out; the 30 fps path is unchanged */
#endif

typedef enum { PSR_INTERP_CAMERA, PSR_INTERP_KINDS } PsrInterpKind;
typedef enum { PSR_PASS_TICK, PSR_PASS_BETWEEN } PsrInterpPass;

/* Pure math, shared with the host tests. Matrices are F3DEX2 row-vector
 * order (v' = v * M), m[row*4+col]. */
typedef struct { float persp[16], view[16]; } PsrCamera;
typedef enum {
    PSR_CAMERA_BLENDED,   /* out is between a and b */
    PSR_CAMERA_SAME,      /* a == b: out is b */
    PSR_CAMERA_CUT,       /* too far apart to be motion: out is b */
    PSR_CAMERA_ODD        /* not a perspective + rigid view pair: out is b */
} PsrCameraBlend;
/* Midpoint of a plausible affine S*R model pair; false leaves out as b. */
bool psr_interp_model_blend(const float a[16],const float b[16],float out[16]);
PsrCameraBlend psr_interp_camera_blend(const PsrCamera* a,const PsrCamera* b,float alpha,PsrCamera* out);
/* Re-projection: the matrix taking a vertex drawn with `tick`'s camera --
 * after psr_gfx.c's viewport mapping `viewport`, a row-vector matrix -- to
 * where `between` puts it, in the same space: q_between = q_tick * out. */
bool psr_interp_reprojection(const PsrCamera* tick,const PsrCamera* between,const float viewport[16],float out[16]);
/* Re-projection of an object that moved too: a vertex drawn with model
 * matrix `model` under the tick's view*projection `tick_vp` goes to where
 * `between_model` under `between_vp` puts it (both then mapped by
 * `viewport`): out = (model*tick_vp*viewport)^-1 * (between_model*between_vp*viewport). */
bool psr_interp_object_reprojection(const float model[16],const float tick_vp[16],const float between_model[16],
                                    const float between_vp[16],const float viewport[16],float out[16]);

#if PSR_INTERP60
void psr_interp_set_enabled(bool on);
bool psr_interp_enabled(void);

/* psr_rsp.c: whether this tick gets an in-between frame. `tick` numbers
 * early display tasks in submit order; the previous drawn tick must be
 * tick-1 for its cameras to be this one's "previous". */
bool psr_interp_want_between(uint32_t tick,bool scene3d,bool queue_empty,bool reproject);
/* reproject: the tick pass also yields each camera's in-between camera
 * (psr_interp_camera) for the PICA to re-project the tick's geometry. */
void psr_interp_pass_begin(PsrInterpPass pass,uint32_t tick,bool reproject);
void psr_interp_pass_end(void);

/* psr_gfx.c, G_MTX: a projection LOAD of a perspective matrix opens a
 * camera, the next projection MUL (the view) closes it. Returns true when
 * persp/view were replaced for this pass. *index is the camera's number in
 * the frame (1-8, 0 past that); in a re-projecting tick pass *between is its
 * in-between camera when *has_between. */
bool psr_interp_camera(float persp[16],float view[16],unsigned* index,PsrCamera* between,bool* has_between);
/* psr_gfx.c, each vertex load under a camera in a tick pass: `key` names
 * the vertices (their address and count), v holds the first and last
 * vertex's position. Paired with the same key in the previous tick, the
 * result is true with *between_model the in-between placement when
 *  - the model matrix changed by a plausible step and the key came once in
 *    both ticks (a Pokemon; copies of one mesh pair by order only), or
 *  - the vertices at that address moved alike (a mesh laid out again every
 *    tick, such as Surf's water): shifted back half way.
 * `built` vertices (in the frame's DYN buffer: particles, Surf's water) get
 * only the second: their addresses say nothing across ticks.
 * Otherwise the vertices are drawn only from the in-between camera. */
bool psr_interp_object(uint32_t key,const float model[16],const int16_t v[6],bool built,float between_model[16]);
/* Whether the last psr_interp_object call moved its vertices' heights. */
bool psr_interp_object_shifted(void);
/* A later duplicate invalidated an earlier model pair in this task. */
bool psr_interp_object_ambiguous(void);

/* Profiling (psr_gpu.c fills one record per psr_gpu_begin/end pair). */
typedef struct {
    uint32_t total_us;     /* begin to end, main thread */
    uint32_t prep_us;      /* display-list interpretation and batching */
    uint32_t submit_us;    /* C3D_FrameEnd: command list to the GPU */
    uint32_t wait_us;      /* previous frame's GPU work, fences, VBlank pacing */
    uint32_t vblank_us;    /* part of wait_us spent pacing to the refresh */
    uint32_t gpu_draw_us;  /* PICA drawing time of the previous frame */
} PsrFrameTiming;
void psr_interp_note_frame(PsrInterpPass pass,const PsrFrameTiming* t);
/* psr_gpu.c: the last psr_gpu_begin/end pair's timing; a battle or minigame
 * shown flat; and pacing the next frame one refresh after the current one. */
void psr_gpu_frame_timing(PsrFrameTiming* out);
bool psr_gpu_interp_scene(void);
void psr_gpu_pace_next_frame(void);
/* psr_rsp.c: game tick spacing and core 2 (simulation) load, for the log. */
void psr_interp_note_tick(uint32_t tick_gap_us,unsigned sim_core_pct);
#endif
#endif
