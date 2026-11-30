#ifndef PS2_NATIVE_MATERIAL_H
#define PS2_NATIVE_MATERIAL_H
#include "native_render.h"
enum {NATIVE_MATERIAL_SLOTS=12,NATIVE_MATERIAL_SHADERS=15};
typedef struct {
    uint32_t initialized,start,continuation,matrix,color,environment,texture,tile,load;
    uint8_t mode,shader,alpha,sphere;
} NativeMaterialSlot;
typedef struct {
    NativeMaterialSlot slots[NATIVE_MATERIAL_SLOTS];
    int32_t active_mode;
    unsigned active_slot,cycle;
    uint32_t synchronized,flags,fog_color,reflection;
    bool enabled,fog;
    uint32_t render_modes[6][11];
    uint8_t combiners[NATIVE_MATERIAL_SHADERS][16];
    int16_t texture_divisor[4];
} NativeMaterialContext;
typedef struct {
    uint8_t shader,alpha,effect;
    uint32_t color,environment,texture,tile,load,matrix;
    int16_t layer,width;
    uint8_t format,size;
    uint32_t image,tile_command;
    bool texture_metadata;
} NativeMaterialDraw;
typedef struct {
    NativeMaterialContext state;
    NativeRenderPlan plan;
    uint32_t patch,patch_target;
    struct {uint32_t location,target;} links[12];
    unsigned link_count;
    uint8_t sphere;
} NativeMaterialResult;
/* Texture identity/state are opaque to this C planner. The current backend
 * supplies command locations to preserve its continuation lists. */
bool native_material_prepare(const NativeMaterialContext *,const NativeMaterialDraw *,uint32_t cursor,NativeMaterialResult *);
bool native_material_reset(const NativeMaterialContext *,NativeMaterialResult *);
bool native_material_pass_begin(const NativeMaterialContext *,unsigned cycle,uint32_t flags,uint32_t cursor,NativeMaterialResult *);
bool native_material_pass_end(const NativeMaterialContext *,uint32_t cursor,NativeMaterialResult *);
#endif
