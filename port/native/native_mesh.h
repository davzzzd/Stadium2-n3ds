/* PNM1: native, little-endian static meshes. No N64 state or command lists.
 * Positions are XYZ, UVs use top-left origin, pixels are linear RGBA bytes.
 * This first version uses opaque texture * baked vertex lighting only. */
#ifndef PS2_NATIVE_MESH_H
#define PS2_NATIVE_MESH_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum { NATIVE_MAGIC=0x314d4e50u, NATIVE_VERSION=1, NATIVE_MAX_BYTES=8*1024*1024 };
/* reserved[0] feature: requires the source draw's live material state.
 * Standalone views/loads reject it; embedded actor views opt in explicitly. */
/* LIVE_TEXTURE: draws use the live TMEM, tiles and gSPTexture scale; UVs hold
 * the source S/T in texels and the texture bank is only a placeholder. */
enum { NATIVE_MESH_LIVE_MATERIAL=1u, NATIVE_MESH_LIVE_TEXTURE=2u };
typedef struct {
    uint32_t magic,version,header_bytes,vertices,batches,textures,pixel_bytes;
    uint32_t vertex_offset,batch_offset,texture_offset,pixel_offset,file_bytes,reserved[4];
} NativeHeader;
typedef struct { float position[3],uv[2],color[4]; } NativeVertex;
typedef struct { uint32_t first,count,texture,flags; } NativeBatch;
typedef struct { uint32_t width,height,offset,bytes; } NativeTexture;
typedef struct {
    void *storage; size_t size;
    const NativeHeader *header;
    const NativeVertex *vertices;
    const NativeBatch *batches;
    const NativeTexture *textures;
    const uint8_t *pixels;
} NativeMesh;
/* Successful views borrow the caller's aligned bytes; file loads own storage. */
bool native_mesh_view(const void *data,size_t size,NativeMesh *out,char *error,size_t cap);
bool native_mesh_source_view(const void *data,size_t size,NativeMesh *out,char *error,size_t cap);
bool native_mesh_load(const char *path,NativeMesh *out,char *error,size_t cap);
void native_mesh_free(NativeMesh *mesh);
/* Matches the viewer's texture layout: Morton 8x8, ABGR bytes, Y inverted. */
unsigned native_texture_size(unsigned n);
size_t native_texture_index(unsigned x,unsigned y,unsigned padded_width);
/* PNM1 has top-left UVs. With our Y-inverted upload, PICA uses positive V;
 * apply allocation padding only, without another 1-V reflection. */
void native_texture_uv(const NativeTexture *t,const float source[2],float gpu[2]);
bool native_texture_swizzle(const NativeTexture *t,const uint8_t *rgba,
                            uint32_t *dst,size_t words);
#endif
