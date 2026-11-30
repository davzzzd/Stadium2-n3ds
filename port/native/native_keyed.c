#include "native_keyed.h"
#include <math.h>

/* Original curves evaluate one binary32 operation at a time. In particular,
 * division cannot become a reciprocal multiply under a non-nearest mode. */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif

static unsigned be16(const uint8_t *p) {return ((unsigned)p[0]<<8)|p[1];}
static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static bool span(size_t bytes,uint32_t offset,size_t length) {
    return offset<=bytes&&length<=bytes-offset;
}
static bool valid_curve(const NativeKeyedClip *c,uint32_t base,unsigned offset,
                        unsigned count,bool split) {
    if(count<2)return true;
    unsigned stride=split?8:6;
    uint64_t at=(uint64_t)base+2*offset;
    if(at>UINT32_MAX||(at&1)||!native_tracks_span(c,(uint32_t)at,(size_t)count*stride))return false;
    uint32_t p=(uint32_t)at;
    for(unsigned i=1;i<count;i++)if(native_tracks_s16(c,p+stride*(i-1))>=native_tracks_s16(c,p+stride*i))return false;
    return true;
}
bool native_keyed_clip_view(const void *data,size_t bytes,NativeKeyedClip *out) {
    if(!data||!out||bytes<4||bytes>NATIVE_MAX_BYTES)return false;
    const uint8_t *p=data;uint32_t at=be32(p);
    if(!span(bytes,at,28))return false;
    const uint8_t *h=p+at;
    NativeKeyedClip c={0};c.data=p;c.bytes=bytes;
    c.flags=be16(h);c.start=be16(h+4);c.loop=be16(h+6);
    c.channels=be16(h+8);c.frames=be16(h+10);
    c.table=be32(h+12);c.scales=be32(h+16);
    c.rotations=be32(h+20);c.translations=be32(h+24);
    if(!(c.flags&8)||c.flags>15||be16(h+2)||!c.channels||c.channels>384||c.channels%3||
       !c.frames||c.frames>4096||c.start>=c.frames||
       (c.loop!=65535&&c.loop>=c.frames)||!span(bytes,c.table,c.channels*10))return false;
    for(unsigned i=0;i<c.channels;i++) {
        const uint8_t *t=p+c.table+10*i;
        if(!valid_curve(&c,c.scales,be16(t+4),t[0],t[3]&4)||
           !valid_curve(&c,c.rotations,be16(t+6),t[1],t[3]&2)||
           !valid_curve(&c,c.translations,be16(t+8),t[2],t[3]&1))return false;
    }
    *out=c;return true;
}
static float curve(const NativeKeyedClip *c,uint32_t base,unsigned offset,
                   unsigned count,unsigned frame,bool split) {
    if(count<2)return (float)(offset<32768?(int)offset:(int)offset-65536);
    unsigned stride=split?8:6;
    uint32_t p=base+2*offset,last=p+(count-1)*stride;
    if((int)frame<=native_tracks_s16(c,p))return (float)native_tracks_s16(c,p+2);
    if((int)frame>=native_tracks_s16(c,last))return (float)native_tracks_s16(c,last+2);
    while((int)frame>=native_tracks_s16(c,p+stride))p+=stride;
    uint32_t q=p+stride;
    float u=(float)((int)frame-native_tracks_s16(c,p))/30.f;
    float v=30.f/(float)(native_tracks_s16(c,q)-native_tracks_s16(c,p));
    float u2=u*u,twice=u+u;
    float cubic=((u2*u)*v)*v;
    float twice_u2=twice*u;
    float quadratic=(((3.f*u)*u)*v)*v;
    float h00=(((((twice_u2*u)*v)*v)*v)-quadratic)+1.f;
    float value=(float)native_tracks_s16(c,p+2)*h00;
    float h01=((((((-2.f*u)*u)*u)*v)*v)*v)+quadratic;
    value=value+(float)native_tracks_s16(c,q+2)*h01;
    float h10=(cubic-twice_u2*v)+u;
    value=value+(float)native_tracks_s16(c,p+(split?6:4))*h10;
    float h11=cubic-u2*v;
    return (float)native_tracks_s16(c,q+4)*h11+value;
}
bool native_keyed_clip_sample(const NativeKeyedClip *c,unsigned channel,
                              unsigned frame,NativeTRS *out) {
    if(!c||!c->data||!out||!(c->flags&8)||c->flags>15||c->channels>384||
       c->frames>4096||channel%3||channel>=c->channels||c->channels-channel<3||frame>=c->frames)return false;
    uint64_t at=(uint64_t)c->table+10u*(uint64_t)channel;
    if(at>UINT32_MAX||(at&1)||!native_tracks_span(c,(uint32_t)at,30))return false;
    NativeTRS value;
    for(unsigned axis=0;axis<3;axis++) {
        uint32_t t=(uint32_t)at+10*axis;
        unsigned ns=native_tracks_u8(c,t),nr=native_tracks_u8(c,t+1),nt=native_tracks_u8(c,t+2),flags=native_tracks_u8(c,t+3);
        unsigned os=native_tracks_u16(c,t+4),orr=native_tracks_u16(c,t+6),ot=native_tracks_u16(c,t+8);
        if(!valid_curve(c,c->scales,os,ns,flags&4)||!valid_curve(c,c->rotations,orr,nr,flags&2)||
           !valid_curve(c,c->translations,ot,nt,flags&1))return false;
        value.translation[axis]=curve(c,c->translations,ot,nt,frame,flags&1);
        value.scale[axis]=curve(c,c->scales,os,ns,frame,flags&4)/100.f;
        float degrees=curve(c,c->rotations,orr,nr,frame,flags&2)/10.f;
        if(!isfinite(degrees)||!isfinite(value.translation[axis])||!isfinite(value.scale[axis]))return false;
        /* Validated signed-16 keys/tangents and frame bounds keep these
         * loops finite. Repeated +/-360 matches the original rounding. */
        while(degrees<0)degrees=degrees+360.f;
        while(degrees>=360.f)degrees=degrees-360.f;
        int angle=(int)((degrees/360.f)*65536.f);
        value.rotation[axis]=(float)(angle<32768?angle:angle-65536);
    }
    *out=value;return true;
}
