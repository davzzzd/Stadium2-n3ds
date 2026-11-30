#include "native_controller.h"
#include <stddef.h>
int32_t native_clock_signed(uint32_t v){return v<=INT32_MAX?(int32_t)v:-1-(int32_t)(UINT32_MAX-v);}
static int16_t short_signed(uint16_t v){return (int16_t)(v<=INT16_MAX?(int32_t)v:-1-(int32_t)(UINT16_MAX-v));}
int32_t native_clock_frame(uint32_t bits){return short_signed((uint16_t)(bits>>16));}
static bool timing_valid(const NativeClipTiming *t){return t&&t->frames;}
bool native_body_select(const NativeBodyClock *c,uint64_t resource,int16_t clip,const NativeClipTiming *t,uint32_t rate,NativeBodyClock *out) {
    if(!c||!out)return false;NativeBodyClock value=*c;
    if(c->resource!=resource||c->clip!=clip){if(!resource||!timing_valid(t))return false;
        value.resource=resource;value.clip=clip;value.frame=((uint32_t)t->start<<16)-rate;}
    value.rate=rate;*out=value;return true;
}
bool native_aux_select(const NativeAuxClock *c,uint64_t resource,int16_t program,const NativeClipTiming *t,NativeAuxClock *out) {
    if(!c||!out)return false;NativeAuxClock value=*c;
    if(c->resource!=resource||c->program!=program){if(!resource||!timing_valid(t))return false;
        value.resource=resource;value.program=program;value.frame=short_signed((uint16_t)(t->start-1u));}
    *out=value;return true;
}
bool native_body_next(const NativeBodyClock *c,const NativeClipTiming *t,uint16_t epoch,uint32_t *out) {
    if(!c||!out||!c->resource||!timing_valid(t))return false;
    uint32_t next=c->frame;
    if(c->epoch!=epoch){next+=c->rate;int32_t frame=native_clock_frame(next);uint16_t replacement;
        if(native_clock_signed(c->rate)>=0){
            if(frame<t->frames){*out=next;return true;}
            replacement=(t->flags&2)?(uint16_t)(t->frames-1):t->loop;
        }else{
            if(frame>=short_signed(t->loop)){*out=next;return true;}
            replacement=(t->flags&2)?t->loop:(uint16_t)(t->frames-1);
        }
        next=(next&65535u)|((uint32_t)replacement<<16);
    }
    *out=next;return true;
}
bool native_aux_next(const NativeAuxClock *c,const NativeClipTiming *t,uint16_t epoch,int16_t *out) {
    if(!c||!out||!c->resource||!timing_valid(t))return false;int16_t next=c->frame;
    if(c->epoch!=epoch){next=short_signed((uint16_t)((uint16_t)next+1u));
        if((int32_t)next>=t->frames)next=(t->flags&2)?short_signed((uint16_t)(t->frames-1)):short_signed(t->loop);}
    *out=next;return true;
}
bool native_body_update(const NativeBodyClock *c,const NativeClipTiming *t,uint16_t epoch,bool enabled,NativeBodyClock *out) {
    if(!c||!out)return false;NativeBodyClock value=*c;
    if(c->resource){if(enabled&&!native_body_next(c,t,epoch,&value.frame))return false;value.epoch=epoch;}
    *out=value;return true;
}
bool native_aux_update(const NativeAuxClock *c,const NativeClipTiming *t,uint16_t epoch,bool enabled,NativeAuxClock *out) {
    if(!c||!out)return false;NativeAuxClock value=*c;
    if(c->resource){if(enabled&&!(c->flags&1)&&!native_aux_next(c,t,epoch,&value.frame))return false;value.epoch=epoch;}
    *out=value;return true;
}
bool native_body_prepare(const NativeBodyClock *c,const NativeClipTiming *t,const NativeBodyStreams *streams,uint16_t epoch,bool enabled,NativeBodyClock *out,NativeBodySample *sample) {
    if(!c||!out||!sample||(c->resource&&(!t||!streams)))return false;
    NativeBodyClock next;NativeBodySample value={0};
    if(!native_body_update(c,t,epoch,enabled,&next))return false;
    if(c->resource){int32_t frame=native_clock_frame(next.frame);value.resource=c->resource;value.streams=*streams;
        value.frame=frame<0?0:(uint16_t)frame;value.flags=(uint8_t)t->flags;value.active=true;}
    *out=next;*sample=value;return true;
}
bool native_aux_prepare(const NativeAuxClock *c,const NativeClipTiming *t,const NativeAuxStreams *streams,uint16_t epoch,bool enabled,NativeAuxClock *out,NativeAuxSample *sample) {
    if(!c||!out||!sample||(c->resource&&(!t||!streams)))return false;
    NativeAuxClock next;NativeAuxSample value={0};
    if(!native_aux_update(c,t,epoch,enabled,&next))return false;
    if(c->resource){value.resource=c->resource;value.streams=*streams;value.frame=next.frame<0?0:(uint16_t)next.frame;value.active=true;}
    *out=next;*sample=value;return true;
}
uint32_t native_aux_track_index(int16_t frame,uint16_t count,uint16_t offset) {
    return (uint32_t)offset+((int32_t)frame<count?(uint32_t)(int32_t)frame:(uint32_t)count-1u);
}
bool native_body_crosses(const NativeBodyClock *c,int16_t target) {
    if(!c)return false;int32_t now=native_clock_signed(c->frame),next=native_clock_signed(c->frame+c->rate);
    int32_t threshold=native_clock_signed((uint32_t)(uint16_t)target<<16);
    return native_clock_signed(c->rate)>=0?now<threshold&&next>=threshold:now>threshold&&next<=threshold;
}
void native_body_stop(NativeBodyClock *c){if(c){c->resource=0;c->clip=-1;}}
void native_aux_stop(NativeAuxClock *c){if(c){c->resource=0;c->program=-1;}}
void native_body_seek(NativeBodyClock *c,int16_t frame){if(c)c->frame=((uint32_t)(uint16_t)frame<<16)-c->rate;}
void native_aux_seek(NativeAuxClock *c,int16_t frame){if(c)c->frame=short_signed((uint16_t)((uint16_t)frame-1u));}
