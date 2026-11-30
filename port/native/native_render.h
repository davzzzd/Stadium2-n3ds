#ifndef PS2_NATIVE_RENDER_H
#define PS2_NATIVE_RENDER_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {uint32_t first,second;} NativeRenderCommand;
typedef struct {NativeRenderCommand command[64];unsigned count;} NativeRenderPlan;
typedef struct {int16_t left,right,bottom,top;} NativeRenderClip;
typedef struct {uint8_t rgb[3];uint16_t mode,duration,elapsed;} NativeFade;
typedef struct {
    NativeFade fade;uint16_t texture_kind,angle,angle_step;
    int16_t radius[2],x[2],y[2];
} NativeWipe;
typedef struct {int16_t x,y,z,s,t;uint8_t rgba[4];} NativeEffectVertex;
typedef struct {uint16_t format,size,width;uint32_t image;} NativeRenderTarget;
/* All products are prepared before publication. Plans describe compatibility
 * backend commands; the planner itself has no guest memory or CPU context. */
bool native_render_overlay_begin(uint32_t projection,uint32_t identity,NativeRenderPlan *);
bool native_render_overlay_end(NativeRenderPlan *);
bool native_render_scissor(const NativeRenderClip *,NativeRenderPlan *);
bool native_render_fade(const NativeFade *,const float bounds[4],NativeEffectVertex out[4]);
bool native_render_wipe(const NativeWipe *,const float *sine,const float *cosine,
                        NativeEffectVertex out[8]);
bool native_render_fade_draw(uint32_t vertices,NativeRenderPlan *);
bool native_render_wipe_draw(uint32_t vertices,uint32_t texture,unsigned texture_kind,NativeRenderPlan *);
bool native_render_clear(const NativeRenderTarget *color,const NativeRenderTarget *depth,bool depth_only,
                        int32_t x,int32_t y,int32_t width,int32_t height,uint16_t fill,NativeRenderPlan *);
#endif
