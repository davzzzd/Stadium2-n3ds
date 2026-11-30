#include "native_draw.h"
#include <math.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif
_Static_assert(sizeof(NativeDrawHeader)==64,"PNB3 header must be identical on PC/ARM");
static bool binding_valid(const NativeDrawBinding *b) {
    return b&&b->generation&&b->bones&&b->bones<=NATIVE_DRAW_MAX_BONES&&
        b->vertices&&b->vertices<=NATIVE_DRAW_MAX_VERTICES&&b->vertices%3==0;
}
size_t native_draw_packet_bytes(unsigned bones) {
    return !bones||bones>NATIVE_DRAW_MAX_BONES?0:sizeof(NativeDrawHeader)+(size_t)bones*48;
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
bool native_draw_packet_write(const NativeDrawBinding *binding,const NativeDrawStamp *stamp,
                              const float (*world)[3][4],unsigned bones,void *storage,size_t capacity) {
    if(!binding_valid(binding)||!stamp||!storage||((uintptr_t)storage&3)||bones!=binding->bones||
       capacity<native_draw_packet_bytes(bones)||!isfinite(stamp->frame)||stamp->frame<0||!matrices_valid(world,bones))return false;
    NativeDrawHeader h={0};h.magic=NATIVE_DRAW_MAGIC;h.version=1;h.bytes=(uint32_t)native_draw_packet_bytes(bones);
    h.model=binding->model;h.generation=binding->generation;h.bones=bones;h.vertices=binding->vertices;h.flags=1;
    for(unsigned i=0;i<4;i++)h.mask[i]=mask(bones,i);
    h.actor=stamp->actor;h.clip=stamp->clip;h.texture=stamp->texture;h.frame=stamp->frame;
    /* Copy payload before the header: both sources may live in the old packet. */
    memmove((uint8_t*)storage+sizeof(h),world,(size_t)bones*48);memcpy(storage,&h,sizeof(h));return true;
}
bool native_draw_packet_view(const void *data,size_t bytes,const NativeDrawBinding *binding,NativeDrawView *out) {
    if(!data||((uintptr_t)data&3)||bytes<sizeof(NativeDrawHeader)||!binding_valid(binding)||!out)return false;
    NativeDrawHeader h;memcpy(&h,data,sizeof(h));
    if(h.magic!=NATIVE_DRAW_MAGIC||h.version!=1||h.flags!=1||h.model!=binding->model||h.generation!=binding->generation||
       h.bones!=binding->bones||h.vertices!=binding->vertices||h.bytes!=native_draw_packet_bytes(h.bones)||h.bytes>bytes||
       !isfinite(h.frame)||h.frame<0)return false;
    for(unsigned i=0;i<4;i++)if(h.mask[i]!=mask(h.bones,i))return false;
    const float (*world)[3][4]=(const float (*)[3][4])((const uint8_t*)data+sizeof(h));
    if(!matrices_valid(world,h.bones))return false;
    NativeDrawView value={(const NativeDrawHeader*)data,world};*out=value;return true;
}
bool native_draw_reflection_basis(const float world[3][4],const float lookat[2][3],bool has_lookat,NativeDrawReflection *out){
    if(!out||(has_lookat&&(!world||!lookat)))return false;
    NativeDrawReflection value={{{1,0,0},{0,1,0}}};
    if(has_lookat)for(unsigned axis=0;axis<2;axis++){
        float length=0;
        for(unsigned k=0;k<3;k++){
            float direction=0;
            for(unsigned j=0;j<3;j++)direction+=lookat[axis][j]*world[j][k];
            value.axis[axis][k]=direction;length+=direction*direction;
        }
        if(!isfinite(length))return false;
        float inverse=length>1e-12f?1.f/sqrtf(length):0;
        for(unsigned k=0;k<3;k++)value.axis[axis][k]*=inverse;
    }
    *out=value;return true;
}
bool native_draw_reflection_uv(const NativeDrawReflection *basis,const float normal[3],const float scale[2],float uv[2]){
    if(!basis||!normal||!scale||!uv)return false;
    float value[2];
    for(unsigned axis=0;axis<2;axis++){
        float dot=0;for(unsigned k=0;k<3;k++)dot+=normal[k]*basis->axis[axis][k];
        value[axis]=(dot+1.f)*512.f*scale[axis];if(!isfinite(value[axis]))return false;
    }
    memcpy(uv,value,sizeof(value));return true;
}
bool native_draw_resource_normal(const float source[3],float decoded[3]){
    if(!source||!decoded)return false;
    static const float inverse=1.f/127.f;float value[3];
    for(unsigned i=0;i<3;i++){
        float x=source[i];if(!isfinite(x)||x< -1.01f||x>1.01f)return false;
        float scaled=x*127.f;int raw=(int)(scaled+(scaled>=0?.5f:-.5f));
        if(raw< -128||raw>127||fabsf(scaled-(float)raw)>.001f)return false;
        value[i]=(float)raw*inverse;
    }
    memcpy(decoded,value,sizeof(value));return true;
}
