#include "native_surface.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Static_assert(sizeof(NativeSurfaceHeader)==64&&sizeof(NativeSurfaceVertex)==24&&sizeof(NativeExpression)==16,"PSS1 layout");
static bool fail(char *error,size_t cap,const char *why) {if(error&&cap)snprintf(error,cap,"Surface: %s",why);return false;}
bool native_surface_view(const void *data,size_t bytes,const NativeMesh *mesh,const NativeAnimation *a,NativeSurface *out,char *error,size_t cap) {
    if(!out)return fail(error,cap,"no destination");memset(out,0,sizeof(*out));
    if(!mesh||!mesh->header||!a||!a->header||!data||((uintptr_t)data&3)||bytes<64||bytes>NATIVE_MAX_BYTES)return fail(error,cap,"size/alignment");
    const NativeSurfaceHeader *h=data;
    if(h->magic!=0x31535350||h->version!=1||h->bytes!=bytes||h->reserved)return fail(error,cap,"header");
    if(h->vertices!=mesh->header->vertices||h->vertices!=a->header->vertices||h->batches!=mesh->header->batches||h->textures!=mesh->header->textures||h->clips!=a->header->clips||!h->tracks||h->tracks>64||h->samples>262144||h->blink_track>=h->tracks)return fail(error,cap,"counts");
    size_t at=64;
    if(h->vertex_offset!=at)return fail(error,cap,"normal offset");at+=(size_t)h->vertices*24;
    if(h->batch_offset!=at)return fail(error,cap,"batch offset");at+=(size_t)h->batches*4;
    if(h->track_offset!=at)return fail(error,cap,"track offset");at+=(size_t)h->tracks*16;
    if(h->clip_offset!=at)return fail(error,cap,"clip offset");at+=(size_t)h->clips*4;
    if(h->sample_offset!=at)return fail(error,cap,"sample offset");at+=(size_t)h->samples*4;
    if(at!=bytes)return fail(error,cap,"truncated/trailing data");
    const uint8_t *p=data;
    const NativeSurfaceVertex *v=(const void*)(p+h->vertex_offset);
    const uint32_t *animated=(const void*)(p+h->batch_offset),*samples=(const void*)(p+h->sample_offset);
    const NativeExpression *tracks=(const void*)(p+h->track_offset);
    const int32_t *clip_tracks=(const void*)(p+h->clip_offset);
    for(unsigned i=0;i<h->vertices;i++) {
        float length=0;
        for(unsigned j=0;j<3;j++) {
            if(!isfinite(v[i].normal[j])||!isfinite(v[i].albedo[j])||v[i].albedo[j]<0||v[i].albedo[j]>1)return fail(error,cap,"normal/albedo");
            length+=v[i].normal[j]*v[i].normal[j];
        }
        if(fabsf(length-1)>.001f)return fail(error,cap,"normal length");
    }
    uint32_t next=0;
    for(unsigned i=0;i<h->tracks;i++) {
        const NativeExpression *t=&tracks[i];
        if(t->first!=next||!t->frames||t->frames>4096||t->flags)return fail(error,cap,"expression range");
        next+=t->frames;if(next>h->samples)return fail(error,cap,"expression samples");
    }
    if(next!=h->samples)return fail(error,cap,"unclaimed samples");
    for(unsigned i=0;i<h->clips;i++) {
        int t=clip_tracks[i];
        if(t<-1||t>=(int)h->tracks||(t>=0&&tracks[t].frames!=a->clips[i].frames))return fail(error,cap,"clip association");
    }
    for(unsigned i=0;i<h->samples;i++)if(samples[i]>=h->textures)return fail(error,cap,"texture index");
    const NativeTexture *eye=&mesh->textures[samples[tracks[h->blink_track].first]];
    for(unsigned i=0;i<h->samples;i++) {
        const NativeTexture *t=&mesh->textures[samples[i]];
        if(t->width!=eye->width||t->height!=eye->height)return fail(error,cap,"expression dimensions");
    }
    unsigned dynamic=0;
    for(unsigned i=0;i<h->batches;i++) {
        if(animated[i]>1)return fail(error,cap,"batch channel");
        if(animated[i]) {
            const NativeTexture *t=&mesh->textures[mesh->batches[i].texture];dynamic++;
            if(t->width!=eye->width||t->height!=eye->height)return fail(error,cap,"batch dimensions");
        }
    }
    if(!dynamic)return fail(error,cap,"no animated material");
    *out=(NativeSurface){NULL,h,v,animated,tracks,clip_tracks,samples};return true;
}
bool native_surface_load(const char *path,const NativeMesh *mesh,const NativeAnimation *a,NativeSurface *out,char *error,size_t cap) {
    memset(out,0,sizeof(*out));FILE *f=fopen(path,"rb");if(!f)return fail(error,cap,"cannot open PSS1");
    if(fseek(f,0,SEEK_END)){fclose(f);return fail(error,cap,"seek");}
    long bytes=ftell(f);if(bytes<64||bytes>NATIVE_MAX_BYTES||fseek(f,0,SEEK_SET)){fclose(f);return fail(error,cap,"file size");}
    void *data=malloc((size_t)bytes);if(!data){fclose(f);return fail(error,cap,"allocation");}
    bool ok=fread(data,1,(size_t)bytes,f)==(size_t)bytes;if(fclose(f))ok=false;
    if(ok)ok=native_surface_view(data,(size_t)bytes,mesh,a,out,error,cap);else fail(error,cap,"read");
    if(!ok){free(data);return false;}out->storage=data;return true;
}
void native_surface_free(NativeSurface *s) {if(s){free(s->storage);memset(s,0,sizeof(*s));}}
unsigned native_surface_texture(const NativeSurface *s,const NativeMesh *mesh,unsigned batch,unsigned clip,float frame,float blink_frame) {
    if(batch>=s->header->batches)return 0;
    unsigned base=mesh->batches[batch].texture;if(!s->animated[batch])return base;
    int track=clip<s->header->clips?s->clip_tracks[clip]:-1;
    if(isfinite(blink_frame)&&blink_frame>=0){track=(int)s->header->blink_track;frame=blink_frame;}
    if(track<0)return s->samples[s->tracks[s->header->blink_track].first];
    const NativeExpression *t=&s->tracks[track];
    if(!isfinite(frame)||frame<0)frame=0;if(frame>=t->frames)frame=(float)(t->frames-1);
    return s->samples[t->first+(unsigned)frame];
}
void native_light_direction(float yaw,float pitch,float azimuth,float out[3]) {
    float x=sinf(azimuth)*.8f,y=.6f,z=cosf(azimuth)*.8f;
    float yy=cosf(pitch)*y+sinf(pitch)*z,zz=-sinf(pitch)*y+cosf(pitch)*z;
    out[0]=cosf(yaw)*x-sinf(yaw)*zz;out[1]=yy;out[2]=sinf(yaw)*x+cosf(yaw)*zz;
}
void native_surface_light(const NativeSurface *s,const NativeAnimation *a,const NativePose *pose,const NativeLight *light,NativeVertex *vertices) {
    float local[NATIVE_MAX_BONES][3];
    for(unsigned bone=0;bone<a->header->bones;bone++)for(unsigned axis=0;axis<3;axis++) {
        local[bone][axis]=0;
        for(unsigned row=0;row<3;row++)local[bone][axis]+=pose->pivot[bone][row][axis]*light->direction[row];
    }
    for(unsigned i=0;i<s->header->vertices;i++) {
        const NativeSurfaceVertex *v=&s->vertices[i];const float *l=local[a->skin[i].bone];
        /* ARM11 has VFP compares, but C fminf/fmaxf call libm for their
         * IEEE edge-case handling. V5 made seven such calls per vertex.
         * Ordered comparisons keep NaN -> zero behavior without fast-math. */
        float diffuse=v->normal[0]*l[0]+v->normal[1]*l[1]+v->normal[2]*l[2];
        diffuse=diffuse>0?diffuse:0;
        for(unsigned j=0;j<3;j++) {
            float value=light->ambient[j]+light->diffuse[j]*diffuse;
            vertices[i].color[j]=v->albedo[j]*(value>0?(value<1?value:1):0);
        }
        vertices[i].color[3]=1;
    }
}
