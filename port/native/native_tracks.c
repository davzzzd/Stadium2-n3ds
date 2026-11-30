#include "native_tracks.h"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif
static bool packed(const NativeTrackClip *c,uint32_t base,uint32_t index,unsigned bits,int *out){
    uint64_t bit=(uint64_t)index*bits,at=(uint64_t)base+bit/8;
    if((base&1u)||at>UINT32_MAX||!native_tracks_span(c,(uint32_t)at,4))return false;
    uint32_t v=0;for(unsigned i=0;i<4;i++)v=(v<<8)|native_tracks_u8(c,(uint32_t)at+i);
    v=(v>>(32-(unsigned)(bit%8)-bits))&((1u<<bits)-1);
    *out=(v&(1u<<(bits-1)))?(int)v-(1<<bits):(int)v;return true;
}
static bool index_at(unsigned offset,unsigned count,unsigned frame,uint32_t *out){
    uint32_t i=frame<count?frame:count-1u;
    if(!count&&!offset)return false;
    *out=offset+i;return true;
}
bool native_packed_clip_sample(const NativeTrackClip *c,unsigned channel,unsigned frame,NativeTRS *out){
    if(!c||!out||(c->flags&~7u)||channel>=c->channels||c->channels-channel<3||frame>=c->frames)return false;
    uint64_t first=(uint64_t)c->table+10u*(uint64_t)channel;
    if(first>UINT32_MAX||(first&1)||!native_tracks_span(c,(uint32_t)first,30))return false;
    NativeTRS value;
    for(unsigned axis=0;axis<3;axis++){
        uint32_t track=(uint32_t)first+10*axis,index;int sv,rv,tv;
        unsigned ns=native_tracks_u8(c,track),nr=native_tracks_u8(c,track+1),nt=native_tracks_u8(c,track+2);
        unsigned os=native_tracks_u16(c,track+4),orr=native_tracks_u16(c,track+6),ot=native_tracks_u16(c,track+8);
        /* The packed format ignores the per-track keyed tangent flags. */
        if(ns==1)sv=(int)os;
        else {if(!index_at(os,ns,frame,&index))return false;uint64_t at=(uint64_t)c->scales+2u*index;
            if(at>UINT32_MAX||(at&1)||!native_tracks_span(c,(uint32_t)at,2))return false;sv=native_tracks_s16(c,(uint32_t)at);}
        if(nr==1)rv=(int)((orr<<4)&65535u);
        else {if(!index_at(orr,nr,frame,&index)||!packed(c,c->rotations,index,12,&rv))return false;rv=(rv*16)&65535;}
        unsigned bits=(c->flags&4)?16:12;
        if(nt==1){unsigned mask=(1u<<bits)-1;tv=ot&mask;if(tv&(1u<<(bits-1)))tv-=1<<bits;}
        else if(!index_at(ot,nt,frame,&index)||!packed(c,c->translations,index,bits,&tv))return false;
        value.translation[axis]=(float)tv;value.scale[axis]=(float)sv/1000.f;
        value.rotation[axis]=(float)(rv<32768?rv:rv-65536);
    }
    *out=value;return true;
}
