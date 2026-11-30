#include "native_actor_draw.h"
#include <math.h>
#include <string.h>
_Static_assert(sizeof(NativeActorDrawHeader)==80,"PNB4 header on PC/ARM");
_Static_assert(sizeof(NativeActorDrawStamp)==20,"PNB4 clock fields");
static bool binding_valid(const NativeDrawBinding *b) {
    return b&&b->model&&b->generation&&b->bones&&b->bones<=NATIVE_DRAW_MAX_BONES&&
        b->vertices&&b->vertices<=NATIVE_DRAW_MAX_VERTICES&&b->vertices%3==0;
}
size_t native_actor_draw_packet_bytes(unsigned bones) {
    return !bones||bones>NATIVE_DRAW_MAX_BONES?0:sizeof(NativeActorDrawHeader)+(size_t)bones*48;
}
static uint32_t mask(unsigned bones,unsigned word) {
    unsigned start=32*word;
    return bones<=start?0:bones-start>=32?UINT32_MAX:(UINT32_C(1)<<(bones-start))-1;
}
static bool matrices_valid(const float (*world)[3][4],unsigned bones) {
    if(!world||((uintptr_t)world&3))return false;
    for(unsigned b=0;b<bones;b++)for(unsigned r=0;r<3;r++)for(unsigned c=0;c<4;c++)
        if(!isfinite(world[b][r][c])||fabsf(world[b][r][c])>1e6f)return false;
    return true;
}
bool native_actor_draw_packet_write(const NativeDrawBinding *binding,const NativeActorDrawStamp *stamp,
    const float (*world)[3][4],unsigned bones,void *storage,size_t capacity) {
    if(!binding_valid(binding)||!stamp||!storage||((uintptr_t)storage&3)||bones!=binding->bones||
       capacity<native_actor_draw_packet_bytes(bones)||!matrices_valid(world,bones))return false;
    NativeActorDrawHeader h={0};h.magic=NATIVE_ACTOR_DRAW_MAGIC;h.version=1;
    h.bytes=(uint32_t)native_actor_draw_packet_bytes(bones);h.model=binding->model;h.generation=binding->generation;
    h.bones=bones;h.vertices=binding->vertices;h.flags=1;h.stamp=*stamp;
    for(unsigned i=0;i<4;i++)h.mask[i]=mask(bones,i);
    memmove((uint8_t*)storage+sizeof(h),world,(size_t)bones*48);memcpy(storage,&h,sizeof(h));return true;
}
bool native_actor_draw_packet_view(const void *data,size_t bytes,const NativeDrawBinding *binding,NativeActorDrawView *out) {
    if(!data||((uintptr_t)data&3)||bytes<sizeof(NativeActorDrawHeader)||!binding_valid(binding)||!out)return false;
    NativeActorDrawHeader h;memcpy(&h,data,sizeof(h));
    if(h.magic!=NATIVE_ACTOR_DRAW_MAGIC||h.version!=1||h.flags!=1||h.model!=binding->model||h.generation!=binding->generation||
       h.bones!=binding->bones||h.vertices!=binding->vertices||h.bytes!=native_actor_draw_packet_bytes(h.bones)||h.bytes>bytes||
       h.reserved[0]||h.reserved[1]||h.reserved[2])return false;
    for(unsigned i=0;i<4;i++)if(h.mask[i]!=mask(h.bones,i))return false;
    const float (*world)[3][4]=(const void*)((const uint8_t*)data+sizeof(h));
    if(!matrices_valid(world,h.bones))return false;
    NativeActorDrawView value={(const NativeActorDrawHeader*)data,world};*out=value;return true;
}
