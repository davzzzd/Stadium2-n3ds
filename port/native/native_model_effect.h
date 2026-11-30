#ifndef PS2_NATIVE_MODEL_EFFECT_H
#define PS2_NATIVE_MODEL_EFFECT_H
#include "native_render.h"
typedef enum {
    NATIVE_MODEL_LIST, NATIVE_MODEL_TWO_LISTS, NATIVE_MODEL_TEXTURE,
    NATIVE_MODEL_DOUBLE_SCROLL, NATIVE_MODEL_SCROLL
} NativeModelEffectKind;
typedef struct {
    NativeModelEffectKind kind;
    uint32_t list[2],texture,setup,output;
    uint16_t epoch;
    int16_t speed;
    bool reflection;
} NativeModelEffectInput;
typedef struct {NativeRenderPlan plan;uint32_t result;} NativeModelEffectResult;
/* Typed planners have no game RAM, CPU registers or allocator dependencies.
 * output and result are opaque backend addresses, retained for the ABI bridge. */
bool native_model_effect(const NativeModelEffectInput *,NativeModelEffectResult *);
unsigned native_model_texture_frame(int16_t species,int16_t clip,int16_t frame,uint16_t epoch);
bool native_model_visible(int16_t clip,uint16_t frame,const uint16_t range[3],bool inverted);
/* Key selection compares signed 16-bit timestamps as unsigned words; channel
 * interpolation intentionally uses their low bytes, matching the asset ABI. */
bool native_model_color(const int16_t *times,const uint8_t (*colors)[4],unsigned count,uint32_t frame,uint8_t out[4]);
typedef struct {uint16_t phase,age,epoch,dirty;} NativeModelEffectClock;
void native_model_effect_tick(NativeModelEffectClock *,uint16_t epoch);
bool native_model_effect_combine(const uint8_t descriptor[16],int32_t mode,uint8_t layer,
                                int16_t species,uint8_t alpha,NativeRenderPlan *);
#endif
