#include "native_mesh.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Static_assert(sizeof(NativeHeader)==64,"PNM1 header size");
_Static_assert(sizeof(NativeVertex)==36,"PNM1 vertex size");
_Static_assert(sizeof(NativeBatch)==16&&sizeof(NativeTexture)==16,"PNM1 table size");
static bool fail(char *error,size_t cap,const char *message) {
    if(error&&cap) snprintf(error,cap,"%s",message);
    return false;
}
static bool span(size_t size,uint32_t offset,uint32_t count,size_t stride) {
    return offset<=size&&count<=(size-offset)/stride;
}
static bool mesh_view(const void *data,size_t size,NativeMesh *out,char *error,size_t cap,bool live_material) {
    if(!out) return false;
    memset(out,0,sizeof(*out));
    if(!data||((uintptr_t)data&3u)||size<sizeof(NativeHeader)||size>NATIVE_MAX_BYTES)
        return fail(error,cap,"Invalid mesh size/alignment");
    const NativeHeader *h=data;
    if(h->magic!=NATIVE_MAGIC||h->version!=NATIVE_VERSION||h->header_bytes!=64||h->file_bytes!=size)
        return fail(error,cap,"Invalid PNM1 header");
    if(!h->vertices||h->vertices>196608||h->vertices%3||!h->batches||h->batches>4096||!h->textures||h->textures>256)
        return fail(error,cap,"Invalid mesh counts");
    if(h->vertex_offset!=64||!span(size,h->vertex_offset,h->vertices,sizeof(NativeVertex))||
       h->batch_offset!=h->vertex_offset+h->vertices*sizeof(NativeVertex)||
       !span(size,h->batch_offset,h->batches,sizeof(NativeBatch))||
       h->texture_offset!=h->batch_offset+h->batches*sizeof(NativeBatch)||
       !span(size,h->texture_offset,h->textures,sizeof(NativeTexture))||
       h->pixel_offset!=h->texture_offset+h->textures*sizeof(NativeTexture)||
       !span(size,h->pixel_offset,h->pixel_bytes,1)||h->pixel_bytes!=size-h->pixel_offset)
        return fail(error,cap,"Invalid mesh ranges");
    if(h->reserved[0]&~(live_material?NATIVE_MESH_LIVE_MATERIAL|NATIVE_MESH_LIVE_TEXTURE:0u))return fail(error,cap,"Unknown mesh features or live material required");
    for(unsigned i=1;i<4;i++) if(h->reserved[i]) return fail(error,cap,"Unknown mesh features");
    const uint8_t *bytes=data;
    const NativeVertex *v=(const void*)(bytes+h->vertex_offset);
    const NativeBatch *b=(const void*)(bytes+h->batch_offset);
    const NativeTexture *t=(const void*)(bytes+h->texture_offset);
    for(unsigned i=0;i<h->vertices;i++) {
        for(unsigned k=0;k<3;k++) if(!isfinite(v[i].position[k])||fabsf(v[i].position[k])>10000)
            return fail(error,cap,"Invalid vertex position");
        for(unsigned k=0;k<2;k++) if(!isfinite(v[i].uv[k])||fabsf(v[i].uv[k])>10000)
            return fail(error,cap,"Invalid vertex UV");
        for(unsigned k=0;k<4;k++) if(!isfinite(v[i].color[k])||v[i].color[k]<0||v[i].color[k]>1)
            return fail(error,cap,"Invalid vertex colour");
    }
    uint32_t covered=0;
    for(unsigned i=0;i<h->batches;i++) {
        if(b[i].first!=covered||!b[i].count||b[i].count%3||b[i].count>h->vertices-covered||
           b[i].texture>=h->textures||b[i].flags)
            return fail(error,cap,"Invalid material batch");
        covered+=b[i].count;
    }
    if(covered!=h->vertices) return fail(error,cap,"Incomplete mesh batches");
    uint32_t pixels=0;
    for(unsigned i=0;i<h->textures;i++) {
        if(!t[i].width||!t[i].height||t[i].width>1024||t[i].height>1024||
           t[i].offset!=pixels||t[i].bytes!=t[i].width*t[i].height*4||
           !span(h->pixel_bytes,t[i].offset,t[i].bytes,1))
            return fail(error,cap,"Invalid texture range");
        pixels+=t[i].bytes;
    }
    if(pixels!=h->pixel_bytes) return fail(error,cap,"Incomplete texture data");
    out->size=size;out->header=h;out->vertices=v;out->batches=b;out->textures=t;out->pixels=bytes+h->pixel_offset;
    if(error&&cap) error[0]=0;
    return true;
}
bool native_mesh_view(const void *data,size_t size,NativeMesh *out,char *error,size_t cap) {
    return mesh_view(data,size,out,error,cap,false);
}
bool native_mesh_source_view(const void *data,size_t size,NativeMesh *out,char *error,size_t cap) {
    return mesh_view(data,size,out,error,cap,true);
}
bool native_mesh_load(const char *path,NativeMesh *out,char *error,size_t cap) {
    if(!out||!path) return fail(error,cap,"Missing mesh path/output");
    memset(out,0,sizeof(*out));
    FILE *f=fopen(path,"rb");if(!f) return fail(error,cap,"Cannot open native mesh");
    if(fseek(f,0,SEEK_END)) {fclose(f);return fail(error,cap,"Cannot seek mesh");}
    long size=ftell(f);
    if(size<64||size>NATIVE_MAX_BYTES||fseek(f,0,SEEK_SET)) {fclose(f);return fail(error,cap,"Invalid mesh file size");}
    void *bytes=malloc((size_t)size);
    if(!bytes) {fclose(f);return fail(error,cap,"Cannot allocate mesh");}
    bool read=fread(bytes,1,(size_t)size,f)==(size_t)size;fclose(f);
    if(!read||!native_mesh_view(bytes,(size_t)size,out,error,cap)) {
        free(bytes);return read?false:fail(error,cap,"Truncated mesh read");
    }
    out->storage=bytes;return true;
}
void native_mesh_free(NativeMesh *m) {if(m){free(m->storage);memset(m,0,sizeof(*m));}}
unsigned native_texture_size(unsigned n) {unsigned p=8;while(p<n&&p<1024)p<<=1;return p;}
size_t native_texture_index(unsigned x,unsigned y,unsigned width) {
    unsigned morton=0;
    for(unsigned bit=0;bit<3;bit++) morton|=((x>>bit)&1u)<<(2*bit)|((y>>bit)&1u)<<(2*bit+1);
    return ((size_t)(y>>3)*(width>>3)+(x>>3))*64+morton;
}
void native_texture_uv(const NativeTexture *t,const float source[2],float gpu[2]) {
    gpu[0]=source[0]*(float)t->width/native_texture_size(t->width);
    gpu[1]=source[1]*(float)t->height/native_texture_size(t->height);
}
bool native_texture_swizzle(const NativeTexture *t,const uint8_t *rgba,uint32_t *dst,size_t words) {
    if(!t||!rgba||!dst||!t->width||!t->height||t->width>1024||t->height>1024) return false;
    unsigned w=native_texture_size(t->width),h=native_texture_size(t->height);
    if(words<(size_t)w*h) return false;
    for(unsigned y=0;y<h;y++) for(unsigned x=0;x<w;x++) {
        unsigned sx=x<t->width?x:t->width-1,sy=y<t->height?y:t->height-1;
        const uint8_t *p=rgba+4*((size_t)sy*t->width+sx);
        dst[native_texture_index(x,h-1-y,w)]=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
    }
    return true;
}
