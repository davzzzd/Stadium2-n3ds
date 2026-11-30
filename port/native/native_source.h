/* PAB1 source identity contract. No pointers or game addresses in the file. */
#ifndef NATIVE_SOURCE_H
#define NATIVE_SOURCE_H
#include "native_actor.h"
enum { NATIVE_SOURCE_MAGIC=0x31424150u,NATIVE_SOURCE_MAX_DRAWS=1024 };
typedef struct {uint32_t magic,version,bytes,record,body,root,resource,cache,relocations,draws,materials,clips;
 uint32_t model_hash[2],actor_hash[2],scale,reserved[3];} NativeSourceHeader;
typedef struct {uint32_t offset,kind,pair;} NativeSourceRelocation;
typedef struct {uint32_t dl,type,bone;int32_t name;uint32_t material,layer,first,vertices,geometry_and,geometry_or;} NativeSourceDraw;
typedef struct {uint32_t kind;int32_t channel,texture,palette;uint32_t setup,rgba;} NativeSourceMaterial;
typedef struct {uint32_t bytes,header,flags,channels,frames,hash[2];} NativeSourceClip;
/* PAB version 2: exact preorder node and initializer-only callback binding. */
typedef struct {uint32_t node,type,callback,param;} NativeSourceInitializer;
/* PAB version 3: every flagged or callback-bearing preorder node. flags is the
 * node byte set by scene command 0x25; param is module-relative (0x8FF00000). */
typedef struct {uint32_t node,type,flags,callback,param;} NativeSourceBinding;
typedef struct {void *storage;const NativeSourceHeader *header;const NativeSourceRelocation *relocations;
 const NativeSourceDraw *draws;const NativeSourceMaterial *materials;const NativeSourceClip *clips;
 const NativeSourceInitializer *initializers;
 const NativeSourceBinding *bindings;} NativeSource;
bool native_source_view(const void *data,size_t bytes,const NativeActor *actor,NativeSource *out);
bool native_source_load(const char *path,const NativeActor *actor,NativeSource *out);
void native_source_free(NativeSource *source);
/* Host-word memory spans after the original loader's relocation. Exact source
 * identity includes all body bytes except the three defined initialization
 * fields. FNV64 is an identity check for trusted assets, not authentication. */
bool native_source_model(const NativeSource *source,const void *words,size_t bytes,uint32_t module);
bool native_source_clip(const NativeSourceClip *clip,const void *words,size_t bytes,uint32_t base);
#endif
