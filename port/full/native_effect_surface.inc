/* Actor material callback: typed texture/color planners, with the existing
 * scratch allocator retained solely as an interoperability service. */
static uint64_t native_effect_surface_calls,native_effect_surface_fallbacks;
struct NativeEffectScratch {unsigned count,channels,allocation;uint8_t times[48],values[5][48];};
struct NativeEffectSurface {
    uint8_t *ram;recomp_context *cpu;uint32_t cursor,actor;unsigned layer;
    NativeRenderPlan plan;
    struct Range {uint32_t at;unsigned bytes;} inputs[128];unsigned input_count;
    NativeEffectScratch scratch[2];unsigned scratch_count;
};
static bool native_effect_surface_read(NativeEffectSurface &s,uint32_t at,unsigned bytes,unsigned alignment=4){
    if(!bytes||bytes>0x800000||(at&(alignment-1))||(at&0xff800000u)!=0x80000000u||
       (at&0x7fffffu)>0x800000u-bytes||s.input_count>=128||
       native_camera_overlap(at,bytes,s.cursor,512)||native_camera_overlap(at,bytes,0x800d0500,0x50)||
       native_camera_overlap(at,bytes,0x80124d60,0x16c0)||
       native_camera_overlap(at,bytes,(uint32_t)s.cpu->r29-0x400,0x480))return false;
    s.inputs[s.input_count++]={at,bytes};return true;
}
static bool native_effect_surface_append(NativeEffectSurface &s,const NativeRenderPlan &p){
    if(p.count>64-s.plan.count)return false;
    for(unsigned i=0;i<p.count;i++)s.plan.command[s.plan.count++]=p.command[i];return true;
}
static bool native_effect_surface_emit(NativeEffectSurface &s,uint32_t a,uint32_t b){
    if(s.plan.count==64)return false;s.plan.command[s.plan.count++]={a,b};return true;
}
static uint32_t native_effect_surface_rgba(const uint8_t *v){return (uint32_t)v[0]<<24|(uint32_t)v[1]<<16|(uint32_t)v[2]<<8|v[3];}
static bool native_effect_surface_clock(NativeEffectSurface &s,uint32_t dynamic,uint32_t *out){
    uint8_t *r=s.ram;int code=native_frontend_signed(r,dynamic),mode=native_frontend_signed(r,dynamic+2);
    if(!mode){
        uint32_t at=code==2?0x80128c38:code==3?0x80128c34:code==4?0x80128c30:0x80128c00;
        if(!native_effect_surface_read(s,at,4))return false;*out=native_word(r,at);return true;
    }
    if(!native_word(r,s.actor+0x44)){*out=0;return true;}
    if(!code)return false;
    *out=(uint32_t)((int16_t)(native_word(r,s.actor+0x48)>>16)/code);return true;
}
static bool native_effect_surface_color(NativeEffectSurface &s,uint32_t header,unsigned frame,unsigned channels,uint8_t *out){
    uint8_t *r=s.ram;int kind=native_frontend_signed(r,header),count=native_frontend_signed(r,header+4);
    uint32_t values=native_word(r,header+(channels==5?12:16));
    if(!kind){
        uint32_t at=values+frame*channels;
        if(!native_effect_surface_read(s,at,channels,1))return false;
        for(unsigned i=0;i<channels;i++)out[i]=r[((at+i)&0x7fffff)^3];return true;
    }
    uint32_t times=native_word(r,header+8);
    if((kind!=1&&kind!=2)||count<1||count>4096||
       !native_effect_surface_read(s,times,2*count,2)||!native_effect_surface_read(s,values,count*channels,1))return false;
    if(kind==1){
        if(count<2)return false;unsigned index=(unsigned)count-2;
        for(unsigned i=0;i<(unsigned)count-1;i++){
            if(frame>=(uint32_t)native_frontend_signed(r,times+2*i)&&
               frame<(uint32_t)native_frontend_signed(r,times+2*i+2)){index=i;break;}
        }
        uint8_t start=(uint8_t)native_frontend_half(r,times+2*index),end=(uint8_t)native_frontend_half(r,times+2*index+2);
        for(unsigned i=0;i<channels;i++)if(!native_effect_linear(start,end,r[((values+index*channels+i)&0x7fffff)^3],
            r[((values+(index+1)*channels+i)&0x7fffff)^3],(uint8_t)frame,&out[i]))return false;
    }else{
        if(count>48||s.scratch_count==2)return false;
        auto &scratch=s.scratch[s.scratch_count];scratch.count=count;scratch.channels=channels;
        scratch.allocation=channels==5?4*count:count;
        for(unsigned i=0;i<(unsigned)count;i++){
            scratch.times[i]=(uint8_t)native_frontend_half(r,times+2*i);
            for(unsigned j=0;j<channels;j++)scratch.values[j][i]=r[((values+i*channels+j)&0x7fffff)^3];
        }
        for(unsigned j=0;j<channels;j++)if(!native_effect_curve(scratch.times,scratch.values[j],count,(uint8_t)frame,&out[j]))return false;
        ++s.scratch_count;
    }
    return true;
}
static bool native_effect_surface_texture(NativeEffectSurface &s,uint32_t material,uint32_t frame,unsigned bank,uint32_t tmem){
    uint8_t *r=s.ram;uint32_t fixed=native_word(r,material),dynamic=native_word(r,material+4),image=0,scroll=0;bool animated=false;
    if(fixed&&!native_effect_surface_read(s,fixed,12))return false;
    if(dynamic){
        if(!native_effect_surface_read(s,dynamic,16))return false;
        uint32_t animation=native_word(r,dynamic+12);scroll=native_word(r,dynamic+4);
        if(animation){
            animated=true;
            if(!native_effect_surface_read(s,animation,8))return false;
            uint32_t count=native_word(r,animation),array=native_word(r,animation+4);
            if(!count)return false;
            unsigned index=native_frontend_signed(r,dynamic+2)==1&&frame>=count?count-1:frame%count;
            uint32_t at=array+4*index;if(!native_effect_surface_read(s,at,4))return false;image=native_word(r,at);
        }
    }
    if(!animated&&fixed)image=native_word(r,fixed);
    /* An animated entry may deliberately select NULL; do not replace it by
     * the static image when an animation sequence exists. */
    NativeRenderPlan p;
    if(image){
        if(!fixed)return false;uint32_t at=native_word(r,fixed+8);
        if(!native_effect_surface_read(s,at,12))return false;
        NativeEffectTexture t={};uint8_t *fields[]={&t.format,&t.size,&t.wrap_s,&t.wrap_t,&t.mask_s,&t.mask_t,&t.shift_s,&t.shift_t};
        for(unsigned i=0;i<8;i++)*fields[i]=r[((at+i)&0x7fffff)^3];
        t.width=(int16_t)native_frontend_signed(r,at+8);t.height=(int16_t)native_frontend_signed(r,at+10);
        if(!native_effect_texture(&t,image,tmem,bank,&p)||!native_effect_surface_append(s,p))return false;
    }
    if(scroll){
        if(!native_effect_surface_read(s,scroll,12,2))return false;
        NativeEffectScroll v={(int16_t)native_frontend_signed(r,scroll),(int16_t)native_frontend_signed(r,scroll+2),
            (int16_t)native_frontend_signed(r,scroll+4),(int16_t)native_frontend_signed(r,scroll+6),
            (int16_t)native_frontend_signed(r,scroll+8),(int16_t)native_frontend_signed(r,scroll+10)};
        if(!native_effect_scroll(&v,frame,bank,&p)||!native_effect_surface_append(s,p))return false;
    }
    return true;
}
static bool native_effect_surface_primary(NativeEffectSurface &s,uint32_t material,uint32_t *clock){
    uint8_t *r=s.ram;uint32_t dynamic=native_word(r,material+4),base=native_word(r,material+8),geometry=native_word(r,material+12);
    uint8_t alpha=r[((s.actor+29)&0x7fffff)^3];int16_t species=(int16_t)native_frontend_signed(r,s.actor+26);
    if(base){
        if(!native_effect_surface_read(s,base,12))return false;
        uint32_t combine=native_word(r,base),primitive=native_word(r,base+4),environment=native_word(r,base+8);
        if(!combine)return false;
        if(combine){
            if(!native_effect_surface_read(s,combine,16))return false;uint8_t descriptor[16];NativeRenderPlan p;
            for(unsigned i=0;i<16;i++)descriptor[i]=r[((combine+i)&0x7fffff)^3];
            if(!native_model_effect_combine(descriptor,1,(uint8_t)s.layer,species,alpha,&p)||!native_effect_surface_append(s,p))return false;
        }
        /* The original skips static colors when a dynamic color header is present. */
        bool animated=false;
        if(dynamic){if(!native_effect_surface_read(s,dynamic,16))return false;animated=native_word(r,dynamic+8)!=0;}
        if(!animated){
            if(primitive){
                if(!native_effect_surface_read(s,primitive,5,1)||!native_effect_surface_emit(s,0xe7000000,0))return false;
                uint8_t value[4];for(unsigned i=0;i<4;i++)value[i]=r[((primitive+i)&0x7fffff)^3];
                if(!native_effect_surface_emit(s,0xfa000000|alpha,native_effect_surface_rgba(value)))return false;
            }
            if(environment){
                if(!native_effect_surface_read(s,environment,4,1))return false;uint8_t value[4];
                for(unsigned i=0;i<4;i++)value[i]=r[((environment+i)&0x7fffff)^3];
                if(!native_effect_surface_emit(s,0xfb000000,native_effect_surface_rgba(value)))return false;
            }
        }
    }
    if(geometry){
        if(!native_effect_surface_read(s,geometry,8)||!native_effect_surface_emit(s,0xd9ffffff,native_word(r,geometry))||
           !native_effect_surface_emit(s,0xd7000002,native_word(r,geometry+4)))return false;
    }
    *clock=0;
    if(dynamic){
        if(!native_effect_surface_read(s,dynamic,16)||!native_effect_surface_clock(s,dynamic,clock))return false;
        uint32_t header=native_word(r,dynamic+8);
        if(header){
            if(!native_effect_surface_read(s,header,20))return false;
            int duration=native_frontend_signed(r,header+2);if(duration<=0)return false;
            unsigned frame=native_frontend_signed(r,dynamic+2)==1&&*clock>=(unsigned)duration?(unsigned)duration-1:*clock%(unsigned)duration;
            if(native_word(r,header+12)){
                uint8_t value[5];if(!native_effect_surface_color(s,header,frame,5,value)||!native_effect_surface_emit(s,0xe7000000,0))return false;
                unsigned fraction=alpha;
                if(species==0xdb){fraction=(alpha*value[3])/255;value[3]=(uint8_t)fraction;}
                if(!native_effect_surface_emit(s,0xfa000000|fraction,native_effect_surface_rgba(value)))return false;
            }
            if(native_word(r,header+16)){
                uint8_t value[4];if(!native_effect_surface_color(s,header,frame,4,value)||
                   !native_effect_surface_emit(s,0xfb000000,native_effect_surface_rgba(value)))return false;
            }
        }
    }
    uint32_t fixed=native_word(r,material);
    if(fixed){
        if(!native_effect_surface_read(s,fixed,12))return false;
        if(native_word(r,fixed)&&!geometry&&!native_effect_surface_emit(s,0xd7000002,UINT32_MAX))return false;
        if(!native_effect_surface_emit(s,0xe3001001,native_word(r,fixed+4)?0x8000:0))return false;
    }
    return native_effect_surface_texture(s,material,*clock,0,0);
}
static bool native_effect_surface_heap(NativeEffectSurface &s){
    if(!s.scratch_count)return true;
    uint8_t *r=s.ram;uint32_t pool=native_word(r,0x800ccdf0);unsigned source_inputs=s.input_count;
    if(!native_effect_surface_read(s,pool,40))return false;
    /* Keep the original callback for contended allocators. The admitted
     * service calls must not wake another game thread between reservations. */
    uint32_t message=native_word(r,pool+24);
    if(native_word(r,pool+4)!=0x800a0110||native_word(r,pool+8)!=0x800a0110||
       native_word(r,pool+12)!=1||native_word(r,pool+16)||native_word(r,pool+20)!=1||
       !native_effect_surface_read(s,message,4))return false;
    for(unsigned i=0;i<source_inputs;i++)if(native_camera_overlap(message,4,s.inputs[i].at,s.inputs[i].bytes))return false;
    struct Block{uint32_t at,bytes;};Block blocks[128];unsigned count=0;
    uint32_t at=native_word(r,pool+36),previous_end=0;
    while(at){
        if(count==128||!native_scene_span(at,8)||at<previous_end)return false;
        unsigned bytes=native_word(r,at+4);if(bytes<8||bytes>0x800000||(bytes&3)||!native_scene_span(at,bytes))return false;
        for(unsigned i=0;i<s.input_count;i++)if(native_camera_overlap(at,bytes,s.inputs[i].at,s.inputs[i].bytes))return false;
        if(native_camera_overlap(at,bytes,s.cursor,512)||native_camera_overlap(at,bytes,(uint32_t)s.cpu->r29-0x400,0x480)||
           native_camera_overlap(at,bytes,0x800d0500,0x50)||native_camera_overlap(at,bytes,0x80124d60,0x16c0))return false;
        blocks[count++]={at,bytes};previous_end=at+bytes;at=native_word(r,at);
    }
    for(unsigned group=0;group<s.scratch_count;group++){
        Block simulation[128];std::memcpy(simulation,blocks,count*sizeof(Block));
        const auto &v=s.scratch[group];unsigned needed=((v.allocation+3)&~3u)+8;
        for(unsigned allocation=0;allocation<=v.channels;allocation++){
            unsigned i=0;while(i<count&&simulation[i].bytes<needed)i++;
            if(i==count)return false;
            unsigned remainder=simulation[i].bytes-needed;
            if(remainder<=8)simulation[i].bytes=0;else{simulation[i].at+=needed;simulation[i].bytes=remainder;}
        }
    }
    return true;
}
static void native_effect_surface_scratch(NativeEffectSurface &s){
    uint8_t *r=s.ram;auto *c=s.cpu;gpr ra=c->r31;
    for(unsigned group=0;group<s.scratch_count;group++){
        const auto &v=s.scratch[group];uint32_t addresses[6];
        for(unsigned i=0;i<=v.channels;i++){
            c->r4=v.allocation;native_invoke(r,c,func_800033B4,0x81000e78);
            addresses[i]=(uint32_t)c->r2;
            if(!native_scene_span(addresses[i],v.allocation))ps2full_fail("Native surface scratch allocation",addresses[i]);
        }
        for(unsigned i=0;i<v.count;i++){
            r[((addresses[0]+i)&0x7fffff)^3]=v.times[i];
            for(unsigned j=0;j<v.channels;j++)r[((addresses[j+1]+i)&0x7fffff)^3]=v.values[j][i];
        }
        for(unsigned i=0;i<=v.channels;i++){c->r4=(int32_t)addresses[i];native_invoke(r,c,func_800033DC,0x81001030);}
    }
    c->r31=ra;
}
static bool native_effect_surface_callback(uint8_t *r,recomp_context *c){
    if((uint32_t)c->r4!=5){++native_effect_surface_calls;return true;}
    NativeEffectSurface s={};s.ram=r;s.cpu=c;s.cursor=native_word(r,0x800d0510);s.actor=native_word(r,0x8009491c);
    uint32_t node=(uint32_t)c->r5;
    if(!native_scene_span(s.actor,32)||!native_scene_span(node,24))return false;
    if(r[((s.actor+28)&0x7fffff)^3]){c->r2=(int32_t)s.actor;++native_effect_surface_calls;return true;}
    if(!native_render_room(r,512)||native_word(r,0x800d0520)<s.cursor+512||
       !native_effect_surface_read(s,node,24)||!native_effect_surface_read(s,s.actor,0xa8))return false;
    s.layer=r[((node+3)&0x7fffff)^3];uint32_t pair=native_word(r,node+20);
    if(!native_effect_surface_read(s,pair,8))return false;
    uint32_t first=native_word(r,pair),second=native_word(r,pair+4),clock=0;
    if(first){if(!native_effect_surface_read(s,first,16)||!native_effect_surface_primary(s,first,&clock))return false;}
    if(second){
        if(!first||!native_effect_surface_read(s,second,16))return false;
        uint32_t dynamic=native_word(r,second+4);unsigned offset=0;
        if(dynamic){if(!native_effect_surface_read(s,dynamic,16)||!native_effect_surface_clock(s,dynamic,&clock))return false;}else clock=0;
        uint32_t a=native_word(r,first),b=native_word(r,second);
        if(!native_effect_surface_read(s,a,12)||!native_effect_surface_read(s,b,12))return false;
        if(native_word(r,a)!=native_word(r,b))offset=0x100;
        if(!native_effect_surface_texture(s,second,clock,1,offset))return false;
    }
    if(!native_effect_surface_heap(s))return false;
    native_effect_surface_scratch(s);native_render_publish(r,&s.plan);c->r2=(int32_t)(s.cursor+s.plan.count*8);
    ++native_effect_surface_calls;return true;
}
