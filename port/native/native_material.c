#include "native_material.h"
#include <string.h>
static void emit(NativeMaterialResult *r,uint32_t a,uint32_t b) {
    r->plan.command[r->plan.count++]=(NativeRenderCommand){a,b};
}
static bool flat(unsigned shader){return shader==0||shader==5||shader==10;}
static void synchronize(NativeMaterialResult *r) {
    if(!r->state.synchronized){r->state.synchronized=1;emit(r,0xe7000000,0);}
}
static void combine(NativeMaterialResult *r,unsigned shader,unsigned alpha) {
    uint8_t m[16];memcpy(m,r->state.combiners[shader],16);
    if(alpha==255){m[12]=m[13]=m[14]=7;m[15]=0;}
    uint32_t a=0xfc000000u|((m[0]&15u)<<20)|((m[2]&31u)<<15)|((m[4]&7u)<<12)|
        ((m[6]&7u)<<9)|((m[8]&15u)<<5)|(m[10]&31u);
    uint32_t b=((uint32_t)m[1]<<28)|((m[3]&7u)<<15)|((m[5]&7u)<<12)|((m[7]&7u)<<9)|
        ((m[9]&15u)<<24)|((m[12]&7u)<<21)|((m[14]&7u)<<18)|((m[11]&7u)<<6)|((m[13]&7u)<<3)|(m[15]&7u);
    emit(r,a,b);
}
static void base_mode(NativeMaterialResult *r) {
    NativeMaterialSlot *s=&r->state.slots[r->state.active_slot];
    r->state.synchronized=1;emit(r,0xe7000000,0);s->environment=0;
    emit(r,0xf8000000,r->state.fog_color);
    uint32_t mode=r->state.render_modes[r->state.cycle][s->mode];
    if((r->state.flags&1)&&r->state.cycle==1&&(s->mode==6||s->mode==8))mode=0x107a58;
    emit(r,0xe200001c,mode|(r->state.fog?0xc8000000u:0x0c080000u));
}
static void reset(NativeMaterialResult *r) {
    NativeMaterialSlot *s=&r->state.slots[r->state.active_slot];
    s->texture=s->tile=s->matrix=0;s->sphere=0;r->state.synchronized=1;
    emit(r,0xe7000000,0);emit(r,0xfa000000u|s->alpha,s->color);emit(r,0xe3001001,0);
    emit(r,flat(s->shader)?0xd7000000u:0xd7000002u,UINT32_MAX);
    combine(r,s->shader,s->alpha);
    emit(r,0xd9ffffff,0x200404);emit(r,0xd9f2ffff,0);
    emit(r,0xdc08000a,r->state.reflection&0x1fffffffu);
    emit(r,0xdc08030a,(r->state.reflection&0x1fffffffu)+16);
    if(r->state.fog)emit(r,0xd9ffffff,0x10000);
}
static bool valid(const NativeMaterialContext *c) {
    if(!c||c->active_slot>=12||c->cycle>=6)return false;
    for(unsigned i=0;i<12;i++)if(c->slots[i].mode>11||c->slots[i].shader>=15)return false;
    return true;
}
bool native_material_reset(const NativeMaterialContext *c,NativeMaterialResult *out) {
    if(!out||!valid(c))return false;
    NativeMaterialResult r={0};r.state=*c;reset(&r);*out=r;return true;
}
bool native_material_pass_begin(const NativeMaterialContext *c,unsigned cycle,uint32_t flags,uint32_t cursor,NativeMaterialResult *out){
    if(!c||!out)return false;
    NativeMaterialResult r={0};r.state=*c;memset(r.state.slots,0,sizeof(r.state.slots));
    for(unsigned i=0;i<12;i++){
        NativeMaterialSlot *s=&r.state.slots[i];s->mode=(uint8_t)i;s->color=UINT32_MAX;s->environment=0xffffff00;s->alpha=255;
    }
    emit(&r,0xe7000000,0);emit(&r,0xe3000a01,0x100000);
    emit(&r,cycle&1?0xd9ffffff:0xd9fffffe,cycle&1?1:0);
    r.state.cycle=cycle;r.state.flags=flags;r.state.enabled=true;
    r.state.slots[0].start=cursor+24;r.state.active_slot=0;r.state.active_mode=0;*out=r;return true;
}
bool native_material_pass_end(const NativeMaterialContext *c,uint32_t cursor,NativeMaterialResult *out){
    if(!out||!valid(c))return false;
    NativeMaterialResult r={0};r.state=*c;
    if(c->active_mode!=11){
        r.state.slots[r.state.active_slot].continuation=cursor;emit(&r,0xde010000,0);
        r.state.active_mode=11;r.state.active_slot=11;
        NativeMaterialSlot *s=&r.state.slots[11];
        if(!s->start)s->start=cursor+8;
        else if(s->continuation){r.patch=s->continuation;r.patch_target=cursor+8;}
    }
    if(r.state.slots[0].continuation){
        unsigned current=0;
        while(current<11){
            unsigned next=current+1;while(next<12&&!r.state.slots[next].start)next++;
            if(next==12||!r.state.slots[current].continuation)return false;
            r.links[r.link_count].location=r.state.slots[current].continuation;
            r.links[r.link_count++].target=r.state.slots[next].start;current=next;
        }
    }
    reset(&r);if(r.state.cycle&1)emit(&r,0xd9fffffe,0);r.state.enabled=false;*out=r;return true;
}
bool native_material_prepare(const NativeMaterialContext *c,const NativeMaterialDraw *d,uint32_t cursor,NativeMaterialResult *out) {
    if(!out||!d||!valid(c)||d->shader>=15)return false;
    NativeMaterialResult r={0};r.state=*c;
    if(!c->enabled||(c->flags&2)||!d->alpha){*out=r;return true;}
    bool reflected=(d->layer>0&&d->layer<4)||d->layer==0x84||d->layer==7;
    r.sphere=reflected?d->effect:0;
    unsigned mode=(uint16_t)d->layer&15;
    if(d->alpha<255){if(mode==1)mode=5;else if(mode==2)mode=7;else if(mode==3)mode=8;else if(mode==4)mode=6;}
    if(mode>=11)return false;
    if((int32_t)mode!=c->active_mode) {
        r.state.slots[r.state.active_slot].continuation=cursor;
        emit(&r,0xde010000,0);r.state.active_mode=(int32_t)mode;r.state.active_slot=mode;
        NativeMaterialSlot *selected=&r.state.slots[mode];
        if(!selected->start)selected->start=cursor+8;
        else if(selected->continuation){r.patch=selected->continuation;r.patch_target=cursor+8;}
    }
    NativeMaterialSlot *s=&r.state.slots[r.state.active_slot];if(s->mode>=11)return false;r.state.synchronized=0;
    if(!s->initialized){base_mode(&r);reset(&r);s->initialized=1;}
    if(d->environment&255) {
        if(s->environment!=d->environment){synchronize(&r);emit(&r,0xf8000000,d->environment);
            emit(&r,0xe200001c,r.state.render_modes[r.state.cycle][s->mode]|0xc4000000u);s->environment=d->environment;}
    }else if(s->environment&255)base_mode(&r);
    if(r.sphere) {
        if(!s->sphere){
            emit(&r,0xfd100000,r.sphere==2?0x010019d0:0x01000000);
            emit(&r,0xf5100000,0x07014451);emit(&r,0xe6000000,0);emit(&r,0xf3000000,0x073ff100);
            emit(&r,0xe7000000,0);emit(&r,0xf5101000,0x14451);emit(&r,0xf2000000,0x7c07c);
            emit(&r,0xd7000002,0x11941194);emit(&r,0xd9ffffff,0x40000);emit(&r,0xd9f7ffff,0);
            emit(&r,0xfc127fff,0xfffff238);s->sphere=1;
        }
    }else{
        if(s->sphere==1)reset(&r);
        if(flat(d->shader)){
            if(!flat(s->shader))emit(&r,0xd7000000,UINT32_MAX);
            s->texture=s->tile=s->load=0;
        }else{
            if(flat(s->shader))emit(&r,0xd7000002,UINT32_MAX);
            if(d->texture&&d->load){
                if(s->texture!=d->texture||s->load!=d->load){
                    if(!d->texture_metadata||d->size>3||!r.state.texture_divisor[d->size])return false;
                    if(d->tile)emit(&r,0xde000000,d->tile_command);else emit(&r,0xe3001001,0);
                    unsigned size=d->size;uint32_t image_width=0;
                    bool direct=d->width%r.state.texture_divisor[size]==0;
                    if(!size){size=direct?2:1;if(!direct)image_width=(uint32_t)((d->width>>1)-1)&4095u;}
                    else if(direct)size=size==3?3:2;
                    else image_width=(uint32_t)(d->width-1)&4095u;
                    emit(&r,0xfd000000u|((d->format&7u)<<21)|((size&3u)<<19)|image_width,d->image);
                    emit(&r,0xde000000,d->load);s->texture=d->texture;
                }
                s->tile=d->tile;s->load=d->load;
            }
        }
        if(s->color!=d->color||s->alpha!=d->alpha){synchronize(&r);emit(&r,0xfa000000u|d->alpha,d->color);s->color=d->color;s->alpha=d->alpha;}
        if(s->shader!=d->shader){synchronize(&r);combine(&r,d->shader,d->alpha);s->shader=d->shader;}
    }
    if(s->matrix!=d->matrix){s->matrix=d->matrix;emit(&r,0xda380003,d->matrix&0x1fffffffu);}
    *out=r;return true;
}
