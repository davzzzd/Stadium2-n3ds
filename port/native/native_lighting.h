#ifndef PS2_NATIVE_LIGHTING_H
#define PS2_NATIVE_LIGHTING_H
#include "native_render.h"
typedef struct {
    uint8_t ambient[8],lights[7][16];
    unsigned count,saved,points;uint32_t resource;
} NativeLighting;
typedef struct {
    uint32_t color;uint16_t elevation,azimuth;int16_t position[3];
    uint8_t attenuation[3];bool point,submit;
} NativeLightInput;
typedef struct {NativeLighting state;NativeRenderPlan plan;} NativeLightingResult;
bool native_lighting_add(const NativeLighting *,const NativeLightInput *,const float *sine,
                         const float *cosine,NativeLightingResult *);
bool native_lighting_ambient(const NativeLighting *,const uint8_t rgb[3],NativeLightingResult *);
bool native_lighting_restore(const NativeLighting *,NativeLightingResult *);
bool native_lighting_fog(int16_t near,int16_t far,uint32_t color,NativeRenderPlan *);
#endif
