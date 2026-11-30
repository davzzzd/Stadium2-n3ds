#ifndef PS2_NATIVE_PARTICLE_H
#define PS2_NATIVE_PARTICLE_H
#include <stdbool.h>
#include "native_render.h"
/* Matrices use the renderer's column-major float layout. Scales and facing
 * consume the upper 3x3 basis; unrotate also consumes translation. Camera
 * composition consumes the full world matrix and the camera's upper 3x3. */
bool native_particle_scales(const float matrix[16],float out[3]);
bool native_particle_facing(const float matrix[16],float out[16]);
bool native_particle_unrotate(const float matrix[16],float out[16]);
bool native_particle_camera(const float matrix[16],const float camera[16],float out[16]);
bool native_particle_material(int16_t species,uint8_t alpha,uint16_t epoch,NativeRenderPlan *out);
typedef struct {
    uint16_t active;int16_t age;
    float position[3],velocity[3],scale[3];
} NativeParticle;
typedef struct {
    NativeParticle particle;
    float actor_scale[3],camera[16],origin[3];
    float matrix_scale,expansion[4],damping,cycle[12];
    uint32_t matrix,setup,geometry,texture,palette[2];
    int16_t species;uint8_t alpha;bool update;
} NativeParticleDrawInput;
typedef struct {
    NativeParticle particle;NativeRenderPlan plan;uint32_t matrix[16];bool updated;
} NativeParticleDrawOutput;
bool native_particle_draw(const NativeParticleDrawInput *,NativeParticleDrawOutput *);
typedef struct {
    NativeParticle particle[10];float parent[3],origin[3],actor_scale[3];
    float initial_scale[3],spawn_scale[3],cycle_start;
    int16_t species,clip,frame,event[6];uint32_t pass,seed;bool dirty;
} NativeParticleEmitterInput;
typedef struct {NativeParticle particle[10];uint32_t seed;unsigned spawns;} NativeParticleEmitterOutput;
bool native_particle_emit(const NativeParticleEmitterInput *,NativeParticleEmitterOutput *);
#endif
