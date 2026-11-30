#ifndef PSR_GFX_H
#define PSR_GFX_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* xform: the PsrDrawState.xform of the load that brought the vertex in. A
 * Pokemon's triangles join vertices of several loads, one per bone. */
typedef struct { float p[4], uv[2], color[4]; uint16_t xform; } PsrVertex;
typedef struct {
    uint8_t fmt,size,palette,cms,cmt,masks,maskt,shifts,shiftt;
    uint16_t line,tmem,uls,ult,lrs,lrt;
} PsrTile;
typedef struct {
    uint32_t geometry,other_h,other_l,combine_h,combine_l;
    uint32_t primitive,environment,blend,fog,fill,ci,zi,width;
    float prim_depth,prim_lod;
    unsigned tile; bool texture;
    /* Which of the frame's cameras transformed the vertices being drawn
     * (1-8; 0: none or an orthographic projection). psr_gpu.c re-projects
     * each camera's geometry for the in-between frame (psr_interp.h). */
    uint8_t camera;
    /* psr_gfx_load_reprojection's entry for the last vertex load (an object
     * that moved between ticks); 0: the camera's re-projection. Each vertex
     * keeps its own load's in PsrVertex.xform. */
    uint16_t xform;
    PsrTile tiles[8];
    /* The last texture loads, newest at loads[(load_next-1)&7] (psr_hdbg.h):
     * TMEM byte offset and length written, physical address read from. A
     * load removes older entries it overwrites. Games load through tile 7
     * (G_TX_LOADTILE) and draw through another tile at the same TMEM
     * offset, so the source is found by offset, not by tile index. */
    struct { uint16_t dest,bytes; uint32_t source; } loads[8];
    unsigned load_next;
    uint8_t tmem[4096]; uint16_t palette[256];
    /* Bumped by psr_gfx.c on every tmem/palette mutation (and once per task
     * reset), from a counter that never restarts. The texture cache keys off
     * a hash of all 4608 of those bytes; recomputing it per draw cost more
     * than every other part of a triangle put together (two lookups per
     * triangle, ~1500 triangles a frame). Consumers may memoize that hash
     * and reuse it while this value is unchanged. */
    uint32_t content_serial;
    /* Serial of the last change to each 64-byte TMEM page and to the palette.
     * A texture key computed at serial S stays valid while every page its
     * tile addresses is <= S. */
    uint32_t tmem_page_serial[64], palette_serial;
    /* Bumped by every command but vertices, triangles, matrices and list
     * calls: while unchanged, a triangle draws with the previous one's state
     * (psr_gpu.c keeps its texture lookup and batch key). Never repeats. */
    uint32_t state_serial;
} PsrDrawState;
typedef struct { uint32_t commands,triangles,rects,textures,unknown,errors; } PsrGfxStats;

bool psr_gfx_execute(uint8_t* ram,const uint32_t task[16],PsrGfxStats* stats);
/* Why the last psr_gfx_execute returned false: the first check that cut the
 * list, the command it was on (address and words), the address and size or
 * count it rejected, and the list call depth and matrix stack depth then. */
enum { PSR_CUT_NONE, PSR_CUT_RANGE, PSR_CUT_MATRIX_STACK, PSR_CUT_VERTEX,
       PSR_CUT_LIST_DEPTH, PSR_CUT_COLOR_IMAGE, PSR_CUT_BUDGET };
typedef struct { unsigned reason,depth,sp; uint32_t pc,w0,w1,a,n; } PsrGfxCut;
void psr_gfx_last_cut(PsrGfxCut* out);

/* Carries out texture loads psr_gfx.c deferred (HD background blocks): the
 * texture path calls it before reading TMEM for anything but an HD block. */
void psr_gfx_tmem_sync(void);
/* Lazy LoadBlocks (psr_gfx.c lazy_block): while the load that holds all of
 * TMEM [start, start+length) is still deferred, the hash the texture path
 * took of those bytes when that load was last written (false: sync and hash
 * TMEM). psr_gfx_lazy_note gives psr_gfx.c that hash, taken of TMEM with
 * nothing deferred. */
bool psr_gfx_lazy_content(unsigned start,unsigned length,uint64_t* content);
void psr_gfx_lazy_note(unsigned start,unsigned length,uint64_t content);
bool psr_jpeg_task(uint8_t* ram,const uint32_t task[16]);
/* RDRAM a JPEG task reads and rewrites (its blocks, in place) and its
 * quantizer tables: up to 4 ranges [lo,hi). 0 when the task is not valid. */
unsigned psr_jpeg_task_ranges(const uint8_t* ram,const uint32_t task[16],uint32_t lo[4],uint32_t hi[4]);
uint32_t psr_texture_pixel(const PsrDrawState*,unsigned tile,unsigned x,unsigned y);
void psr_texture_extent(const PsrTile*,unsigned* width,unsigned* height);
/* La columna de la pantalla superior de un x de las imágenes de 640: x*k + o
 * (psr_gpu.c la fija según el estirado; los glifos se ajustan a ella). */
void psr_gfx_set_glyph_grid(float k,float o);
void psr_gfx_set_glyph_redrawn(bool on);
/* Texto nítido (psr_gpu.c, texturas ×2): la textura de un rectángulo de una
 * imagen de 320 de ancho, en intensidad (IA o I), con recorte en los dos ejes
 * y de hasta 128x64 texels. Son los glifos de las fuentes (celdas de 16x12,
 * 16x16, 23x24...), las etiquetas de las cajas (HP:, 112x9) y las piezas
 * monocromas de los marcos. Con el estirado de 320 a 400 (×1,25) se
 * muestrean ampliadas ×2 con vecino más cercano y luego con filtro bilineal:
 * cada texel cubre 1,25 píxeles y solo su borde se mezcla, en 0,6 píxeles
 * ("sharp bilinear"), en vez de difuminarse en 1,25. Ni los modelos
 * (triángulos) ni las imágenes en color ni los menús de 640 cambian. */
static inline bool psr_text_prescale(const PsrDrawState* d,const PsrTile* t,bool rect) {
    if(!rect||d->width!=320u||((d->other_h>>20)&3u)>=2u) return false;
    if(t->fmt!=3u&&t->fmt!=4u) return false;
    if(!((t->cms&2u)||!t->masks)||!((t->cmt&2u)||!t->maskt)) return false;
    unsigned w,h; psr_texture_extent(t,&w,&h);
    return w<=128u&&h<=64u;
}

bool psr_gpu_init(void);
void psr_gpu_shutdown(void);
#ifdef PS2_NATIVE_BATTLE
void psr_gpu_native_drain(void);
#endif
void psr_gpu_begin(void);
/* Where the graphics thread is inside psr_gpu (static strings): the 3DS
 * watchdog logs it when a command takes seconds. */
extern const char* volatile psr_gpu_phase;
void psr_gpu_end(void);
/* `size` is the G_SETCOLORIMAGE size field (2 = RGBA16, 3 = RGBA32) and
 * `height` the scissor height, both needed to copy an offscreen render
 * back into guest RDRAM in the format the game will sample it as. */
void psr_gpu_target(uint32_t address,unsigned width,unsigned size,unsigned height);
/* Whether a color image is the screen rather than an image the game samples
 * later. Learned from the image each display task ends on; until then, the
 * 320/640 widths. The WIN/LOSE portraits and screen transitions draw
 * into 320-wide buffers that are not the screen, were never read back, and
 * showed black or the clear color. */
bool psr_gfx_is_display_address(uint32_t address,unsigned width);
/* FULL mode: widen the perspective frustum instead of stretching the raster. */
void psr_gfx_set_wide(bool on);
/* 3D: how far (guest NDC) the right eye's shift reaches past the screen's
 * sides; the scene is kept that far beyond them (psr_gpu.c). */
void psr_gfx_set_stereo_margin(float margin);
/* FULL: the guest image fills the screen, so primitives may overshoot its
 * edges by a little instead of being clipped there. */
void psr_gfx_set_edge_slack(bool on);
/* Guest rows the VI puts on a 320-wide screen (237 in NTSC); below them
 * nothing is drawn. */
void psr_gfx_set_vi_rows(unsigned rows);
/* Copies every offscreen target drawn this task back into guest RDRAM. */
void psr_gpu_sync_range(uint8_t* ram,uint32_t address,uint32_t bytes);
void psr_gpu_readback(uint8_t* ram);
void psr_gpu_triangle(const PsrVertex v[3],const PsrDrawState* s,bool rect);
/* Both triangles of a rectangle (v[0..2], v[3..5]): the same as two
 * psr_gpu_triangle(..., true) calls, with one lookup of their state. */
void psr_gpu_rect_pair(const PsrVertex v[6],const PsrDrawState* s);
void psr_gpu_depth_clear(void);
/* A guest fill rectangle covering the whole offscreen colour image; rgba is
 * the fill colour as 0xRRGGBBAA. Ignored for display images. */
void psr_gpu_clear_color(uint32_t rgba);
/* Diagnostics: save the next presented top screen as a BMP in the dump folder,
 * and the number of frames presented so far. */
void psr_gpu_request_screenshot(void);
unsigned psr_gpu_frame_count(void); /* Internal render serial; includes offscreen passes. */
/* Top-screen transfers: GPU completion plus direct CPU framebuffer swaps.
 * A stereo pair counts once; internal/offscreen render passes do not count. */
unsigned psr_gpu_present_count(void);
/* False while offscreen images the game reads back are in use. */
bool psr_gpu_can_skip_frame(void);
/* True unless every color image in the list is the 320-wide screen (see psr_gfx.c). */
bool psr_gfx_task_composes(uint8_t* ram,const uint32_t task[16]);
bool psr_gfx_task_has_color_width(uint8_t* ram,const uint32_t task[16],unsigned width);
bool psr_gfx_draws_offscreen(uint8_t* ram,const uint32_t task[16]);
/* Stadium 2: physical address of the colour image a task ends on (0 if unknown). */
uint32_t psr_gfx_task_screen_image(uint8_t* ram,const uint32_t task[16]);
/* Present the display image this task drew instead of the one VI names. */
void psr_gpu_present_latest(bool latest);
/* Experimental (video.cfg overlap=1): the next psr_gpu_begin may record the
 * task with no PICA frame open, while the PICA still draws the previous one,
 * and replay it at psr_gpu_end. Only for tasks the game does not wait on. */
void psr_gpu_set_overlap(bool on);
bool psr_gpu_overlap(void);
void psr_gpu_defer_next(void);
bool psr_gpu_overlap_scene(void);
/* Re-projection (interp60=1 with overlap=1): the next deferred task is also
 * drawn into an in-between picture, each camera's geometry moved by the
 * matrix psr_gfx.c hands over (row-vector order, after the viewport mapping).
 * psr_gpu_service presents the tick's own picture a refresh later; call it
 * often from the main thread. */
void psr_gpu_reproject_next(void);
void psr_gpu_set_reprojection(unsigned camera,const float m[16]);
void psr_gpu_service(void);
/* Finish queued presentation before the port takes over the paused screen. */
void psr_gpu_pause_present_finish(void);
/* psr_gfx.c: this frame's geometry cannot be moved safely (a triangle would
 * fall behind the in-between camera): no in-between picture for it. */
void psr_gpu_reproject_unsafe(void);
void psr_gpu_reproject_exposed(void);
/* How far (guest NDC) perspective geometry is kept past the screen's edges
 * so the moved picture has no gaps there; 0 when not re-projecting. */
void psr_gfx_set_reproject_margin(float margin);
/* This task's per-object re-projection matrices (PsrDrawState.xform). */
const float* psr_gfx_load_reprojection(unsigned id);
/* Physical [base, base+len) reads from bytes (word-swapped like RDRAM); NULL clears. */
void psr_gfx_set_shadow(const uint8_t* bytes,uint32_t base,uint32_t len);
void psr_gpu_vi(uint32_t framebuffer,bool black);
/* repeat_line: osViRepeatLine(1) -- the buffer's first line fills the screen. */
void psr_gpu_cpu_framebuffer(uint8_t* ram,uint32_t framebuffer,unsigned width,bool repeat_line);
void psr_gpu_set_gbtower(bool on);
/* Y in the GB Tower (main thread): the top screen switches between the
 * tower's picture (frame) and the Game Boy screen alone, with a fade. */
void psr_gpu_gbtower_next_view(void);
/* X in the GB Tower (main thread): the colour filter's name, shown for 2 s
 * rotated in the top screen's left margin (the text is copied). */
void psr_gpu_gbtower_label(const char* text);
/* The GB Tower's picture is on the bottom screen (the port menu leaves it). */
bool psr_gpu_gbtower_bottom(void);
void psr_gpu_gbtower_framebuffer(uint8_t* ram,uint32_t framebuffer,unsigned width);
/* The offscreen images a task draws, sampled when the game submits it (when
 * the RSP would start it): psr_gpu.c drops a readback over bytes the CPU has
 * written since -- on the N64 the RDP wrote first and the CPU's data stayed.
 * The game reuses that memory once the RSP is done, often before the 3DS has
 * drawn the task. Bands of 8 rows, sampled every 16 bytes. */
enum { PSR_GUARD_IMAGES=16, PSR_GUARD_BANDS=32 };
/* rows: the image's height (its scissor): the last band stops there, since
 * the CPU may keep using the bytes right below (the "Ready" panel's). */
typedef struct { uint32_t base,width; uint16_t rows; uint8_t bpp,bands; uint32_t band[PSR_GUARD_BANDS]; } PsrGuardImage;
/* What the list held when it was sent, so that data met while drawing can
 * be told apart: there already when the game sent the task, or written
 * after it (psr_gfx_guard_seen). odd: the first commands psr_gfx_execute
 * would not know (data where GBI should be), exactly. call_pc, call_cmd:
 * Bloom filters (two bits each in 4096) of every sublist the list called,
 * by address and by address and first command: a task calls ~500 (~300
 * distinct), too many to keep each in all 64 guards. */
enum { PSR_GUARD_ODD=8, PSR_GUARD_BLOOM=4096 };
typedef struct { uint32_t pc,w0,w1; } PsrGuardCmd;
typedef struct { unsigned images; PsrGuardImage image[PSR_GUARD_IMAGES];
                 unsigned calls,odd; PsrGuardCmd odd_cmd[PSR_GUARD_ODD];
                 uint32_t call_pc[PSR_GUARD_BLOOM/32],call_cmd[PSR_GUARD_BLOOM/32]; } PsrTaskGuard;
/* What the list held at pc when it was sent: 2 the same command was there
 * (data before the game sent it), 1 another command (rewritten since),
 * 0 not known (the list was not followed through pc then). From the
 * filters (a sublist's start) the answer is probable, not certain; *w0,
 * *w1 hold the command seen then only from odd (else both 0). */
int psr_gfx_guard_seen(const PsrTaskGuard* g,uint32_t pc,uint32_t w0,uint32_t w1,uint32_t* then_w0,uint32_t* then_w1);
void psr_gfx_task_guard(const uint8_t* ram,const uint32_t task[16],PsrTaskGuard* g);
/* Whether rows [y0,y1) of the image at base still hold what they held then. */
bool psr_gfx_guard_intact(const uint8_t* ram,const PsrTaskGuard* g,uint32_t base,unsigned y0,unsigned y1);
/* RDRAM [lo,hi) was written by a readback: those bands are the new reference. */
void psr_gfx_guard_refresh(const uint8_t* ram,PsrTaskGuard* g,uint32_t lo,uint32_t hi);
/* The guard of the task being drawn; NULL when there is none. */
void psr_gpu_set_task_guard(PsrTaskGuard* g);
/* The RDRAM a display list may read (texture loads and palettes, vertices,
 * matrices, movemem) or write (color and depth images), merged into at most
 * PSR_TASK_RANGES ranges. all: the list could not be followed, so it touches
 * everything. For the host to know whether a CPU-side task (JPEG) may run
 * before the 3DS has drawn a list already sent. */
enum { PSR_TASK_RANGES=32 };
typedef struct { bool all; unsigned n; uint32_t lo[PSR_TASK_RANGES],hi[PSR_TASK_RANGES]; } PsrTaskRanges;
void psr_gfx_task_ranges(const uint8_t* ram,const uint32_t task[16],PsrTaskRanges* out);
bool psr_task_ranges_overlap(const PsrTaskRanges* t,uint32_t lo,uint32_t hi);
/* psr_gfx_task_ranges plus the display lists' own commands (every list and
 * sublist followed): for the CPU writes that may land on a list not drawn
 * yet (main_3ds.c gfx_write_wait). */
void psr_gfx_task_ranges_code(const uint8_t* ram,const uint32_t task[16],PsrTaskRanges* out);
void psr_log(const char* format, ...);
#endif
