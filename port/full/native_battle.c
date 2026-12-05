#include "native_battle.h"
#include "native_benchmark.h"
#include "native_control.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fenv.h>
/* Standalone asset/renderer probes do not link the game's dispatcher. */
extern void ps2_native_graphics_trace(FILE *) __attribute__((weak));
_Static_assert(sizeof(Ps2NativePacket)==88,"PNB1 packet layout");
_Static_assert(sizeof(Ps2NativePosePacket)==1536,"PNB2 packet layout");
NativeMesh ps2_native_mesh;
NativeAnimation ps2_native_animation;
NativeSurface ps2_native_surface;
Ps2NativeTextureSelection ps2_native_texture_selection;
#include "native_bulbasaur.inc"
#include "native_bulbasaur_data.h"
static bool ready;
static NativeSkeleton skeleton;
static Ps2NativeDrawModel draw_models[PS2_NATIVE_MODELS];
static unsigned draw_models_count;
static const Ps2NativeDrawModel *draw_model;
static uint32_t draw_generation;
static NativeActor owned_actor;
static NativeSource owned_actor_source;
static NativeActor source_actors[PS2_NATIVE_MODELS-2];
static NativeSource source_bindings[PS2_NATIVE_MODELS-2];
static bool source_pinned[PS2_NATIVE_MODELS-2];
static void residency_init(const char *directory);
static void residency_reset(void);
static void residency_poll(void);
static bool residency_frame_driven; /* ps2_native_residency_frame (native_residency.inc) */
static FILE *trace;
static volatile bool trace_dirty; /* lines not yet written to the SD */
/* main_3ds.c's log thread, off the game thread: the buffered lines to the SD. */
void ps2_native_battle_trace_flush(void) { if(trace&&trace_dirty){trace_dirty=false;fflush(trace);} }
static uint32_t word(const uint8_t *r,uint32_t a) {uint32_t v;memcpy(&v,r+(a&0x7fffff),4);return v;}
static unsigned byte(const uint8_t *r,uint32_t a) {return r[(a&0x7fffff)^3];}
static unsigned half(const uint8_t *r,uint32_t a) {return byte(r,a)*256+byte(r,a+1);}
static bool span(uint32_t a,unsigned n) {return (a&0xff800003u)==0x80000000u&&(a&0x7fffff)<=0x800000u-n;}
bool ps2_native_battle_init(const char *directory) {
    char path[256],error[160]={0};
    /* Reinitialization must not free resources underneath queued readers. */
    if(ready)return true;
    /* Bulbasaur va dentro del ejecutable (native_bulbasaur_data.h): las vistas
     * apuntan a esos datos sin copiarlos (storage NULL: free no hace nada). */
    if(!native_mesh_view(native_bulbasaur_mesh,sizeof native_bulbasaur_mesh,&ps2_native_mesh,error,sizeof(error)))goto failed;
    if(!native_animation_view(native_bulbasaur_animation,sizeof native_bulbasaur_animation,ps2_native_mesh.header->vertices,
                              &ps2_native_animation,error,sizeof(error)))goto failed;
    if(!native_surface_view(native_bulbasaur_surface,sizeof native_bulbasaur_surface,&ps2_native_mesh,&ps2_native_animation,
                            &ps2_native_surface,error,sizeof(error)))goto failed;
    if(ps2_native_mesh.header->vertices!=1944||ps2_native_mesh.header->textures!=16||ps2_native_animation.header->bones!=30||ps2_native_animation.header->clips!=7) {
        snprintf(error,sizeof(error),"Wrong Bulbasaur resources");goto failed;
    }
    if(!native_skeleton_init(ps2_native_animation.parents,30,&skeleton)) {
        snprintf(error,sizeof(error),"Invalid native skeleton");goto failed;
    }
    draw_model=ps2_native_battle_register_model(1,&ps2_native_mesh,&ps2_native_animation,&ps2_native_surface,ps2_native_normals);
    if(!draw_model){snprintf(error,sizeof(error),"Cannot register native Bulbasaur resources");goto failed;}
    snprintf(path,sizeof(path),"%s/native-battle.log",directory);trace=fopen(path,"w");
    /* Written from the game thread: each line flushed to the SD stalled it
     * tens of milliseconds, eight lines in a row when Bulbasaur first came
     * in (~1 s of lag on the console), and a 64 KiB buffer filling up in a
     * battle stalled it once more. The lines stay in a 256 KiB buffer; the
     * log thread writes them (ps2_native_battle_trace_flush). */
    if(trace)setvbuf(trace,NULL,_IOFBF,256*1024);
    if(trace){fprintf(trace,"native migration integration: C timing, body/aux sampling and 128-bone core; ARM game rules and compatibility scene handlers retained\n");fflush(trace);}
#ifdef PS2_NATIVE_KERNEL_BENCH
    ps2_native_benchmark_init(directory);
#endif
    ready=true;
    residency_init(directory);
    /* Optional integrated resource. Missing/invalid files preserve the
     * established path; no resource is generated or written on the console. */
    snprintf(path,sizeof(path),"%s/model-001.pact",directory);
    FILE *optional=fopen(path,"rb");
    if(optional) {
        fclose(optional);
        if(!native_actor_load(path,&owned_actor,error,sizeof(error))||owned_actor.header->record!=1||owned_actor.header->bytes>8u*1024u*1024u||
           !ps2_native_battle_register_actor(0x10001u,&owned_actor)) {
            if(trace)fprintf(trace,"optional PACT1 unavailable/invalid: %s\n",error);
            native_actor_free(&owned_actor);
        } else if(trace)fprintf(trace,"optional PACT1 ready: record=1, PNB4 node capture enabled\n");
    }
    if(owned_actor.header) {
        snprintf(path,sizeof(path),"%s/model-001.pabs",directory);
        if(native_source_load(path,&owned_actor,&owned_actor_source)) {
            if(owned_actor.header->bytes+owned_actor_source.header->bytes<=8u*1024u*1024u)
                ((Ps2NativeDrawModel*)ps2_native_battle_draw_model(0x10001u,0))->source=&owned_actor_source;
            else native_source_free(&owned_actor_source);
        }
    }
    /* Explicit startup selection, with a shared eight-MiB CPU asset budget.
     * Registration occurs before the graphics-ready barrier releases the game.
     * Additional records require both PACT1 and their PAB1 source contract. */
    snprintf(path,sizeof(path),"%s/native-actors.list",directory);FILE *selection=fopen(path,"r");
    if(selection) {
        size_t used=owned_actor.header?owned_actor.header->bytes:0;if(owned_actor_source.header)used+=owned_actor_source.header->bytes;
        unsigned record,loaded=0,entries=0;
        while(entries++<282&&loaded<PS2_NATIVE_MODELS-2&&fscanf(selection,"%u",&record)==1) {
            if(record>281||record==1||ps2_native_battle_draw_model(0x10000u+record,0))continue;
            NativeActor *a=&source_actors[loaded];NativeSource *s=&source_bindings[loaded];
            snprintf(path,sizeof(path),"%s/model-%03u.pact",directory,record);
            bool ok=native_actor_load(path,a,error,sizeof(error))&&a->header->record==record;
            if(ok){snprintf(path,sizeof(path),"%s/model-%03u.pabs",directory,record);ok=native_source_load(path,a,s);}
            if(ok)ok=used<=8u*1024u*1024u&&a->header->bytes+s->header->bytes<=8u*1024u*1024u-used&&ps2_native_battle_register_source(0x10000u+record,a,s)!=NULL;
            if(!ok){native_source_free(s);native_actor_free(a);if(trace)fprintf(trace,"source pair skipped: record=%u\n",record);continue;}
            used+=a->header->bytes+s->header->bytes;source_pinned[loaded]=true;loaded++;
            if(trace)fprintf(trace,"source pair ready: record=%u CPU_asset_bytes=%lu\n",record,(unsigned long)used);
        }
        fclose(selection);
    }
    return true;
failed:
    fprintf(stderr,"native battle disabled: %s\n",error);ps2_native_battle_free();return false;
}
void ps2_native_battle_free(void) {
    residency_reset();
    ps2_native_source_invalidate(0,0);
    ready=false;ps2_native_benchmark_finish();if(trace)fclose(trace);trace=NULL;
    ps2_native_texture_selection=(Ps2NativeTextureSelection){0};
    memset(draw_models,0,sizeof(draw_models));draw_models_count=0;draw_model=NULL;
    native_actor_free(&owned_actor);
    native_source_free(&owned_actor_source);
    for(unsigned i=0;i<PS2_NATIVE_MODELS-2;i++){native_source_free(&source_bindings[i]);native_actor_free(&source_actors[i]);source_pinned[i]=false;}
    native_surface_free(&ps2_native_surface);native_animation_free(&ps2_native_animation);native_mesh_free(&ps2_native_mesh);
}
const Ps2NativeDrawModel *ps2_native_battle_draw_model(uint32_t model,uint32_t generation) {
    if(!ready||!model)return NULL;
    for(unsigned i=0;i<draw_models_count;i++)if(draw_models[i].binding.model==model&&
        (!generation||draw_models[i].binding.generation==generation))return &draw_models[i];
    return NULL;
}
static Ps2NativeDrawModel *draw_slot(uint32_t model) {
    if(!model||draw_generation==UINT32_MAX)return NULL;
    for(unsigned i=0;i<draw_models_count;i++)if(draw_models[i].binding.model==model)return NULL;
    for(unsigned i=0;i<draw_models_count;i++)if(!draw_models[i].binding.model)return &draw_models[i];
    return draw_models_count<PS2_NATIVE_MODELS?&draw_models[draw_models_count++]:NULL;
}
const Ps2NativeDrawModel *ps2_native_battle_register_model(uint32_t model,
    const NativeMesh *mesh,const NativeAnimation *animation,const NativeSurface *surface,const float (*normals)[3]) {
    if(!model||draw_generation==UINT32_MAX||!mesh||!animation||!surface||!normals||
       !mesh->header||!animation->header||!surface->header||!mesh->vertices||!mesh->batches||!mesh->textures||!mesh->pixels||
       !animation->skin||!animation->clips||!surface->animated)return NULL;
    for(unsigned i=0;i<draw_models_count;i++)if(draw_models[i].binding.model==model)return NULL;
    unsigned vertices=mesh->header->vertices,bones=animation->header->bones;
    if(!native_draw_packet_bytes(bones)||!vertices||vertices>NATIVE_DRAW_MAX_VERTICES||vertices%3||
       !mesh->header->textures||mesh->header->textures>256||!mesh->header->batches||mesh->header->batches>4096||
       !animation->header->clips||animation->header->vertices!=vertices||surface->header->vertices!=vertices||
       surface->header->batches!=mesh->header->batches||surface->header->textures!=mesh->header->textures||
       surface->header->clips!=animation->header->clips)return NULL;
    unsigned next=0;
    for(unsigned i=0;i<mesh->header->batches;i++) {
        const NativeBatch *b=&mesh->batches[i];
        /* Only the current opaque textured material is supported. A future
         * material must have an explicit contract rather than inherit it. */
        if(b->flags||b->first!=next||!b->count||b->count%3||b->count>vertices-next||
           b->texture>=mesh->header->textures||surface->animated[i]>1)return NULL;
        next+=b->count;
    }
    if(next!=vertices)return NULL;
    for(unsigned i=0;i<mesh->header->textures;i++) {
        const NativeTexture *t=&mesh->textures[i];
        if(!t->width||t->width>1024||!t->height||t->height>1024||t->bytes!=t->width*t->height*4u||
           t->offset>mesh->header->pixel_bytes||t->bytes>mesh->header->pixel_bytes-t->offset)return NULL;
    }
    for(unsigned i=0;i<vertices;i++)if(animation->skin[i].bone>=bones)return NULL;
    Ps2NativeDrawModel *out=draw_slot(model);if(!out)return NULL;
    *out=(Ps2NativeDrawModel){.binding={model,++draw_generation,bones,vertices},
        .mesh=mesh,.animation=animation,.surface=surface,.normals=normals};
    return out;
}
const Ps2NativeDrawModel *ps2_native_battle_register_actor(uint32_t model,const NativeActor *actor) {
    if(!ready||!model||!actor||!actor->header||draw_generation==UINT32_MAX)return NULL;
    for(unsigned i=0;i<draw_models_count;i++)if(draw_models[i].binding.model==model)return NULL;
    /* Actor views have already validated all sections and their cross-links.
     * Borrowed storage follows the same drain-before-free registry lifetime. */
    Ps2NativeDrawModel *out=draw_slot(model);if(!out)return NULL;
    *out=(Ps2NativeDrawModel){.binding={model,++draw_generation,actor->header->bones,actor->header->vertices},
        .mesh=&actor->mesh,.animation=&actor->animation,.normals=actor->normals,.actor=actor};return out;
}
size_t ps2_native_actor_packet_bytes(const Ps2NativeDrawModel *model) {
    if(!model||!model->actor||ps2_native_battle_draw_model(model->binding.model,model->binding.generation)!=model)return 0;
    return native_actor_draw_packet_bytes(model->binding.bones);
}
bool ps2_native_actor_publish(const Ps2NativeDrawModel *model,const NativeActorDrawStamp *stamp,
    const float (*world)[3][4],unsigned bones,void *storage,size_t capacity) {
    if(!ps2_native_actor_packet_bytes(model)||!stamp)return false;
    const NativeActor *a=model->actor;
    if(stamp->clip>=a->animation.header->clips||stamp->frame>=a->animation.clips[stamp->clip].frames||
       (stamp->expression.program!=NATIVE_EXPRESSION_NONE&&stamp->expression.program>=a->expressions.header->programs))return false;
    return native_actor_draw_packet_write(&model->binding,stamp,world,bones,storage,capacity);
}
/* Match the actual auxiliary program, including every reachable byte. Frame
 * count alone is not an identity. Identical programs may use the first equal
 * native program: they have identical selection semantics for every frame. */
static bool actor_expression(const uint8_t *r,uint32_t node,const NativeActor *a,NativeExpressionState *out) {
    uint32_t aux=word(r,node+0x58);NativeExpressionState value={NATIVE_EXPRESSION_NONE,0};
    if(!aux){*out=value;return true;}
    if(!span(aux,20))return false;
    unsigned channels=half(r,aux+8),frames=half(r,aux+10);
    uint32_t table=word(r,aux+12),samples=word(r,aux+16);
    int frame=(int16_t)(word(r,node+0x5c)>>16);
    if(half(r,aux+2)||channels>64||!span(table,channels*4)||
       (samples&0xff800000u)!=0x80000000u||frame<0)return false;
    for(unsigned i=0;i<a->expressions.header->programs;i++) {
        const NativeExpressionProgram *p=&a->expressions.programs[i];
        if(p->flags!=half(r,aux)||p->channels!=channels||p->frames!=frames||
           p->start!=half(r,aux+4)||p->loop!=half(r,aux+6))continue;
        bool equal=true;
        for(unsigned c=0;c<channels&&equal;c++) {
            const NativeExpressionTrack *t=&a->expressions.tracks[p->first+c];
            unsigned count=half(r,table+4*c),offset=half(r,table+4*c+2);
            if(count!=t->count||(samples&0x7fffff)+offset+count>0x800000u){equal=false;break;}
            for(unsigned n=0;n<count;n++)if(byte(r,samples+offset+n)!=a->expressions.samples[t->first+n]){equal=false;break;}
        }
        if(equal){value=(NativeExpressionState){i,(unsigned)frame};*out=value;return true;}
    }
    return false;
}
#include "native_actor_source.inc"
#include "native_residency.inc"
typedef struct {uint32_t seen[1024];unsigned count,bones,draws;bool lists[sizeof(ps2_native_dl_offsets)/sizeof(*ps2_native_dl_offsets)];} ActorScan;
static bool actor_scan(const uint8_t *r,uint32_t node,uint32_t module,int parent,unsigned depth,
                       Ps2NativeActorCapture *capture,ActorScan *scan) {
    if(depth>=32||!span(node,24)||node<module||node-module>=0x10000||scan->count>=1024||
       byte(r,node+1)!=0x11||word(r,node+16))return false;
    for(unsigned i=0;i<scan->count;i++)if(scan->seen[i]==node)return false;
    scan->seen[scan->count++]=node;unsigned type=byte(r,node);
    uint32_t handler;
    switch(type){case 0:handler=0x8003a1c8;break;case 0xe:handler=0x8003b250;break;
    case 0xf:handler=0x8003c290;break;case 0x13:handler=0x8003b500;break;case 0x14:handler=0x8003b5d8;break;
    case 0x15:handler=0x8003bb48;break;case 0x19:handler=0x8003bf80;break;case 0x1a:handler=0x8003c00c;break;
    case 0x1b:handler=0x8003c244;break;default:return false;}
    if(word(r,0x80096204+4*type)!=handler)return false;
    if(type==0x14) {
        unsigned slot=scan->bones;
        if(slot>=capture->model->binding.bones||!span(node,52))return false;
        const NativeActorBone *b=&capture->model->actor->bones[slot];
        if(b->parent!=parent||b->id!=byte(r,node+48)||b->mode!=byte(r,node+49)||
           (b->channel<0?255:b->channel)!=(int)half(r,node+50))return false;
        capture->nodes[slot]=node;scan->bones++;parent=(int)slot;
    }
    if(type==0x15||type==0x19) {
        if(!span(node,28)||byte(r,node+3)!=1)return false;
        uint32_t dl=word(r,node+24);unsigned i=0;
        while(i<sizeof(scan->lists)/sizeof(*scan->lists)&&dl!=module+ps2_native_dl_offsets[i])i++;
        if(i==sizeof(scan->lists)/sizeof(*scan->lists)||scan->lists[i])return false;
        scan->lists[i]=true;scan->draws++;
    }
    uint32_t first=word(r,node+12),child=first;
    if(first)do {
        if(!actor_scan(r,child,module,parent,depth+1,capture,scan))return false;
        child=word(r,child+8);
    }while(child!=first);
    return true;
}
bool ps2_native_actor_capture_begin(const uint8_t *r,const Ps2NativePacket *source,uint32_t module,Ps2NativeActorCapture *out) {
    if(!r||!source||!out)return false;
    Ps2NativePacket checked;uint32_t base;
    if(!ps2_native_battle_capture(r,source->actor,&checked,&base)||base!=module||memcmp(&checked,source,sizeof(checked)))return false;
    const Ps2NativeDrawModel *model=NULL;
    for(unsigned i=0;i<draw_models_count;i++)if(draw_models[i].actor&&draw_models[i].actor->header->record==1){model=&draw_models[i];break;}
    if(!model||model->binding.bones!=ps2_native_animation.header->bones||
       model->animation->header->clips!=ps2_native_animation.header->clips)return false;
    for(unsigned i=0;i<model->animation->header->clips;i++)
        if(model->animation->clips[i].frames!=ps2_native_animation.clips[i].frames)return false;
    Ps2NativeActorCapture value={0};value.model=model;value.binding=model->binding;value.stamp.actor=source->actor;
    value.stamp.clip=source->clip;value.stamp.frame=(unsigned)source->frame;
    if(!actor_expression(r,source->actor,model->actor,&value.stamp.expression))return false;
    ActorScan scan={0};uint32_t root=word(r,source->actor+12);
    if(!span(root,24)||word(r,root+8)!=root||!actor_scan(r,root,module,-1,0,&value,&scan)||
       scan.bones!=model->binding.bones||scan.draws!=sizeof(scan.lists)/sizeof(*scan.lists))return false;
    *out=value;return true;
}
bool ps2_native_actor_capture_matrix(const float matrix[16],uint32_t node,Ps2NativeActorCapture *capture) {
    if(!matrix||!capture||!capture->model||
       ps2_native_battle_draw_model(capture->binding.model,capture->binding.generation)!=capture->model||
       memcmp(&capture->binding,&capture->model->binding,sizeof(capture->binding)))return false;
    unsigned slot=0,bones=capture->model->binding.bones;
    while(slot<bones&&capture->nodes[slot]!=node)slot++;
    if(slot==bones||capture->mask[slot/32]&(1u<<(slot%32)))return false;
    for(unsigned i=0;i<16;i++)if(!isfinite(matrix[i])||fabsf(matrix[i])>1e6f)return false;
    if(fabsf(matrix[3])+fabsf(matrix[7])+fabsf(matrix[11])>1e-6f||fabsf(matrix[15]-1)>1e-6f)return false;
    for(unsigned row=0;row<3;row++)for(unsigned col=0;col<4;col++)capture->world[slot][row][col]=matrix[4*col+row];
    capture->mask[slot/32]|=1u<<(slot%32);return true;
}
bool ps2_native_actor_capture_joint(const uint8_t *r,uint32_t node,Ps2NativeActorCapture *capture) {
    if(!r)return false;unsigned depth=word(r,0x80127708);if(!depth||depth>=32)return false;
    float matrix[16];memcpy(matrix,r+0x124f68+64*depth,64);
    return ps2_native_actor_capture_matrix(matrix,node,capture);
}
bool ps2_native_actor_capture_publish(const uint8_t *r,const Ps2NativeActorCapture *capture,void *storage,size_t capacity) {
    if(!r||!capture||!capture->model||
       ps2_native_battle_draw_model(capture->binding.model,capture->binding.generation)!=capture->model||
       memcmp(&capture->binding,&capture->model->binding,sizeof(capture->binding))||
       !ps2_native_actor_packet_bytes(capture->model))return false;
    unsigned bones=capture->model->binding.bones;
    for(unsigned word_index=0;word_index<4;word_index++) {
        unsigned start=32*word_index;uint32_t expected=bones<=start?0:bones-start>=32?UINT32_MAX:(1u<<(bones-start))-1;
        if(capture->mask[word_index]!=expected)return false;
    }
    NativeExpressionState state;
    if((int16_t)(word(r,capture->stamp.actor+0x48)>>16)!=(int)capture->stamp.frame||
       !actor_expression(r,capture->stamp.actor,capture->model->actor,&state)||
       memcmp(&state,&capture->stamp.expression,sizeof(state)))return false;
    if(!ps2_native_actor_publish(capture->model,&capture->stamp,capture->world,bones,storage,capacity))return false;
    static unsigned published;
    if(trace&&(published++<8||published%120==0)){fprintf(trace,
        "PNB4 published: record=%lu model=%lu generation=%lu nodes=%u clip=%lu frame=%lu expression=%lu aux_frame=%lu bytes=%u\n",
        (unsigned long)capture->model->actor->header->record,(unsigned long)capture->model->binding.model,
        (unsigned long)capture->model->binding.generation,bones,(unsigned long)capture->stamp.clip,
        (unsigned long)capture->stamp.frame,(unsigned long)capture->stamp.expression.program,
        (unsigned long)capture->stamp.expression.frame,(unsigned)native_actor_draw_packet_bytes(bones));
        if(ps2_native_graphics_trace)ps2_native_graphics_trace(trace);trace_dirty=true;
    }
    return true;
}
size_t ps2_native_battle_packet_bytes(void) {
    return ready?native_draw_packet_bytes(draw_model->binding.bones):0;
}
bool ps2_native_battle_publish(const Ps2NativePosePacket *pose,void *storage,size_t capacity) {
    if(!ready||!pose||!storage||capacity<ps2_native_battle_packet_bytes())return false;
    if(pose->bone_mask==PS2_NATIVE_ALL_BONES) {
        NativeDrawStamp stamp={pose->base.actor,pose->base.clip,pose->base.texture,pose->base.frame};
        return native_draw_packet_write(&draw_model->binding,&stamp,pose->world,draw_model->binding.bones,storage,capacity);
    }
    /* Historical evaluator fallback for incomplete capture. PNB1 has no
     * shared matrices; never label an incomplete snapshot as PNB3. */
    Ps2NativePacket legacy=pose->base;legacy.magic=PS2_NATIVE_PACKET;
    memset(storage,0,ps2_native_battle_packet_bytes());memcpy(storage,&legacy,sizeof(legacy));return true;
}
bool ps2_native_battle_capture(const uint8_t *r,uint32_t node,Ps2NativePacket *out,uint32_t *module) {
    if(!ready||!r||!out||!module||!span(node,0x168)||byte(r,node)!=0x16||!(byte(r,node+1)&1)||half(r,node+0x1a)!=1)return false;
    if(word(r,0x800961fc)!=node||!word(r,0x80096280)||(word(r,0x801278a4)&2)||!byte(r,0x801278b1))return false;
    static unsigned seen;
    if(trace&&seen++<4){fprintf(trace,"candidate actor=%08lx flags=%02x color=%08lx anim=%08lx aux=%08lx\n",(unsigned long)node,byte(r,node+2),(unsigned long)word(r,node+0x3c),(unsigned long)word(r,node+0x44),(unsigned long)word(r,node+0x58));trace_dirty=true;}
    /* Shadow/billboard/custom matrix modes, hidden actors and translucent
     * colors keep the original path until their individual contracts pass. */
    if(byte(r,node+2)&0x9e||word(r,node+0x3c)!=0xffffff00u||word(r,node+0xa0)!=0xffffff00u)return false;
    uint32_t child=word(r,node+12);
    if(!span(child,48)||byte(r,child)!=0x0e)return false;
    uint32_t base=word(r,child+44);
    if(!span(base,0xc4f0)||word(r,base+8)!=0x46524147||word(r,base+12)!=0x4d454e54||half(r,base+0xc4d4)!=1||
       word(r,child+24)!=base+0x6300||word(r,child+32)!=base+0x6498||half(r,child+38)!=1062)return false;
    uint32_t anim=word(r,node+0x44);
    if(!span(anim,28)||half(r,anim+8)!=54)return false;
    unsigned clip=7;
    for(unsigned i=0;i<7;i++)if(ps2_native_animation.clips[i].frames==half(r,anim+10))clip=i;
    if(clip==7||half(r,anim)!=(clip?2:1))return false;
    int frame=(int16_t)(word(r,node+0x48)>>16);
    if(frame<0||frame>=(int)ps2_native_animation.clips[clip].frames)return false;
    unsigned texture=7;uint32_t aux=word(r,node+0x58);
    const unsigned eye_map[6]={7,11,12,13,14,15};
    if(aux) {
        if(!span(aux,20)||half(r,aux)!=2||half(r,aux+8)!=1)return false;
        uint32_t table=word(r,aux+12),data=word(r,aux+16);
        if(!span(table,4)||!span(data,4))return false;
        unsigned n=half(r,table),offset=half(r,table+2);
        int f=(int16_t)(word(r,node+0x5c)>>16);
        if(!n||n>4096||f<0||(data&0x7fffff)+offset+n>0x800000)return false;
        unsigned eye=byte(r,data+offset+((unsigned)f<n?(unsigned)f:n-1));
        if(eye<4||eye>9)return false;texture=eye_map[eye-4];
    }
    uint32_t depth=word(r,0x80127708);
    if(!depth||depth>=64)return false;
    *out=(Ps2NativePacket){.magic=PS2_NATIVE_PACKET,.actor=node,.clip=clip,.texture=texture,.frame=(float)frame,.root_scale=6553.f/65536.f};
    for(unsigned i=0;i<16;i++) {
        uint32_t bits=word(r,0x80126668+depth*64+i*4);memcpy(&out->root[i],&bits,4);
        if(!isfinite(out->root[i])||fabsf(out->root[i])>1e6f)return false;
    }
    if(fabsf(out->root[3])+fabsf(out->root[7])+fabsf(out->root[11])>1e-6f||fabsf(out->root[15]-1)>1e-6f)return false;
    *module=base;return true;
}
bool ps2_native_battle_geometry(uint32_t address,uint32_t module) {
    /* Only the known immutable Bulbasaur geometry block. Other submissions
     * (effects/shadows) remain handled by the original renderer. */
    for(unsigned i=0;i<sizeof(ps2_native_dl_offsets)/sizeof(*ps2_native_dl_offsets);i++)if(address==module+ps2_native_dl_offsets[i])return true;
    return false;
}
int ps2_native_battle_bone_index(unsigned id) {
    for(unsigned i=0;i<30;i++)if(ps2_native_bone_ids[i]==id)return (int)i;return -1;
}
const NativeSkeleton *ps2_native_battle_skeleton(void) {return ready?&skeleton:NULL;}
bool ps2_native_battle_matrix_joint(const float matrix[16],unsigned bone,Ps2NativePosePacket *p) {
    if(!matrix||!p||bone>=30||(p->bone_mask&(1u<<bone)))return false;
    for(unsigned i=0;i<16;i++)if(!isfinite(matrix[i])||fabsf(matrix[i])>1e6f)return false;
    if(fabsf(matrix[3])+fabsf(matrix[7])+fabsf(matrix[11])>1e-6f||fabsf(matrix[15]-1)>1e-6f)return false;
    for(unsigned row=0;row<3;row++)for(unsigned col=0;col<4;col++)p->world[bone][row][col]=matrix[col*4+row];
    p->bone_mask|=1u<<bone;return true;
}
bool ps2_native_battle_joint(const uint8_t *r,uint32_t node,uint32_t module,Ps2NativePosePacket *p) {
    if(!span(node,52)||node<module||node-module>=0x10000||byte(r,node)!=0x14)return false;
    int bone=ps2_native_battle_bone_index(byte(r,node+48));
    uint32_t depth=word(r,0x80127708);
    if(bone<0||!depth||depth>=32||(p->bone_mask&(1u<<bone)))return false;
    float matrix[16];memcpy(matrix,r+0x124f68+depth*64,64);
    return ps2_native_battle_matrix_joint(matrix,(unsigned)bone,p);
}
bool ps2_native_matrix_encode(uint8_t *r,uint32_t destination,uint32_t source) {
    if(!span(destination,64)||!span(source,64)||
       (destination<source+64&&source<destination+64))return false;
    float matrix[16];memcpy(matrix,r+(source&0x7fffff),64);
    return ps2_native_matrix_encode_value(r,destination,matrix);
}
bool ps2_native_matrix_encode_value(uint8_t *r,uint32_t destination,const float matrix[16]) {
    if(!r||!matrix||!span(destination,64))return false;
    int32_t fixed[16];
    for(unsigned i=0;i<16;i++) {
        float value=matrix[i];
        /* The original trunc.w.s handles exceptional values. Preserve its
         * path rather than invoking an out-of-range C conversion. */
        if(!isfinite(value)||value< -32768.f||value>=32768.f)return false;
        fixed[i]=(int32_t)(value*65536.f);
    }
    for(unsigned i=0;i<8;i++) {
        uint32_t a=(uint32_t)fixed[2*i],b=(uint32_t)fixed[2*i+1];
        uint32_t high=(a&0xffff0000u)|(b>>16),low=(a<<16)|(b&0xffffu);
        memcpy(r+(destination&0x7fffff)+4*i,&high,4);memcpy(r+(destination&0x7fffff)+32+4*i,&low,4);
    }
    return true;
}
/* The packed track sampler reads the live animation context, so the game
 * remains responsible for frame advancement, clip selection and transitions.
 * Decode all axes before writing: unsupported tracks leave the original path
 * untouched. Guest bytes/halfwords retain the engine's host-word layout. */
static bool byte_span(uint32_t a,unsigned n) {
    return (a&0xff800000u)==0x80000000u&&n<=0x800000u&&(a&0x7fffffu)<=0x800000u-n;
}
static void put_half(uint8_t *r,uint32_t a,unsigned v) {r[(a&0x7fffff)^3]=v>>8;r[((a+1)&0x7fffff)^3]=v;}
bool ps2_native_clip_sample(const Ps2NativePacket *p,unsigned bone,int channel,Ps2NativeTrs *out) {
    if(!ready||!p||!out||bone>=30||channel<0||channel>=18||
       ps2_native_bone_channels[bone]!=channel||!isfinite(p->frame)||p->frame<0||p->frame>=4096)return false;
    unsigned frame=(unsigned)p->frame;if((float)frame!=p->frame)return false;
    NativeTRS sample;
    NativeRounding rounding=NATIVE_ROUND_NEAREST;
    switch(fegetround()) {
    case FE_TOWARDZERO:rounding=NATIVE_ROUND_ZERO;break;
    case FE_UPWARD:rounding=NATIVE_ROUND_UP;break;
    case FE_DOWNWARD:rounding=NATIVE_ROUND_DOWN;break;
    }
    if(!native_animation_sample_exact(&ps2_native_animation,p->clip,frame,bone,rounding,&sample))return false;
    Ps2NativeTrs value={0};
    for(unsigned i=0;i<3;i++) {
        if(!isfinite(sample.translation[i])||!isfinite(sample.scale[i])||!isfinite(sample.rotation[i])||
           sample.rotation[i]<-32768||sample.rotation[i]>32767)return false;
        int32_t angle=(int32_t)sample.rotation[i];if((float)angle!=sample.rotation[i])return false;
        value.translation[i]=sample.translation[i];value.scale[i]=sample.scale[i];value.rotation[i]=(uint16_t)angle;
    }
    *out=value;return true;
}
bool ps2_native_channels_decode(const uint8_t *r,uint32_t actor,int channel,Ps2NativeTrs *out) {
    if(!ready||!r||!out||channel<0||channel%3||channel>51||!span(actor,0x168))return false;
    int active=(int32_t)word(r,0x80127ae0);
    if(active<0||active>1)return false;
    uint32_t context=0x80127ab0+24*active,header=word(r,context+4),table=word(r,context+8);
    if(byte(r,context)!=1||(byte(r,context+1)&~7u)||header!=word(r,actor+0x44)||
       !span(header,28)||half(r,header+8)!=54||!byte_span(table,54*10))return false;
    int frame=(int16_t)half(r,context+2);
    if(frame<0||frame>=(int)half(r,header+10))return false;
    return ps2_native_body_decode(r,channel,out);
}
bool ps2_native_battle_channels(uint8_t *r,uint32_t translation,uint32_t rotation,uint32_t scale,int channel,uint32_t actor) {
    if(!r||!span(translation,12)||!byte_span(rotation,6)||(rotation&1)||!span(scale,12))return false;
    if((translation<scale+12&&scale<translation+12)||
       (translation<rotation+6&&rotation<translation+12)||(scale<rotation+6&&rotation<scale+12))return false;
    Ps2NativeTrs value;
    if(!ps2_native_channels_decode(r,actor,channel,&value))return false;
    memcpy(r+(translation&0x7fffff),value.translation,12);memcpy(r+(scale&0x7fffff),value.scale,12);
    for(unsigned i=0;i<3;i++)put_half(r,rotation+2*i,value.rotation[i]);return true;
}
static float real(const uint8_t *r,uint32_t a) {float v;memcpy(&v,r+(a&0x7fffff),4);return v;}
static bool finite_matrix(const float result[16]) {
    for(unsigned i=0;i<16;i++)if(!isfinite(result[i]))return false;return true;
}
bool ps2_native_trs_matrix(const uint8_t *r,unsigned operation,const Ps2NativeTrs *trs,float out[16]) {
    if(!r||!trs||!out||(operation!=PS2_NATIVE_ROTATE&&operation!=PS2_NATIVE_LOCAL))return false;
    /* Boundary only: the arithmetic core consumes native table pointers and
     * typed TRS, with no knowledge of guest addresses or the battle packet. */
    NativeJointTrig trig={(const float*)(r+0x87e50),(const float*)(r+0x88e50),4096};
    return native_joint_local(&trig,trs,operation==PS2_NATIVE_LOCAL,out);
}
bool ps2_native_concat_matrix(const float left[16],const float right[16],float out[16]) {
    return native_matrix_concat(left,right,out);
}
bool ps2_native_battle_transform(uint8_t *r,unsigned operation,uint32_t destination,uint32_t a,uint32_t b,uint32_t scale) {
    if(!r||!span(destination,64)||operation>PS2_NATIVE_LOCAL)return false;
    float result[16]={0};result[15]=1;
    if(operation==PS2_NATIVE_ROTATE||operation==PS2_NATIVE_LOCAL) {
        if(!span(a,12)||!byte_span(b,6)||(b&1)||!span(scale,12))return false;
        Ps2NativeTrs trs;memcpy(trs.translation,r+(a&0x7fffff),12);memcpy(trs.scale,r+(scale&0x7fffff),12);
        for(unsigned i=0;i<3;i++)trs.rotation[i]=(uint16_t)half(r,b+2*i);
        if(!ps2_native_trs_matrix(r,operation,&trs,result))return false;
    } else {
        if(!span(a,64)||!span(b,operation==PS2_NATIVE_CONCAT?64:12))return false;
        float left[16];memcpy(left,r+(a&0x7fffff),64);
        if(operation==PS2_NATIVE_CONCAT) {
            float right[16];memcpy(right,r+(b&0x7fffff),64);
            if(!ps2_native_concat_matrix(left,right,result))return false;
        } else {
            for(unsigned row=0;row<4;row++)for(unsigned col=0;col<4;col++)
                result[row*4+col]=row<3?left[row*4+col]*real(r,b+4*row):left[row*4+col];
        }
    }
    if(!finite_matrix(result))return false;
    memcpy(r+(destination&0x7fffff),result,64);return true;
}
void ps2_native_battle_trace(const Ps2NativePosePacket *packet,unsigned skipped,unsigned matrices,unsigned restored,unsigned packed,unsigned channels,unsigned transforms,unsigned actor_us,bool native_math,unsigned lists,unsigned nodes,unsigned callbacks,unsigned pushes,unsigned native_bones,unsigned bone_fallbacks,unsigned host_trs,unsigned guest_scratch,unsigned pose_bones,unsigned pose_legacy,unsigned pose_captures,unsigned clip_samples,unsigned clip_legacy) {
    const Ps2NativePacket *p=&packet->base;
    static unsigned draws;
    if(trace&&(draws++<8||draws%120==0)){fprintf(trace,"draw=%u actor=%08lx clip=%lu frame=%.0f eye=%lu skipped_dl=%u shared_pose=%u bones=%u skipped_mtx=%u restored_mtx=%u native_packed=%u native_channels=%u native_transforms=%u actor_us=%u math_mode=%s native_lists=%u native_nodes=%u native_callbacks=%u native_pushes=%u native_bones=%u bone_fallbacks=%u host_trs=%u guest_bone_scratch=%u pose_bones=%u pose_legacy=%u pose_captures=%u clip_samples=%u clip_legacy=%u\n",draws,(unsigned long)p->actor,(unsigned long)p->clip,p->frame,(unsigned long)p->texture,skipped,p->magic==PS2_NATIVE_SHARED_PACKET,(unsigned)__builtin_popcount(packet->bone_mask),matrices>restored?matrices-restored:0,restored,packed,channels,transforms,actor_us,native_math?"v4":"v3",lists,nodes,callbacks,pushes,native_bones,bone_fallbacks,host_trs,guest_scratch,pose_bones,pose_legacy,pose_captures,clip_samples,clip_legacy);
        if(ps2_native_graphics_trace)ps2_native_graphics_trace(trace);trace_dirty=true;}
}
