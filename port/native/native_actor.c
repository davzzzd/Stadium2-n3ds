#include "native_actor.h"
#include <math.h>
#include <fenv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Static_assert(sizeof(NativeActorHeader)==64&&sizeof(NativeActorBone)==16,"PACT1 layout");
static bool fail(char *error,size_t cap,const char *why){if(error&&cap)snprintf(error,cap,"Actor: %s",why);return false;}
bool native_actor_view(const void *data,size_t bytes,NativeActor *out,char *error,size_t cap) {
    if(!data||((uintptr_t)data&3)||!out||bytes<64||bytes>NATIVE_MAX_BYTES)return fail(error,cap,"size/alignment");
    const NativeActorHeader *h=data;
    if(h->magic!=NATIVE_ACTOR_MAGIC||(h->version!=1&&h->version!=2)||h->bytes!=bytes||h->record>=282||(h->version==1&&h->reserved)||
       !h->bones||h->bones>128||!h->vertices||h->vertices>196608||!h->batches||h->batches>4096)return fail(error,cap,"header");
    size_t at=64;
    if(h->mesh_offset!=at||h->mesh_bytes>bytes-at)return fail(error,cap,"mesh range");at+=h->mesh_bytes;
    if((at&3)||h->animation_offset!=at||h->animation_bytes>bytes-at)return fail(error,cap,"animation range");at+=h->animation_bytes;
    if((at&3)||h->expression_offset!=at||h->expression_bytes>bytes-at)return fail(error,cap,"expression range");at+=h->expression_bytes;
    if((at&3)||h->bone_offset!=at||h->bones>(bytes-at)/16)return fail(error,cap,"bone range");at+=(size_t)h->bones*16;
    const uint8_t *p=data;NativeActor a={0};a.header=h;
    if(!native_mesh_source_view(p+h->mesh_offset,h->mesh_bytes,&a.mesh,error,cap)||a.mesh.header->vertices!=h->vertices||a.mesh.header->batches!=h->batches||
       !native_animation_view(p+h->animation_offset,h->animation_bytes,h->vertices,&a.animation,error,cap)||a.animation.header->bones!=h->bones||
       !native_expression_view(p+h->expression_offset,h->expression_bytes,&a.mesh,&a.expressions))return fail(error,cap,"incompatible sections");
    size_t masks=(size_t)a.animation.header->clips*h->bones;
    if(masks>(bytes-at)/4)return fail(error,cap,"scale mask range");
    a.scale_masks=(const void*)(p+at);at+=masks*4;
    if(h->batches>(bytes-at)/4)return fail(error,cap,"geometry range");
    a.geometry=(const void*)(p+at);at+=(size_t)h->batches*4;
    if(h->normal_offset!=at||h->vertices>(bytes-at)/12)return fail(error,cap,"normal range");
    at+=(size_t)h->vertices*12;
    if(h->version==2) {
        unsigned count=a.animation.header->clips,keyed=0;
        if(h->reserved!=at||count>(bytes-at)/sizeof(NativeActorKeyed))return fail(error,cap,"keyed directory");
        const NativeActorKeyed *directory=(const void*)(p+at);at+=count*sizeof(*directory);
        for(unsigned i=0;i<count;i++) {
            const NativeActorKeyed *d=&directory[i];
            if(!d->bytes){if(d->offset)return fail(error,cap,"empty keyed entry");continue;}
            if(d->offset!=at||(d->bytes&3)||d->bytes>bytes-at||
               !native_keyed_clip_view(p+at,d->bytes,&a.keyed[i]))return fail(error,cap,"keyed curve range");
            const NativeKeyedClip *k=&a.keyed[i];const NativeClip *c=&a.animation.clips[i];
            if(k->frames!=c->frames||k->start!=c->start||(k->loop==65535?0:k->loop)!=c->loop||
               (k->flags&1)!=c->flags)return fail(error,cap,"keyed clip metadata");
            for(unsigned b=0;b<h->bones;b++)if(a.scale_masks[i*h->bones+b])return fail(error,cap,"keyed scale mask");
            at+=d->bytes;keyed++;
        }
        if(!keyed)return fail(error,cap,"empty keyed directory");
    }
    if(at!=bytes)return fail(error,cap,"trailing data");
    a.bones=(const void*)(p+h->bone_offset);a.normals=(const void*)(p+h->normal_offset);
    if(!native_skeleton_init(a.animation.parents,h->bones,&a.skeleton))return fail(error,cap,"skeleton");
    for(unsigned i=0;i<h->bones;i++)if(a.bones[i].parent!=a.animation.parents[i]||a.bones[i].id>255||a.bones[i].mode>3||
        a.bones[i].channel<-1||a.bones[i].channel>=128)return fail(error,cap,"bone metadata");
    for(size_t i=0;i<masks;i++)if(a.scale_masks[i]>7)return fail(error,cap,"scale masks");
    for(unsigned i=0;i<h->batches;i++)if((a.geometry[i]&~0x600u)!=0x20001u&&(a.geometry[i]&~0x600u)!=0x1u)return fail(error,cap,"geometry flags");
    for(unsigned i=0;i<h->vertices;i++)for(unsigned j=0;j<3;j++)if(!isfinite(a.normals[i][j])||fabsf(a.normals[i][j])>1.008f)return fail(error,cap,"normals");
    if(error&&cap)*error=0;*out=a;return true;
}
bool native_actor_load(const char *path,NativeActor *out,char *error,size_t cap) {
    if(!path||!out)return fail(error,cap,"missing input");FILE *f=fopen(path,"rb");if(!f)return fail(error,cap,"open");
    if(fseek(f,0,SEEK_END)){fclose(f);return fail(error,cap,"seek");}
    long n=ftell(f);if(n<64||n>NATIVE_MAX_BYTES||fseek(f,0,SEEK_SET)){fclose(f);return fail(error,cap,"file size");}
    void *data=malloc((size_t)n);if(!data){fclose(f);return fail(error,cap,"allocation");}
    bool ok=fread(data,1,(size_t)n,f)==(size_t)n;if(fclose(f))ok=false;
    NativeActor a;
    if(!ok||!native_actor_view(data,(size_t)n,&a,error,cap)){free(data);return ok?false:fail(error,cap,"read");}
    a.storage=data;*out=a;return true;
}
void native_actor_free(NativeActor *a){if(a){free(a->storage);memset(a,0,sizeof(*a));}}
bool native_actor_sample(const NativeActor *a,unsigned clip,unsigned frame,unsigned bone,NativeRounding rounding,NativeJointTrs *out) {
    if(!a||!a->header||!out||clip>=a->animation.header->clips||bone>=a->header->bones||(unsigned)rounding>NATIVE_ROUND_DOWN)return false;
    NativeTRS v;
    const NativeKeyedClip *k=&a->keyed[clip];int channel=a->bones[bone].channel;
    if(k->data&&channel>=0&&(unsigned)(channel*3+2)<k->channels) {
        const int modes[]={FE_TONEAREST,FE_TOWARDZERO,FE_UPWARD,FE_DOWNWARD};
        int prior=fegetround();if(prior<0)return false;
        if(prior!=modes[rounding]&&fesetround(modes[rounding]))return false;
        bool ok=native_keyed_clip_sample(k,(unsigned)channel*3,frame,&v);
        if(prior!=modes[rounding]&&fesetround(prior))return false;
        if(!ok)return false;
    } else if(!native_animation_sample_masked(&a->animation,clip,frame,bone,a->scale_masks[clip*a->header->bones+bone],rounding,&v))return false;
    NativeJointTrs result={0};memcpy(result.translation,v.translation,12);memcpy(result.scale,v.scale,12);
    for(unsigned i=0;i<3;i++){if(!isfinite(v.rotation[i])||v.rotation[i]<-32768||v.rotation[i]>32767||(float)(int)v.rotation[i]!=v.rotation[i])return false;result.rotation[i]=(uint16_t)(int)v.rotation[i];}
    *out=result;return true;
}
bool native_actor_pose(const NativeActor *a,unsigned clip,unsigned frame,NativeRounding rounding,const NativeJointTrig *trig,
    const NativeJointState *root,const NativeJointCamera *camera,NativeJointPose *out) {
    if(!a||!a->header||!root||!out)return false;NativeJointPose p;
    if(!native_joint_pose_begin(&a->skeleton,root,&p))return false;
    for(unsigned i=0;i<a->header->bones;i++) {
        NativeJointTrs v;
        if(!native_actor_sample(a,clip,frame,i,rounding,&v)||!native_joint_pose_step(&a->skeleton,&p,i,a->bones[i].mode,trig,&v,camera))return false;
    }
    *out=p;return true;
}
