#ifndef PS2_NATIVE_EFFECT_SURFACE_H
#define PS2_NATIVE_EFFECT_SURFACE_H
#include "native_render.h"
typedef struct {
    uint8_t format,size,wrap_s,wrap_t,mask_s,mask_t,shift_s,shift_t;
    int16_t width,height;
} NativeEffectTexture;
typedef struct {int16_t x,y,speed_s,speed_t,width,height;} NativeEffectScroll;
/* Opaque image addresses and backend command plans are the interoperability
 * boundary. The calculations do not read game RAM or CPU registers. */
bool native_effect_texture(const NativeEffectTexture *,uint32_t image,uint32_t tmem,uint32_t bank,NativeRenderPlan *);
bool native_effect_scroll(const NativeEffectScroll *,uint32_t frame,unsigned bank,NativeRenderPlan *);
bool native_effect_linear(uint8_t start,uint8_t end,uint8_t first,uint8_t last,uint8_t frame,uint8_t *out);
bool native_effect_curve(const uint8_t *times,const uint8_t *values,unsigned count,uint8_t frame,uint8_t *out);
#endif
