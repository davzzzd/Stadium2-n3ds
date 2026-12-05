#include "native_control.h"
#include "../native/native_keyed.h"
#include <math.h>
#include <string.h>
static bool span(uint32_t a,unsigned n){return (a&0xff800003u)==0x80000000u&&(a&0x7fffffu)<=0x800000u-n;}
static uint32_t word(const uint8_t *r,uint32_t a){uint32_t v;memcpy(&v,r+(a&0x7fffffu),4);return v;}
static unsigned half(const uint8_t *r,uint32_t a){return (unsigned)r[(a&0x7fffffu)^3]<<8|r[((a+1)&0x7fffffu)^3];}
static int16_t signed_half(unsigned v){v&=65535;return (int16_t)(v<=32767?(int)v:-1-(int)(65535-v));}
static void put_word(uint8_t *r,uint32_t a,uint32_t v){memcpy(r+(a&0x7fffffu),&v,4);}
static void put_half(uint8_t *r,uint32_t a,unsigned v){r[(a&0x7fffffu)^3]=(uint8_t)(v>>8);r[((a+1)&0x7fffffu)^3]=(uint8_t)v;}
static unsigned byte(const uint8_t *r,uint32_t a){return r[(a&0x7fffffu)^3];}
static void put_byte(uint8_t *r,uint32_t a,unsigned v){r[(a&0x7fffffu)^3]=(uint8_t)v;}
static bool bytes_span(uint32_t a,unsigned n){return (a&0xff800000u)==0x80000000u&&n<=0x800000u&&(a&0x7fffffu)<=0x800000u-n;}
static bool overlaps(uint32_t a,unsigned n,uint32_t b,unsigned m){return a<b+m&&b<a+n;}
static uint32_t stream_offset(uint32_t a){return bytes_span(a,1)?a&0x7fffffu:UINT32_MAX;}
static bool body_clip(const uint8_t *r,NativeTrackClip *clip,int *frame){
    uint32_t depth=word(r,0x80127ae0);if(depth>=2)return false;
    uint32_t at=0x80127ab0+24*depth,header=word(r,at+4);
    if(byte(r,at)!=1||!span(header,12))return false;
    *clip=(NativeTrackClip){.data=r,.bytes=0x800000,.table=stream_offset(word(r,at+8)),
        .scales=stream_offset(word(r,at+12)),.rotations=stream_offset(word(r,at+16)),
        .translations=stream_offset(word(r,at+20)),.flags=(uint16_t)byte(r,at+1),
        .channels=(uint16_t)half(r,header+8),.frames=(uint16_t)half(r,header+10),.byte_xor=3};
    *frame=signed_half(half(r,at+2));return true;
}
static bool body_decode(const uint8_t *r,int channel,const NativeTrackRange *avoid,unsigned avoid_count,NativeJointTrs *out){
    if(!r||!out||channel<0)return false;
    NativeTrackClip clip;int frame;NativeTRS sample;NativeJointTrs value={0};
    if(!body_clip(r,&clip,&frame)||frame<0)return false;
    clip.avoid=avoid;clip.avoid_count=avoid_count;
    if(
       !(clip.flags&8?native_keyed_clip_sample(&clip,(unsigned)channel,(unsigned)frame,&sample):
                       native_packed_clip_sample(&clip,(unsigned)channel,(unsigned)frame,&sample)))return false;
    for(unsigned i=0;i<3;i++){
        float angle=sample.rotation[i];
        if(!isfinite(angle)||angle<-32768||angle>32767||(float)(int)angle!=angle)return false;
        value.translation[i]=sample.translation[i];value.scale[i]=sample.scale[i];value.rotation[i]=(uint16_t)(int)angle;
    }
    *out=value;return true;
}
bool ps2_native_body_decode(const uint8_t *r,int channel,NativeJointTrs *out){return body_decode(r,channel,NULL,0,out);}
bool ps2_native_body_merge(const uint8_t *r,int channel,NativeJointTrs *inout){
    if(!r||!inout)return false;
    uint32_t depth=word(r,0x80127ae0);if(depth>=2||channel<0)return true;
    uint32_t at=0x80127ab0+24*depth;if(byte(r,at)!=1)return true;
    uint32_t header=word(r,at+4);if(!span(header,12)||channel>INT32_MAX-2)return false;
    if((uint32_t)channel+2u>=half(r,header+8))return true;
    NativeJointTrs value;if(!body_decode(r,channel,NULL,0,&value))return false;
    *inout=value;return true;
}
bool ps2_native_body_read(uint8_t *r,uint32_t t,uint32_t a,uint32_t s,int channel){
    if(!r)return false;uint32_t depth=word(r,0x80127ae0);
    if(depth>=2)return true;uint32_t at=0x80127ab0+24*depth;
    if(byte(r,at)!=1||channel<0)return true;
    uint32_t header=word(r,at+4);if(!span(header,12))return false;
    if(channel>INT32_MAX-2)return false;
    if((uint32_t)channel+2u>=half(r,header+8))return true;
    if(!span(t,12)||!bytes_span(a,6)||(a&1u)||!span(s,12)||
       overlaps(t,12,a,6)||overlaps(t,12,s,12)||overlaps(a,6,s,12))return false;
    /* The original stores components between reads. Keep that path for
     * destinations aliasing the descriptor or any live track storage. */
    uint32_t destinations[3]={t,a,s};unsigned sizes[3]={12,6,12};NativeTrackRange avoid[3];
    for(unsigned i=0;i<3;i++){
        if(overlaps(destinations[i],sizes[i],at,24)||overlaps(destinations[i],sizes[i],header,12)||
           overlaps(destinations[i],sizes[i],0x80127ae0,4))return false;
        avoid[i]=(NativeTrackRange){destinations[i]&0x7fffffu,sizes[i]};
    }
    NativeJointTrs value;if(!body_decode(r,channel,avoid,3,&value))return false;
    memcpy(r+(t&0x7fffffu),value.translation,12);memcpy(r+(s&0x7fffffu),value.scale,12);
    for(unsigned i=0;i<3;i++)put_half(r,a+2*i,value.rotation[i]);return true;
}
static bool timing(const uint8_t *r,uint32_t p,NativeClipTiming *out){
    if(!span(p,12)||!half(r,p+10))return false;
    *out=(NativeClipTiming){half(r,p),half(r,p+4),half(r,p+6),half(r,p+10)};return true;
}
static bool resolved(const uint8_t *r,uint32_t p,uint32_t *out){
    uint32_t bytes=word(r,0x80088ad4);if(!bytes||bytes>0x800000u)return false;
    if(p<bytes)p|=0x80000000u;
    else if(p<0x80000000u||p>=0x80000000u+bytes)return false;
    if(!span(p,12))return false;*out=p;return true;
}
/* Streams can be unaligned and resolution does not read their contents.
 * Segment/overlay identities are deliberately left to the original resolver. */
static bool stream_resolved(const uint8_t *r,uint32_t p,uint32_t *out){
    uint32_t bytes=word(r,0x80088ad4);if(!bytes||bytes>0x800000u)return false;
    if(p<bytes)p|=0x80000000u;
    else if(p<0x80000000u||p>=0x80000000u+bytes)return false;
    *out=p;return true;
}
bool ps2_native_aux_texture(const uint8_t *r,uint32_t table,int channel,uint32_t *texture){
    if(!r||!texture)return false;
    uint32_t depth=word(r,0x80127B10);if(depth>=2||channel<0)return true;
    uint32_t context=0x80127af0u+16*depth;if(byte(r,context)!=1)return true;
    uint32_t header=word(r,context+4);if(!span(header,12))return false;
    if((unsigned)channel>=half(r,header+8))return true;
    uint32_t track=word(r,context+8)+4u*(unsigned)channel;
    if((track&1u)||!bytes_span(track,4))return false;
    uint32_t index=native_aux_track_index(signed_half(half(r,context+2)),half(r,track),half(r,track+2));
    uint32_t sample=word(r,context+12)+index;if(!bytes_span(sample,1))return false;
    *texture=table+12u*byte(r,sample);return true;
}
bool ps2_native_sampling(uint8_t *r,unsigned op,uint32_t a0,uint32_t a1,uint32_t a2,Ps2NativeControlResult *out){
    if(!r||!out||op>=PS2_SAMPLE_COUNT)return false;
    bool body=op<=PS2_SAMPLE_BODY_POP;uint32_t depth_at=body?0x80127ae0u:0x80127B10u;
    uint32_t depth=word(r,depth_at);Ps2NativeControlResult result={0,false};
    if(op==PS2_SAMPLE_BODY_RESET||op==PS2_SAMPLE_AUX_RESET)put_word(r,depth_at,UINT32_MAX);
    else if(op==PS2_SAMPLE_BODY_POP||op==PS2_SAMPLE_AUX_POP){
        result.value=depth;result.returns_value=true;
        if(native_clock_signed(depth)>=0)put_word(r,depth_at,depth-1u);
    }else if(op==PS2_SAMPLE_AUX_READ){
        if(depth<2){uint32_t context=0x80127af0u+16*depth;
            if(byte(r,context)==1&&native_clock_signed(a2)>=0){
                uint32_t header=word(r,context+4);if(!span(header,12))return false;
                if(a2<half(r,header+8)){
                    uint32_t track=word(r,context+8)+4*a2;
                    if((track&1u)||!bytes_span(track,4)||!span(a0,4))return false;
                    uint32_t index=native_aux_track_index(signed_half(half(r,context+2)),half(r,track),half(r,track+2));
                    uint32_t sample=word(r,context+12)+index;if(!bytes_span(sample,1))return false;
                    put_word(r,a0,a1+12u*byte(r,sample));
                }
            }
        }
    }else{
        if(!span(a0,body?20u:12u)||native_clock_signed(depth)<-1||depth==INT32_MAX)return false;
        uint32_t next_depth=depth+1u;
        if(next_depth<2){
            uint32_t resource=word(r,a0+4),context=(body?0x80127ab0u:0x80127af0u)+(body?24u:16u)*next_depth;
            unsigned clock_bytes=body?20u:12u,context_bytes=body?24u:16u,header_bytes=body?28u:20u;
            if(overlaps(a0,clock_bytes,context,context_bytes)||overlaps(a0,clock_bytes,depth_at,4))return false;
            NativeClipTiming t={0};uint32_t streams[4]={0};
            if(resource){
                if(!span(resource,header_bytes)||overlaps(resource,header_bytes,a0,clock_bytes)||
                   overlaps(resource,header_bytes,context,context_bytes)||overlaps(resource,header_bytes,depth_at,4))return false;
                t=(NativeClipTiming){half(r,resource),half(r,resource+4),half(r,resource+6),half(r,resource+10)};
                for(unsigned i=0;i<(body?4u:2u);i++)if(!stream_resolved(r,word(r,resource+12+4*i),&streams[i]))return false;
            }
            if(body){
                NativeBodyClock clock={resource,signed_half(half(r,a0)),half(r,a0+18),word(r,a0+8),word(r,a0+12)},next;
                NativeBodyStreams keys={streams[0],streams[1],streams[2],streams[3]};NativeBodySample sample;
                if(!native_body_prepare(&clock,&t,&keys,(uint16_t)a1,a2!=0,&next,&sample))return false;
                if(sample.active){
                    put_word(r,a0+8,next.frame);put_half(r,a0+18,next.epoch);
                    put_byte(r,context+1,sample.flags);put_half(r,context+2,sample.frame);put_word(r,context+4,(uint32_t)sample.resource);
                    put_word(r,context+8,(uint32_t)sample.streams.tracks);put_word(r,context+12,(uint32_t)sample.streams.scales);
                    put_word(r,context+16,(uint32_t)sample.streams.rotations);put_word(r,context+20,(uint32_t)sample.streams.translations);
                }
                put_byte(r,context,sample.active);
            }else{
                NativeAuxClock clock={resource,signed_half(half(r,a0)),signed_half(half(r,a0+8)),half(r,a0+2),half(r,a0+10)},next;
                NativeAuxStreams keys={streams[0],streams[1]};NativeAuxSample sample;
                if(!native_aux_prepare(&clock,&t,&keys,(uint16_t)a1,a2!=0,&next,&sample))return false;
                if(sample.active){
                    put_half(r,a0+8,(uint16_t)next.frame);put_half(r,a0+10,next.epoch);put_half(r,context+2,sample.frame);
                    put_word(r,context+4,(uint32_t)sample.resource);put_word(r,context+8,(uint32_t)sample.streams.tracks);put_word(r,context+12,(uint32_t)sample.streams.samples);
                }
                put_byte(r,context,sample.active);
            }
        }
        put_word(r,depth_at,next_depth);
    }
    *out=result;return true;
}
bool ps2_native_control(uint8_t *r,unsigned op,uint32_t actor,uint32_t a1,uint32_t a2,uint32_t a3,Ps2NativeControlResult *out) {
    if(!r||!out||op>=PS2_CONTROL_COUNT)return false;
    bool body=op<=PS2_CONTROL_BODY_PREDICT,raw=op==PS2_CONTROL_BODY_NEXT||op==PS2_CONTROL_AUX_NEXT;
    if(!span(actor,raw?(body?20u:12u):0x60u))return false;
    uint32_t at=raw?actor:actor+(body?0x40u:0x54u);NativeClipTiming t={0};
    Ps2NativeControlResult result={0,true};
    if(body){
        NativeBodyClock c={word(r,at+4),signed_half(half(r,at)),half(r,at+18),word(r,at+8),word(r,at+12)},next;
        switch(op){
        case PS2_CONTROL_BODY_NEXT:
            if(!timing(r,(uint32_t)c.resource,&t)||!native_body_next(&c,&t,(uint16_t)a1,&result.value))return false;break;
        case PS2_CONTROL_BODY_SELECT:{uint32_t key;
            if(!resolved(r,a2,&key))return false;
            if((c.resource!=key||c.clip!=signed_half(a1))&&!timing(r,key,&t))return false;
            if(!native_body_select(&c,key,signed_half(a1),&t,a3,&next))return false;
            put_half(r,at,(uint16_t)next.clip);put_word(r,at+4,(uint32_t)next.resource);put_word(r,at+8,next.frame);put_word(r,at+12,next.rate);
            result.value=(uint32_t)native_clock_frame(next.frame);break;}
        case PS2_CONTROL_BODY_STOP:native_body_stop(&c);put_half(r,at,(uint16_t)c.clip);put_word(r,at+4,0);result.returns_value=false;break;
        case PS2_CONTROL_BODY_RATE:put_word(r,at+12,a1);result.value=(uint32_t)native_clock_frame(c.frame);break;
        case PS2_CONTROL_BODY_SEEK:native_body_seek(&c,signed_half(a1));put_word(r,at+8,c.frame);result.returns_value=false;break;
        case PS2_CONTROL_BODY_CROSSES:result.value=native_body_crosses(&c,signed_half(a1));break;
        case PS2_CONTROL_BODY_END_CROSSES:
        case PS2_CONTROL_BODY_DONE:
            if(!timing(r,(uint32_t)c.resource,&t))return false;
            result.value=op==PS2_CONTROL_BODY_END_CROSSES?native_body_crosses(&c,signed_half(t.frames-1u)):
                native_clock_signed(c.frame)>=native_clock_signed((uint32_t)(t.frames-1u)<<16);break;
        case PS2_CONTROL_BODY_PREDICT:result.value=(uint32_t)native_clock_frame(c.frame+c.rate);break;
        default:return false;
        }
    }else{
        NativeAuxClock c={word(r,at+4),signed_half(half(r,at)),signed_half(half(r,at+8)),half(r,at+2),half(r,at+10)},next;
        switch(op){
        case PS2_CONTROL_AUX_NEXT:{int16_t frame;
            if(!timing(r,(uint32_t)c.resource,&t)||!native_aux_next(&c,&t,(uint16_t)a1,&frame))return false;result.value=(uint32_t)(int32_t)frame;break;}
        case PS2_CONTROL_AUX_SELECT:{uint32_t key;
            if(!resolved(r,a2,&key))return false;
            if((c.resource!=key||c.program!=signed_half(a1))&&!timing(r,key,&t))return false;
            if(!native_aux_select(&c,key,signed_half(a1),&t,&next))return false;
            put_half(r,at,(uint16_t)next.program);put_word(r,at+4,(uint32_t)next.resource);put_half(r,at+8,(uint16_t)next.frame);
            result.value=(uint32_t)(int32_t)next.frame;break;}
        case PS2_CONTROL_AUX_STOP:native_aux_stop(&c);put_half(r,at,(uint16_t)c.program);put_word(r,at+4,0);result.returns_value=false;break;
        case PS2_CONTROL_AUX_SEEK:native_aux_seek(&c,signed_half(a1));put_half(r,at+8,(uint16_t)c.frame);result.returns_value=false;break;
        case PS2_CONTROL_AUX_PAUSE:put_half(r,at+2,c.flags|1u);result.returns_value=false;break;
        case PS2_CONTROL_AUX_RESUME:put_half(r,at+2,c.flags&~1u);result.returns_value=false;break;
        case PS2_CONTROL_AUX_REACHES:result.value=(int32_t)c.frame+1==signed_half(a1);break;
        case PS2_CONTROL_AUX_PENULTIMATE:
        case PS2_CONTROL_AUX_LAST:
            if(!timing(r,(uint32_t)c.resource,&t))return false;
            result.value=(int32_t)c.frame+(op==PS2_CONTROL_AUX_LAST?1:2)==t.frames;break;
        default:return false;
        }
    }
    *out=result;return true;
}
