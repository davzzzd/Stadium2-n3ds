#include "psr_diagnostic_options.h"
/* F3DEX2/RDP HLE for Stadium. No MK64 command interpreter is used here. */
#include "psr_gfx.h"
#include "psr_prof.h"
#include "psr_rsp.h"
#include "psr_interp.h"
#include "psr_background.h"
#include <3ds.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* Standalone renderer tests intentionally omit the RSP timeline. */
extern void psr_rsp_timeline(char type,uint32_t a,uint32_t b) __attribute__((weak));

typedef struct {
    PsrDrawState d;
    float model[32][16],projection[16],combined[16]; unsigned sp;
    float scale[3],trans[3],texscale[2],scissor[4];
    PsrVertex vertices[32]; bool valid[32];
    uint32_t segments[16],image,half,stack[32]; unsigned depth,image_width,image_size;
    unsigned color_size; bool target_pending;
    float lights[8][3],directions[8][3]; unsigned nlights;
    float lookat[2][3]; bool lookat_set; /* G_MV_LIGHT offsets 0 and 24 */
    float fog_mult,fog_offset;
} State;
static State s;
/* G_VTX time (two ticks per command, every frame) and the triangle-path
 * profile (psr_prof.h), logged every 60th frame and for frames that take
 * over 30 ms to execute. */
static uint64_t t_vertex;
static unsigned frame_vertices;
PsrTriProfile psr_prof;
bool psr_prof_sample;
uint32_t psr_prof_ticks;
uint64_t psr_prof_svc_cost;
/* Host tests link this file without psr_gpu.c. */
__attribute__((weak)) bool psr_gpu_perf_due(void) { return false; }
/* A host test that includes this file may define these itself. */
#ifndef PSR_GFX_HOST_GPU_HOOKS
__attribute__((weak)) void psr_gpu_set_reprojection(unsigned camera,const float m[16]) { (void)camera; (void)m; }
__attribute__((weak)) void psr_gpu_service(void) {}
__attribute__((weak)) void psr_gpu_reproject_unsafe(void) {}
__attribute__((weak)) void psr_gpu_reproject_exposed(void) {}
#endif
#if PSR_INTERP60
__attribute__((weak)) bool psr_interp_camera(float persp[16],float view[16],unsigned* index,PsrCamera* between,bool* has_between) {
    (void)persp; (void)view; (void)between; *index=0; *has_between=false; return false;
}
__attribute__((weak)) bool psr_interp_reprojection(const PsrCamera* tick,const PsrCamera* between,const float viewport[16],float out[16]) {
    (void)tick; (void)between; (void)viewport; (void)out; return false;
}
__attribute__((weak)) bool psr_interp_object(uint32_t key,const float model[16],const int16_t v[6],bool built,float between_model[16]) {
    (void)key; (void)model; (void)v; (void)built; (void)between_model; return false;
}
__attribute__((weak)) bool psr_interp_object_shifted(void) { return false; }
__attribute__((weak)) bool psr_interp_object_ambiguous(void) { return false; }
__attribute__((weak)) bool psr_interp_object_reprojection(const float model[16],const float tick_vp[16],const float between_model[16],
                                                          const float between_vp[16],const float viewport[16],float out[16]) {
    (void)model; (void)tick_vp; (void)between_model; (void)between_vp; (void)viewport; (void)out; return false;
}
#endif
__attribute__((weak)) void psr_gpu_perf_log_request(void) {}
/* Absent from small host harnesses: retain the ordinary tile path. */
#ifndef PSR_GFX_HOST_BG_HOOKS
__attribute__((weak)) uint32_t psr_gpu_background_tag(uint32_t source) { (void)source; return 0; }
__attribute__((weak)) bool psr_gpu_background_begin(uint32_t tag) { (void)tag; return false; }
__attribute__((weak)) void psr_gpu_background_end(void) {}
__attribute__((weak)) bool psr_gpu_rdram_background_begin(uint32_t base) { (void)base; return false; }
#endif
/* Never restarts, so no two distinct tmem/palette contents ever share a
 * serial -- not even across the memset at the top of psr_gfx_execute. */
static uint32_t content_serial_counter;
static void content_changed(void) { s.d.content_serial=++content_serial_counter; }
static uint8_t* ram;
static PsrGfxStats* stats;
static bool bad;
static uint32_t unknown_seen[256];

static PsrGfxCut cut;
static uint32_t cmd_pc,cmd_w0,cmd_w1;
static void cut_at(unsigned why,uint32_t a,uint32_t n) {
    if(!cut.reason) {
        cut.reason=why; cut.pc=cmd_pc; cut.w0=cmd_w0; cut.w1=cmd_w1;
        cut.a=a; cut.n=n; cut.depth=s.depth; cut.sp=s.sp;
    }
    bad=true; ++stats->errors;
}
void psr_gfx_last_cut(PsrGfxCut* out) { *out=cut; }
static bool range(uint32_t a,unsigned n) { if(a>0x800000 || n>0x800000-a) { psr_log("GFX RDRAM range rejected: %08lX + %u",(unsigned long)a,n); cut_at(PSR_CUT_RANGE,a,n); return false; } return true; }
/* A display task completed at submit is drawn from a copy of the frame's
 * dynamic buffer (see psr_rsp_submit): Stadium builds each frame's display
 * list, matrices and vertices in one of two alternating DYN buffers and
 * starts overwriting it two frames later, while a heavy frame may still be
 * drawing. Addresses outside that buffer (models, textures) read RDRAM. */
static const uint8_t* shadow_bytes;
static uint32_t shadow_base,shadow_len;
void psr_gfx_set_shadow(const uint8_t* bytes,uint32_t base,uint32_t len) {
    shadow_bytes=bytes; shadow_base=base; shadow_len=bytes?len:0;
}
static inline uint8_t gram(uint32_t a) {
    const uint32_t d=a-shadow_base;
    return d<shadow_len?shadow_bytes[d^3u]:ram[a^3u];
}
/* No byte of [a, a+n) is in the DYN shadow: read RDRAM directly. */
static inline bool source_unshadowed(uint32_t a,unsigned n) {
    return !shadow_len || a+n<=shadow_base || a>=shadow_base+shadow_len;
}
/* Where the bytes [a, a+n) can be read as words: guest byte x is
 * src[(x-*delta)^3], RDRAM or the DYN shadow (same word-swapped layout).
 * NULL when the span straddles the shadow's edge: read it with gram(). */
static inline const uint8_t* source_bytes(uint32_t a,unsigned n,uint32_t* delta) {
    if(source_unshadowed(a,n)) { *delta=0; return ram; }
    const uint32_t d=a-shadow_base;
    if(!(shadow_base&3u)&&d<shadow_len&&n<=shadow_len-d) { *delta=shadow_base; return shadow_bytes; }
    return NULL;
}
static uint8_t rb(uint32_t a) { return range(a,1)?gram(a):0; }
/* RDRAM is word-swapped (guest byte a at ram[a^3]), so an aligned guest
 * word is one host word and an aligned halfword one host halfword at a^2.
 * Display list words and vertices take this path. */
static inline bool direct_word(uint32_t a,unsigned n) {
    return !(a&(n-1u))&&a<=0x800000u-n&&source_unshadowed(a,n);
}
static uint16_t rh(uint32_t a) {
    if(direct_word(a,2u)) { uint16_t v; memcpy(&v,ram+(a^2u),2); return v; }
    return (uint16_t)rb(a)*256+rb(a+1);
}
static uint32_t rw(uint32_t a) {
    if(direct_word(a,4u)) { uint32_t v; memcpy(&v,ram+a,4); return v; }
    return (uint32_t)rh(a)*65536+rh(a+2);
}
/* Unchecked forms for spans already validated with range(): texture loads
 * and G_VTX blocks read hundreds of thousands of bytes a frame. */
static inline uint8_t rbu(uint32_t a) { return gram(a); }
static inline uint16_t rhu(uint32_t a) {
    if(direct_word(a,2u)) { uint16_t v; memcpy(&v,ram+(a^2u),2); return v; }
    return (uint16_t)((gram(a)<<8)|gram(a+1));
}
static inline uint32_t rwu(uint32_t a) {
    if(direct_word(a,4u)) { uint32_t v; memcpy(&v,ram+a,4); return v; }
    return ((uint32_t)rhu(a)<<16)|rhu(a+2);
}
static uint32_t phys(uint32_t a) {
    if(a&0x80000000u) return a&0x1fffffffu;
    unsigned segment=(a>>24)&15;
    return (s.segments[segment]+(a&0xffffff))&0x1fffffff;
}
static void identity(float* m) { memset(m,0,64); for(unsigned i=0;i<4;++i) m[i*4+i]=1; }
static void mul(float* out,const float* a,const float* b) {
    float t[16]; for(unsigned i=0;i<4;++i) for(unsigned j=0;j<4;++j) {
        t[i*4+j]=0; for(unsigned k=0;k<4;++k) t[i*4+j]+=a[i*4+k]*b[k*4+j];
    } memcpy(out,t,64);
}
/* VFP division is several times a multiply; per-vertex paths use reciprocals. */
static const float inv255=1.0f/255.0f, inv127=1.0f/127.0f;
static inline float clampf(float v,float lo,float hi) { return v<lo?lo:v>hi?hi:v; }
static void rgba(float* c,uint32_t v) { for(unsigned i=0;i<4;++i) c[i]=(float)((v>>(24-8*i))&255)*inv255; }
static uint32_t rgba16(uint16_t v) {
    unsigned r=(v>>11)&31,g=(v>>6)&31,b=(v>>1)&31;
    return ((r*255/31)<<24)|((g*255/31)<<16)|((b*255/31)<<8)|((v&1)?255:0);
}
void psr_texture_extent(const PsrTile* t,unsigned* w,unsigned* h) {
    *w=t->lrs>=t->uls?(t->lrs-t->uls)/4+1:1;
    *h=t->lrt>=t->ult?(t->lrt-t->ult)/4+1:1;
    if(t->masks && !(t->cms&2)) *w=1u<<t->masks;
    if(t->maskt && !(t->cmt&2)) *h=1u<<t->maskt;
    if(*w>1024) *w=1024;
    if(*h>1024) *h=1024;
}
/* The RDP clamps a texel coordinate to the tile first and then applies the
 * mask, mirroring on the bit above it. psr_texture_extent keeps the tile
 * extent when the clamp bit is set, so a clamped tile can be wider than its
 * mask. When the mask is at least the extent this is an identity. */
static unsigned rdp_mask(unsigned c,unsigned mask,unsigned mode) {
    if(!mask) return c;
    unsigned m=1u<<mask,q=c&(2u*m-1u);
    if(mode&1u) return q<m?q:2u*m-1u-q;
    return c&(m-1u);
}
uint32_t psr_texture_pixel(const PsrDrawState* d,unsigned tile,unsigned x,unsigned y) {
    const PsrTile* t=&d->tiles[tile&7];
    unsigned w,h; psr_texture_extent(t,&w,&h);
    /* A masked axis without clamp wraps in rdp_mask itself: % 2^mask here
     * would clear the bit that selects the mirrored copy (Shadow Ball's ball,
     * a quarter sphere mirrored on both axes, came out as four quarters). */
    if(!t->masks||(t->cms&2)) x%=w;
    if(!t->maskt||(t->cmt&2)) y%=h;
    x=rdp_mask(x,t->masks,t->cms); y=rdp_mask(y,t->maskt,t->cmt);
    unsigned stride=t->line*8;
    if(!stride) stride=(w*(4u<<t->size)+7)/8;
    unsigned a=t->tmem*8+y*stride+(x*(4u<<t->size))/8;
    /* RDP TMEM interleaves 32-bit words on odd scanlines.  Loads write that
     * physical layout and the texture unit applies the same XOR while reading. */
    if(y&1) a^=4;
    unsigned v=d->tmem[a&4095];
    if(t->size==0) v=(v>>(x&1?0:4))&15;
    if(t->fmt==0 && t->size==2) return rgba16((v<<8)|d->tmem[(a+1)&4095]);
    if(t->fmt==0 && t->size==3) {
        a=(t->tmem*8+y*stride+x*2)&2047;
        if(y&1) a^=4;
        return ((uint32_t)d->tmem[a]<<24)|((uint32_t)d->tmem[(a+1)&2047]<<16)|
            ((uint32_t)d->tmem[a+2048]<<8)|d->tmem[((a+1)&2047)+2048];
    }
    if(t->fmt==2) {
        if(t->size==0) v+=t->palette*16;
        uint16_t p=d->palette[v&255];
        if(((d->other_h>>14)&3)==3) return ((uint32_t)(p>>8)*0x01010100u)|(p&255);
        return rgba16(p);
    }
    if(t->fmt==3) {
        unsigned i,alpha;
        if(t->size==0) { i=(v>>1)*255/7; alpha=(v&1)*255; }
        else if(t->size==1) { i=(v>>4)*17; alpha=(v&15)*17; }
        else { i=v; alpha=d->tmem[(a+1)&4095]; }
        return i*0x01010100u+alpha;
    }
    if(t->fmt==4) { if(!t->size) v*=17; return v*0x01010101u; }
    return 0xffffffffu;
}
/* FULL mode: the 4:3 picture on a 5:3 screen. Stretching the raster makes
 * every model 25% wide; scaling clip x by 0.8 instead widens the frustum by
 * that same 1.25, so models stay round and more of the scene is visible.
 * Applied in viewport(), which knows whether this draw is a screen or one of
 * the images the game samples back (those keep their own framing), and only
 * under a perspective projection: the 2D interface is orthographic and keeps
 * stretching, as asked for. */
static bool wide_projection,projection_perspective,wide_now;
/* This list has drawn widened 3D. Its 2D interface then keeps its 4:3 place
 * in the middle of the screen. Rects spanning the whole width (backgrounds,
 * fades, flashes) still stretch, and lists without widened 3D are unchanged. */
static bool wide_scene;
void psr_gfx_set_wide(bool on) { wide_projection=on; }
/* In 3D the right eye's picture moves sideways by up to this much of the
 * half width. Geometry past the screen's sides is kept that far out (the clip
 * planes below), so the shifted eye shows more scene instead of an empty
 * strip. Layers laid exactly edge to edge are stretched by the same amount. */
static float stereo_margin;
void psr_gfx_set_stereo_margin(float margin) { stereo_margin=margin; }
/* The screen fills the display edge to edge (FULL): nothing past the guest
 * image's sides is seen, so primitives may overshoot them (psr_gpu.c). */
static bool edge_slack;
void psr_gfx_set_edge_slack(bool on) { edge_slack=on; }
/* Guest rows the VI shows on a 320-wide screen (psr_gpu.c's VI window). */
static unsigned vi_rows=240u;
void psr_gfx_set_vi_rows(unsigned rows) { vi_rows=rows>=200u&&rows<=240u?rows:240u; }
#if PSR_INTERP60
static bool camera_open;
static float camera_persp[16];
/* The camera the projection now holds (PsrDrawState.camera). */
static uint8_t current_camera;
/* This task's re-projection matrices, as handed to psr_gpu.c. */
static float reproj_matrix[9][16];
static bool reproj_known[9];
/* Each camera's in-between view*projection and viewport mapping, for the
 * objects that moved (psr_interp_object). */
static float camera_between_vp[9][16],camera_viewport[9][16];
/* Moved objects' re-projections, PsrDrawState.xform 1..LOAD_XFORMS. */
enum { LOAD_XFORMS=2047u };
static float (*load_xform)[16]; /* heap */
static unsigned load_xforms;
const float* psr_gfx_load_reprojection(unsigned id) {
    return id&&id<=load_xforms&&load_xform?load_xform[id-1u]:NULL;
}
/* Whether re-projecting the triangle would put a vertex behind the
 * in-between camera, where the PICA would drop it. Such a frame gets no
 * in-between picture (psr_gpu_reproject_unsafe). */
/* A vertex's re-projection: its load's if that object moved, else its
 * camera's. */
static const float* vertex_reprojection(const PsrVertex* v,unsigned camera) {
    const float* object=v->xform?psr_gfx_load_reprojection(v->xform):NULL;
    return object?object:reproj_matrix[camera];
}
static bool behind_after_reprojection(const PsrVertex tri[3],unsigned camera) {
    for(unsigned i=0;i<3;++i) {
        const float* p=tri[i].p,*m=vertex_reprojection(&tri[i],camera);
        const float w=p[0]*m[3]+p[1]*m[7]+p[2]*m[11]+p[3]*m[15];
        if(w<=1e-4f) return true;
    }
    return false;
}
/* A large triangle the tick shows that would face away from the in-between
 * camera, where the PICA culls it: no in-between picture for such a frame
 * (psr_gpu_reproject_exposed). Small ones are left alone: a closed model's
 * silhouette turns triangles away all the time, covered by its front. */
static void flips_after_reprojection(const PsrVertex tri[3],unsigned camera) {
    float q[3][3];
    for(unsigned i=0;i<3;++i) {
        const float* p=tri[i].p,*r=vertex_reprojection(&tri[i],camera);
        q[i][0]=p[0]*r[0]+p[1]*r[4]+p[2]*r[8]+p[3]*r[12];
        q[i][1]=p[0]*r[1]+p[1]*r[5]+p[2]*r[9]+p[3]*r[13];
        q[i][2]=p[0]*r[3]+p[1]*r[7]+p[2]*r[11]+p[3]*r[15];
    }
    const float* p0=tri[0].p,*p1=tri[1].p,*p2=tri[2].p;
    const float before=p0[0]*(p1[1]*p2[3]-p2[1]*p1[3])-p0[1]*(p1[0]*p2[3]-p2[0]*p1[3])+p0[3]*(p1[0]*p2[1]-p2[0]*p1[1]);
    const float after=q[0][0]*(q[1][1]*q[2][2]-q[2][1]*q[1][2])-q[0][1]*(q[1][0]*q[2][2]-q[2][0]*q[1][2])+
                      q[0][2]*(q[1][0]*q[2][1]-q[2][0]*q[1][1]);
    if((before<0.0f)==(after<0.0f)) return;
    /* Its area in the tick, in NDC units (the screen is 4). */
    const float w=p0[3]*p1[3]*p2[3];
    if(w>0.0f&&fabsf(before)>0.04f*w) psr_gpu_reproject_exposed();
}
#endif
static float reproject_margin;
void psr_gfx_set_reproject_margin(float margin) { reproject_margin=margin; }
static void matrix(uint32_t a,unsigned flags) {
    float m[16]; if(!range(a,64)) return;
    for(unsigned i=0;i<16;++i) m[i]=(int16_t)rhu(a+i*2)+rhu(a+32+i*2)/65536.0f;
    flags^=1; /* G_MTX_PUSH is inverted in the F3DEX2 DMA encoding. */
    /* m[11] is row 2, column 3: -1 under perspective (w = -z), 0 otherwise. */
    if((flags&4)&&(flags&2)) projection_perspective=m[11]<-0.99f&&m[11]>-1.01f;
    if(!(flags&4) && (flags&1)) {
        /* F3DEX2 never checks a push: it writes the matrix past its 1 KiB
         * RDRAM stack and goes on. The cup-clear ceremony (fragment67) pushes
         * once per sparkle without popping, so the stack filled up before the
         * texture rectangles of its title and CLEAR! at the end of the list;
         * cutting the task there lost them. A full stack drops its deepest
         * level instead: only pops past 31 levels see a different matrix. */
        if(s.sp==31) memmove(s.model[0],s.model[1],31*64);
        else ++s.sp;
        memcpy(s.model[s.sp],s.model[s.sp-1],64);
    }
#if PSR_INTERP60
    /* A camera: the perspective LOAD and the view MUL after it (psr_interp.h).
     * The in-between pass gets both replaced. */
    if(flags&4) {
        if(flags&2) {
            camera_open=projection_perspective; current_camera=0;
            if(camera_open) memcpy(camera_persp,m,64);
        } else if(camera_open) {
            camera_open=false;
            float persp[16],view[16];
            memcpy(persp,camera_persp,64); memcpy(view,m,64);
            unsigned index; bool has_between; PsrCamera between;
            const bool replaced=psr_interp_camera(persp,view,&index,&between,&has_between);
            current_camera=(uint8_t)index;
            if(has_between&&!wide_projection) {
                /* viewport()'s mapping as a matrix: the re-projection works
                 * on the vertices exactly as they reach the PICA. */
                PsrCamera tick;
                memcpy(tick.persp,camera_persp,64); memcpy(tick.view,m,64);
                const float width=s.d.width?(float)s.d.width:320.0f,height=width*0.75f,half=7.0f/16.0f;
                float viewport_matrix[16]={0},reprojection[16];
                viewport_matrix[0]=s.scale[0]*2.0f/width;  viewport_matrix[12]=(s.trans[0]+half)*2.0f/width-1.0f;
                viewport_matrix[5]=s.scale[1]*2.0f/height; viewport_matrix[13]=1.0f-(s.trans[1]+half)*2.0f/height;
                viewport_matrix[10]=1.0f; viewport_matrix[15]=1.0f;
                if(psr_interp_reprojection(&tick,&between,viewport_matrix,reprojection)) {
                    psr_gpu_set_reprojection(index,reprojection);
                    if(index<9u) {
                        memcpy(reproj_matrix[index],reprojection,64); reproj_known[index]=true;
                        mul(camera_between_vp[index],between.view,between.persp);
                        memcpy(camera_viewport[index],viewport_matrix,64);
                    }
                }
            }
            if(replaced) {
                mul(s.projection,view,persp);
                mul(s.combined,s.model[s.sp],s.projection);
                return;
            }
        } else current_camera=0; /* something else multiplied onto the projection */
    }
#endif
    float* dest=(flags&4)?s.projection:s.model[s.sp];
    if(flags&2) memcpy(dest,m,64); else mul(dest,m,dest);
    mul(s.combined,s.model[s.sp],s.projection);
}
/* Which load last wrote each vertex slot (never restarts): with the state
 * serial it keys triangle()'s cache of viewport-mapped vertices. */
static uint32_t vtx_serial[32],vtx_counter;
static void vertex_impl(uint32_t a,unsigned n,unsigned first);
/* svcGetSystemTick is a supervisor call, not a register read: fine per G_VTX
 * command (a few hundred a frame), not per triangle -- see psr_prof.h. */
static void vertex(uint32_t a,unsigned n,unsigned first) {
    uint64_t started=svcGetSystemTick();
    vertex_impl(a,n,first);
    t_vertex+=svcGetSystemTick()-started;
}
static void vertex_impl(uint32_t a,unsigned n,unsigned first) {
    if(first>32 || n>32-first || !range(a,n*16)) { cut_at(PSR_CUT_VERTEX,a,n<<8|first); return; }
    frame_vertices+=n;
#if PSR_INTERP60
    s.d.camera=current_camera; s.d.xform=0;
    if(current_camera&&current_camera<9u) {
        /* DYN-built vertices (particles, flames, water) change from tick to
         * tick: psr_interp_object pairs them only by position. */
        const uint32_t d=a-shadow_base;
        const bool built=shadow_len&&d<shadow_len;
#ifdef PSR_GFX_DEBUG_LOADS
        if(getenv("PSR_LOADS")) {
            const float* mm=s.model[s.sp];
            printf("load cam=%u a=%08x dyn=%d d=%06x n=%u first=%u v0=%d,%d,%d vl=%d,%d,%d t=%.1f,%.1f,%.1f\n",current_camera,a,built,built?d:0,n,first,
                   (int16_t)rhu(a),(int16_t)rhu(a+2),(int16_t)rhu(a+4),(int16_t)rhu(a+(n-1)*16),(int16_t)rhu(a+(n-1)*16+2),(int16_t)rhu(a+(n-1)*16+4),mm[12],mm[13],mm[14]);
        }
#endif
        const uint32_t key=a^(n<<24)^(first<<19)^((uint32_t)current_camera<<16);
        float between_model[16],xform[16];
        const uint32_t last=a+(n?n-1u:0u)*16u;
        const int16_t positions[6]={(int16_t)rhu(a),(int16_t)rhu(a+2),(int16_t)rhu(a+4),
                                    (int16_t)rhu(last),(int16_t)rhu(last+2u),(int16_t)rhu(last+4u)};
        const bool paired=psr_interp_object(key,s.model[s.sp],positions,built,between_model);
        /* Water whose heights changed since the last tick: such frames keep
         * only the tick's picture. */
        if(psr_interp_object_shifted()) psr_gpu_reproject_exposed();
        if(psr_interp_object_ambiguous()) psr_gpu_reproject_unsafe();
        if(paired&&reproj_known[current_camera]) {
            if(!load_xform) load_xform=malloc(LOAD_XFORMS*sizeof(*load_xform));
            if(load_xform&&load_xforms<LOAD_XFORMS&&
               psr_interp_object_reprojection(s.model[s.sp],s.projection,between_model,
                                              camera_between_vp[current_camera],camera_viewport[current_camera],xform)) {
                memcpy(load_xform[load_xforms++],xform,64);
                s.d.xform=(uint16_t)load_xforms;
            }
        }
    }
#endif
    /* F3DEX2 transforms each light direction by the modelview and normalizes
     * it before the dot product with the model-space normal. The matrix is
     * fixed for the whole G_VTX command, so this is done once per light. */
    float light_dir[8][3];
    if(s.d.geometry&0x20000) {
        for(unsigned l=0;l<s.nlights;++l) {
            float len=0;
            for(unsigned k=0;k<3;++k) {
                float dir=0;
                for(unsigned j=0;j<3;++j) dir+=s.directions[l][j]*s.model[s.sp][k*4+j];
                light_dir[l][k]=dir; len+=dir*dir;
            }
            len=len>1e-12f?1.0f/sqrtf(len):0.0f;
            for(unsigned k=0;k<3;++k) light_dir[l][k]*=len;
        }
    }
    /* G_TEXTURE_GEN: s/t come from the normal against the camera's lookat X/Y,
     * which F3DEX2 brings into model space the same way as the lights. Using
     * the bare model-space normal glued the reflection to the model (Harden,
     * Starmie's jewel). */
    float lookat_dir[2][3]={{1,0,0},{0,1,0}};
    if((s.d.geometry&0x60000)==0x60000&&s.lookat_set) {
        for(unsigned l=0;l<2;++l) {
            float len=0;
            for(unsigned k=0;k<3;++k) {
                float dir=0;
                for(unsigned j=0;j<3;++j) dir+=s.lookat[l][j]*s.model[s.sp][k*4+j];
                lookat_dir[l][k]=dir; len+=dir*dir;
            }
            len=len>1e-12f?1.0f/sqrtf(len):0.0f;
            for(unsigned k=0;k<3;++k) lookat_dir[l][k]*=len;
        }
    }
    /* Each Vtx is four big-endian words: x y | z flag | s t | rgba (or normal),
     * read as whole words from RDRAM or the DYN shadow. */
    uint32_t delta=0; const uint8_t* src=source_bytes(a,n*16,&delta);
    if(a&3u) src=NULL;
    for(unsigned i=0;i<n;++i,a+=16) {
        PsrVertex* v=&s.vertices[first+i];
        uint32_t g0,g1,g2,g3;
        if(src) { const uint8_t* w=src+(a-delta); memcpy(&g0,w,4); memcpy(&g1,w+4,4); memcpy(&g2,w+8,4); memcpy(&g3,w+12,4); }
        else { g0=rwu(a); g1=rwu(a+4); g2=rwu(a+8); g3=rwu(a+12); }
        float in[4]={(int16_t)(g0>>16),(int16_t)g0,(int16_t)(g1>>16),1};
        /* Sums in locals, same order from +0: through v->p (inside `s`, like
         * s.combined) every step went back to memory. */
        for(unsigned j=0;j<4;++j) {
            const float* c=s.combined+j;
            float p=0; p+=in[0]*c[0]; p+=in[1]*c[4]; p+=in[2]*c[8]; p+=in[3]*c[12];
            v->p[j]=p;
        }
        v->uv[0]=(int16_t)(g2>>16)*0.03125f*s.texscale[0];
        v->uv[1]=(int16_t)g2*0.03125f*s.texscale[1];
        rgba(v->color,g3);
        v->xform=s.d.xform;
#ifdef PSR_GFX_NATIVE_EXPORT
        extern void ps2_native_vertex(PsrVertex*,const float*,uint32_t,const float*);
        ps2_native_vertex(v,in,a,s.model[s.sp]);
#endif
        if(s.d.geometry&0x20000) {
            float normal[3]={(int8_t)(g3>>24)*inv127,(int8_t)(g3>>16)*inv127,(int8_t)(g3>>8)*inv127};
            float diffuse[8]={0};
            for(unsigned l=0;l<s.nlights;++l)
                for(unsigned k=0;k<3;++k) diffuse[l]+=normal[k]*light_dir[l][k];
            for(unsigned c=0;c<3;++c) {
                float color=s.lights[s.nlights][c];
                for(unsigned l=0;l<s.nlights;++l)
                    if(diffuse[l]>0) color+=s.lights[l][c]*diffuse[l];
                v->color[c]=clampf(color,0.0f,1.0f);
            }
            if(s.d.geometry&0x40000) {
                float gen[2]={0,0};
                for(unsigned l=0;l<2;++l)
                    for(unsigned k=0;k<3;++k) gen[l]+=normal[k]*lookat_dir[l][k];
                v->uv[0]=(gen[0]+1)*512*s.texscale[0];
                v->uv[1]=(gen[1]+1)*512*s.texscale[1];
            }
        }
        /* G_FOG replaces shade alpha with the fog factor, which the RDP blender
         * (G_BL_CLR_FOG x G_BL_A_SHADE) uses to fade toward the fog color.
         * alpha = clamp(z/w * multiplier + offset, 0, 255). */
        if(s.d.geometry&0x10000) {
            float w=v->p[3];
            float fog=fabsf(w)>1e-6f?v->p[2]/w*s.fog_mult+s.fog_offset:255.0f;
            v->color[3]=clampf(fog,0.0f,255.0f)*inv255;
        }
        s.valid[first+i]=true;
        vtx_serial[first+i]=++vtx_counter;
    }
}
static float shift_coord(float v,unsigned shift) {
    static const float scale[16]={1.0f,0.5f,0.25f,0.125f,0.0625f,0.03125f,0.015625f,0.0078125f,
        0.00390625f,0.001953125f,0.0009765625f,32.0f,16.0f,8.0f,4.0f,2.0f};
    return v*scale[shift&15u];
}
#define PSR_HALF_PIXEL (7.0f/16.0f)
#ifndef PSR_DOME_SCALE
#define PSR_DOME_SCALE 1.3f
#endif
static void viewport(PsrVertex* v,bool rect) {
    float w=v->p[3],width=s.d.width?s.d.width:320;
    static float cached_width,two_over_width,two_over_height;
    if(width!=cached_width) { cached_width=width; two_over_width=2.0f/width; two_over_height=2.0f/(width*0.75f); }
    /* About half a guest pixel right and down. The RDP evaluates colour, depth
     * and S/T at each pixel's top-left corner; the PICA at the pixel centre.
     * Triangles move 7/16, not a half, so integer edges do not pass through
     * pixel centres, where the PICA's coarse sub-pixel grid decides coverage.
     * The scissor stays on the pixel grid. Rectangles keep their integer edges
     * and shift their texture coordinates by the exact half instead (rect()). */
    if(!rect) {
        float x=v->p[0]*s.scale[0]+s.trans[0]*w+PSR_HALF_PIXEL*w;
        float y=-v->p[1]*s.scale[1]+s.trans[1]*w+PSR_HALF_PIXEL*w;
        v->p[0]=x*two_over_width-w;
        v->p[1]=w-y*two_over_height;
        if(wide_now) v->p[0]*=0.8f;
    } else {
        v->p[0]=v->p[0]*two_over_width-1;
        v->p[1]=1-v->p[1]*two_over_height;
    }
    PsrTile* t=&s.d.tiles[s.d.tile];
    v->uv[0]=shift_coord(v->uv[0],t->shifts)-t->uls/4.0f;
    v->uv[1]=shift_coord(v->uv[1],t->shiftt)-t->ult/4.0f;
}
/* Homogeneous clipping also enforces the guest scissor, before PICA rotation. */
static float plane(const PsrVertex* v,unsigned p,const float bounds[4]) {
    float lo=bounds[0],hi=bounds[1],top=bounds[2],bottom=bounds[3];
    switch(p) {
    case 0:return v->p[3]-.00001f;
    case 1:return v->p[0]-lo*v->p[3]; case 2:return hi*v->p[3]-v->p[0];
    case 3:return v->p[1]-bottom*v->p[3]; case 4:return top*v->p[3]-v->p[1];
    case 5:return v->p[2]+v->p[3]; default:return v->p[3]-v->p[2];
    }
}
static inline bool inside_clip(const PsrVertex* v,const float bounds[4]) {
    const float x=v->p[0],y=v->p[1],z=v->p[2],w=v->p[3];
    return w-.00001f>=0 && x-bounds[0]*w>=0 && bounds[1]*w-x>=0 &&
           y-bounds[3]*w>=0 && bounds[2]*w-y>=0 && z+w>=0 && w-z>=0;
}
/* Also when the colour image is the Z image: a fill there is a depth clear
 * and never reaches here (rect), but anything else is a colour draw. */
/* The tallest scissor set on each colour image during this task. MY ROOM
 * draws its image with a 0-240 scissor, switches to another image, comes back
 * and draws the 3D room first with a 39-200 one: taking that as the height
 * squeezed 240 rows into 200 and the labels lost whole rows of each letter
 * (ORNAMENT read OKNHMENT). */
enum { TALL_SLOTS=8 };
static struct { uint32_t ci,task; float bottom; } tall[TALL_SLOTS];
static uint32_t execute_counter; /* psr_gfx_execute calls */
static float tall_bottom(uint32_t ci,float bottom,bool remember) {
    unsigned free_slot=TALL_SLOTS;
    for(unsigned i=0;i<TALL_SLOTS;++i) {
        if(tall[i].task!=execute_counter) { if(free_slot==TALL_SLOTS) free_slot=i; continue; }
        if(tall[i].ci!=ci) continue;
        if(remember&&bottom>tall[i].bottom) tall[i].bottom=bottom;
        return tall[i].bottom>bottom?tall[i].bottom:bottom;
    }
    if(remember&&free_slot<TALL_SLOTS) { tall[free_slot].ci=ci; tall[free_slot].task=execute_counter; tall[free_slot].bottom=bottom; }
    return bottom;
}
static void select_target(void) {
    if(s.target_pending) {
        /* SetColorImage precedes SetScissor in the real menu lists. Wait for
         * the first primitive so the new image gets its own height, or the
         * tallest scissor it already had in this task. */
        psr_gpu_target(s.d.ci,s.d.width,s.color_size,(unsigned)tall_bottom(s.d.ci,s.scissor[3],false));
        s.target_pending=false;
    }
}
#if PSR_ENABLE_MASK_DIAG
static unsigned mask_diag_task,mask_diag_in_task,mask_diag_lines;
static bool mask_diag_candidate(const PsrVertex a[3],bool rect) {
    if(rect||mask_diag_in_task>=4u||mask_diag_lines>=512u||s.d.width!=320u)return false;
    float lo=1e9f,hi=-1e9f;
    for(unsigned i=0;i<3u;++i) {
        if(fabsf(a[i].p[3]-1.0f)>0.001f||a[i].color[0]>0.001f||
           a[i].color[1]>0.001f||a[i].color[2]>0.001f||a[i].color[3]<0.99f)return false;
        if(a[i].p[0]<lo)lo=a[i].p[0];if(a[i].p[0]>hi)hi=a[i].p[0];
    }
    /* The original iris has outer vertices at +/-2000, not an ordinary
     * panel or a full-screen fill. Record before the scissor clips it. */
    return hi-lo>4.0f;
}
#endif
/* draw()'s per-draw setup, also for rect_pair_fast and triangle()'s vertex
 * cache: the target, whether it is the screen, the widened 3D view. Only
 * state the next draw would set the same way. */
static uint32_t display_ci,display_width,display_counter; static bool display_now;
static void draw_begin(bool rect) {
    select_target();
    /* psr_gfx_is_display_address scans the learned screens: once per colour
     * image and task, not four times a triangle. */
    if(display_ci!=s.d.ci||display_width!=s.d.width||display_counter!=execute_counter) {
        display_ci=s.d.ci; display_width=s.d.width; display_counter=execute_counter;
        display_now=psr_gfx_is_display_address(s.d.ci,s.d.width);
    }
    wide_now=wide_projection&&projection_perspective&&!rect&&display_now;
}
/* Scissor planes are invariant for this draw, including clipped vertices,
 * and usually for the whole list: four divisions per primitive before. */
static float clip_planes[4],clip_planes_key[6]={-1,-1,-1,-1,-1,-1};
static void draw_bounds(bool* vi_cut,bool* full_out) {
    float width=s.d.width?s.d.width:320,height=width*.75f;
    /* The margin only on a screen whose scissor spans its full width. The
     * eyes differ horizontally only, so a full-width band also takes it:
     * the battle intro's split screen (two half-height scissors) left the
     * right eye an uncovered strip at its left edge. */
    const bool full=edge_slack&&width==320.0f&&s.scissor[0]<=0.0f&&s.scissor[2]>=width&&display_now;
    *full_out=full;
    /* No slack past the edges: clipping is the same from either side of a
     * shared edge, rather than left to the PICA one triangle at a time. A
     * 320-wide screen is cut at the last row the VI shows. */
    const float margin=full&&stereo_margin>0.0f?stereo_margin:0.0f;
    *vi_cut=width==320.0f&&display_now&&s.scissor[3]>(float)vi_rows;
    const float bottom_row=*vi_cut?(float)vi_rows:s.scissor[3];
    float* const bounds=clip_planes; float* const bounds_key=clip_planes_key;
    if(bounds_key[0]!=s.scissor[0]||bounds_key[1]!=s.scissor[1]||bounds_key[2]!=s.scissor[2]||
       bounds_key[3]!=bottom_row||bounds_key[4]!=width||bounds_key[5]!=margin) {
        bounds_key[0]=s.scissor[0]; bounds_key[1]=s.scissor[1]; bounds_key[2]=s.scissor[2];
        bounds_key[3]=bottom_row; bounds_key[4]=width; bounds_key[5]=margin;
        bounds[0]=s.scissor[0]*2/width-1-margin; bounds[1]=s.scissor[2]*2/width-1+margin;
        bounds[2]=1-s.scissor[1]*2/height; bounds[3]=1-bottom_row*2/height;
    }
}
/* m: the primitive's profile mark when it is sampled, else NULL. pre: in[]
 * is viewport-mapped already (triangle()'s cache). */
void psr_gpu_full_screen(bool on) __attribute__((weak));
static void draw(PsrVertex* in,bool rect,PsrProfMark* m,bool pre) {
#ifdef PSR_GFX_NATIVE_EXPORT
    /* Offline conversion only: retain the complete posed geometry before
     * viewport mapping, clipping and face rejection. Not built into the game. */
    extern void ps2_native_capture(const PsrVertex*,const PsrDrawState*,bool,const float*);
    ps2_native_capture(in,&s.d,rect,s.projection);
    return;
#endif
    if(!s.d.ci) return;   /* no colour image yet in this task (see rect()) */
    const uint8_t phase_was=psr_phase_set(PSR_PH_DRAW);
    draw_begin(rect);
    PsrVertex a[16],b[16]; unsigned count=3;
    bool vi_cut,full;
    draw_bounds(&vi_cut,&full);
    const float* const bounds=clip_planes; const float* const bounds_key=clip_planes_key;
    (void)full;
    if(pre) memcpy(a,in,3u*sizeof(*a));   /* triangle(): mapped already */
    else for(unsigned i=0;i<3;++i) { a[i]=in[i]; viewport(&a[i],rect); }
    /* Move-effect domes drawn around the camera (Meditate, Fly): round,
     * so the original leaves the screen's corners uncovered. Grown from the
     * screen centre until they reach them; the widened 3D view (wide_now,
     * 0.8 across) narrowed them further. Recognised by combiner and mode,
     * which nothing else in the battles uses. */
    const bool dome=s.d.other_l==0x0C1849D8u&&
        ((s.d.combine_h==0x00272C60u&&s.d.combine_l==0x15149F7Bu)||   /* Meditate */
         (s.d.combine_h==0x00FFAAC7u&&s.d.combine_l==0xF513F37Fu));    /* Fly */
    if(!rect&&display_now&&dome) {
        const float kx=wide_now?PSR_DOME_SCALE/0.8f:PSR_DOME_SCALE;
        for(unsigned i=0;i<3;++i) { a[i].p[0]*=kx; a[i].p[1]*=PSR_DOME_SCALE; }
    }
    /* 3D (stereo_margin): a 2D layer laid edge to edge (flashes, fades, bars)
     * reaches the shifted eye's edge. Only rectangles and 2D triangles (w = 1),
     * never 3D geometry. */
    const bool flat2d=rect||(fabsf(a[0].p[3]-1.0f)<0.001f&&fabsf(a[1].p[3]-1.0f)<0.001f&&fabsf(a[2].p[3]-1.0f)<0.001f);
    if(flat2d&&stereo_margin>0.0f&&(s.d.width?s.d.width:320u)==320u&&display_now) {
        for(unsigned i=0;i<3;++i) {
            const float x=fabsf(a[i].p[0]),w=fabsf(a[i].p[3]);
            if(x>=0.99f*w&&x<=1.01f*w) a[i].p[0]*=1.0f+stereo_margin;
        }
    }
    if(wide_now) wide_scene=true;
    else if(rect&&wide_scene&&wide_projection&&display_now) {
        float lo=a[0].p[0],hi=a[0].p[0];
        for(unsigned i=1;i<3;++i) { if(a[i].p[0]<lo) lo=a[i].p[0]; if(a[i].p[0]>hi) hi=a[i].p[0]; }
        if(lo>-0.98f||hi<0.98f) for(unsigned i=0;i<3;++i) a[i].p[0]*=0.8f;
    }
    if(m) psr_prof.viewport+=psr_prof_lap(m);
    /* Re-projection moves this frame's 3D geometry for the in-between
     * picture: what is cut at the screen's edges here would leave a gap
     * there. Perspective geometry is kept a margin past the edges -- past the
     * sides only in FULL, where they are off the screen (in 4:3 they are the
     * letterbox); the PICA cuts the rest at the screen's own edges. */
    float widened[4];
    const float* clip_bounds=bounds;
    if(reproject_margin>0.0f&&!flat2d&&(s.d.width?s.d.width:320u)==320u&&display_now) {
        /* Past the sides too when the guest's scissor spans the screen: off
         * the screen in FULL, behind psr_gpu.c's letterbox scissor in 4:3. */
        const bool sides=s.scissor[0]<=0.0f&&s.scissor[2]>=320.0f;
        widened[0]=bounds[0]-(sides?reproject_margin:0.0f); widened[1]=bounds[1]+(sides?reproject_margin:0.0f);
        widened[2]=bounds[2]+reproject_margin; widened[3]=bounds[3]-reproject_margin;
        clip_bounds=widened;
    }
    /* A 3D scene framed by a border of a few pixels (the 3D map in Oak's lab:
     * scissor 4,4-316,236 over a blue fill) left the border visible; a TV's
     * overscan hid it. Its perspective geometry, which goes on past the
     * border, is cut at the screen's edges instead; 2D keeps the scissor. */
    float opened[4];
    if(!flat2d&&display_now&&(s.d.width?s.d.width:320u)==320u&&
       s.scissor[0]<=8.0f&&s.scissor[1]<=8.0f&&s.scissor[2]>=312.0f&&s.scissor[3]>=232.0f&&
       (s.scissor[0]>0.0f||s.scissor[1]>0.0f||s.scissor[2]<320.0f||s.scissor[3]<240.0f)) {
        opened[0]=clip_bounds[0]<-1.0f?clip_bounds[0]:-1.0f;
        opened[1]=clip_bounds[1]>1.0f?clip_bounds[1]:1.0f;
        opened[2]=clip_bounds[2]>1.0f?clip_bounds[2]:1.0f;
        const float bottom=1.0f-(float)(vi_rows<240u?vi_rows:240u)*2.0f/240.0f;
        opened[3]=clip_bounds[3]<bottom?clip_bounds[3]:bottom;
        clip_bounds=opened;
    }
#if PSR_INTERP60
    /* A layer held in front of the camera (one depth, across the whole
     * screen) moves with it: such triangles keep their tick position in the
     * in-between picture (camera 0). */
    bool screen_layer=false;
    if(reproject_margin>0.0f&&!rect&&!flat2d&&s.d.camera&&count==3) {
        /* Nearly one depth (the mask tilts a little while it rises) and
         * across the whole width; any height. */
        float w0=a[0].p[3],w1=w0,x0=1e9f,x1=-1e9f;
        for(unsigned i=0;i<3;++i) {
            const float w=a[i].p[3];
            if(w<w0) w0=w; if(w>w1) w1=w;
            if(w>0.0f) { const float x=a[i].p[0]/w; if(x<x0)x0=x; if(x>x1)x1=x; }
        }
        screen_layer=w0>1.0f&&w1<150.0f&&w1-w0<=w0*0.08f&&x1-x0>1.9f;
    }
#endif
#if PSR_ENABLE_MASK_DIAG
    const bool trace_mask=mask_diag_candidate(a,rect);
    if(trace_mask) {
        ++mask_diag_in_task;++mask_diag_lines;
        psr_log("MASK input task=%u ci=%08lX geom=%08lX other=%08lX/%08lX comb=%08lX/%08lX tex=%u scissor=%.3f,%.3f,%.3f,%.3f vp=%.3f,%.3f,%.3f,%.3f stereo_margin=%.5f full=%u wide=%u vi=%u x=%.5f,%.5f,%.5f y=%.5f,%.5f,%.5f",
            mask_diag_task,(unsigned long)s.d.ci,(unsigned long)s.d.geometry,
            (unsigned long)s.d.other_h,(unsigned long)s.d.other_l,(unsigned long)s.d.combine_h,(unsigned long)s.d.combine_l,(unsigned)s.d.texture,
            s.scissor[0],s.scissor[1],s.scissor[2],s.scissor[3],s.scale[0],s.scale[1],s.trans[0],s.trans[1],
            stereo_margin,(unsigned)full,(unsigned)wide_projection,vi_rows,
            a[0].p[0],a[1].p[0],a[2].p[0],a[0].p[1],a[1].p[1],a[2].p[1]);
    }
#endif
    bool clipped=false;
    /* Most intro triangles are entirely inside. Avoid seven polygon walks
     * and temporary distance arrays for that case, using identical planes. */
    const bool all_inside=inside_clip(&a[0],clip_bounds)&&inside_clip(&a[1],clip_bounds)&&inside_clip(&a[2],clip_bounds);
    for(unsigned p=0;!all_inside&&p<7 && count;++p) {
        float distances[16]; unsigned inside=0;
        for(unsigned i=0;i<count;++i) {
            distances[i]=plane(&a[i],p,clip_bounds);
            inside+=distances[i]>=0;
        }
        if(inside==count) continue; /* No clipping or polygon copy needed. */
        if(!inside) { ++psr_prof.rejected; if(m) psr_prof.clip+=psr_prof_lap(m); psr_phase=phase_was; return; }
        clipped=true;
        unsigned out=0;
        for(unsigned i=0;i<count;++i) {
            PsrVertex* x=&a[i]; PsrVertex* y=&a[(i+1)%count];
            float dx=distances[i],dy=distances[(i+1)%count];
            if(dx>=0) b[out++]=*x;
            if((dx>=0)!=(dy>=0)) {
                /* Interpolate from the same end whichever triangle clips the
                 * edge, so two triangles sharing it cut it at the same point. */
                const PsrVertex* p=x; const PsrVertex* q=y; float dp=dx,dq=dy;
                if(memcmp(q->p,p->p,sizeof(p->p))<0) { p=y; q=x; dp=dy; dq=dx; }
                float t=dp/(dp-dq); PsrVertex* v=&b[out++];
                for(unsigned k=0;k<4;++k) { v->p[k]=p->p[k]+t*(q->p[k]-p->p[k]); v->color[k]=p->color[k]+t*(q->color[k]-p->color[k]); }
                for(unsigned k=0;k<2;++k) v->uv[k]=p->uv[k]+t*(q->uv[k]-p->uv[k]);
                v->xform=t<0.5f?p->xform:q->xform;
            }
        }
        count=out; memcpy(a,b,count*sizeof(*a));
    }
    if(clipped) ++psr_prof.clipped;
#if PSR_ENABLE_MASK_DIAG
    if(trace_mask) {
        float lo=1e9f,hi=-1e9f,top=-1e9f,bottom=1e9f;
        for(unsigned i=0;i<count;++i) {
            float x=a[i].p[0]/a[i].p[3],y=a[i].p[1]/a[i].p[3];
            if(x<lo)lo=x;if(x>hi)hi=x;if(y<bottom)bottom=y;if(y>top)top=y;
        }
        psr_log("MASK clipped task=%u count=%u clipped=%u x=%.6f..%.6f y=%.6f..%.6f planes=%.6f,%.6f,%.6f,%.6f",
            mask_diag_task,count,(unsigned)clipped,lo,hi,bottom,top,bounds[0],bounds[1],bounds[2],bounds[3]);
    }
#endif

    /* The last rows the VI shows: the RDP fills a row a polygon only enters,
     * the PICA only one whose centre it covers. An edge of a full-width layer
     * inside those rows goes to the bottom (after clipping). */
    if(!rect&&vi_cut&&vi_rows<240u&&count>=3u) {
        /* Layers only (one depth, the whole width): moving a vertex re-slopes
         * its triangle's edges. */
        float w0=a[0].p[3],w1=w0,x0=1e9f,x1=-1e9f;
        for(unsigned i=0;i<count;++i) {
            const float w=a[i].p[3];
            if(w<w0) w0=w; if(w>w1) w1=w;
            if(w>0.0f) { const float x=a[i].p[0]/w; if(x<x0) x0=x; if(x>x1) x1=x; }
        }
        /* Two rows. */
        const float row=(w0>0.0f&&w1-w0<=w0*0.08f&&x0<=bounds[0]+0.01f&&x1>=bounds[1]-0.01f)?4.0f/(bounds_key[4]*0.75f):0.0f;
        for(unsigned i=0;row>0.0f&&i<count;++i) {
            const float w=a[i].p[3];
            if(w>0.0f&&a[i].p[1]>bounds[3]*w&&a[i].p[1]<(bounds[3]+row)*w) a[i].p[1]=bounds[3]*w;
        }
    }
#if PSR_INTERP60
    /* An edge this clipping made (past the margin, or at the near plane)
     * that re-projection brings onto the screen leaves a hole there: no
     * in-between picture for this frame. */
    if(clipped&&clip_bounds==widened&&!screen_layer&&s.d.camera&&s.d.camera<9u&&reproj_known[s.d.camera]) {
        const bool sides=clip_bounds[0]<bounds[0];
        for(unsigned i=0;i<count;++i) {
            const float* p=a[i].p,*r=vertex_reprojection(&a[i],s.d.camera); const float w=p[3],tol=1e-4f*fabsf(w)+1e-6f;
            const bool on_edge=fabsf(p[1]-clip_bounds[3]*w)<=tol||fabsf(clip_bounds[2]*w-p[1])<=tol||fabsf(p[2]+w)<=tol||
                               (sides&&(fabsf(p[0]-clip_bounds[0]*w)<=tol||fabsf(clip_bounds[1]*w-p[0])<=tol));
            if(!on_edge) continue;
            const float rw=p[0]*r[3]+p[1]*r[7]+p[2]*r[11]+p[3]*r[15];
            if(rw<=1e-4f) continue; /* behind_after_reprojection's case */
            const float x=(p[0]*r[0]+p[1]*r[4]+p[2]*r[8]+p[3]*r[12])/rw,y=(p[0]*r[1]+p[1]*r[5]+p[2]*r[9]+p[3]*r[13])/rw;
            if(x>bounds[0]+0.01f&&x<bounds[1]-0.01f&&y<bounds[2]-0.01f&&y>bounds[3]+0.01f) { psr_gpu_reproject_exposed(); break; }
        }
    }
#endif
    if(m) psr_prof.clip+=psr_prof_lap(m);
    /* A flat primitive over the whole image (the white fades are 2D
     * triangles and rectangles) also covers the columns the overscan keeps
     * black (psr_gpu.c). */
    bool full_screen=false;
    if(flat2d&&count>=3u&&psr_gpu_full_screen) {
        float x0=1e9f,x1=-1e9f,y0=1e9f,y1=-1e9f;
        for(unsigned i=0;i<count;++i) {
            const float w=a[i].p[3],x=a[i].p[0]/w,y=a[i].p[1]/w;
            if(x<x0) x0=x; if(x>x1) x1=x; if(y<y0) y0=y; if(y>y1) y1=y;
        }
        full_screen=x0<=-0.98f&&x1>=0.98f&&y0<=-0.98f&&y1>=0.98f;
        if(full_screen) psr_gpu_full_screen(true);
    }
    for(unsigned i=1;i+1<count;++i) {
        /* An unclipped triangle is a[0..2] itself: no copy. */
        PsrVertex fan[3];
        PsrVertex* const tri=count==3u?a:fan;
        if(count!=3u) { fan[0]=a[0]; fan[1]=a[i]; fan[2]=a[i+1]; }
        if(!rect && (s.d.geometry&0x600)) {
            /* Homogeneous determinant: after clipping every w is positive, so
             * its sign is the NDC cross product's without six divisions. */
            const float* p0=tri[0].p,*p1=tri[1].p,*p2=tri[2].p;
            float cross=p0[0]*(p1[1]*p2[3]-p2[1]*p1[3])-p0[1]*(p1[0]*p2[3]-p2[0]*p1[3])+
                p0[3]*(p1[0]*p2[1]-p2[0]*p1[1]);
            if(((s.d.geometry&0x400)&&cross<0)||((s.d.geometry&0x200)&&cross>0)) { ++psr_prof.culled; continue; }
        }
        if(m) psr_prof.emit+=psr_prof_lap(m);
#if PSR_INTERP60
        const uint8_t camera=s.d.camera;
        if(screen_layer) s.d.camera=0;
        /* Surf's sea (its own combiner): no in-between picture, Surf stays
         * at 30 fps. */
        else if(reproject_margin>0.0f&&(s.d.combine_h&0xFFFFFFu)==0x277E60u&&s.d.combine_l==0x1510F77Fu)
            psr_gpu_reproject_exposed();
        else if(camera&&camera<9u&&!rect&&reproj_known[camera]) {
            if(behind_after_reprojection(tri,camera)) psr_gpu_reproject_unsafe();
            else if(s.d.geometry&0x600) flips_after_reprojection(tri,camera);
        }
        psr_gpu_triangle(tri,&s.d,rect); ++stats->triangles;
        s.d.camera=camera;
#else
        psr_gpu_triangle(tri,&s.d,rect); ++stats->triangles;
#endif
        psr_phase=PSR_PH_DRAW;
        if(m) psr_prof.gpucall+=psr_prof_lap(m);
    }
    if(full_screen) psr_gpu_full_screen(false);
    if(m) psr_prof.emit+=psr_prof_lap(m);
    psr_phase=phase_was;
}
/* Decides whether the next primitive is one of the 1-in-16 timed ones. */
/* Perf frames (psr_gpu_perf_due) sample every primitive. */
static bool prof_all;
static inline bool sample_primitive(void) {
    ++psr_prof.prims;
    psr_prof_sample=prof_all||!(psr_prof.prims&15u);
    if(psr_prof_sample) ++psr_prof.sampled;
    return psr_prof_sample;
}
/* Backface test on the untransformed vertices, before viewport and
 * clipping. draw()'s test is the determinant of (x,y,w) after
 * the viewport; that transform is linear in (x,y,w) with determinant
 * scale[0]*scale[1]*(2/width)*(2/height), so before it the sign only needs
 * scale[0]*scale[1]'s. With every w > 0 no vertex is behind the eye, and
 * clipping against the remaining planes keeps each piece's winding, so
 * draw() would cull all of them. Near-degenerate triangles, and any with a
 * vertex at or behind w=0, still take draw()'s path. */
static bool early_backface(const float* p0,const float* p1,const float* p2) {
    const float sign=s.scale[0]*s.scale[1];
    if(!(sign>0.0f||sign<0.0f)) return false;
    if(!(p0[3]>0.0f&&p1[3]>0.0f&&p2[3]>0.0f)) return false;
    float cross=p0[0]*(p1[1]*p2[3]-p2[1]*p1[3])-p0[1]*(p1[0]*p2[3]-p2[0]*p1[3])+
        p0[3]*(p1[0]*p2[1]-p2[0]*p1[1]);
    if(sign<0.0f) cross=-cross;
    const float m0=fabsf(p0[0])+fabsf(p0[1])+p0[3],m1=fabsf(p1[0])+fabsf(p1[1])+p1[3],
        m2=fabsf(p2[0])+fabsf(p2[1])+p2[3];
    /* float32 cancellation error in this determinant is ~1e-6 of m0*m1*m2;
     * 2e-5 keeps a 20x margin. */
    const float margin=2e-5f*m0*m1*m2;
    return ((s.d.geometry&0x400)&&cross<-margin)||((s.d.geometry&0x200)&&cross>margin);
}
#ifdef PS2_NATIVE_BATTLE
#include "native_battle_draw.inc"
#endif
static void triangle(uint32_t word) {
    ++psr_prof.tri_cmds;
    PsrProfMark mark,*m=NULL;
    if(sample_primitive()) { mark=psr_prof_mark(); m=&mark; }
    unsigned a=(word>>17)&127,b=(word>>9)&127,c=(word>>1)&127;
    if(a>=32||b>=32||c>=32||!s.valid[a]||!s.valid[b]||!s.valid[c]) { ++stats->errors; return; }
#ifndef PSR_GFX_NATIVE_EXPORT
    if(s.d.geometry&0x600) {
        select_target(); /* draw() does this first even for a culled triangle */
        if(early_backface(s.vertices[a].p,s.vertices[b].p,s.vertices[c].p)) {
            ++psr_prof.culled; ++psr_prof.early_culled;
            if(m) psr_prof.decode+=psr_prof_lap(m);
            return;
        }
    }
#endif
#if !defined(PSR_GFX_NATIVE_EXPORT)
    /* A mesh's vertices are shared by several triangles: each is mapped to
     * the viewport once per load and state (the same arithmetic as draw()'s,
     * so the same floats), not once per corner. */
    if(s.d.ci) {
        draw_begin(false);
        static PsrVertex mapped[32];
        static uint32_t mapped_state[32],mapped_vtx[32]; static bool mapped_wide[32];
        PsrVertex v[3];
        const unsigned idx[3]={a,b,c};
        for(unsigned k=0;k<3;++k) {
            const unsigned i=idx[k];
            if(mapped_state[i]!=s.d.state_serial||mapped_vtx[i]!=vtx_serial[i]||mapped_wide[i]!=wide_now) {
                mapped[i]=s.vertices[i]; viewport(&mapped[i],false);
                mapped_state[i]=s.d.state_serial; mapped_vtx[i]=vtx_serial[i]; mapped_wide[i]=wide_now;
            }
            v[k]=mapped[i];
        }
        if(m) psr_prof.decode+=psr_prof_lap(m);
        draw(v,false,m,true);
        return;
    }
#endif
    PsrVertex v[3]={s.vertices[a],s.vertices[b],s.vertices[c]};
    if(m) psr_prof.decode+=psr_prof_lap(m);
    draw(v,false,m,false);
}
/* Stadium 2: whether the combiner reads TEXEL0/TEXEL1 in any input of either
 * cycle (colour a/b/c/d, alpha a/b/c/d, including the texel alphas of colour C). */
static bool combiner_reads_texel(uint32_t h,uint32_t l) {
    const unsigned ca[2]={h>>20&15,h>>5&15},cc[2]={h>>15&31,h&31},cb[2]={l>>28&15,l>>24&15},cd[2]={l>>15&7,l>>6&7};
    const unsigned aa[2]={h>>12&7,l>>21&7},ac[2]={h>>9&7,l>>18&7},ab[2]={l>>12&7,l>>3&7},ad[2]={l>>9&7,l&7};
    for(unsigned i=0;i<2;++i) {
        if(ca[i]==1||ca[i]==2||cb[i]==1||cb[i]==2||cd[i]==1||cd[i]==2) return true;
        if(cc[i]==1||cc[i]==2||cc[i]==8||cc[i]==9) return true;
        if(aa[i]==1||aa[i]==2||ac[i]==1||ac[i]==2||ab[i]==1||ab[i]==2||ad[i]==1||ad[i]==2) return true;
    }
    return false;
}
/* psr_gpu.c: the triangles since the last call were one rectangle's, all
 * drawn with the same state (absent in the PC rasterizer). */
void psr_gpu_rect_done(void) __attribute__((weak));
void psr_gpu_rect_coverage(unsigned x0,unsigned y0,unsigned x1,unsigned y1,const PsrDrawState* d) __attribute__((weak));
/* Diagnostic (main_3ds.c: vigilar.txt): logs the rectangles drawn into the
 * 80-wide panel images (Pokémon Academy cells) and those starting just below
 * MY ROOM's frame on a 320-wide screen, and asks the host to dump the task. */
bool psr_gfx_watch;
void psr_gfx_watch_hit(bool row) __attribute__((weak));
static void watch_rect(float x0,float y0,float x1,float y1,unsigned cycle,bool textured) {
    static unsigned logged_room,logged_panel; static uint32_t hit_task;
    const bool panel=s.d.width==80u;
    const bool row=s.d.width==320u&&y0>=199.5f&&y0<208.0f&&x0<250.0f;
    if(!panel&&!row) return;
    const PsrTile* t=&s.d.tiles[s.d.tile&7u];
    const unsigned dest=((unsigned)t->tmem*8u)&4095u;
    uint32_t source=0;
    for(unsigned i=0;i<8u;++i) if(s.d.loads[i].bytes&&s.d.loads[i].dest==dest) { source=s.d.loads[i].source; break; }
    /* Rows: each (source, position, mode, content) once -- the redraw that
     * brings the marks comes seconds after the first ones. h hashes TMEM's
     * first 640 bytes (the strip's first row as loaded). */
    uint32_t h=2166136261u;
    for(unsigned i=0;i<640u;++i) h=(h^s.d.tmem[(dest+i)&4095u])*16777619u;
    bool fresh=panel;
    if(row) {
        static uint32_t seen[64]; static unsigned nseen;
        const uint32_t key=h^source*2654435761u^(uint32_t)(x0*4.0f)*40503u^(uint32_t)(y0*4.0f)*9973u^s.d.other_l^s.d.combine_l;
        fresh=true;
        for(unsigned i=0;i<nseen&&fresh;++i) fresh=seen[i]!=key;
        if(fresh&&nseen<64u) seen[nseen++]=key;
    }
    if(!fresh) return;
    if(panel?logged_panel>=80u:logged_room>=120u) return;
    if(panel) ++logged_panel; else ++logged_room;
    psr_log("WATCH %s task=%lu ci=%08lX rect4 %u,%u-%u,%u tex=%u cyc=%u comb=%08lX %08lX om=%08lX %08lX blend=%08lX prim=%08lX env=%08lX fill=%08lX tile=%u fmt=%u siz=%u line=%u tmem=%u cm=%u,%u src=%08lX tmemhash=%08lX",
            panel?"panel":"row",(unsigned long)execute_counter,(unsigned long)s.d.ci,(unsigned)(x0*4.0f),(unsigned)(y0*4.0f),(unsigned)(x1*4.0f),(unsigned)(y1*4.0f),
            (unsigned)textured,cycle,(unsigned long)s.d.combine_h,(unsigned long)s.d.combine_l,(unsigned long)s.d.other_h,(unsigned long)s.d.other_l,
            (unsigned long)s.d.blend,(unsigned long)s.d.primitive,(unsigned long)s.d.environment,(unsigned long)s.d.fill,
            s.d.tile&7u,t->fmt,t->size,t->line,t->tmem,t->cms,t->cmt,(unsigned long)source,(unsigned long)h);
    if(row&&hit_task!=execute_counter&&psr_gfx_watch_hit) { hit_task=execute_counter; psr_gfx_watch_hit(row); }
}
/* rect()'s two triangles (v0 v1 v2, v0 v2 v3) as draw() would draw them,
 * when nothing makes them differ: inside the scissor, no full-screen layer,
 * no re-projection case. One psr_gpu_rect_pair call instead of two draws.
 * False (nothing done but draw_begin, which draw() repeats) for the rest. */
static bool rect_pair_fast(const PsrVertex v[4]) {
#if defined(PSR_GFX_NATIVE_EXPORT)||PSR_ENABLE_MASK_DIAG
    (void)v; return false;
#else
#if PSR_INTERP60
    if(reproject_margin>0.0f&&(s.d.combine_h&0xFFFFFFu)==0x277E60u&&s.d.combine_l==0x1510F77Fu) return false;
#endif
    draw_begin(true);
    bool vi_cut,full;
    draw_bounds(&vi_cut,&full);
    PsrVertex w[4];
    for(unsigned i=0;i<4;++i) { w[i]=v[i]; viewport(&w[i],true); }
    /* draw()'s 2D adjustments depend on each vertex alone, or (the widened
     * scene) on the x extent, which both halves share. */
    if(stereo_margin>0.0f&&(s.d.width?s.d.width:320u)==320u&&display_now) {
        for(unsigned i=0;i<4;++i) {
            const float x=fabsf(w[i].p[0]),ww=fabsf(w[i].p[3]);
            if(x>=0.99f*ww&&x<=1.01f*ww) w[i].p[0]*=1.0f+stereo_margin;
        }
    }
    if(wide_scene&&wide_projection&&display_now) {
        float lo=w[0].p[0],hi=w[0].p[0];
        for(unsigned i=1;i<4;++i) { if(w[i].p[0]<lo) lo=w[i].p[0]; if(w[i].p[0]>hi) hi=w[i].p[0]; }
        if(lo>-0.98f||hi<0.98f) for(unsigned i=0;i<4;++i) w[i].p[0]*=0.8f;
    }
    for(unsigned i=0;i<4;++i) if(!inside_clip(&w[i],clip_planes)) return false;
    if(psr_gpu_full_screen) {
        float x0=1e9f,x1=-1e9f,y0=1e9f,y1=-1e9f;
        for(unsigned i=0;i<4;++i) {
            const float ww=w[i].p[3],x=w[i].p[0]/ww,y=w[i].p[1]/ww;
            if(x<x0) x0=x; if(x>x1) x1=x; if(y<y0) y0=y; if(y>y1) y1=y;
        }
        if(x0<=-0.98f&&x1>=0.98f&&y0<=-0.98f&&y1>=0.98f) return false;
    }
    PsrProfMark mark,*m=NULL;
    for(unsigned half=0;half<2;++half) {
        ++psr_prof.rect_prims;
        if(sample_primitive()&&!m) { mark=psr_prof_mark(); m=&mark; }
    }
    const PsrVertex six[6]={w[0],w[1],w[2],w[0],w[2],w[3]};
    psr_gpu_rect_pair(six,&s.d);
    psr_phase=PSR_PH_CMD0+PSR_CMD_RECT;
    stats->triangles+=2;
    if(m) psr_prof.gpucall+=psr_prof_lap(m);
    return true;
#endif
}
/* Los glifos que rect() ajusta al píxel de salida (snap_x) deben estar
 * quietos. La línea de ayuda en marquesina de la selección de Pokémon avanza
 * 2 columnas de 640 por cuadro (1,25 píxeles de salida): ajustada letra a
 * letra, cada una avanzaba 1 o 2 píxeles en cuadros distintos de sus vecinas
 * y el espacio entre letras cambiaba de 5 a 6 píxeles y vuelta; se veían dar
 * saltos a la derecha. Un glifo se ajusta solo si una de las dos tareas con
 * glifos anteriores lo dibujó igual (mismas esquinas, textura y s,t).
 * Un glifo ya quieto lo sigue estando si vuelve tras un hueco de hasta
 * GLYPH_STILL_KEEP tareas: con R pulsado en la selección de equipo, el cuadro
 * 1P parpadea (nombres amarillos/blancos) y el juego solo lo redibuja al
 * cambiar de color, 5 tareas seguidas cada ~11; en las demás queda en el
 * framebuffer. Con la regla de 2 tareas, la primera de cada ráfaga dibujaba
 * los nombres sin ajustar y las siguientes ajustados: 0,4 columnas de ida y
 * vuelta en cada parpadeo, los nombres temblaban. */
#define GLYPH_STILL_KEEP 64u
/* La proyección de las imágenes de 640 en la pantalla de 400 (psr_gpu.c):
 * columna de salida = x*k + o. Con el estirado, 401/640 y -0,5; sin él,
 * 0,5 y 40. */
static float glyph_grid_k=401.0f/640.0f,glyph_grid_o=-0.5f;
/* Una celda de las fuentes de 24x20 o 16x16 (IA8) dibujada entera, de ancho
 * múltiplo de 8 (el ™ y los títulos del modo Stadium empiezan en la columna 0):
 * sin tinta en sus últimas columnas, a diferencia de las esquinas de los
 * recuadros (16x16), que llegan al borde. */
static bool glyph_cell(const PsrTile* t) {
    unsigned w,h; psr_texture_extent(t,&w,&h);
    if(t->fmt!=3u||t->size!=1u||!((w==24u&&h==20u)||(w==16u&&h==16u))) return false;
    for(unsigned y=0;y<h;++y)
        for(unsigned x=w-(w==24u?4u:2u);x<w;++x)
            if(psr_texture_pixel(&s.d,(unsigned)(t-s.d.tiles),x,y)&255u) return false;
    return true;
}
void psr_gfx_set_glyph_grid(float k,float o) { glyph_grid_k=k; glyph_grid_o=o; }
/* Sin la fuente de 640 redibujada (fuente-original.txt), el ajuste de antes:
 * al múltiplo de 1,6 texels más cercano, sin el ancla ni las filas pares. */
static bool glyph_redrawn=false;   /* va con font640_enabled (psr_gpu.c): apagada por defecto */
void psr_gfx_set_glyph_redrawn(bool on) { glyph_redrawn=on; }
static struct { uint32_t w0,w1,image,st,gen; bool still; } glyph_seen[1024];
static uint32_t glyph_gen=1;
static bool glyph_drawn;
static bool glyph_still(uint32_t w0,uint32_t w1,uint32_t image,uint32_t st) {
    w0&=0xffffffu; w1&=0xffffffu;
    const unsigned h=((w0*0x9E3779B1u)^(w1*0x85EBCA6Bu)^(image*0xC2B2AE35u)^st)>>22;
    unsigned victim=h;
    glyph_drawn=true;
    for(unsigned k=0;k<8;++k) {
        const unsigned i=(h+k)&1023u;
        const uint32_t age=glyph_gen-glyph_seen[i].gen;
        if(glyph_seen[i].gen&&glyph_seen[i].w0==w0&&glyph_seen[i].w1==w1&&glyph_seen[i].image==image&&glyph_seen[i].st==st) {
            if(age) { glyph_seen[i].still=age<=2u||(glyph_seen[i].still&&age<=GLYPH_STILL_KEEP); glyph_seen[i].gen=glyph_gen; }
            return glyph_seen[i].still;
        }
        /* Victim: an empty slot, else the oldest glyph that would no longer
         * count as still (the marquee's, never still), else the oldest. The
         * marquee's ~40 new entries a task must not push out a blinking
         * panel's still glyphs during its gap. */
        const uint32_t vage=glyph_gen-glyph_seen[victim].gen;
        const bool keep=glyph_seen[i].gen&&glyph_seen[i].still&&age<=GLYPH_STILL_KEEP;
        const bool vkeep=glyph_seen[victim].gen&&glyph_seen[victim].still&&vage<=GLYPH_STILL_KEEP;
        if(!glyph_seen[victim].gen) continue;
        if(!glyph_seen[i].gen||(vkeep&&!keep)||(keep==vkeep&&age>vage)) victim=i;
    }
    glyph_seen[victim].w0=w0; glyph_seen[victim].w1=w1; glyph_seen[victim].image=image; glyph_seen[victim].st=st;
    glyph_seen[victim].gen=glyph_gen; glyph_seen[victim].still=false;
    return false;
}
static void rect(uint32_t w0,uint32_t w1,uint32_t st,uint32_t step,bool textured,bool flip) {
    /* Before the task's first SetColorImage. The RDP would draw into the image
     * the previous task ended on, already finished and swapped: the LIBRARY
     * draws its 40x25 hand cursor there first in every frame and never shows
     * it. With no image here it fell on the screen, at twice its position. */
    if(!s.d.ci) return;
    float x0=((w1>>12)&4095)/4.0f,y0=(w1&4095)/4.0f;
    float x1=((w0>>12)&4095)/4.0f,y1=(w0&4095)/4.0f;
    unsigned cycle=(s.d.other_h>>20)&3;
    if(cycle>=2) { x1+=1; y1+=1; }
    /* The RDP reads rectangle corners as unsigned 10.2: a negative left edge
     * arrives past the right edge and the rectangle covers no pixel. */
    if(x1<=x0||y1<=y0) return;
    if(psr_gfx_watch) watch_rect(x0,y0,x1,y1,cycle,textured);
    /* Trace full-screen transition colours in the timeline (no SD logging). */
    /* Within a pixel of every edge: a 1-cycle fill ends at 639, not 640. */
    if(x0<=1.0f && y0<=1.0f &&
       x1>=(float)(s.d.width?s.d.width:320)-1.0f && y1>=s.scissor[3]-1.0f && psr_rsp_timeline) {
        psr_rsp_timeline('p',s.d.primitive,s.d.environment);
        psr_rsp_timeline('c',s.d.combine_h,s.d.combine_l);
        /* Its other modes (cycle type, blender): 't' when textured, 'o' not. */
        psr_rsp_timeline(textured?'t':'o',s.d.other_h,s.d.other_l);
    }
    if(s.d.ci==s.d.zi && !textured) { psr_gpu_depth_clear(); return; }
    /* A fill rectangle covering the whole colour image is a clear: the RDP
     * writes the fill word straight to memory, bypassing the blender.
     * Clearing also covers the target's padding rows. */
    if(cycle==3 && !textured && x0<=0 && y0<=0 &&
       x1>=(float)(s.d.width?s.d.width:320) && y1>=s.scissor[3] &&
       !psr_gfx_is_display_address(s.d.ci,s.d.width)) {
        select_target();
        psr_gpu_clear_color(rgba16(s.d.fill>>16));
        ++stats->rects;
        return;
    }
    bool old=s.d.texture; unsigned oldtile=s.d.tile;
    /* Stadium 2 (battle move panel): a 1/2-cycle FILLRECT whose combiner reads
     * TEXEL0 still goes through the texture unit, at texel (0,0) of the current
     * tile -- transparent there -- not as an opaque white texel. */
    if(!textured && cycle<2 && combiner_reads_texel(s.d.combine_h,s.d.combine_l)) {
        s.d.texture=true;
        st=0; step=0;
    } else {
        s.d.texture=textured; if(textured) s.d.tile=(w1>>24)&7;
    }
    PsrVertex v[4]={0};
    float u=(int16_t)(st>>16)/32.0f,t=(int16_t)st/32.0f;
    float du=(int16_t)(step>>16)/1024.0f,dv=(int16_t)step/1024.0f;
    if(cycle==2) du/=4;
    /* The corner-versus-centre half pixel (see viewport()), as texture
     * coordinates: the PICA samples a rectangle half a step further in than
     * the RDP does. */
    u-=0.5f*du; t-=0.5f*dv;
    /* The RDP has no shade in a rectangle: SHADE reads 0 in 1/2-cycle modes.
     * Stadium 2's intro (Pichu) uses (NOISE - SHADE) * PRIM_LOD_FRAC + TEXEL1;
     * with the primitive colour as shade the noise vanished. */
    float color[4]={0,0,0,0};
    if(cycle==3) rgba(color,rgba16(s.d.fill>>16));
    else if(cycle==2) rgba(color,s.d.primitive);
    /* Los menús de 640x480 se ven a 400x240: cada píxel de la pantalla
     * superior junta 1,6 columnas del juego. Un glifo de texto que empieza a
     * mitad de un píxel de salida reparte sus trazos de 2 texels entre dos
     * píxeles y se ve borroso; la misma letra en otra columna, nítida (texto
     * de las lecciones de la Academia Pokémon). Se desplaza el rectángulo
     * entero, con su textura, al píxel de salida más cercano: todas las
     * letras quedan con la misma fase. Glifo: textura de intensidad (IA/I),
     * mezclada por alfa, de 8x8 a 32x32 y anchura no múltiplo de 8 (celdas
     * de 23x24, 23x20 y 15x16); las esquinas de 16x16 de los recuadros y las
     * piezas finas de los marcos (2x24, 13x3), contiguas a otras, no se
     * mueven. Solo los glifos quietos (glyph_still): el texto que se
     * desplaza conserva las posiciones del juego. */
    float snap_x=0.0f,snap_y=0.0f;
    if(textured&&s.d.width==640u&&(s.d.other_l&0x4000u)&&
       x1-x0>=8.0f&&y1-y0>=8.0f&&x1-x0<=32.0f&&y1-y0<=32.0f&&
       (fmodf(x1-x0,8.0f)!=0.0f||(glyph_redrawn&&glyph_cell(&s.d.tiles[(w1>>24)&7])))&&
       (s.d.tiles[(w1>>24)&7].fmt==3u||s.d.tiles[(w1>>24)&7].fmt==4u)&&
       psr_gfx_is_display_address(s.d.ci,s.d.width)&&glyph_still(w0,w1,s.image,st))
    {
        /* Al borde de píxel de salida más cercano según la proyección de
         * psr_gpu.c (X = x*glyph_grid_k + glyph_grid_o: x*401/640 - 0,5 con el
         * estirado), y la fila a una par (Y = y/2 - 1/32): cada fila de
         * salida junta dos filas del glifo, sin mezclar media fila de la
         * siguiente. Así la fuente redibujada (psr_font640.h) cae exacta. */
        /* Ancla: la columna 1 y la fila 0 de la textura, no el borde del
         * rectángulo. Los títulos del modo Stadium dibujan la celda desde la
         * columna 0 y los diálogos desde la 1: anclar en el borde dejaba unos
         * 0,6 píxeles corridos respecto al diseño. */
        const PsrTile* gt=&s.d.tiles[(w1>>24)&7];
        const bool unit=!flip&&fabsf(du-1.0f)<0.01f&&fabsf(dv-1.0f)<0.01f;
        const float s0=u+0.5f*du-gt->uls/4.0f,t0=t+0.5f*dv-gt->ult/4.0f;
        const float ax=unit?x0+1.0f-s0:x0,ay=unit?y0-t0:y0;
        const float X=ax*glyph_grid_k+glyph_grid_o;
        snap_x=(floorf(X+0.5f)-glyph_grid_o)/glyph_grid_k-ax;
        snap_y=floorf(ay*0.5f+0.5f)*2.0f-ay;
        if(!glyph_redrawn) { snap_x=floorf(x0/1.6f+0.5f)*1.6f-x0; snap_y=0.0f; }
    }
    for(unsigned i=0;i<4;++i) {
        float dx=(i==1||i==2)?x1-x0:0,dy=i>=2?y1-y0:0;
        v[i].p[0]=x0+snap_x+dx; v[i].p[1]=y0+snap_y+dy; v[i].p[2]=s.d.prim_depth; v[i].p[3]=1;
        v[i].uv[0]=u+(flip?dy:dx)*du; v[i].uv[1]=t+(flip?dx:dy)*dv;
        memcpy(v[i].color,color,sizeof(color));
    }
    PsrVertex a[3]={v[0],v[1],v[2]},b[3]={v[0],v[2],v[3]};
    const uint64_t draw_started=prof_all?svcGetSystemTick():0;
    if(!rect_pair_fast(v)) for(unsigned half=0;half<2;++half) {
        ++psr_prof.rect_prims;
        PsrProfMark mark,*m=NULL;
        if(sample_primitive()) { mark=psr_prof_mark(); m=&mark; }
        draw(half?b:a,true,m,false);
    }
    if(prof_all) { psr_prof.rect_draw+=svcGetSystemTick()-draw_started; ++psr_prof.rect_calls; }
    if(psr_gpu_rect_coverage) {
        /* The pixels whose centres the rectangle covers, inside the scissor. */
        const float cx0=x0>s.scissor[0]?x0:s.scissor[0],cy0=y0>s.scissor[1]?y0:s.scissor[1];
        const float cx1=x1<s.scissor[2]?x1:s.scissor[2],cy1=y1<s.scissor[3]?y1:s.scissor[3];
        if(cx1>cx0&&cy1>cy0&&cx0>=0.0f&&cy0>=0.0f)
            psr_gpu_rect_coverage((unsigned)ceilf(cx0),(unsigned)ceilf(cy0),(unsigned)ceilf(cx1),(unsigned)ceilf(cy1),&s.d);
    }
    if(psr_gpu_rect_done) psr_gpu_rect_done();
    s.d.texture=old; s.d.tile=oldtile; ++stats->rects;
}
/* Loads bump the content serial only when a byte actually changes. */
static bool tmem_dirty;
/* A changing load ends in content_changed(), which takes the next serial. */
static inline void tmem_put(unsigned p,uint8_t v) {
    if(s.d.tmem[p]!=v) { s.d.tmem[p]=v; tmem_dirty=true; s.d.tmem_page_serial[p>>6]=content_serial_counter+1u; }
}
/* TMEM rows start on multiples of 8, so every 8 bytes of a
 * load land in one 8-byte slot of one 64-byte page, and the odd-line swap
 * (p^4) just exchanges that slot's two halves. n <= 8 bytes from guest
 * address a go to slot c; direct when no source byte is in the DYN shadow.
 * tests/gfx_load_host.c compares every write with the per-byte loader. */
static inline void tmem_chunk(unsigned c,uint32_t a,unsigned n,bool swap,const uint8_t* src,uint32_t delta) {
    uint8_t* dst=s.d.tmem+c;
    uint8_t diff=0;
    psr_prof.texload_bytes+=n;
    if(src&&n==8u&&!(a&3u)) {
        /* Two guest words (host words at ram+a hold their values); TMEM keeps
         * bytes in guest order, i.e. each value stored big-endian. */
        uint32_t w0,w1,d0,d1;
        memcpy(&w0,src+(a-delta),4); memcpy(&w1,src+(a-delta)+4,4);
        const uint32_t first=swap?w1:w0,second=swap?w0:w1;
        const uint32_t host_first=__builtin_bswap32(first),host_second=__builtin_bswap32(second);
        memcpy(&d0,dst,4); memcpy(&d1,dst+4,4);
        ++psr_prof.texload_word_chunks;
        if(d0!=host_first||d1!=host_second) {
            memcpy(dst,&host_first,4); memcpy(dst+4,&host_second,4);
            tmem_dirty=true; s.d.tmem_page_serial[c>>6]=content_serial_counter+1u;
        }
        return;
    }
    if(src) {
        const uint32_t r=a-delta;
        if(swap) for(unsigned b=0;b<n;++b) { const uint8_t v=src[(r+b)^3u]; diff|=dst[b^4u]^v; dst[b^4u]=v; }
        else for(unsigned b=0;b<n;++b) { const uint8_t v=src[(r+b)^3u]; diff|=dst[b]^v; dst[b]=v; }
    } else {
        for(unsigned b=0;b<n;++b) { const unsigned i=swap?(b^4u):b; const uint8_t v=gram(a+b); diff|=dst[i]^v; dst[i]=v; }
    }
    if(diff) { tmem_dirty=true; s.d.tmem_page_serial[c>>6]=content_serial_counter+1u; }
}
/* nq whole qwords from guest a (word aligned, src direct) to TMEM slot c
 * onward, all with the same odd-line swap: tmem_chunk's fast path as one
 * loop, marking each 64-byte page once. Stadium 2 reloads ~500 KB of
 * mostly unchanged texels per task, so this loop is the loader's cost. */
static void tmem_run(unsigned c,uint32_t a,unsigned nq,bool swap,const uint8_t* src,uint32_t delta) {
    const uint8_t* in=src+(a-delta);
    const unsigned mark=content_serial_counter+1u;
    psr_prof.texload_bytes+=nq*8u; psr_prof.texload_word_chunks+=nq;
    while(nq) {
        c&=4095u;
        /* Qwords left in this 64-byte page (pages never straddle the wrap). */
        unsigned n=(64u-(c&63u))/8u; if(n>nq) n=nq;
        uint32_t diff=0;
        uint8_t* dst=s.d.tmem+c;
        for(unsigned q=0;q<n;++q,in+=8,dst+=8) {
            uint32_t w0,w1,d0,d1;
            memcpy(&w0,in,4); memcpy(&w1,in+4,4);
            const uint32_t first=__builtin_bswap32(swap?w1:w0),second=__builtin_bswap32(swap?w0:w1);
            memcpy(&d0,dst,4); memcpy(&d1,dst+4,4);
            diff|=(d0^first)|(d1^second);
            memcpy(dst,&first,4); memcpy(dst+4,&second,4);
        }
        if(diff) { tmem_dirty=true; s.d.tmem_page_serial[c>>6]=mark; }
        c+=n*8u; nq-=n;
    }
}
/* One RGBA32 texel into TMEM's split layout (bytes 0-1 in the low 2 KiB,
 * 2-3 in the high 2 KiB), exactly as four tmem_put calls. */
static inline void tmem_rgba32(unsigned p,uint32_t w) {
    const unsigned serial=content_serial_counter+1u;
    uint8_t* m=s.d.tmem;
    if(!(p&1u)) {
        /* Every caller passes an even p (tmem*8 + 2*texel, ^4 on odd rows):
         * each half's two bytes share one aligned halfword and one 64-byte
         * page, so compare and store them as 16-bit units. */
        const uint16_t lo=(uint16_t)((w>>24)|((w>>8)&0xFF00u)),hi=(uint16_t)(((w>>8)&0xFFu)|((w&0xFFu)<<8));
        uint16_t old_lo,old_hi;
        memcpy(&old_lo,m+p,2); memcpy(&old_hi,m+p+2048u,2);
        if(old_lo!=lo) { memcpy(m+p,&lo,2); tmem_dirty=true; s.d.tmem_page_serial[p>>6]=serial; }
        if(old_hi!=hi) { memcpy(m+p+2048u,&hi,2); tmem_dirty=true; s.d.tmem_page_serial[(p+2048u)>>6]=serial; }
        return;
    }
    const unsigned q=(p+1u)&2047u;
    const uint8_t v0=(uint8_t)(w>>24),v1=(uint8_t)(w>>16),v2=(uint8_t)(w>>8),v3=(uint8_t)w;
    if(m[p]!=v0) { m[p]=v0; tmem_dirty=true; s.d.tmem_page_serial[p>>6]=serial; }
    if(m[q]!=v1) { m[q]=v1; tmem_dirty=true; s.d.tmem_page_serial[q>>6]=serial; }
    if(m[p+2048u]!=v2) { m[p+2048u]=v2; tmem_dirty=true; s.d.tmem_page_serial[(p+2048u)>>6]=serial; }
    if(m[q+2048u]!=v3) { m[q+2048u]=v3; tmem_dirty=true; s.d.tmem_page_serial[(q+2048u)>>6]=serial; }
}
/* Two consecutive RGBA32 texels at a p that is a multiple of 4: both halves'
 * four bytes are one aligned word in one 64-byte page. */
static inline void tmem_rgba32_pair(unsigned p,uint32_t w0,uint32_t w1) {
    const unsigned serial=content_serial_counter+1u;
    const uint32_t lo=(w0>>24)|((w0>>8)&0xFF00u)|((w1>>8)&0xFF0000u)|((w1<<8)&0xFF000000u);
    const uint32_t hi=((w0>>8)&0xFFu)|((w0&0xFFu)<<8)|((w1<<8)&0xFF0000u)|((w1&0xFFu)<<24);
    uint8_t* m=s.d.tmem;
    uint32_t old;
    memcpy(&old,m+p,4);
    if(old!=lo) { memcpy(m+p,&lo,4); tmem_dirty=true; s.d.tmem_page_serial[p>>6]=serial; }
    memcpy(&old,m+p+2048u,4);
    if(old!=hi) { memcpy(m+p+2048u,&hi,4); tmem_dirty=true; s.d.tmem_page_serial[(p+2048u)>>6]=serial; }
}
static inline uint32_t texel_word(uint32_t a,const uint8_t* src,uint32_t delta) {
    if(src) { uint32_t w; memcpy(&w,src+(a-delta),4); return w; }
    return ((uint32_t)rbu(a)<<24)|((uint32_t)rbu(a+1)<<16)|((uint32_t)rbu(a+2)<<8)|rbu(a+3);
}
/* memcmp(a,b,n)==0 for n a multiple of 8, 32 bytes per test: the bench's
 * library memcmp went a byte at a time and was 14% of a menu task (lazy and RGBA32 loads). */
static bool same_bytes(const uint8_t* a,const uint8_t* b,unsigned n) {
    for(;n>=32u;n-=32u,a+=32,b+=32) {
        uint32_t x[8],y[8]; memcpy(x,a,32); memcpy(y,b,32);
        if((x[0]^y[0])|(x[1]^y[1])|(x[2]^y[2])|(x[3]^y[3])|(x[4]^y[4])|(x[5]^y[5])|(x[6]^y[6])|(x[7]^y[7])) return false;
    }
    uint32_t diff=0;
    for(;n;n-=8u,a+=8,b+=8) { uint32_t x[2],y[2]; memcpy(x,a,8); memcpy(y,b,8); diff|=(x[0]^y[0])|(x[1]^y[1]); }
    return !diff;
}
/* Cache of split-bank RGBA32 conversions for blocks reloaded every frame.
 * Every source byte is checked on reuse, so nothing stale is returned. Heap
 * storage keeps this 1 MiB outside the 3DSX image. */
enum { RGBA_LOAD_CACHE=128 };
typedef struct {
    uint8_t source[4096], split[4096];
} RgbaLoad;
typedef struct { uint32_t address, width, dxt, age; } RgbaLoadMeta;
static RgbaLoad* rgba_loads;
/* Search keys kept apart from the 8 KiB payloads. */
static RgbaLoadMeta rgba_load_meta[RGBA_LOAD_CACHE];
static uint32_t rgba_load_age;
static bool cached_rgba_block(uint32_t from,unsigned width,unsigned dest,unsigned dxt,
                              const uint8_t* src,uint32_t delta) {
    if(!src||(from&3u)||(width&3u)||!width||width>1024u||(dest&7u)||
       dxt>1024u||(dxt&&(dxt&(dxt-1u)))) return false;
    if(!rgba_loads) rgba_loads=calloc(RGBA_LOAD_CACHE,sizeof(*rgba_loads));
    if(!rgba_loads) return false;
    const uint8_t* input=src+from-delta;
    unsigned slot=RGBA_LOAD_CACHE,oldest=0;
    for(unsigned i=0;i<RGBA_LOAD_CACHE;++i) {
        const RgbaLoadMeta* q=&rgba_load_meta[i];
        if(q->width==width&&q->address==from&&q->dxt==dxt) { slot=i; break; }
        if(q->age<rgba_load_meta[oldest].age) oldest=i;
    }
    if(slot==RGBA_LOAD_CACHE) slot=oldest;
    RgbaLoad* e=&rgba_loads[slot];
    RgbaLoadMeta* meta=&rgba_load_meta[slot];
    if(meta->width!=width||meta->address!=from||meta->dxt!=dxt||!same_bytes(e->source,input,width*4u)) {
        ++psr_prof.rgba_cache_misses;
        memcpy(e->source,input,width*4u);
        meta->width=width; meta->address=from; meta->dxt=dxt;
        for(unsigned pixel=0;pixel<width;pixel+=2u) {
            uint32_t a,b; memcpy(&a,input+pixel*4u,4); memcpy(&b,input+pixel*4u+4u,4);
            const uint32_t lo=(a>>24)|((a>>8)&0xff00u)|((b>>8)&0xff0000u)|((b<<8)&0xff000000u);
            const uint32_t hi=((a>>8)&255u)|((a&255u)<<8)|((b<<8)&0xff0000u)|((b&255u)<<24);
            const unsigned p=(pixel*2u)^((((pixel/2u*dxt)>>11)&1u)?4u:0u);
            memcpy(e->split+p,&lo,4); memcpy(e->split+2048u+p,&hi,4);
        }
    } else ++psr_prof.rgba_cache_hits;
    meta->age=++rgba_load_age;
    /* Copy only touched bytes, splitting at page and bank boundaries. The
     * page serial changes iff the old loader would have changed that page. */
    for(unsigned bank=0;bank<4096u;bank+=2048u) {
        for(unsigned offset=0;offset<width*2u;) {
            const unsigned p=bank+((dest+offset)&2047u);
            unsigned n=64u-(p&63u); if(n>width*2u-offset) n=width*2u-offset;
            bool changed=false;
            /* Word aligned: compare and update in one pass. */
            for(unsigned i=0;i<n;i+=4u) {
                uint32_t old_word,new_word;
                memcpy(&old_word,s.d.tmem+p+i,4);
                memcpy(&new_word,e->split+bank+offset+i,4);
                if(old_word!=new_word) {
                    memcpy(s.d.tmem+p+i,&new_word,4);
                    changed=true;
                }
            }
            if(changed) {
                s.d.tmem_page_serial[p>>6]=content_serial_counter+1u; tmem_dirty=true;
            }
            offset+=n;
        }
    }
    return true;
}
/* psr_gfx.h PsrDrawState.loads. */
static void record_load(unsigned dest,unsigned bytes,uint32_t source) {
    dest&=4095u; if(bytes>4096u) bytes=4096u;
    for(unsigned i=0;i<8u;++i) {
        const unsigned d=s.d.loads[i].dest,b=s.d.loads[i].bytes;
        if(b&&d<dest+bytes&&dest<d+b) s.d.loads[i].bytes=0;
    }
    const unsigned slot=s.d.load_next++&7u;
    s.d.loads[slot].dest=(uint16_t)dest; s.d.loads[slot].bytes=(uint16_t)bytes; s.d.loads[slot].source=source;
}
/* Loads of HD background blocks left out of TMEM until something reads it:
 * each draw shows a baked block found by the source address alone
 * (psr_hdbg_tag). A deferred load keeps everything the load depended on and
 * is carried out, in order,
 * before any TMEM reader: another load that only partly covers it, the
 * texture path when a draw does not become an HD block (psr_gfx_tmem_sync),
 * and the end of the task (TMEM persists across tasks). A load that writes
 * all of its bytes makes it moot. */
bool psr_gpu_hd_block(uint32_t source) __attribute__((weak));
static void load_now(uint32_t w0,uint32_t w1,bool block);
/* lazy: 1 + the LazyLoad whose copy the load writes (see lazy_block), 0 for
 * an HD block. */
typedef struct {
    uint32_t w0,w1,image; unsigned image_size,image_width,dest,bytes;
    PsrTile tile; unsigned lazy;
} PendingLoad;
enum { PENDING_LOADS=8 };
static PendingLoad pending_loads[PENDING_LOADS];
static unsigned npending_loads;
static void lazy_apply(unsigned slot);
/* Writing deferred loads: none of them is deferred again. */
static bool lazy_syncing;
void psr_gfx_tmem_sync(void) {
    if(!npending_loads) return;
    const uint32_t image=s.image; const unsigned image_size=s.image_size,image_width=s.image_width;
    const unsigned n=npending_loads; npending_loads=0;
    for(unsigned i=0;i<n;++i) {
        const PendingLoad* p=&pending_loads[i];
        if(p->lazy) { lazy_apply(p->lazy-1u); continue; }
        PsrTile* t=&s.d.tiles[(p->w1>>24)&7u];
        const PsrTile saved=*t;
        *t=p->tile; s.image=p->image; s.image_size=p->image_size; s.image_width=p->image_width;
        lazy_syncing=true; load_now(p->w0,p->w1,true); lazy_syncing=false;
        *t=saved;
    }
    s.image=image; s.image_size=image_size; s.image_width=image_width;
}
static void load(uint32_t w0,uint32_t w1,bool block) {
    const PsrTile* t=&s.d.tiles[(w1>>24)&7];
    const unsigned x=((w0>>12)&4095)>>2,y=(w0&4095)>>2;
    const unsigned width=block?((w1>>12)&4095)+1:(((w1>>12)&4095)>>2)-x+1;
    const unsigned height=block?1:((w1&4095)>>2)-y+1;
    const unsigned bpp=4u<<s.image_size;
    const unsigned dest=(t->tmem*8u)&4095u;
    const unsigned bytes=block?(width*bpp+7)/8:(height-1)*t->line*8u+(width*bpp+7)/8;
    if(npending_loads) {
        /* Deferred loads this one writes all of are moot; one it only partly
         * covers must land first. A block row writes every byte of its span;
         * a tile only its rows, so it covers nothing. */
        /* RGBA32 splits each texel between the two 2 KiB halves: no simple
         * span, so it counts as touching everything. */
        const bool split=s.image_size==3u;
        const bool whole=block&&!split&&dest+bytes<=4096u&&width*bpp%64u==0u;
        unsigned kept=0; bool overlap=false,dropped=false;
        for(unsigned i=0;i<npending_loads;++i) {
            const PendingLoad* p=&pending_loads[i];
            const bool inside=whole&&p->dest>=dest&&p->dest+p->bytes<=dest+bytes;
            /* Dropped: TMEM as the game sees it changes without a write
             * (consumers keyed on content_serial must look again). */
            if(inside) { dropped=true; continue; }
            if(split||dest+bytes>4096u||(p->dest<dest+bytes&&dest<p->dest+p->bytes)) overlap=true;
            pending_loads[kept++]=*p;
        }
        npending_loads=kept;
        if(dropped) content_changed();
        if(overlap) psr_gfx_tmem_sync();
    }
    if(block&&s.image_size==2u&&width==256u&&dest+512u<=4096u&&psr_gpu_hd_block) {
        const uint32_t from=s.image+(y*s.image_width+x)*bpp/8;
        if(range(from,512u)&&psr_gpu_hd_block(from)) {
            if(npending_loads==PENDING_LOADS) psr_gfx_tmem_sync();
            PendingLoad* p=&pending_loads[npending_loads++];
            p->w0=w0; p->w1=w1; p->image=s.image; p->image_size=s.image_size; p->image_width=s.image_width;
            p->dest=dest; p->bytes=512u; p->tile=*t; p->lazy=0;
            record_load(dest,512u,from);
            psr_gpu_sync_range(ram,from,512u);
            ++stats->textures;
            return;
        }
    }
    load_now(w0,w1,block);
}
/* A LoadBlock (not RGBA32) into TMEM: runs of whole qwords between row (DXT)
 * boundaries, each toggling the odd-line word swap, then any tail. */
static void block_to_tmem(unsigned dest,uint32_t from,unsigned bytes,unsigned dxt,const uint8_t* src,uint32_t delta) {
    const unsigned qwords=(bytes+7)/8;
    unsigned qword=0;
    if(src&&!(from&3u)) {
        const unsigned whole=bytes/8u;
        while(qword<whole) {
            unsigned next=whole;
            bool odd=false;
            if(dxt) {
                const unsigned k=(unsigned)(((uint64_t)qword*dxt)>>11);
                odd=k&1u;
                const unsigned edge=(unsigned)((((uint64_t)k+1u)*2048u+dxt-1u)/dxt);
                if(edge<next) next=edge;
            }
            tmem_run(dest+qword*8u,from+qword*8u,next-qword,odd,src,delta);
            qword=next;
        }
    }
    for(;qword<qwords;++qword) {
        bool odd=dxt && (((uint64_t)qword*dxt)>>11)&1;
        unsigned count=bytes-qword*8; if(count>8) count=8;
        tmem_chunk((dest+qword*8)&4095u,from+qword*8,count,odd,src,delta);
    }
}
/* Lazy LoadBlocks. Stadium 2's menus reload every block of the background
 * and every glyph before each rectangle, ~400 loads of 0.5-4 KiB per task,
 * almost always the same bytes as in the previous frame. A load whose
 * source equals the copy kept from its last time (same address, length,
 * DXT and TMEM offset) is not written: it waits in pending_loads, written
 * from that copy if something reads TMEM, and usually made moot by the next
 * load to the same offset. The texture path asks psr_gfx_lazy_content for
 * the hash of the tile's bytes, learnt (psr_gfx_lazy_note) the last time the
 * load was really written, and finds the texture without TMEM. Since the
 * write comes from the copy, it is the load's bytes at load time even if
 * RDRAM changes before the write. */
typedef struct {
    uint32_t from; uint16_t bytes,dest,dxt; bool used,keyed;
    uint16_t span_start,span_length; uint64_t content;
    uint32_t age; uint8_t* copy;
} LazyLoad;
/* Copies by size class, 8-way sets of 512 B, 1 KiB and 4 KiB slots (1.5 MiB):
 * a menu task loads ~300 background blocks of 512 B, glyphs of ~1 KiB and
 * ~60 blocks of 3.8-4 KiB, and a load must survive until the next frame. */
enum { LAZY_WAYS=8, LAZY_CLASSES=3 };
static const struct { unsigned bytes,sets,first; } lazy_class[LAZY_CLASSES]={
    {512u,128u,0u},{1024u,64u,1024u},{4096u,16u,1536u}};
enum { LAZY_SLOTS=1664, LAZY_BIG=4096, LAZY_POOL=3u*512u*1024u };
static LazyLoad lazy_loads[LAZY_SLOTS];
static uint8_t* lazy_pool; static bool lazy_failed;
static uint32_t lazy_age;
/* Slots whose bytes TMEM holds as written, nothing having written over them
 * since: psr_gfx_lazy_note keys the one holding the hashed span. */
enum { LAZY_WRITTEN=8 };
static uint16_t lazy_written[LAZY_WRITTEN]; static unsigned nlazy_written;
/* Any TMEM write to [dest, dest+bytes) (bytes 4096: all of it). */
static void lazy_written_drop(unsigned dest,unsigned bytes) {
    unsigned kept=0;
    for(unsigned i=0;i<nlazy_written;++i) {
        const LazyLoad* e=&lazy_loads[lazy_written[i]];
        if(bytes<4096u&&dest+bytes<=4096u&&(e->dest>=dest+bytes||dest>=(unsigned)e->dest+e->bytes)) lazy_written[kept++]=lazy_written[i];
    }
    nlazy_written=kept;
}
static void lazy_written_add(unsigned slot) {
    if(nlazy_written==LAZY_WRITTEN) { memmove(lazy_written,lazy_written+1,(LAZY_WRITTEN-1u)*sizeof(*lazy_written)); --nlazy_written; }
    lazy_written[nlazy_written++]=(uint16_t)slot;
}
static void lazy_apply(unsigned slot) {
    LazyLoad* e=&lazy_loads[slot];
    ++psr_prof.lazy_writes;
    tmem_dirty=false;
    lazy_written_drop(e->dest,e->bytes);
    block_to_tmem(e->dest,e->from,e->bytes,e->dxt,e->copy,e->from);
    if(tmem_dirty) content_changed();
    lazy_written_add(slot);
}
static bool lazy_block(unsigned dest,uint32_t from,unsigned bytes,unsigned dxt,const uint8_t* src,uint32_t delta,int* eager) {
    *eager=-1;
    if(!src||(from&3u)||(bytes&7u)||!bytes||bytes>LAZY_BIG||dest+bytes>4096u||lazy_failed||lazy_syncing) return false;
    if(!lazy_pool) {
        lazy_pool=malloc(LAZY_POOL);
        if(!lazy_pool) { lazy_failed=true; psr_log("GFX lazy loads off: no %u KiB",LAZY_POOL/1024u); return false; }
        size_t offset=0;
        for(unsigned c=0;c<LAZY_CLASSES;++c)
            for(unsigned i=0;i<lazy_class[c].sets*LAZY_WAYS;++i,offset+=lazy_class[c].bytes)
                lazy_loads[lazy_class[c].first+i].copy=lazy_pool+offset;
    }
    const unsigned c=bytes<=512u?0u:bytes<=1024u?1u:2u;
    const uint32_t h=((from>>3)^(bytes<<20)^(dest<<8)^dxt)*0x9E3779B1u;
    const unsigned first=lazy_class[c].first+((h>>16)&(lazy_class[c].sets-1u))*LAZY_WAYS;
    const uint8_t* input=src+(from-delta);
    unsigned slot=first;
    for(unsigned i=first;i<first+LAZY_WAYS;++i) {
        LazyLoad* e=&lazy_loads[i];
        if(e->used&&e->from==from&&e->bytes==bytes&&e->dest==dest&&e->dxt==dxt) {
            e->age=++lazy_age;
            if(same_bytes(e->copy,input,bytes)) {
                if(npending_loads==PENDING_LOADS) psr_gfx_tmem_sync();
                PendingLoad* p=&pending_loads[npending_loads++];
                memset(p,0,sizeof(*p)); p->dest=dest; p->bytes=bytes; p->lazy=i+1u;
                /* TMEM as the game sees it is the copy's from here on. */
                content_changed();
                ++psr_prof.lazy_loads;
                return true;
            }
            slot=i; goto refill;
        }
        if(!e->used) { slot=i; break; }
        if(e->age<lazy_loads[slot].age) slot=i;
    }
refill:
    /* The slot's copy is about to change: write any load still waiting on it. */
    for(unsigned i=0;i<npending_loads;++i) if(pending_loads[i].lazy==slot+1u) { psr_gfx_tmem_sync(); break; }
    LazyLoad* e=&lazy_loads[slot];
    memcpy(e->copy,input,bytes);
    e->from=from; e->bytes=(uint16_t)bytes; e->dest=(uint16_t)dest; e->dxt=(uint16_t)dxt;
    e->used=true; e->keyed=false; e->age=++lazy_age;
    *eager=(int)slot;
    return false;
}
/* psr_gfx.h. The pending lazy load holding all of [start, start+length). */
bool psr_gfx_lazy_content(unsigned start,unsigned length,uint64_t* content) {
    for(unsigned i=0;i<npending_loads;++i) {
        const PendingLoad* p=&pending_loads[i];
        if(p->dest<start+length&&start<p->dest+p->bytes) {
            /* Pending loads never overlap one another (load() writes or drops
             * the ones a new load touches), so this one alone decides. */
            if(!p->lazy||start<p->dest||start+length>p->dest+p->bytes) return false;
            const LazyLoad* e=&lazy_loads[p->lazy-1u];
            if(!e->keyed||e->span_start!=start||e->span_length!=length) return false;
            *content=e->content; return true;
        }
    }
    return false;
}
void psr_gfx_lazy_note(unsigned start,unsigned length,uint64_t content) {
    if(npending_loads) return;
    for(unsigned i=0;i<nlazy_written;++i) {
        LazyLoad* e=&lazy_loads[lazy_written[i]];
        if(start>=e->dest&&start+length<=(unsigned)e->dest+e->bytes) {
            e->span_start=(uint16_t)start; e->span_length=(uint16_t)length; e->content=content; e->keyed=true;
            return;
        }
    }
}
/* LoadTiles done in this task (load_now). A slot is valid while every TMEM
 * page its rows cover keeps a serial no newer than `stamp`. */
enum { TILE_MEMO=16 };
typedef struct { uint32_t task,w0,w1,image,stamp; unsigned image_size,image_width,tmem,line; } TileMemo;
static TileMemo tile_memo[TILE_MEMO];
static bool tile_pages_since(unsigned dest,unsigned stride,unsigned rows,unsigned bytes,uint32_t stamp) {
    for(unsigned row=0;row<rows;++row) {
        const unsigned c=(dest+row*stride)&4095u;
        for(unsigned page=c>>6;page<=(c+bytes-1u)>>6;++page)
            if(s.d.tmem_page_serial[page&63u]>stamp) return false;
    }
    return true;
}
static void load_now(uint32_t w0,uint32_t w1,bool block) {
    PsrTile* t=&s.d.tiles[(w1>>24)&7];
    tmem_dirty=false;
    unsigned x=((w0>>12)&4095)>>2,y=(w0&4095)>>2;
    unsigned width=block?((w1>>12)&4095)+1:(((w1>>12)&4095)>>2)-x+1;
    unsigned height=block?1:((w1&4095)>>2)-y+1;
    unsigned bpp=4u<<s.image_size;
    if(width>4096||height>1024 || width*height*bpp>32768) {
        psr_log("GFX texture load rejected: block=%u width=%u height=%u bpp=%u",block,width,height,bpp);
        ++stats->errors; return;
    }
    record_load(t->tmem*8u,block?(width*bpp+7)/8:(height-1)*t->line*8u+(width*bpp+7)/8,
                s.image+(y*s.image_width+x)*bpp/8);
    /* What this load writes is no longer any lazy load's bytes (RGBA32 splits
     * texels between the halves: all of TMEM). */
    if(s.image_size==3u) lazy_written_drop(0,4096u);
    else lazy_written_drop((t->tmem*8u)&4095u,block?(width*bpp+7)/8:(height-1)*t->line*8u+(width*bpp+7)/8);
    /* An offscreen image drawn over the source is committed to RDRAM first. */
    psr_gpu_sync_range(ram,s.image+(y*s.image_width+x)*bpp/8,
                       block?(width*bpp+7)/8:(height*s.image_width*bpp+7)/8);

    if(block) {
        /* LoadBlock is a linear transfer whose 12-bit DXT accumulator marks
         * source row boundaries.  Each completed row toggles the RDP's odd-line
         * 32-bit word swap.  Preserve the physical TMEM layout here so tiles
         * with arbitrary line strides sample it exactly like the RDP. */
        unsigned bytes=(width*bpp+7)/8;
        unsigned dxt=w1&0xfff;
        uint32_t from=s.image+(y*s.image_width+x)*bpp/8;
        unsigned dest=t->tmem*8;
        if(!range(from,s.image_size==3?width*4u:bytes)) return;
        if(s.image_size==3) {
            ++psr_prof.texload_rgba32;
            uint32_t delta=0; const uint8_t* src=source_bytes(from,width*4u,&delta);
            if(from&3u) src=NULL;
            psr_prof.texload_rgba32_bytes+=width*4u; if(!src) psr_prof.texload_slow_bytes+=width*4u;
            if(cached_rgba_block(from,width,dest,dxt,src,delta)) {
                ++stats->textures; if(tmem_dirty) content_changed();
                return;
            }
            unsigned pixel=0;
            for(;pixel+1u<width;pixel+=2u) {
                /* Both texels of a pair share qword pixel/2, so one odd bit. */
                const unsigned qword=pixel/2;
                const bool odd=dxt && (((uint64_t)qword*dxt)>>11)&1;
                unsigned p=(dest+pixel*2)&2047;
                if(odd) p^=4;
                const uint32_t w0=texel_word(from+pixel*4,src,delta),w1=texel_word(from+pixel*4+4u,src,delta);
                if(!(p&3u)) tmem_rgba32_pair(p,w0,w1);
                else { tmem_rgba32(p,w0); unsigned q=(dest+pixel*2+2u)&2047u; if(odd) q^=4; tmem_rgba32(q,w1); }
            }
            for(;pixel<width;++pixel) {
                unsigned qword=pixel/2;
                bool odd=dxt && (((uint64_t)qword*dxt)>>11)&1;
                unsigned p=(dest+pixel*2)&2047;
                if(odd) p^=4;
                tmem_rgba32(p,texel_word(from+pixel*4,src,delta));
            }
        } else {
            uint32_t delta=0; const uint8_t* src=source_bytes(from,bytes,&delta);
            if(!src) psr_prof.texload_slow_bytes+=bytes;
            int eager;
            if(lazy_block(dest,from,bytes,dxt,src,delta,&eager)) { ++stats->textures; return; }
            block_to_tmem(dest,from,bytes,dxt,src,delta);
            if(eager>=0) lazy_written_add((unsigned)eager);
        }
        ++stats->textures; if(tmem_dirty) content_changed();
        return;
    }

    /* A LoadTile repeating one already done in this task (same command, image
     * and tile), with no TMEM page it covers changed since, writes the same
     * bytes again: the rain-view arena floor reloads two tiles 24 and 96
     * times per task (~200 KB, most of tmem_run). Within a task the image is
     * taken as unchanged, as the RDP would read it at its own time anyway. */
    /* PS2BENCH_NOMEMO (bench): every LoadTile written, for comparisons. */
    static int memo_off=-1; if(memo_off<0) memo_off=getenv("PS2BENCH_NOMEMO")!=NULL;
    const bool memo_ok=s.image_size!=3u&&!memo_off;
    unsigned memo_slot=0;
    if(memo_ok) {
        memo_slot=(((w0^w1^s.image)*0x9E3779B1u)>>28)&(TILE_MEMO-1u);
        const TileMemo* m=&tile_memo[memo_slot];
        if(m->task==execute_counter&&m->w0==w0&&m->w1==w1&&m->image==s.image&&m->image_size==s.image_size&&
           m->image_width==s.image_width&&m->tmem==t->tmem&&m->line==t->line&&
           tile_pages_since(t->tmem*8u,t->line*8u,height,(width*bpp+7)/8,m->stamp)) {
            ++stats->textures; ++psr_prof.tile_memo_hits;
            return;
        }
    }
    for(unsigned row=0;row<height;++row) {
        uint32_t from=s.image+((y+row)*s.image_width+x)*bpp/8;
        unsigned bytes=(width*bpp+7)/8;
        unsigned dest=t->tmem*8+row*t->line*8;
        if(!range(from,s.image_size==3?width*4u:bytes)) return;
        if(s.image_size==3) {
            if(!row) ++psr_prof.texload_rgba32;
            uint32_t delta=0; const uint8_t* src=source_bytes(from,width*4u,&delta);
            if(from&3u) src=NULL;
            psr_prof.texload_rgba32_bytes+=width*4u; if(!src) psr_prof.texload_slow_bytes+=width*4u;
            unsigned col=0;
            for(;col+1u<width;col+=2u) {
                unsigned p=(dest+col*2)&2047;
                if(row&1) p^=4;
                const uint32_t w0=texel_word(from+col*4,src,delta),w1=texel_word(from+col*4+4u,src,delta);
                if(!(p&3u)) tmem_rgba32_pair(p,w0,w1);
                else { tmem_rgba32(p,w0); unsigned q=(dest+col*2+2u)&2047u; if(row&1) q^=4; tmem_rgba32(q,w1); }
            }
            for(;col<width;++col) {
                unsigned p=(dest+col*2)&2047;
                if(row&1) p^=4;
                tmem_rgba32(p,texel_word(from+col*4,src,delta));
            }
        } else {
            uint32_t delta=0; const uint8_t* src=source_bytes(from,bytes,&delta);
            if(!src) psr_prof.texload_slow_bytes+=bytes;
            unsigned b=0;
            if(src&&!(from&3u)&&bytes>=8u) { b=bytes&~7u; tmem_run(dest,from,b/8u,(row&1)!=0,src,delta); }
            for(;b<bytes;b+=8) {
                unsigned count=bytes-b; if(count>8) count=8;
                tmem_chunk((dest+b)&4095u,from+b,count,(row&1)!=0,src,delta);
            }
        }
    }
    ++stats->textures; if(tmem_dirty) content_changed();
    if(memo_ok) {
        TileMemo* m=&tile_memo[memo_slot];
        m->task=execute_counter; m->w0=w0; m->w1=w1; m->image=s.image; m->image_size=s.image_size;
        m->image_width=s.image_width; m->tmem=t->tmem; m->line=t->line; m->stamp=content_serial_counter;
    }
}
static void other(uint32_t* value,uint32_t w0,uint32_t w1) {
    unsigned len=(w0&255)+1,encoded=(w0>>8)&255;
    if(len>32||encoded+len>32) { ++stats->errors; return; }
    unsigned shift=32-encoded-len;
    uint32_t mask=len==32?~0u:((1u<<len)-1)<<shift;
    *value=(*value&~mask)|(w1&mask);
}
static unsigned command_class(unsigned op) {
    switch(op) {
    case 0x01: return PSR_CMD_VTX;
    case 0x05: case 0x06: case 0x07: return PSR_CMD_TRI;
    case 0xda: case 0xd8: return PSR_CMD_MATRIX;
    case 0xde: case 0xdf: return PSR_CMD_DL;
    case 0xf3: case 0xf4: return PSR_CMD_TEXLOAD;
    case 0xf0: return PSR_CMD_TLUT;
    case 0xf5: case 0xf2: case 0xfd: case 0xd7: return PSR_CMD_TEXSTATE;
    case 0xe4: case 0xe5: case 0xf6: return PSR_CMD_RECT;
    case 0xff: case 0xfe: case 0xed: return PSR_CMD_TARGET;
    case 0xd9: case 0xe1: case 0xe2: case 0xe3: case 0xef: case 0xee: case 0xdb: case 0xdc:
    case 0xf7: case 0xf8: case 0xf9: case 0xfa: case 0xfb: case 0xfc: return PSR_CMD_STATE;
    case 0x03: case 0x04: return PSR_CMD_CULL;
    default: return PSR_CMD_OTHER;
    }
}
/* Which color images are the screen. A task presents the image it ends on;
 * an image it draws earlier and leaves is one the game samples later. An
 * address that has ended DISPLAY_LEARN_TASKS tasks also stays the screen, for
 * tasks that draw it and then finish on an image of their own. */
enum { DISPLAY_SLOTS=4, DISPLAY_LEARN_TASKS=24, COLOR_IMAGE_SCAN=64 };
static struct { uint32_t address; unsigned count; } display_seen[DISPLAY_SLOTS];
static uint32_t task_display; /* 0: unknown, fall back to the widths */
static uint32_t scan_word(const uint8_t* r,uint32_t a);
static void note_display_address(uint32_t address) {
    unsigned weakest=0;
    for(unsigned i=0;i<DISPLAY_SLOTS;++i) {
        if(display_seen[i].address==address) { if(display_seen[i].count<100000u) ++display_seen[i].count; return; }
        if(display_seen[i].count<display_seen[weakest].count) weakest=i;
    }
    display_seen[weakest].address=address; display_seen[weakest].count=1;
}
static bool display_learned(uint32_t address) {
    for(unsigned i=0;i<DISPLAY_SLOTS;++i)
        if(display_seen[i].address==address&&display_seen[i].count>=DISPLAY_LEARN_TASKS) return true;
    return false;
}
/* The G_SETCOLORIMAGE targets of a display list in order, following G_DL and
 * segment 6 the way the interpreter does. -1 when the list cannot be walked
 * or has more images than `max`. */
static int scan_color_images(const uint8_t* r,const uint32_t task[16],uint32_t* addresses,unsigned* widths,unsigned max) {
    uint32_t segments[16]={0},stack[32];
    uint32_t depth_image=UINT32_MAX;
    unsigned depth=0,count=0;
    uint32_t pc=task[12]&0x1fffffffu;
    for(unsigned n=0;n<200000u;++n) {
        if(pc>0x800000u-8u||(pc&3u)) return -1;
        const uint32_t w0=scan_word(r,pc),w1=scan_word(r,pc+4);
        pc+=8;
        switch(w0>>24) {
        case 0xdb:
            if(((w0>>16)&255)==6) segments[((w0&65535)/4)&15]=w1&0x1fffffffu;
            break;
        case 0xde: {
            const uint32_t target=(w1&0x80000000u)?(w1&0x1fffffffu):((segments[(w1>>24)&15]+(w1&0xffffffu))&0x1fffffffu);
            if(((w0>>16)&255)==0) { if(depth==32u) return -1; stack[depth++]=pc; }
            pc=target;
            break;
        }
        case 0xdf:
            if(!depth) return (int)count;
            pc=stack[--depth];
            break;
        case 0xe4: case 0xe5:
            pc+=16;
            break;
        case 0xfe:
            depth_image=(w1&0x80000000u)?(w1&0x1fffffffu):((segments[(w1>>24)&15]+(w1&0xffffffu))&0x1fffffffu);
            break;
        case 0xff: {
            const uint32_t address=(w1&0x80000000u)?(w1&0x1fffffffu):((segments[(w1>>24)&15]+(w1&0xffffffu))&0x1fffffffu);
            /* The RDP clears depth via SetColorImage on the Z buffer: not a
             * composed colour image. */
            if(address==depth_image) break;
            /* Stadium 2 sets the same image again before many draws. */
            if(count&&addresses[count-1]==address&&widths[count-1]==(w0&4095u)+1u) break;
            if(count==max) return -1;
            addresses[count]=address;
            widths[count++]=(w0&4095u)+1u;
            break;
        }
        default:
            break;
        }
    }
    return -1;
}
static uint32_t guard_band(const uint8_t* r,const PsrGuardImage* m,unsigned k) {
    const uint32_t row=m->width*m->bpp,a=(m->base+k*8u*row)&~3u;
    uint32_t e=m->base+((k+1u)*8u<m->rows?(k+1u)*8u:m->rows)*row;
    if(e>0x800000u) e=0x800000u;
    uint32_t h=2166136261u;
    for(uint32_t p=a;p+4u<=e;p+=16u) h=(h^*(const uint32_t*)(r+p))*16777619u;
    return h;
}
static inline uint32_t guard_mix(uint32_t h) {
    h^=h>>16; h*=0x7feb352du; h^=h>>15; h*=0x846ca68bu; h^=h>>16; return h;
}
static inline void guard_bloom_set(uint32_t* bits,uint32_t h) {
    bits[(h&4095u)>>5]|=1u<<(h&31u); h>>=12; bits[(h&4095u)>>5]|=1u<<(h&31u);
}
static inline bool guard_bloom_has(const uint32_t* bits,uint32_t h) {
    if(!(bits[(h&4095u)>>5]&(1u<<(h&31u)))) return false;
    h>>=12; return (bits[(h&4095u)>>5]&(1u<<(h&31u)))!=0;
}
static inline uint32_t guard_cmd_hash(uint32_t pc,uint32_t w0,uint32_t w1) { return guard_mix(pc^guard_mix(w0^guard_mix(w1))); }
static void guard_bloom_add(PsrTaskGuard* g,uint32_t pc,uint32_t w0,uint32_t w1) {
    guard_bloom_set(g->call_pc,guard_mix(pc)); guard_bloom_set(g->call_cmd,guard_cmd_hash(pc,w0,w1));
}
void psr_gfx_task_guard(const uint8_t* r,const uint32_t task[16],PsrTaskGuard* g) {
    uint32_t segments[16]={0},stack[32],rows[PSR_GUARD_IMAGES]={0};
    bool own[PSR_GUARD_IMAGES]={false}; /* rows came from the image's own scissor */
    uint32_t depth_image=UINT32_MAX;
    unsigned depth=0,current=PSR_GUARD_IMAGES,scissor_rows=0;
    uint32_t pc=task[12]&0x1fffffffu;
    g->images=0; g->calls=0; g->odd=0;
    memset(g->call_pc,0,sizeof(g->call_pc)); memset(g->call_cmd,0,sizeof(g->call_cmd));
    for(unsigned n=0;n<200000u;++n) {
        if(pc>0x800000u-8u||(pc&3u)) { g->images=0; return; }
        const uint32_t w0=scan_word(r,pc),w1=scan_word(r,pc+4);
        {   /* psr_gfx_execute's commands: 00-07, C0, D7-FF but DD. */
            const unsigned op=w0>>24;
            if(!(op<=7u||op==0xc0u||(op>=0xd7u&&op!=0xddu))&&g->odd<PSR_GUARD_ODD)
                g->odd_cmd[g->odd++]=(PsrGuardCmd){pc,w0,w1};
        }
        pc+=8;
        const uint32_t address=(w1&0x80000000u)?(w1&0x1fffffffu):((segments[(w1>>24)&15]+(w1&0xffffffu))&0x1fffffffu);
        switch(w0>>24) {
        case 0xdb: if(((w0>>16)&255)==6) segments[((w0&65535)/4)&15]=w1&0x1fffffffu; break;
        case 0xde:
            if(((w0>>16)&255)==0) { if(depth==32u) { g->images=0; return; } stack[depth++]=pc; }
            pc=address;
            if(pc<=0x800000u-8u&&!(pc&3u)) { guard_bloom_add(g,pc,scan_word(r,pc),scan_word(r,pc+4)); ++g->calls; }
            break;
        case 0xdf: if(!depth) n=200000u; else pc=stack[--depth]; break;
        case 0xe4: case 0xe5: pc+=16; break;
        case 0xfe: depth_image=address; break;
        case 0xed:
            scissor_rows=((w1&4095u)+3u)/4u;
            if(current<g->images) {
                if(!own[current]) { own[current]=true; rows[current]=0; }
                if(scissor_rows>rows[current]) rows[current]=scissor_rows;
            }
            break;
        case 0xff: {
            const unsigned width=(w0&4095u)+1u,size=(w0>>19)&3u;
            current=PSR_GUARD_IMAGES;
            if(address==depth_image||width>1024u||(size!=2u&&size!=3u)||psr_gfx_is_display_address(address,width)) break;
            for(unsigned i=0;i<g->images;++i) if(g->image[i].base==address&&g->image[i].width==width) current=i;
            if(current==PSR_GUARD_IMAGES&&g->images<PSR_GUARD_IMAGES) {
                current=g->images++;
                g->image[current].base=address; g->image[current].width=width; g->image[current].bpp=size==3u?4u:2u;
                rows[current]=0; own[current]=false;
            }
            if(current<g->images&&!own[current]&&scissor_rows>rows[current]) rows[current]=scissor_rows;
            break;
        }
        default: break;
        }
    }
    for(unsigned i=0;i<g->images;++i) {
        PsrGuardImage* m=&g->image[i];
        const unsigned h=rows[i]?(rows[i]>8u*PSR_GUARD_BANDS?8u*PSR_GUARD_BANDS:rows[i]):64u;
        m->rows=(uint16_t)h;
        m->bands=(uint8_t)((h+7u)/8u);
        if(m->base>=0x800000u) m->bands=0;
        for(unsigned k=0;k<m->bands;++k) m->band[k]=guard_band(r,m,k);
    }
}
int psr_gfx_guard_seen(const PsrTaskGuard* g,uint32_t pc,uint32_t w0,uint32_t w1,uint32_t* then_w0,uint32_t* then_w1) {
    if(!g) return 0;
    *then_w0=*then_w1=0;
    for(unsigned i=0;i<g->odd;++i) if(g->odd_cmd[i].pc==pc) {
        *then_w0=g->odd_cmd[i].w0; *then_w1=g->odd_cmd[i].w1;
        return g->odd_cmd[i].w0==w0&&g->odd_cmd[i].w1==w1?2:1;
    }
    if(!guard_bloom_has(g->call_pc,guard_mix(pc))) return 0;
    return guard_bloom_has(g->call_cmd,guard_cmd_hash(pc,w0,w1))?2:1;
}
bool psr_gfx_guard_intact(const uint8_t* r,const PsrTaskGuard* g,uint32_t base,unsigned y0,unsigned y1) {
    if(!g) return true;
    for(unsigned i=0;i<g->images;++i) {
        const PsrGuardImage* m=&g->image[i];
        if(m->base!=base) continue;
        for(unsigned k=y0/8u;k<m->bands&&k*8u<y1;++k) if(m->band[k]!=guard_band(r,m,k)) return false;
    }
    return true;
}
void psr_gfx_guard_refresh(const uint8_t* r,PsrTaskGuard* g,uint32_t lo,uint32_t hi) {
    if(!g) return;
    for(unsigned i=0;i<g->images;++i) {
        PsrGuardImage* m=&g->image[i];
        const uint32_t row=m->width*m->bpp;
        for(unsigned k=0;k<m->bands;++k) {
            const uint32_t a=m->base+k*8u*row,e=m->base+((k+1u)*8u<m->rows?(k+1u)*8u:m->rows)*row;
            if(a<hi&&lo<e) m->band[k]=guard_band(r,m,k);
        }
    }
}
/* Ranges closer than this are merged: fewer, slightly wider ranges. */
enum { RANGE_SLACK=1024u };
static bool ranges_with_code; /* psr_gfx_task_ranges_code */
static void range_add(PsrTaskRanges* t,uint32_t lo,uint32_t hi) {
    if(t->all) return;
    if(hi>0x800000u) hi=0x800000u;
    if(lo>=hi) return;
    for(unsigned i=0;i<t->n;++i)
        if(lo<=t->hi[i]+RANGE_SLACK&&t->lo[i]<=hi+RANGE_SLACK) {
            if(lo<t->lo[i]) t->lo[i]=lo;
            if(hi>t->hi[i]) t->hi[i]=hi;
            return;
        }
    if(t->n<PSR_TASK_RANGES) { t->lo[t->n]=lo; t->hi[t->n]=hi; ++t->n; return; }
    /* Full: widen the range that grows least. */
    unsigned best=0; uint32_t grow=UINT32_MAX;
    for(unsigned i=0;i<t->n;++i) {
        const uint32_t g=(lo<t->lo[i]?t->lo[i]-lo:0u)+(hi>t->hi[i]?hi-t->hi[i]:0u);
        if(g<grow) { grow=g; best=i; }
    }
    if(lo<t->lo[best]) t->lo[best]=lo;
    if(hi>t->hi[best]) t->hi[best]=hi;
}
void psr_gfx_task_ranges_code(const uint8_t* r,const uint32_t task[16],PsrTaskRanges* t) {
    ranges_with_code=true;
    psr_gfx_task_ranges(r,task,t);
    ranges_with_code=false;
}
bool psr_task_ranges_overlap(const PsrTaskRanges* t,uint32_t lo,uint32_t hi) {
    if(t->all) return true;
    for(unsigned i=0;i<t->n;++i) if(lo<t->hi[i]&&t->lo[i]<hi) return true;
    return false;
}
/* Walks the list like the interpreter: G_DL (call and branch), segment 6
 * words, G_BRANCH_Z targets as further entry points, texture rectangles with
 * their two extra words. Generous where it guesses: a load counts whole rows
 * of its image, an image every row of its scissor (240/480 when none). */
void psr_gfx_task_ranges(const uint8_t* r,const uint32_t task[16],PsrTaskRanges* t) {
    uint32_t segments[16]={0},stack[32],entries[8],half=0;
    unsigned nentries=1,steps=0,segments_set=1u;
    entries[0]=task[12]&0x1fffffffu;
    t->all=false; t->n=0;
    uint32_t image=0,image_width=1,image_size=0,ci=0,ci_width=0,ci_size=2,zi=0,rows=0,scissor_rows=0;
    bool have_ci=false;
#define SEG(w) (((w)&0x80000000u)?((w)&0x1fffffffu):((segments[((w)>>24)&15]+((w)&0xffffffu))&0x1fffffffu))
#define FLUSH_CI() do { if(have_ci) { const uint32_t h=rows?rows:(ci_width>320u?480u:240u),row=(ci_width<<ci_size)>>1; \
        range_add(t,ci,ci+h*row); if(zi) range_add(t,zi,zi+h*ci_width*2u); } } while(0)
    for(unsigned e=0;e<nentries;++e) {
        uint32_t pc=entries[e];
        unsigned depth=0;
        for(;;) {
            if(++steps>400000u||pc>0x800000u-8u||(pc&3u)) { t->all=true; return; }
            const uint32_t w0=scan_word(r,pc),w1=scan_word(r,pc+4);
            pc+=8;
            if(ranges_with_code) range_add(t,pc-8u,pc);
            const uint32_t address=SEG(w1);
            /* A segment this list never set: the interpreter would use the
             * previous list's, which the scan cannot know. */
            if(!(w1&0x80000000u)&&((w1>>24)&15u)&&!(segments_set>>((w1>>24)&15u)&1u)&&(w0>>24)!=0xdb&&(w0>>24)!=0xe1&&
               ((w0>>24)==0x01||(w0>>24)==0xda||(w0>>24)==0xdc||(w0>>24)==0xde||(w0>>24)==0xfd||(w0>>24)==0xfe||(w0>>24)==0xff)) { t->all=true; return; }
            bool end=false;
            switch(w0>>24) {
            case 0x01: { const unsigned n=(w0>>12)&255; range_add(t,address,address+n*16u); break; }
            case 0x04:
                if(nentries==8u) { t->all=true; return; }
                entries[nentries++]=SEG(half); break;
            case 0xda: range_add(t,address,address+64u); break;
            case 0xdc: range_add(t,address,address+256u); break;
            case 0xdb: if(((w0>>16)&255)==6) { segments[((w0&65535)/4)&15]=w1&0x1fffffffu; segments_set|=1u<<(((w0&65535)/4)&15); } break;
            case 0xde:
                if(((w0>>16)&255)==0) { if(depth==32u) { t->all=true; return; } stack[depth++]=pc; }
                pc=address; break;
            case 0xdf: if(depth) pc=stack[--depth]; else end=true; break;
            case 0xe1: half=w1; break;
            case 0xe4: case 0xe5: pc+=16; break;
            case 0xed:
                scissor_rows=((w1&4095u)+3u)/4u;
                if(scissor_rows>rows) rows=scissor_rows;
                break;
            case 0xf0: {
                const uint32_t start=((w0>>12)&4095u)/4u,n=((w1>>14)&1023u)+1u;
                range_add(t,image+start*2u,image+(start+n)*2u); break;
            }
            case 0xf3: case 0xf4: {
                const uint32_t x=((w0>>12)&4095u)>>2,y=(w0&4095u)>>2,row=(image_width<<image_size)>>1;
                if((w0>>24)==0xf3) {
                    const uint32_t n=((w1>>12)&4095u)+1u;
                    range_add(t,image+((x<<image_size)>>1),image+(((x+n)<<image_size)>>1)+8u);
                } else {
                    const uint32_t y1=((w1&4095u)>>2)+1u;
                    range_add(t,image+y*row,image+(y1>y?y1:y+1u)*row+8u);
                }
                break;
            }
            case 0xfd: image=address; image_width=(w0&4095u)+1u; image_size=(w0>>19)&3u; break;
            case 0xfe: zi=address; break;
            case 0xff:
                if((w0&4095u)+1u>1024u) { if(depth) pc=stack[--depth]; else end=true; break; }
                FLUSH_CI();
                have_ci=true; ci=address; ci_width=(w0&4095u)+1u; ci_size=(w0>>19)&3u; rows=scissor_rows;
                break;
            default: break;
            }
            if(end) break;
        }
    }
    FLUSH_CI();
#undef FLUSH_CI
#undef SEG
}
bool psr_gfx_is_display_address(uint32_t address,unsigned width) {
    if(width!=320u&&width!=640u) return false;
    address&=0x1fffffffu;
    if(!task_display) return true;
    return address==task_display||display_learned(address);
}

/* Selected opaque, complete HD backgrounds. Validate every
 * command before allocating or mutating interpreter state. Until the atlas
 * is ready, or if allocation fails, the original list is interpreted. */
static bool full_hd_background(uint32_t pc,uint32_t source_word) {
    if(s.d.width!=640u || s.color_size!=2u || !psr_gfx_is_display_address(s.d.ci,s.d.width) ||
       s.d.other_l!=0x0f0a4000u || ((s.d.other_h>>20)&3u)!=0u ||
       s.d.combine_h!=0xffffffu || s.d.combine_l!=0xfffcf87cu ||
       s.scissor[0]!=0.0f || s.scissor[1]!=0.0f || s.scissor[2]!=640.0f || s.scissor[3]!=480.0f) return false;
    const uint32_t base=phys(source_word);
    if(base>0x800000u-300u*512u || pc>0x800000u-PSR_BG_RUN_BYTES) return false;
    const uint32_t tag=psr_gpu_background_tag(base);
    if(!(tag&0x80000000u) || !psr_bg_supported(tag) || (tag&0xfffu)!=0u) return false;
    uint32_t delta;
    const uint8_t* bytes=source_bytes(pc,PSR_BG_RUN_BYTES,&delta);
    if(!bytes || !psr_bg_match(bytes+pc-delta)) return false;
    select_target();
    if(!psr_gpu_background_begin(tag)) return false;
    /* The 300 loads overwrite the same 512 TMEM bytes. Keep the final load,
     * tiles, image and ring position for anything the following list reads. */
    s.image=base+299u*512u; s.image_width=1u; s.image_size=2u;
    s.d.tiles[7]=(PsrTile){.size=2,.cms=2,.cmt=2};
    s.d.tiles[0]=(PsrTile){.size=2,.line=4,.cms=2,.cmt=2,.lrs=60,.lrt=60};
    s.d.load_next+=299u;
    load(0xf3000000u,0x070ff200u,true);
    rect(0xe4a00780u,0u,0u,0x04000400u,true,false);
    psr_gpu_background_end();
    static unsigned logged;
    if(logged++<12u) psr_log("GFX background fused: id=%u tiles=300 triangles=2 commands_saved=2999",(unsigned)((tag>>12)&0xfffu));
    return true;
}

/* The same run at 1:1 on a 320x240 screen: a picture the game decoded into
 * RDRAM (the minigame menus' JPEG backgrounds), 300 blocks in 16-pixel steps.
 * Drawn as one rectangle from a texture built from those blocks; TMEM, tiles
 * and the load ring end as after the 300 loads. */
bool psr_gfx_rdram_background_off;   /* host switch (main_3ds.c: fondo-rdram-off.txt) */
static bool rdram_background(uint32_t pc,uint32_t source_word) {
    if(psr_gfx_rdram_background_off || s.d.width!=320u || s.color_size!=2u || !psr_gfx_is_display_address(s.d.ci,s.d.width) ||
       s.d.other_l!=0x0f0a4000u || ((s.d.other_h>>20)&3u)!=0u ||
       s.d.combine_h!=0xffffffu || s.d.combine_l!=0xfffcf87cu ||
       s.scissor[0]!=0.0f || s.scissor[1]!=0.0f || s.scissor[2]!=320.0f || s.scissor[3]!=240.0f) return false;
    const uint32_t base=phys(source_word);
    if(base>0x800000u-300u*512u || pc>0x800000u-PSR_BG_RUN_BYTES) return false;
    uint32_t delta;
    const uint8_t* bytes=source_bytes(pc,PSR_BG_RUN_BYTES,&delta);
    if(!bytes || !psr_bg_match_scaled(bytes+pc-delta,64u,0x04000400u)) return false;
    select_target();
    if(!psr_gpu_rdram_background_begin(base)) return false;
    s.image=base+299u*512u; s.image_width=1u; s.image_size=2u;
    s.d.tiles[7]=(PsrTile){.size=2,.cms=2,.cmt=2};
    s.d.tiles[0]=(PsrTile){.size=2,.line=4,.cms=2,.cmt=2,.lrs=60,.lrt=60};
    s.d.load_next+=299u;
    load(0xf3000000u,0x070ff200u,true);
    rect(0xe45003c0u,0u,0u,0x04000400u,true,false);
    psr_gpu_background_end();
    static unsigned logged;
    if(logged++<12u) psr_log("GFX RDRAM background fused: %08lX tiles=300 triangles=2",(unsigned long)base);
    return true;
}

/* Host hook (main_3ds.c): the first command of a task that is not GBI -- a
 * display list overwritten with other data. Called once per task. */
void psr_gfx_on_garbage(const uint8_t* ram,const uint32_t task[16],uint32_t pc,uint32_t w0,uint32_t w1) __attribute__((weak));
static const uint32_t* garbage_task; static bool garbage_seen;
static uint32_t state_counter; /* PsrDrawState.state_serial: never restarts */
bool psr_gfx_execute(uint8_t* r,const uint32_t task[16],PsrGfxStats* result) {
    garbage_task=task; garbage_seen=false; ++execute_counter;
    psr_phase=PSR_PH_SETUP;
    const uint64_t execute_started=svcGetSystemTick();
    frame_vertices=0;
    memset(&psr_prof,0,sizeof(psr_prof));
    psr_prof_sample=false;
    ram=r; stats=result; bad=false; wide_scene=false;
    memset(&cut,0,sizeof cut); cmd_pc=task[12]&0x1fffffff; cmd_w0=cmd_w1=0;
#if PSR_ENABLE_MASK_DIAG
    ++mask_diag_task;mask_diag_in_task=0;
#endif
    {
        uint32_t addresses[COLOR_IMAGE_SCAN]; unsigned widths[COLOR_IMAGE_SCAN];
        const int images=scan_color_images(r,task,addresses,widths,COLOR_IMAGE_SCAN);
        task_display=(images>0&&(widths[images-1]==320u||widths[images-1]==640u))?addresses[images-1]:0;
    }
    /* Setup split for the perf line: 3.9 ms in rain on the console, 0.04 in
     * the PC bench. */
    const uint64_t setup_scanned=svcGetSystemTick();
    uint64_t setup_synced;
    {
        /* TMEM and the palette are RDP memory: they persist across tasks. */
        psr_gfx_tmem_sync();
        setup_synced=svcGetSystemTick();
        static uint8_t saved_tmem[sizeof(s.d.tmem)];
        static uint16_t saved_palette[sizeof(s.d.palette)/sizeof(s.d.palette[0])];
        static uint32_t saved_pages[sizeof(s.d.tmem_page_serial)/sizeof(s.d.tmem_page_serial[0])];
        const uint32_t saved_serial=s.d.content_serial,saved_palette_serial=s.d.palette_serial;
        memcpy(saved_tmem,s.d.tmem,sizeof(saved_tmem));
        memcpy(saved_palette,s.d.palette,sizeof(saved_palette));
        memcpy(saved_pages,s.d.tmem_page_serial,sizeof(saved_pages));
        memset(&s,0,sizeof(s));
        memcpy(s.d.tmem,saved_tmem,sizeof(saved_tmem));
        memcpy(s.d.palette,saved_palette,sizeof(saved_palette));
        memcpy(s.d.tmem_page_serial,saved_pages,sizeof(saved_pages));
        s.d.content_serial=saved_serial; s.d.palette_serial=saved_palette_serial;
        if(!saved_serial) content_changed();
    }
    s.d.state_serial=++state_counter;
    t_vertex=0;
    if(glyph_drawn) { ++glyph_gen; glyph_drawn=false; }
#if PSR_INTERP60
    camera_open=false; current_camera=0;
    memset(reproj_known,0,sizeof(reproj_known));
    load_xforms=0;
#endif
    s.d.width=320; s.d.zi=~0u; s.d.primitive=s.d.environment=~0u;
    s.texscale[0]=s.texscale[1]=1; s.scale[0]=s.trans[0]=160; s.scale[1]=s.trans[1]=120;
    s.scissor[2]=320; s.scissor[3]=240; s.d.geometry=0;
    for(unsigned k=0;k<3;++k) s.lights[0][k]=1;
    identity(s.projection); identity(s.model[0]); identity(s.combined);
    uint32_t pc=task[12]&0x1fffffff;
    if(task[13] && !range(pc,task[13])) return false;
    bool done=false;
    /* Perf frames time every command: one in 16 aliased with the display
     * lists' repeating patterns and left ~13 of 35 ms unattributed in rain. */
    const bool time_all=psr_gpu_perf_due();
    prof_all=time_all;
    uint64_t service_ticks=0;
    const uint64_t setup_ticks=svcGetSystemTick()-execute_started;
    while(!done&&!bad && stats->commands<200000) {
        if(!range(pc,8)) break;
        uint32_t w0=rwu(pc),w1=rwu(pc+4); cmd_pc=pc; cmd_w0=w0; cmd_w1=w1; pc+=8; ++stats->commands;
        /* A re-projected frame's own picture is due a refresh after its
         * in-between one, while this (next) task is still interpreted. */
        if(!(stats->commands&63u)) {
            const uint64_t service_started=time_all?svcGetSystemTick():0;
            psr_gpu_service();
            if(time_all) service_ticks+=svcGetSystemTick()-service_started;
        }
        unsigned op=w0>>24;
        const unsigned cmd_class=command_class(op);
        if(cmd_class!=PSR_CMD_VTX&&cmd_class!=PSR_CMD_TRI&&cmd_class!=PSR_CMD_MATRIX&&cmd_class!=PSR_CMD_DL&&op)
            s.d.state_serial=++state_counter;
        ++psr_prof.cmd_count[cmd_class];
        psr_phase=(uint8_t)(PSR_PH_CMD0+cmd_class);
        PsrProfMark cmd_mark={0,0};
        const bool cmd_timed=time_all||!(stats->commands&15u);
        if(cmd_timed) { ++psr_prof.cmd_sampled[cmd_class]; cmd_mark=psr_prof_mark(); }
        switch(op) {
        case 0x00: case 0xe0: case 0xe6: case 0xe7: case 0xe8: case 0xe9: case 0xf1: break;
        case 0x01: { unsigned n=(w0>>12)&255,end=(w0>>1)&127; vertex(phys(w1),n,end>=n?end-n:33); break; }
        case 0x02: {
            unsigned i=(w0>>1)&32767,where=(w0>>16)&255;
            if(i>=32) { ++stats->errors; break; }
            if(where==0x10) rgba(s.vertices[i].color,w1);
            else if(where==0x14) { s.vertices[i].uv[0]=(int16_t)(w1>>16)/32.0f; s.vertices[i].uv[1]=(int16_t)w1/32.0f; }
            else if(where==0x18 && s.scale[0] && s.scale[1]) {
                float w=s.vertices[i].p[3];
                s.vertices[i].p[0]=((int16_t)(w1>>16)/4.0f-s.trans[0])*w/s.scale[0];
                s.vertices[i].p[1]=(s.trans[1]-(int16_t)w1/4.0f)*w/s.scale[1];
            } else if(where==0x1c && s.scale[2]) s.vertices[i].p[2]=(w1/65536.0f-s.trans[2])*s.vertices[i].p[3]/s.scale[2];
            else ++stats->unknown;
            break;
        }
        case 0x03: break; /* Conservative cull-DL: retain geometry for clipping. */
        case 0x04: {
            unsigned i=(w0&4095)/2;
            if(i<32 && s.valid[i] && s.vertices[i].p[3]!=0 &&
                s.vertices[i].p[2]/s.vertices[i].p[3]*s.scale[2]+s.trans[2] <= (int32_t)w1) pc=phys(s.half);
            break;
        }
        case 0x05: triangle(w0); break;
#ifdef PS2_NATIVE_BATTLE
        case 0xc0:
            if(w0==PS2_NATIVE_COMMAND)psr_native_battle_draw(w1&0x1fffffff);
            else if((w0&0xffff0000u)==PS2_NATIVE_SOURCE_COMMAND)psr_native_source_draw(w1&0x1fffffff,w0&65535u);
            else ++stats->unknown;
            break;
#endif
        case 0x06: case 0x07: triangle(w0); triangle(w1); break;
        case 0xd7: s.d.texture=(w0&255)!=0; s.d.tile=(w0>>8)&7; s.texscale[0]=(w1>>16)/65536.0f; s.texscale[1]=(w1&65535)/65536.0f; break;
        case 0xd8: { unsigned n=w1/64; s.sp=n>s.sp?0:s.sp-n; mul(s.combined,s.model[s.sp],s.projection); break; }
        case 0xd9: s.d.geometry=(s.d.geometry&(w0&0xffffff))|w1; break;
        case 0xda: matrix(phys(w1),w0&255); break;
        case 0xdb: {
            unsigned index=(w0>>16)&255,offset=w0&65535;
            if(index==6) s.segments[(offset/4)&15]=w1&0x1fffffff;
            else if(index==2) s.nlights=(w1/24)<8?w1/24:7;
            /* G_MW_FOG: gSPFogFactor(multiplier, offset). */
            else if(index==8) { s.fog_mult=(int16_t)(w1>>16); s.fog_offset=(int16_t)(w1&0xffff); }
            else if(index!=0x0e && index!=8 && index!=4) ++stats->unknown;
            break;
        }
        case 0xdc: {
            uint32_t a=phys(w1); unsigned index=w0&255,offset=((w0>>8)&255)*8;
            if(index==8) for(unsigned k=0;k<3;++k) { s.scale[k]=(int16_t)rh(a+k*2)/4.0f; s.trans[k]=(int16_t)rh(a+8+k*2)/4.0f; }
            else if(index==10 && offset<48) {
                const unsigned l=offset/24;
                for(unsigned k=0;k<3;++k) s.lookat[l][k]=(int8_t)rb(a+8+k)/127.0f;
                s.lookat_set=true;
            }
            else if(index==10 && offset>=48) {
                unsigned l=(offset-48)/24;
                if(l<8) for(unsigned k=0;k<3;++k) { s.lights[l][k]=rb(a+k)/255.0f; s.directions[l][k]=(int8_t)rb(a+8+k)/127.0f; }
            }
            break;
        }
        case 0xde:
            if(((w0>>16)&255)==0) { if(s.depth==32) { cut_at(PSR_CUT_LIST_DEPTH,phys(w1),0); break; } s.stack[s.depth++]=pc; }
            pc=phys(w1); break;
        case 0xdf: if(s.depth) pc=s.stack[--s.depth]; else done=true; break;
        case 0xe1: s.half=w1; break;
        case 0xe2: other(&s.d.other_l,w0,w1); break;
        case 0xe3: other(&s.d.other_h,w0,w1); break;
        case 0xe4: case 0xe5: {
            if(!range(pc,16)) break;
            uint32_t a=rw(pc),b=rw(pc+8);
            if((a>>24)!=0xe1||(b>>24)!=0xf1) { ++stats->errors; break; }
            rect(w0,w1,rw(pc+4),rw(pc+12),true,op==0xe5); pc+=16; stats->commands+=2; break;
        }
        case 0xed: s.scissor[0]=((w0>>12)&4095)/4.0f; s.scissor[1]=(w0&4095)/4.0f;
            s.scissor[2]=((w1>>12)&4095)/4.0f; s.scissor[3]=(w1&4095)/4.0f;
            tall_bottom(s.d.ci,s.scissor[3],true); break;
        case 0xee: s.d.prim_depth=(w1>>16)/32767.0f*2-1; break;
        case 0xef: s.d.other_h=w0&0xffffff; s.d.other_l=w1; break;
        case 0xf0: {
            psr_gfx_tmem_sync();
            unsigned tile=(w1>>24)&7,n=((w1>>14)&1023)+1,base=(s.d.tiles[tile].tmem-256)&255;
            unsigned start=((w0>>12)&4095)/4;
            psr_gpu_sync_range(ram,s.image+start*2u,(n<256u?n:256u)*2u);
            bool palette_changed=false;
            for(unsigned i=0;i<n&&i<256;++i) {
                const uint16_t entry=rh(s.image+(start+i)*2);
                if(s.d.palette[(base+i)&255]!=entry) { s.d.palette[(base+i)&255]=entry; palette_changed=true; }
            }
            ++stats->textures;
            if(palette_changed) { s.d.palette_serial=content_serial_counter+1u; content_changed(); }
            break;
        }
        case 0xf2: { PsrTile* t=&s.d.tiles[(w1>>24)&7]; t->uls=(w0>>12)&4095; t->ult=w0&4095; t->lrs=(w1>>12)&4095; t->lrt=w1&4095; break; }
        case 0xf3: load(w0,w1,true); break;
        case 0xf4: load(w0,w1,false); break;
        case 0xf5: {
            PsrTile* t=&s.d.tiles[(w1>>24)&7];
            t->fmt=(w0>>21)&7; t->size=(w0>>19)&3; t->line=(w0>>9)&511; t->tmem=w0&511;
            t->palette=(w1>>20)&15; t->cmt=(w1>>18)&3; t->maskt=(w1>>14)&15; t->shiftt=(w1>>10)&15;
            t->cms=(w1>>8)&3; t->masks=(w1>>4)&15; t->shifts=w1&15; break;
        }
        case 0xf6: rect(w0,w1,0,0,false,false); break;
        case 0xf7: s.d.fill=w1; break;
        case 0xf8: s.d.fog=w1; break;
        case 0xf9: s.d.blend=w1; break;
        case 0xfa: s.d.primitive=w1; s.d.prim_lod=(w0&255)/255.0f; break;
        case 0xfb: s.d.environment=w1; break;
        case 0xfc: s.d.combine_h=w0&0xffffff; s.d.combine_l=w1; break;
        case 0xfd:
            if(w0==0xfd100000u && (full_hd_background(pc-8u,w1)||rdram_background(pc-8u,w1))) { pc+=PSR_BG_RUN_BYTES-8u; break; }
            s.image=phys(w1); s.image_width=(w0&4095)+1; s.image_size=(w0>>19)&3; break;
        case 0xfe: s.d.zi=phys(w1); break;
        case 0xff:
            /* No readback here: loads commit what they read
             * (psr_gpu_sync_range), psr_gpu_target commits before recycling a
             * slot, and the task end commits the rest. */
            if((w0&4095)+1>1024) {
                psr_log("GBI color image too wide at %08lX: %08lX %08lX",(unsigned long)(pc-8),(unsigned long)w0,(unsigned long)w1);
                /* In a called list it is data (an icon of 0xFF words), not a
                 * target: back to the caller as for an unknown command. */
                if(s.depth) { ++stats->unknown; pc=s.stack[--s.depth]; break; }
                cut_at(PSR_CUT_COLOR_IMAGE,phys(w1),(w0&4095)+1); break;
            }
            s.d.ci=phys(w1); s.d.width=(w0&4095)+1;
            s.color_size=(w0>>19)&3; s.target_pending=true;
            break;
        case 0xea: case 0xeb: case 0xec: break; /* key/convert parameters: no keying/YUV on initial path */
        default:
            ++stats->unknown;
            if(unknown_seen[op]++<3) psr_log("GBI unsupported %02X at %08lX: %08lX %08lX",op,(unsigned long)(pc-8),(unsigned long)w0,(unsigned long)w1);
            if(!garbage_seen&&psr_gfx_on_garbage) { garbage_seen=true; psr_gfx_on_garbage(ram,garbage_task,pc-8,w0,w1); }
            /* A called list that is not GBI (the minigame menus call a model
             * whose memory now holds an icon): back to the caller, as if it had
             * ended, instead of running the data and losing the whole frame. */
            if(s.depth) pc=s.stack[--s.depth];
            break;
        }
        if(cmd_timed) psr_prof.cmd_time[cmd_class]+=psr_prof_lap(&cmd_mark);
        psr_phase=PSR_PH_LOOP;
    }
    if(!done&&!bad) { cut_at(PSR_CUT_BUDGET,pc,stats->commands); psr_log("GBI instruction budget exceeded at %08lX",(unsigned long)pc); }
    const uint64_t end_started=svcGetSystemTick();
    psr_phase=PSR_PH_TASK_END;
    /* The menus render portraits and panels into offscreen color images and
     * sample them back out of RDRAM: write them back at the task's end. */
    psr_gfx_tmem_sync(); /* TMEM outlives the task */
    psr_gpu_readback(ram);
    if(!bad&&s.d.ci&&(s.d.width==320u||s.d.width==640u)) note_display_address(s.d.ci);
    const uint64_t end_ticks=svcGetSystemTick()-end_started;
    const uint64_t per_us=SYSCLOCK_ARM11/1000000ULL;
    const unsigned long execute_us=(unsigned long)((svcGetSystemTick()-execute_started)/per_us);
    /* Profile records on a periodic sample, not on every slow frame. */
    if(psr_gpu_perf_due()) {
        const PsrTriProfile* q=&psr_prof;
        /* Sampled sums scaled to all calls, in microseconds. */
        #define PRIM_US(x) (unsigned long)(q->sampled?(x)*q->prims/q->sampled/per_us:0)
        #define GPU_US(x) (unsigned long)(q->gpu_sampled?(x)*q->gpu_calls/q->gpu_sampled/per_us:0)
        const uint64_t inner=q->gbuf+q->gtex+q->gkey+q->gflush+q->gstate+q->gwrite;
        const unsigned long gpucall_us=PRIM_US(q->gpucall),inner_us=GPU_US(inner);
        psr_log("GFX profile: us_execute=%lu us_vtx=%lu vtx=%u cmds=%lu tri_cmds=%lu rect_prims=%lu sampled=%lu/%lu"
                " us_decode=%lu us_viewport=%lu us_clip=%lu us_emit=%lu us_gpucall=%lu"
                " emitted=%lu clipped=%lu rejected=%lu culled=%lu early_culled=%lu svc_ticks=%llu",
                execute_us,(unsigned long)(t_vertex/per_us),frame_vertices,(unsigned long)stats->commands,
                (unsigned long)q->tri_cmds,(unsigned long)q->rect_prims,(unsigned long)q->sampled,(unsigned long)q->prims,
                PRIM_US(q->decode),PRIM_US(q->viewport),PRIM_US(q->clip),PRIM_US(q->emit),PRIM_US(q->gpucall),
                (unsigned long)q->gpu_calls,(unsigned long)q->clipped,(unsigned long)q->rejected,(unsigned long)q->culled,
                (unsigned long)q->early_culled,
                (unsigned long long)psr_prof_svc_cost);
        psr_log("GFX gpu profile: sampled=%lu/%lu us_buf=%lu us_tex=%lu us_key=%lu us_flush=%lu us_state=%lu us_write=%lu us_other=%lu"
                " drawarrays=%lu tris_per_draw_x10=%lu key_miss=%lu closed=%lu gap=%lu tex=%lu combine=%lu mode=%lu color=%lu other=%lu"
                " fences=%lu memo_hit=%lu memo_miss=%lu tex_fast=%lu tri_reuse=%lu",
                (unsigned long)q->gpu_sampled,(unsigned long)q->gpu_calls,
                GPU_US(q->gbuf),GPU_US(q->gtex),GPU_US(q->gkey),GPU_US(q->gflush),GPU_US(q->gstate),GPU_US(q->gwrite),
                gpucall_us>inner_us?gpucall_us-inner_us:0ul,
                (unsigned long)q->drawarrays,(unsigned long)(q->drawarrays?q->gpu_calls*10u/q->drawarrays:0),
                (unsigned long)q->key_miss,(unsigned long)q->miss_closed,(unsigned long)q->miss_gap,
                (unsigned long)q->miss_tex,(unsigned long)q->miss_combine,(unsigned long)q->miss_mode,
                (unsigned long)q->miss_color,(unsigned long)q->miss_other,
                (unsigned long)q->fences,(unsigned long)q->memo_hits,(unsigned long)q->memo_misses,
                (unsigned long)q->tex_fast,(unsigned long)q->tri_reuse);
        {
            static const char* const names[PSR_CMD_CLASSES]={"vtx","tri","matrix","dl","texload","tlut",
                "texstate","rect","target","state","cull","other"};
            char line[480]; int used=0; uint64_t attributed=0;
            for(unsigned c=0;c<PSR_CMD_CLASSES&&used>=0&&used<(int)sizeof(line);++c) {
                const uint64_t est=q->cmd_sampled[c]?q->cmd_time[c]*q->cmd_count[c]/q->cmd_sampled[c]:0;
                attributed+=est;
                used+=snprintf(line+used,sizeof(line)-(size_t)used," %s=%lu/%lu",names[c],
                               (unsigned long)q->cmd_count[c],(unsigned long)(est/per_us));
            }
            const unsigned long attributed_us=(unsigned long)(attributed/per_us);
            psr_log("GFX cmd profile (count/us):%s us_loop=%lu us_setup=%lu (scan %lu sync %lu) us_end=%lu us_service=%lu rect_draw=%lu/%lu texload_bytes=%lu word_chunks=%lu rgba32_loads=%lu rgba32_bytes=%lu slow_bytes=%lu rgba_cache=%lu/%lu lazy_loads=%lu tile_memo=%lu",line,
                    execute_us>attributed_us?execute_us-attributed_us:0ul,(unsigned long)(setup_ticks/per_us),
                    (unsigned long)((setup_scanned-execute_started)/per_us),(unsigned long)((setup_synced-setup_scanned)/per_us),(unsigned long)(end_ticks/per_us),(unsigned long)(service_ticks/per_us),(unsigned long)q->rect_calls,(unsigned long)(q->rect_draw/per_us),(unsigned long)q->texload_bytes,
                    (unsigned long)q->texload_word_chunks,(unsigned long)q->texload_rgba32,
                    (unsigned long)q->texload_rgba32_bytes,(unsigned long)q->texload_slow_bytes,
                    (unsigned long)q->rgba_cache_hits,(unsigned long)q->rgba_cache_misses,(unsigned long)q->lazy_loads,(unsigned long)q->tile_memo_hits);
        }
        #undef PRIM_US
        #undef GPU_US
        psr_gpu_perf_log_request();
    }
    return !bad;
}

/* Does this display list set a color image other than a 320- or 640-wide
 * screen? Those tasks render panels the game samples back out of RDRAM
 * (GAMEPAK CHECK icons, portraits) and must finish before the game continues.
 * Walks G_DL calls and segment 6 only; G_BRANCH_Z is followed on its
 * fall-through path. Anything it cannot follow counts as offscreen. */
static uint32_t scan_word(const uint8_t* r,uint32_t a) {
    /* RDRAM holds guest words as host words: an aligned one is one load. */
    if(!(a&3u)) { uint32_t w; memcpy(&w,r+a,4); return w; }
    return ((uint32_t)r[a^3]<<24)|((uint32_t)r[(a+1)^3]<<16)|((uint32_t)r[(a+2)^3]<<8)|r[(a+3)^3];
}
/* The task draws into an image that is not a screen (a menu panel, a portrait):
 * what ZR's user-off captures wait for. psr_gfx_draws_offscreen is broader --
 * every 640-wide menu task is synchronous. */
bool psr_gfx_task_composes(uint8_t* r,const uint32_t task[16]) {
    uint32_t addresses[COLOR_IMAGE_SCAN]; unsigned widths[COLOR_IMAGE_SCAN];
    const int images=scan_color_images(r,task,addresses,widths,COLOR_IMAGE_SCAN);
    for(int i=0;i<images;++i)
        if((widths[i]!=320u&&widths[i]!=640u)||(i+1<images&&addresses[i]!=addresses[images-1]&&!display_learned(addresses[i])))
            return true;
    return false;
}
bool psr_gfx_task_has_color_width(uint8_t* r,const uint32_t task[16],unsigned width) {
    uint32_t addresses[COLOR_IMAGE_SCAN]; unsigned widths[COLOR_IMAGE_SCAN];
    const int images=scan_color_images(r,task,addresses,widths,COLOR_IMAGE_SCAN);
    for(int i=0;i<images;++i) if(widths[i]==width) return true;
    return false;
}
/* Stadium 2 (frame skipping): the colour image a task ends on, 0 if unknown. */
uint32_t psr_gfx_task_screen_image(uint8_t* r,const uint32_t task[16]) {
    uint32_t addresses[COLOR_IMAGE_SCAN]; unsigned widths[COLOR_IMAGE_SCAN];
    const int images=scan_color_images(r,task,addresses,widths,COLOR_IMAGE_SCAN);
    return images>0?addresses[images-1]:0u;
}
bool psr_gfx_draws_offscreen(uint8_t* r,const uint32_t task[16]) {
    uint32_t addresses[COLOR_IMAGE_SCAN]; unsigned widths[COLOR_IMAGE_SCAN];
    const int images=scan_color_images(r,task,addresses,widths,COLOR_IMAGE_SCAN);
    if(images<0) return true;
    /* Only the 320-wide screen completes early. The 640-wide menus compose
     * one picture over several tasks and stay synchronous. Any other image the
     * task draws is sampled later and must be read back before the game
     * continues. */
    for(int i=0;i<images;++i) if(widths[i]!=320u) return true;
    for(int i=0;i+1<images;++i)
        if(addresses[i]!=addresses[images-1]&&!display_learned(addresses[i])) return true;
    return false;
}
