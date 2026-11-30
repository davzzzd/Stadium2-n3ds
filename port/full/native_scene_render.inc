/* Remaining scene orchestration uses host locals. Legacy node storage and
 * command submission are explicit boundaries, not a second CPU evaluator. */
static bool native_scene_render_enabled=true;
static uint64_t native_scene_render_calls[20],native_scene_render_fallbacks;
static bool native_scene_reference(uint8_t *r,recomp_context *c){
    uint32_t node=(uint32_t)c->r4;if(!native_scene_span(node,28))return false;
    uint32_t target=native_word(r,node+24);
    if(target&&!native_scene_span(target,20))return false;
    gpr ra=c->r31;
    if(target&&(r[((target+1)&0x7fffff)^3]&1)){
        NativeSceneBridge b={r,c};
        native_scene_callback(&b,target,native_word(r,target+16),2);
        // Phase 2 callbacks may change the node type or handler table.
        native_scene_visit(&b,target,2);
    }
    c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,0x8003a4bc);
    c->r31=ra;++native_scene_render_calls[0];return true;
}
static bool native_scene_group(uint8_t *r,recomp_context *c,bool scoped){
    uint32_t node=(uint32_t)c->r4;if(!native_scene_span(node,16))return false;
    gpr ra=c->r31;
    if(scoped)native_write(r,0x8009490c,node);
    native_invoke(r,c,func_8003A2C8,scoped?0x8003a7e0:0x8003c380);
    if(scoped)native_write(r,0x8009490c,0);
    c->r31=ra;++native_scene_render_calls[scoped?1:2];return true;
}
static bool native_scene_selector(uint8_t *r,recomp_context *c){
    uint32_t node=(uint32_t)c->r4;if(!native_scene_span(node,28))return false;
    uint32_t child=native_word(r,node+12);int index=native_frontend_signed(r,node+26);
    for(int i=0;i<index;i++){
        if(!native_scene_span(child,12))return false;child=native_word(r,child+8);
    }
    if(!native_scene_span(child,2))return false;
    gpr ra=c->r31;
    if(r[((child+1)&0x7fffff)^3]&1){
        // Selectors deliberately omit the phase 2 callback.
        NativeSceneBridge b={r,c};native_scene_visit(&b,child,2);
    }
    c->r31=ra;++native_scene_render_calls[3];return true;
}
static bool native_scene_matrix(uint8_t *r,recomp_context *c,unsigned kind){
    uint32_t node=(uint32_t)c->r4;unsigned size=kind==0?44:kind==1?92:44;
    if(!native_scene_span(node,size))return false;
    auto *s=native_state_current(r,c);unsigned depth=s?s->depth:native_word(r,0x80126008);
    if(depth>=31||native_camera_overlap(node,size,0x80124d60,0x16c0)||
       native_camera_overlap(node,size,0x800d0500,0x50))return false;
    uint32_t top=native_word(r,0x800d0520),cursor=native_word(r,0x800d0510);
    if(top<cursor||top-cursor<64||!native_general_buffer(top-64)||
       native_camera_overlap(node,size,top-64,64))return false;
    float parent[16];NativeJointState value={};
    if(s)std::memcpy(parent,s->world[depth],64);else std::memcpy(parent,r+0x124f68+64*depth,64);
    if(kind==0){
        NativeJointTrs trs={};std::memcpy(trs.translation,r+((node+24)&0x7fffff),12);
        for(unsigned i=0;i<3;i++)trs.rotation[i]=(uint16_t)native_frontend_half(r,node+36+2*i);
        NativeJointTrig trig={(const float*)(r+0x87e50),(const float*)(r+0x88e50),4096};
        if(!native_actor_transform(&trig,&trs,parent,value.world))return false;
    }else if(kind==1){
        float local[16];std::memcpy(local,r+((node+28)&0x7fffff),64);
        if(!native_matrix_concat(local,parent,value.world))return false;
    }else{
        NativeJointCamera camera;float translation[3],scale;
        std::memcpy(translation,r+((node+28)&0x7fffff),12);std::memcpy(&scale,r+((node+40)&0x7fffff),4);
        if(!native_state_camera(r,c,&camera)||!native_actor_billboard(parent,&camera,translation,scale,value.world))return false;
    }
    gpr ra=c->r31,s0=c->r16,s1=c->r17;
    native_general_publish(r,c,depth+1,0,&value);
    c->r4=(int32_t)node;
    if(kind==0)native_invoke(r,c,func_8003A2C8,0x8003b5dc);
    else if(!native_frontend_draw(r,c,false))ps2full_fail("Native scene matrix draw",node);
    native_state_pop(r,c,false);c->r31=ra;c->r16=s0;c->r17=s1;
    ++native_scene_render_calls[4+kind];return true;
}
static bool native_scene_attachment(uint8_t *r,recomp_context *c){
    auto *s=native_state_current(r,c);uint32_t actor=s?(uint32_t)s->actor:native_word(r,0x8009491c);
    if(actor){
        if(!native_scene_span(actor,0xa8))return false;
        unsigned count=r[((actor+0xa7)&0x7fffff)^3];
        if(count<12){
            unsigned depth=s?s->depth:native_word(r,0x80126008);uint32_t entry=actor+0xa8+16*count;
            if(depth>=32||!native_scene_span(entry,16)||native_camera_overlap(actor,0x168,0x80124d60,0x16c0))return false;
            float position[3];
            if(s)std::memcpy(position,s->world[depth]+12,12);else std::memcpy(position,r+0x124f68+64*depth+48,12);
            r[((actor+0xa7)&0x7fffff)^3]=(uint8_t)(count+1);
            uint16_t id=(uint16_t)c->r4;r[(entry&0x7fffff)^3]=(uint8_t)(id>>8);r[((entry+1)&0x7fffff)^3]=(uint8_t)id;
            std::memcpy(r+((entry+4)&0x7fffff),position,12);
        }
    }
    ++native_scene_render_calls[7];return true;
}
static bool native_scene_attachment_node(uint8_t *r,recomp_context *c){
    uint32_t node=(uint32_t)c->r4;if(!native_scene_span(node,28))return false;
    // Prepare the attachment before any nested traversal. Restore the input
    // register if admission fails so the original sees its untouched ABI.
    gpr ra=c->r31,input=c->r4;c->r4=native_frontend_signed(r,node+24);
    if(!native_scene_attachment(r,c)){c->r4=input;return false;}
    c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,0x8003c364);
    c->r31=ra;++native_scene_render_calls[8];return true;
}
static bool native_scene_initialize(uint8_t *r,recomp_context *c,bool scale){
    auto *s=native_state_current(r,c);
    if(scale){
        float initial[3];std::memcpy(initial,r+0x948e4,12);
        native_write(r,0x80126190,0);std::memcpy(r+0x126010,initial,12);
        if(s){s->scale_depth=0;std::memcpy(s->scale[0],initial,12);}
    }else{
        uint32_t buffer=(uint32_t)c->r4,top=native_word(r,0x800d0520);
        if(!native_general_buffer(buffer))return false;
        if(!buffer&&((top&7)||top<native_word(r,0x800d0510)+64||!native_general_buffer(top-64)))return false;
        float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};gpr ra=c->r31;
        native_write(r,0x80126008,0);r[0x125fe8^3]=0;std::memcpy(r+0x124f68,identity,64);
        if(!buffer){c->r4=64;native_invoke(r,c,func_80006DEC,0x800390ac);buffer=(uint32_t)c->r2;}
        native_write(r,0x80125f68,buffer);
        if(!ps2_native_matrix_encode_value(r,buffer,identity))ps2full_fail("Native identity allocation",buffer);
        if(s){s->depth=0;s->separate[0]=0;s->fixed[0]=buffer;std::memcpy(s->world[0],identity,64);}
        c->r31=ra;
    }
    ++native_scene_render_calls[scale?16:15];return true;
}
static bool native_scene_view(uint8_t *r,recomp_context *c){
    uint32_t node=(uint32_t)c->r4;if(!native_scene_span(node,40))return false;
    gpr ra=c->r31,s0=c->r16,s1=c->r17;
    if(native_word(r,node+12)){
        uint32_t top=native_word(r,0x800d0520),cursor=native_word(r,0x800d0510);
        if(!native_render_area(r,node,40)||!native_render_room(r,40)||top<cursor||top-cursor<224||
           (top&7)||!native_general_buffer(top-184)||!native_render_area(r,top-120,120)||
           native_camera_overlap(node,40,top-184,184)||native_camera_overlap(node,40,0x80124d60,0x16c0)||
           native_camera_overlap(top-184,184,0x80124d60,0x16c0)||native_camera_overlap(top-184,184,0x80087e50,8192))return false;
        r[((node+29)&0x7fffff)^3]=0;native_write(r,node+32,UINT32_MAX);
        c->r4=120;native_invoke(r,c,func_80006DEC,0x8003a824);uint32_t lights=(uint32_t)c->r2;
        native_write(r,node+36,lights);
        for(unsigned i:{28u,30u,31u})r[((node+i)&0x7fffff)^3]=0;
        for(unsigned i=0;i<3;i++)r[((lights+i)&0x7fffff)^3]=0;
        native_camera_command(r,0xd980f9fa,0);native_camera_command(r,0xd9ffffff,0x200404);
        native_camera_command(r,0xd7000000,0);native_camera_command(r,0xe3000a01,0x100000);
        native_invoke(r,c,func_8003E7A0,0x8003a8b8);native_invoke(r,c,func_8003ED08,0x8003a8c0);
        c->r4=0;native_invoke(r,c,func_80039070,0x8003a8cc);native_invoke(r,c,func_800393C0,0x8003a8d4);
        auto *s=native_state_current(r,c);unsigned depth=s?s->depth:native_word(r,0x80126008);
        uint32_t fixed=s?(uint32_t)s->fixed[depth]:native_word(r,0x80125f68+4*depth);
        native_camera_command(r,0xda380003,fixed&0x1fffffffu);native_write(r,0x80094910,node);
        c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,0x8003a938);native_write(r,0x80094910,0);
    }
    native_camera_half(r,node+26,native_frontend_half(r,0x80094904));
    c->r31=ra;c->r16=s0;c->r17=s1;++native_scene_render_calls[11];return true;
}
static bool native_scene_pass(uint8_t *r,recomp_context *c,unsigned projection){
    uint32_t node=(uint32_t)c->r4;
    if(native_word(r,0x80094914)){++native_scene_render_calls[12+projection];return true;}
    if(!native_scene_span(node,16))return false;
    if(!native_word(r,node+12)){++native_scene_render_calls[12+projection];return true;}
    if(projection){
        uint32_t camera=native_word(r,0x80094908);unsigned bytes=projection==1?16:40;
        if(!native_render_area(r,node,16)||!native_render_area(r,camera,0xa8)||!native_render_room(r,bytes))return false;
        if(projection==1){
            native_camera_command(r,0xdb0e0000,65535);native_camera_command(r,0xda380007,native_word(r,camera+0x40)&0x1fffffffu);
        }else{
            uint32_t ref=native_word(r,camera+0xa4)&0x1fffffffu;
            native_camera_command(r,0xdc08000a,ref);native_camera_command(r,0xdc08030a,ref+16);
            native_camera_command(r,0xdb0e0000,native_frontend_half(r,camera+40));
            native_camera_command(r,0xda380007,native_word(r,camera+36)&0x1fffffffu);
            native_camera_command(r,0xda380005,native_word(r,camera+96)&0x1fffffffu);
        }
        gpr ra=c->r31;native_invoke(r,c,func_8003A960,projection==1?0x8003aa48:0x8003ab58);c->r31=ra;
    }else{
        gpr ra=c->r31;native_write(r,0x80094914,node);
        c->r4=r[((node+2)&0x7fffff)^3]&7;c->r5=(int32_t)native_word(r,0x80094900);
        native_invoke(r,c,func_8003DB38,0x8003a9a8);c->r4=(int32_t)node;
        native_invoke(r,c,func_8003A2C8,0x8003a9b0);native_invoke(r,c,func_8003DD2C,0x8003a9b8);
        native_write(r,0x80094914,0);c->r31=ra;
    }
    ++native_scene_render_calls[12+projection];return true;
}
static bool native_scene_effect_space(uint8_t *r,uint32_t node,unsigned node_bytes,uint32_t actor,unsigned allocation){
    uint32_t top=native_word(r,0x800d0520),cursor=native_word(r,0x800d0510);
    if(!native_render_area(r,node,node_bytes)||!native_render_area(r,actor,0x168)||
       !native_render_room(r,512)||(top&7)||top<cursor||top-cursor<allocation+512||
       !native_general_buffer(top-allocation)||!native_scene_span(top-allocation,allocation))return false;
    for(uint32_t target:{node,actor})if(native_camera_overlap(target,target==node?node_bytes:0x168,top-allocation,allocation)||
       native_camera_overlap(target,target==node?node_bytes:0x168,0x80124d60,0x16c0))return false;
    return !native_camera_overlap(top-allocation,allocation,0x800cc5b0,2048)&&
           !native_camera_overlap(top-allocation,allocation,0x80087e50,8192)&&
           !native_camera_overlap(top-allocation,allocation,0x800d0500,0x50)&&
           !native_camera_overlap(top-allocation,allocation,0x80124d60,0x16c0);
}
static bool native_scene_model_shadow(uint8_t *r,recomp_context *c){
    uint32_t node=(uint32_t)c->r4;auto *s=native_state_current(r,c);
    uint32_t actor=s?(uint32_t)s->actor:native_word(r,0x8009491c);unsigned depth=s?s->depth:native_word(r,0x80126008);
    if(depth>=31||!native_scene_effect_space(r,node,42,actor,64))return false;
    float parent[16];if(s)std::memcpy(parent,s->world[depth],64);else std::memcpy(parent,r+0x124f68+64*depth,64);
    NativeJointTrs trs={};trs.translation[0]=parent[12];trs.translation[2]=parent[14];trs.rotation[1]=(uint16_t)native_frontend_half(r,actor+32);
    NativeJointTrig trig={(const float*)(r+0x87e50),(const float*)(r+0x88e50),4096};NativeJointState value={};
    if(!native_actor_local(&trig,&trs,value.world))return false;
    gpr ra=c->r31,s0=c->r16;uint32_t fixed=native_general_publish(r,c,depth+1,0,&value);
    c->r4=0;c->r5=(int32_t)fixed;native_invoke(r,c,func_8003D888,0x8003b3f4);
    c->r4=0x01000d90;c->r5=1;native_invoke(r,c,func_8003DA20,0x8003b400);
    native_state_pop(r,c,false);c->r31=ra;c->r16=s0;++native_scene_render_calls[17];return true;
}
static bool native_scene_attachment_find(uint8_t *r,uint32_t actor,int id,uint32_t *found){
    if(!native_scene_span(actor,0xa8))return false;
    unsigned count=r[((actor+0xa7)&0x7fffff)^3];if(count>12||!native_scene_span(actor,0xa8+16*count))return false;
    *found=0;for(unsigned i=0;i<count;i++){
        uint32_t at=actor+0xa8+16*i;
        if(id==(int)native_frontend_half(r,at)){*found=at+4;break;}
    }return true;
}
static bool native_scene_attachment_lookup(uint8_t *r,recomp_context *c){
    uint32_t found,out=(uint32_t)c->r6;
    if(!native_scene_attachment_find(r,(uint32_t)c->r4,(int16_t)(uint16_t)c->r5,&found)||
       (found&&out&&!native_scene_span(out,12)))return false;
    if(found&&out)for(unsigned i=0;i<3;i++)native_write(r,out+4*i,native_word(r,found+4*i));
    c->r2=(int32_t)found;++native_scene_render_calls[19];return true;
}
static bool native_scene_effect_shadow(uint8_t *r,recomp_context *c){
    uint32_t node=(uint32_t)c->r4;auto *s=native_state_current(r,c);
    uint32_t actor=s?(uint32_t)s->actor:native_word(r,0x8009491c),found;unsigned depth=s?s->depth:native_word(r,0x80126008);
    if(depth>=31||!native_scene_effect_space(r,node,32,actor,80)||!native_scene_attachment_find(r,actor,100,&found))return false;
    unsigned flags=r[((actor+2)&0x7fffff)^3];NativeJointState value={};uint8_t alpha=0;
    if(flags&0x40){
        float parent[16];if(s)std::memcpy(parent,s->world[depth],64);else std::memcpy(parent,r+0x124f68+64*depth,64);
        NativeJointTrig trig={(const float*)(r+0x87e50),(const float*)(r+0x88e50),4096};
        if(!native_actor_shadow(&trig,parent,(uint16_t)native_frontend_half(r,actor+32),
           (int16_t)native_frontend_signed(r,node+26),(int16_t)native_frontend_signed(r,node+28),value.world,&alpha))return false;
    }
    uint32_t dl=native_resource_resolve(r,native_frontend_signed(r,node+24)?0x01000d08:0x01000c80);
    gpr ra=c->r31,s0=c->r16,s1=c->r17;c->r4=16;native_invoke(r,c,func_80006DEC,0x8003c3c8);uint32_t commands=(uint32_t)c->r2;
    if(!found){c->r4=100;if(!native_scene_attachment(r,c))ps2full_fail("Native shadow attachment",actor);}
    if(flags&0x40){
        uint32_t fixed=native_general_publish(r,c,depth+1,0,&value);
        native_write(r,commands+8,0xde010000);native_write(r,commands+12,dl);native_write(r,commands,0xfb000000);native_write(r,commands+4,alpha);
        c->r4=(r[((actor+2)&0x7fffff)^3]&2)?7:6;c->r5=(int32_t)fixed;native_invoke(r,c,func_8003D888,0x8003c62c);
        native_camera_command(r,0xf8000000,0xffffff00);native_camera_command(r,0xfa000000|r[((actor+29)&0x7fffff)^3],UINT32_MAX);
        c->r4=commands&0x1fffffffu;c->r5=1;native_invoke(r,c,func_8003DA20,0x8003c68c);
        c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,0x8003c694);native_state_pop(r,c,false);
    }
    c->r31=ra;c->r16=s0;c->r17=s1;++native_scene_render_calls[18];return true;
}
