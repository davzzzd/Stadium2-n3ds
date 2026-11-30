#ifndef PS2_NATIVE_EFFECT_MODEL_H
#define PS2_NATIVE_EFFECT_MODEL_H
#include "native_render.h"
typedef struct {float position[3],color[3];int16_t uv[2];uint8_t alpha;} NativeEffectModelVertex;
/* Preserve wrapping of the destination fields after signed truncation. */
bool native_effect_model_vertex(const NativeEffectModelVertex *,NativeEffectVertex *);
bool native_effect_model_geometry(uint32_t vertices,uint32_t geometry,NativeRenderPlan *);
typedef struct {
    float initial[3],position[3],velocity[3],color[3];
    int16_t order,start,ordered_start,uv[2];uint16_t flags,counter;uint8_t alpha;
} NativeEffectFlamePoint;
typedef struct {int16_t first,second,weight[2];float length;} NativeEffectFlameEdge;
typedef struct {
    NativeEffectFlamePoint point[10];NativeEffectFlameEdge edge[9];
    float world[16],distance_epsilon[3],position_epsilon[3],length_epsilon,velocity_epsilon,damping;
    bool initialize;
} NativeEffectFlameInput;
typedef struct {NativeEffectFlamePoint point[10];NativeEffectFlameEdge edge[9];} NativeEffectFlameOutput;
bool native_effect_flame(const NativeEffectFlameInput *,NativeEffectFlameOutput *);
bool native_effect_model_fixed(float scale,uint32_t out[16]);
/* General engine steps: vertical/vector gravity, integration, vertical force. */
typedef struct {
    float position[3],velocity[3];uint16_t counter;
    int16_t category,gravity;bool mapped;
} NativeEffectMotionPoint;
bool native_effect_motion(unsigned kind,const NativeEffectMotionPoint *,float amount,
    float epsilon,float damping,NativeEffectMotionPoint *);
typedef struct {float position[3],velocity[3];uint16_t flags;} NativeEffectConstraintPoint;
typedef struct {
    unsigned count,edges;bool velocity;
    NativeEffectConstraintPoint point[64];NativeEffectFlameEdge edge[63];
    float strength,distance_epsilon[3],length_epsilon,position_epsilon[3];
} NativeEffectConstraintInput;
typedef struct {NativeEffectConstraintPoint point[64];} NativeEffectConstraintOutput;
bool native_effect_constraint(const NativeEffectConstraintInput *,NativeEffectConstraintOutput *);
bool native_effect_initial_transform(const float initial[3],const float matrix[16],float position[3]);
typedef struct {
    unsigned count,adjacency_count;
    int16_t order[64],start[64],mapping[64],group[64],weight[64],category[64],adjacency[1024];
    float position[64][3],distance_epsilon[3];
} NativeEffectConnectionsInput;
typedef struct {unsigned count;NativeEffectFlameEdge edge[64];} NativeEffectConnectionsOutput;
bool native_effect_connections(const NativeEffectConnectionsInput *,NativeEffectConnectionsOutput *);
typedef struct {int16_t position[3],uv[2];int8_t color[3];uint8_t alpha;} NativeEffectSeedPoint;
bool native_effect_prepare_point(const NativeEffectSeedPoint *,const float pre[16],
    const float world[16],NativeEffectFlamePoint *);
bool native_effect_prepare_order(NativeEffectFlamePoint *,const uint16_t *groups,unsigned count);
typedef struct {float initial[3],position[3],velocity[3];} NativeEffectTransformPoint;
bool native_effect_transform_point(const NativeEffectTransformPoint *,const float matrix[16],
    bool interpolate,float coefficient,NativeEffectTransformPoint *);
typedef struct {
    unsigned count,triangles;float position[64][3];int16_t triangle[1024][3],mapping[64];
} NativeEffectNormalsInput;
typedef struct {float sum[64][3],normal[64][3];uint16_t count[64];} NativeEffectNormalsOutput;
bool native_effect_normals(const NativeEffectNormalsInput *,NativeEffectNormalsOutput *);
bool native_effect_transform_velocity(const NativeEffectTransformPoint *,const float matrix[16],
    float coefficient,NativeEffectTransformPoint *);

/* One complete general-engine update. The adapter supplies resolved data;
 * this core does not access guest RAM or call generated code. */
typedef struct {
    unsigned type,count,edges;
    NativeEffectFlamePoint point[64];
    int16_t category[64],gravity[64],control[64];
    float matrix[64][16],coefficient[64];
    NativeEffectNormalsInput normals;
    NativeEffectFlameEdge edge[63];
    float distance_epsilon[3],position_epsilon[3],length_epsilon,velocity_epsilon,damping;
} NativeEffectFrameInput;
typedef struct {
    NativeEffectFlamePoint point[64];
    NativeEffectNormalsOutput normals;
    int16_t control_source[17];float control_position[17][3];
} NativeEffectFrameOutput;
bool native_effect_frame(const NativeEffectFrameInput *,NativeEffectFrameOutput *);
#endif
