#include "native_draw_sequence.h"
#include <math.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif
_Static_assert(sizeof(NativeDrawSequenceHeader)==80,"PNB5 host/ARM header");
static bool binding_valid(const NativeDrawSequenceBinding *b){
    return b&&b->model&&b->generation&&b->transforms&&b->transforms<=NATIVE_DRAW_SEQUENCE_MAX&&
        b->vertices&&b->vertices<=NATIVE_DRAW_MAX_VERTICES&&b->vertices%3==0;
}
size_t native_draw_sequence_bytes(unsigned count){
    return !count||count>NATIVE_DRAW_SEQUENCE_MAX?0:80+(size_t)((count+31)/32)*4+(size_t)count*48;
}
static bool mask_valid(const uint32_t *active,unsigned count){
    if(!active||((uintptr_t)active&3))return false;
    unsigned words=(count+31)/32;uint32_t any=0;
    for(unsigned i=0;i<words;i++)any|=active[i];
    return any&&(!(count%32)||!(active[words-1]>>((count%32))));
}
static bool active_values(const float (*world)[3][4],const uint32_t *active,unsigned count){
    if(!world||((uintptr_t)world&3))return false;
    for(unsigned i=0;i<count;i++)if(active[i/32]&(UINT32_C(1)<<(i%32)))
        for(unsigned row=0;row<3;row++)for(unsigned col=0;col<4;col++)
            if(!isfinite(world[i][row][col])||fabsf(world[i][row][col])>1e6f)return false;
    return true;
}
bool native_draw_sequence_write(const NativeDrawSequenceBinding *b,const NativeActorDrawStamp *stamp,
    const uint32_t *active,const float (*world)[3][4],void *storage,size_t capacity){
    if(!b)return false;
    NativeDrawSequenceBinding binding;memcpy(&binding,b,sizeof(binding));b=&binding;
    if(!binding_valid(b)||!stamp||!storage||((uintptr_t)storage&3)||
       capacity<native_draw_sequence_bytes(b->transforms)||!mask_valid(active,b->transforms)||
       !active_values(world,active,b->transforms))return false;
    NativeDrawSequenceHeader h={0};h.magic=NATIVE_DRAW_SEQUENCE_MAGIC;h.version=1;
    h.bytes=(uint32_t)native_draw_sequence_bytes(b->transforms);h.model=b->model;h.generation=b->generation;
    h.transforms=b->transforms;h.vertices=b->vertices;h.flags=1;memcpy(&h.stamp,stamp,sizeof(*stamp));h.mask_words=(b->transforms+31)/32;
    uint32_t masks[NATIVE_DRAW_SEQUENCE_MAX/32];memcpy(masks,active,h.mask_words*4);
    uint8_t *data=storage;float (*target)[3][4]=(void*)(data+80+h.mask_words*4);
    memmove(target,world,(size_t)h.transforms*48);
    for(unsigned i=0;i<h.transforms;i++)if(!(masks[i/32]&(UINT32_C(1)<<(i%32))))memset(target[i],0,48);
    memcpy(data+80,masks,h.mask_words*4);memcpy(data,&h,80);return true;
}
bool native_draw_sequence_view(const void *data,size_t bytes,const NativeDrawSequenceBinding *b,NativeDrawSequenceView *out){
    if(!data||((uintptr_t)data&3)||bytes<80||!binding_valid(b)||!out)return false;
    NativeDrawSequenceHeader h;memcpy(&h,data,80);
    if(h.magic!=NATIVE_DRAW_SEQUENCE_MAGIC||h.version!=1||h.bytes!=native_draw_sequence_bytes(b->transforms)||h.bytes>bytes||
       h.model!=b->model||h.generation!=b->generation||h.transforms!=b->transforms||h.vertices!=b->vertices||h.flags!=1||
       h.mask_words!=(b->transforms+31)/32)return false;
    for(unsigned i=0;i<6;i++)if(h.reserved[i])return false;
    const uint8_t *p=data;const uint32_t *active=(const void*)(p+80);
    const float (*world)[3][4]=(const void*)(p+80+h.mask_words*4);
    if(!mask_valid(active,h.transforms)||!active_values(world,active,h.transforms))return false;
    for(unsigned i=0;i<h.transforms;i++)if(!(active[i/32]&(UINT32_C(1)<<(i%32)))){
        const uint8_t *raw=(const void*)world[i];for(unsigned j=0;j<48;j++)if(raw[j])return false;
    }
    NativeDrawSequenceView value={(const void*)data,active,world};*out=value;return true;
}
const float (*native_draw_sequence_transform(const NativeDrawSequenceView *view,unsigned index))[4]{
    if(!view||!view->header||!view->active||!view->world||index>=view->header->transforms||
       !(view->active[index/32]&(UINT32_C(1)<<(index%32))))return NULL;
    return view->world[index];
}
bool native_draw_sequence_matrix(const uint32_t words[16],float world[3][4]){
    if(!words||!world)return false;
    uint32_t data[16];memcpy(data,words,64);float full[16],value[3][4];
    for(unsigned i=0;i<16;i++){
        unsigned shift=i%2?0:16,high=(data[i/2]>>shift)&65535,low=(data[8+i/2]>>shift)&65535;
        int integer=high<=32767?(int)high:-1-(int)(65535-high);
        full[i]=(float)integer+(float)low/65536.f;
    }
    if(full[3]!=0||full[7]!=0||full[11]!=0||full[15]!=1)return false;
    for(unsigned row=0;row<3;row++)for(unsigned col=0;col<4;col++)value[row][col]=full[4*col+row];
    memcpy(world,value,48);return true;
}
