/* Shared model callbacks. Plans are prepared before allocation/publication;
 * resource addresses and the frame allocator remain compatibility interfaces. */
static bool native_model_effect_enabled=true;
static uint64_t native_model_effect_calls[16],native_model_effect_fallbacks;
static bool native_model_effect_region(uint8_t *r,recomp_context *c,uint32_t at,unsigned bytes){
    return native_render_area(r,at,bytes)&&
        !native_camera_overlap(at,bytes,0x80124d60,0x16c0)&&
        !native_camera_overlap(at,bytes,(uint32_t)c->r29-0x200,0x280);
}
/* Recognize the fixed resource getter format, rather than executing its
 * generated instructions. No other code shape is admitted as metadata. */
static bool native_model_effect_descriptor(uint8_t *r,uint32_t getter,uint32_t *out){
    if(!native_scene_span(getter,4))return false;
    uint32_t base=getter;
    if(native_word(r,getter)==0xafa50004)base=getter-0x20;
    if(!native_scene_span(base,0x3c)||native_word(r,base+8)!=0x46524147||native_word(r,base+12)!=0x4d454e54)return false;
    uint32_t jump=0x08000000|(((base+0x20)&0x0fffffff)>>2);
    if(native_word(r,base)!=jump||native_word(r,base+4)||
       native_word(r,base+0x20)!=0xafa50004||native_word(r,base+0x24)!=0x14800003||
       native_word(r,base+0x28)!=0x00001825||native_word(r,base+0x2c)>>16!=0x3c03||
       native_word(r,base+0x30)>>16!=0x2463||native_word(r,base+0x34)!=0x03e00008||native_word(r,base+0x38)!=0x00601025)return false;
    uint32_t value=(native_word(r,base+0x2c)<<16)+(int16_t)native_word(r,base+0x30),bytes=native_word(r,base+20);
    if(bytes<0x3c||bytes>0x800000||!native_scene_span(base,bytes)||value<base||value-base>bytes-24||!native_scene_span(value,24))return false;
    *out=value;return true;
}
static bool native_model_effect_expression(uint8_t *r,recomp_context *c){
    uint32_t node=(uint32_t)c->r5,phase=(uint32_t)c->r4;
    if(phase!=0&&phase!=2){c->r2=(int32_t)0x80090000;return true;}
    if(!native_model_effect_region(r,c,node,36))return false;
    if(!phase){native_write(r,node+20,(uint32_t)native_frontend_signed(r,node+32));return true;}
    uint32_t actor=native_word(r,0x8009491c),model=native_word(r,0x80094920);
    if(!actor||!model){c->r2=(int32_t)actor;return true;}
    if(!native_model_effect_region(r,c,actor,0xa8)||!native_model_effect_region(r,c,model,48))return false;
    uint32_t descriptor;
    if(!native_model_effect_descriptor(r,native_word(r,model+44),&descriptor))return false;
    uint32_t headers=native_word(r,descriptor+16);
    if(!native_model_effect_region(r,c,headers,4))return false;
    uint32_t header=native_word(r,headers);
    if(!native_model_effect_region(r,c,header,20))return false;
    int program=(int8_t)r[((actor+0xa6)&0x7fffff)^3];
    if(program<0||program>=(int)native_frontend_half(r,header+10))program=0;
    uint32_t track=native_word(r,header+12)+4*native_word(r,node+20);
    if(!native_model_effect_region(r,c,track,4))return false;
    unsigned count=native_frontend_half(r,track),offset=native_frontend_half(r,track+2);
    uint32_t index=offset+(program<(int)count?(unsigned)program:count-1u);
    uint32_t sample=native_word(r,header+16)+index;
    if((sample&0xff800000u)!=0x80000000u)return false;
    /* The original invalidates the selector before reading the sample. */
    if(native_camera_overlap(node+32,2,sample,1)||native_camera_overlap(node+32,2,header,20)||
       native_camera_overlap(node+32,2,track,4))return false;
    uint8_t value=r[(sample&0x7fffff)^3];
    native_camera_half(r,node+32,65535);native_camera_half(r,node+28,value);c->r2=(int32_t)index;return true;
}
static bool native_model_effect_info(uint8_t *r,recomp_context *c,uint32_t actor,uint32_t *out){
    if(!native_model_effect_region(r,c,actor,16))return false;
    uint32_t model=native_word(r,actor+12);
    if(!model){*out=0;return true;}
    if(!native_model_effect_region(r,c,model,48))return false;
    uint32_t descriptor;
    if(!native_model_effect_descriptor(r,native_word(r,model+44),&descriptor)||!native_model_effect_region(r,c,descriptor,28))return false;
    uint32_t pointer=native_word(r,descriptor+24);
    if(!pointer){*out=0;return true;}
    pointer=native_resource_resolve(r,pointer);
    if(!native_model_effect_region(r,c,pointer,8))return false;
    *out=pointer;return true;
}
static bool native_model_effect_service(uint8_t *r,recomp_context *c,unsigned kind){
    if(kind==15){
        uint32_t stack=(uint32_t)c->r29;
        if(!native_scene_span(stack,8)||native_camera_overlap(stack,8,0x801261b0,24))return false;
        native_write(r,0x801261b8,(uint32_t)c->r4);
        r[0x1261b1^3]=(uint8_t)c->r5;r[0x1261b2^3]=(uint8_t)c->r6;
        c->r2=(int32_t)0x801261b0;return true;
    }
    if(kind==14){
        uint32_t output=(uint32_t)c->r4,descriptor=(uint32_t)c->r5,actor=0;
        int32_t mode=(int32_t)c->r6;uint8_t alpha=255;int16_t species=0;
        if(!native_model_effect_region(r,c,descriptor,16)||!native_scene_span(output,8)||
           native_camera_overlap(output,8,descriptor,16)||native_camera_overlap(output,8,0x800d0500,0x50)||
           native_camera_overlap(output,8,0x80124d60,0x16c0)||native_camera_overlap(output,8,0x8009491c,8)||
           native_camera_overlap(output,8,(uint32_t)c->r29-0x200,0x280))return false;
        if(mode==1){
            actor=native_word(r,0x8009491c);
            if(!native_model_effect_region(r,c,actor,32)||native_camera_overlap(output,8,actor,32))return false;
            species=(int16_t)native_frontend_signed(r,actor+26);alpha=r[((actor+29)&0x7fffff)^3];
        }
        uint8_t bytes[16];for(unsigned i=0;i<16;i++)bytes[i]=r[((descriptor+i)&0x7fffff)^3];
        NativeRenderPlan plan;
        if(!native_model_effect_combine(bytes,mode,(uint8_t)c->r7,species,alpha,&plan))return false;
        native_write(r,output,plan.command[0].first);native_write(r,output+4,plan.command[0].second);
        if(mode==1)c->r2=(int32_t)actor;return true;
    }
    if(kind==12){
        if(!native_scene_span((uint32_t)c->r29,4)||native_camera_overlap((uint32_t)c->r29,4,0x80129078,2))return false;
        native_camera_half(r,0x80129078,native_frontend_half(r,0x80129078)+1);
        c->r2=(int32_t)0x80129078;return true;
    }
    if(kind==13){
        uint32_t globals=(uint32_t)section_addresses[83]+0x6784;
        if(!native_model_effect_region(r,c,globals,8))return false;
        native_write(r,globals,0);native_write(r,globals+4,0);return true;
    }
    uint32_t actor=(uint32_t)c->r4,info;
    if(!native_model_effect_info(r,c,actor,&info))return false;
    if(kind==10||!info){c->r2=(int32_t)info;return true;}
    if(!native_model_effect_region(r,c,actor,28))return false;
    if(native_frontend_signed(r,actor+26)==0xdb){c->r2=(int32_t)info;return true;}
    uint32_t base=native_word(r,0x800cc630),globals=base+0x6784;
    if(!native_model_effect_region(r,c,globals,8)||
       native_camera_overlap(info,8,0x800cc5b0,2048)||native_camera_overlap(info,8,0x800871f4,4)||
       native_camera_overlap(info,8,0x80094904,2)||
       native_camera_overlap(info,8,globals,8))return false;
    NativeModelEffectClock clock={(uint16_t)native_frontend_half(r,info),(uint16_t)native_frontend_half(r,info+2),
        (uint16_t)native_frontend_half(r,info+4),(uint16_t)native_frontend_half(r,info+6)};
    native_model_effect_tick(&clock,(uint16_t)native_frontend_half(r,0x80094904));
    native_camera_half(r,info,clock.phase);native_camera_half(r,info+2,clock.age);
    native_camera_half(r,info+4,clock.epoch);native_camera_half(r,info+6,clock.dirty);
    native_write(r,globals,0);native_write(r,globals+4,0);
    c->r2=(int32_t)(base+0x3f44);return true;
}
static bool native_model_effect_callback(uint8_t *r,recomp_context *c,unsigned kind){
    if(kind>=16)return false;
    if(kind>=10){if(!native_model_effect_service(r,c,kind))return false;++native_model_effect_calls[kind];return true;}
    if(kind==9){if(!native_model_effect_expression(r,c))return false;++native_model_effect_calls[kind];return true;}
    uint32_t phase=(uint32_t)c->r4,node=(uint32_t)c->r5;
    if(kind==0){
        if(!phase&&!native_word(r,0x80094bb0))native_write(r,0x80094bb0,node);
        c->r2=0;++native_model_effect_calls[kind];return true;
    }
    if(phase!=2){++native_model_effect_calls[kind];return true;}
    uint32_t actor=native_word(r,0x8009491c);
    if(!native_model_effect_region(r,c,node,28)||!native_model_effect_region(r,c,actor,0x4c))return false;
    uint32_t param=native_word(r,node+20);
    unsigned param_bytes=kind==1?4:kind==2||kind==6?8:kind==4||kind==5?6:kind==8?20:36;
    if(!native_model_effect_region(r,c,param,param_bytes))return false;
    if(kind==8){
        unsigned duration=native_frontend_half(r,param+2),count=native_frontend_half(r,param+4);
        uint32_t times=native_word(r,param+8),colors=native_word(r,param+16);
        if(!duration||duration>32767||count<2||count>4096||
           !native_model_effect_region(r,c,node,32)||
           !native_model_effect_region(r,c,times,2*count)||!native_model_effect_region(r,c,colors,4*count))return false;
        for(auto input:{std::pair<uint32_t,unsigned>{actor,0x4c},{param,20},{times,2*count},{colors,4*count}})
            if(native_camera_overlap(node+24,8,input.first,input.second))return false;
        uint32_t frame=native_word(r,0x80128c00)%duration;unsigned index=count-2;
        for(unsigned i=0;i<count-1;i++){
            uint32_t first=(uint32_t)native_frontend_signed(r,times+2*i);
            uint32_t last=(uint32_t)native_frontend_signed(r,times+2*i+2);
            if(frame>=first&&frame<last){index=i;break;}
        }
        int16_t keys[2];uint8_t rgba[2][4],value[4];
        for(unsigned i=0;i<2;i++){
            keys[i]=(int16_t)native_frontend_signed(r,times+2*(index+i));
            for(unsigned j=0;j<4;j++)rgba[i][j]=r[((colors+4*(index+i)+j)&0x7fffff)^3];
        }
        if(!native_model_color(keys,rgba,2,frame,value))return false;
        for(unsigned i=0;i<3;i++)r[((node+24+i)&0x7fffff)^3]=value[i];
        native_camera_half(r,node+28,native_frontend_half(r,actor+0x1e)-0x1800);
        native_camera_half(r,node+30,native_frontend_half(r,actor+0x20)+(native_frontend_half(r,param)?0x2000:-0x2000));
        /* This callback returns its now-retired RGBA temporary, whose address
         * is observed by the scene walker even though its bytes are not live. */
        c->r2=(int32_t)((uint32_t)c->r29-0x1c);++native_model_effect_calls[kind];return true;
    }
    if(kind==4||kind==5){
        uint32_t target=native_word(r,node+4);
        if(!native_model_effect_region(r,c,target,4))return false;
        uint16_t range[3];for(unsigned i=0;i<3;i++)range[i]=(uint16_t)native_frontend_half(r,param+2*i);
        bool visible=native_model_visible((int16_t)native_frontend_signed(r,actor+0x40),
            (uint16_t)(native_word(r,actor+0x48)>>16),range,kind==5);
        uint8_t &flag=r[((target+1)&0x7fffff)^3];flag=(uint8_t)((flag&~1u)|(visible?1:0));
        c->r2=(int32_t)target;++native_model_effect_calls[kind];return true;
    }
    unsigned allocation=kind==6?0xf0:0x50;
    uint32_t top=native_word(r,0x800d0520),output=top-allocation;
    if((top&7)||!native_render_room(r,512)||output<native_word(r,0x800d0510)+512||
       !native_model_effect_region(r,c,output,allocation)||
       native_camera_overlap(output,allocation,0x80087e50,8192)||
       native_camera_overlap(output,allocation,0x800cc5b0,2048))return false;
    uint32_t setup=(uint32_t)section_addresses[83]+0x61b0;
    if(kind==6&&(!native_scene_span(setup,8)||native_camera_overlap(output,allocation,setup,8)))return false;
    for(auto input:{std::pair<uint32_t,unsigned>{node,28},{actor,0x4c},{param,param_bytes}}){
        if(native_camera_overlap(output,allocation,input.first,input.second)||
           native_camera_overlap(input.first,input.second,0x800d0500,0x50))return false;
    }
    if(native_camera_overlap(node+24,4,actor,0x4c)||native_camera_overlap(node+24,4,param,param_bytes))return false;
    NativeModelEffectInput in={};NativeModelEffectResult result;
    in.kind=kind==1?NATIVE_MODEL_LIST:kind==2?NATIVE_MODEL_TWO_LISTS:kind==3?NATIVE_MODEL_TEXTURE:
        kind==6?NATIVE_MODEL_DOUBLE_SCROLL:NATIVE_MODEL_SCROLL;
    in.output=output;in.setup=setup;in.epoch=(uint16_t)native_frontend_half(r,0x80094904);
    in.reflection=r[((actor+0x1c)&0x7fffff)^3]!=0;
    if(kind==1||kind==2||kind==6){in.list[0]=native_word(r,param);if(kind!=1)in.list[1]=native_word(r,param+4);}
    if(kind==3){
        unsigned frame=native_model_texture_frame((int16_t)native_frontend_signed(r,actor+0x1a),
            (int16_t)native_frontend_signed(r,actor+0x40),(int16_t)(native_word(r,actor+0x48)>>16),in.epoch);
        in.texture=native_word(r,param+4+4*frame);
    }
    if(kind==7){in.speed=(int16_t)native_frontend_signed(r,param);in.texture=native_word(r,param+4+4*(in.epoch&7));}
    if(!native_model_effect(&in,&result)||result.plan.count*8>allocation)return false;
    gpr ra=c->r31;c->r4=allocation;native_invoke(r,c,func_80006DEC,0x810039f0);
    if((uint32_t)c->r2!=output)ps2full_fail("Native model effect allocation",(uint32_t)c->r2);
    native_write(r,node+24,output);
    for(unsigned i=0;i<result.plan.count;i++){
        native_write(r,output+8*i,result.plan.command[i].first);native_write(r,output+8*i+4,result.plan.command[i].second);
    }
    c->r31=ra;c->r2=(int32_t)result.result;++native_model_effect_calls[kind];return true;
}
