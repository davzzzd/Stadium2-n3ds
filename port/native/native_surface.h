/* PSS1: normals, diffuse base colors and native expression texture tracks. */
#ifndef PS2_NATIVE_SURFACE_H
#define PS2_NATIVE_SURFACE_H
#include "native_animation.h"
typedef struct {
    uint32_t magic,version,bytes,vertices,batches,tracks,clips,samples;
    uint32_t vertex_offset,batch_offset,track_offset,clip_offset,sample_offset,textures,blink_track,reserved;
} NativeSurfaceHeader;
typedef struct { float normal[3],albedo[3]; } NativeSurfaceVertex;
typedef struct { uint32_t first,frames,source,flags; } NativeExpression;
typedef struct {
    void *storage;
    const NativeSurfaceHeader *header;
    const NativeSurfaceVertex *vertices;
    const uint32_t *animated;
    const NativeExpression *tracks;
    const int32_t *clip_tracks;
    const uint32_t *samples;
} NativeSurface;
typedef struct { float direction[3],ambient[3],diffuse[3]; } NativeLight;
bool native_surface_view(const void *data,size_t bytes,const NativeMesh *mesh,const NativeAnimation *animation,
                         NativeSurface *out,char *error,size_t cap);
bool native_surface_load(const char *path,const NativeMesh *mesh,const NativeAnimation *animation,
                         NativeSurface *out,char *error,size_t cap);
void native_surface_free(NativeSurface *surface);
unsigned native_surface_texture(const NativeSurface *surface,const NativeMesh *mesh,unsigned batch,
                                unsigned clip,float frame,float blink_frame);
/* A camera-space directional lamp brought back through Rx(pitch)*Ry(yaw). */
void native_light_direction(float yaw,float pitch,float azimuth,float direction[3]);
void native_surface_light(const NativeSurface *surface,const NativeAnimation *animation,const NativePose *pose,
                          const NativeLight *light,NativeVertex *vertices);
#endif
