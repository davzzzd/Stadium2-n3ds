/* Import native material values, prepare the complete update, then publish.
 * No generated material routines execute on an admitted plan. */
static bool native_material_enabled=true;
static uint64_t native_material_draws,native_material_resets,native_material_fallbacks,native_material_submissions;
static uint64_t native_material_bindings;
static uint64_t native_material_pass_begins,native_material_pass_ends;
static uint32_t native_resource_module(uint8_t *r,uint32_t address){
    if(address>=0x81000000u&&address<0x90000000u){
        uint32_t base=native_word(r,0x800cdd90+8*(((address>>20)&255)-16));
        if(base)address=base+(address&0xfffffu);
    }return address;
}
static uint32_t native_resource_resolve(uint8_t *r,uint32_t address){
    uint32_t size=native_word(r,0x80088ad4);
    if(address<size)return address|0x80000000u;
    if(address<0x10000000u){uint32_t base=native_word(r,0x800cdd10+8*(address>>24));return base?base+(address&0xffffffu):address;}
    if(address>=0x81000000u&&address<0x90000000u)return native_resource_module(r,address);
    return address>=0x80000000u&&address<size+0x80000000u?address:0;
}
static bool native_material_binding(uint8_t *r,recomp_context *c) {
    uint32_t node=(uint32_t)c->r4;auto *state=native_state_current(r,c);
    uint32_t model=state?(uint32_t)state->model:native_word(r,0x80096200);
    uint32_t actor=state?(uint32_t)state->actor:native_word(r,0x800961fc);
    if(!native_scene_span(node,40)||!native_scene_span(model,32)||(actor&&!native_scene_span(actor,64)))return false;
    if(native_camera_overlap(node,40,0x801278b0,24))return false;
    unsigned shader=r[((node+34)&0x7fffff)^3];uint32_t color=shader==1?UINT32_MAX:native_word(r,node+36);
    uint32_t table=native_word(r,model+24),texture=0,tile=0,load=native_word(r,node+24);
    int texture_index=native_frontend_signed(r,node+28),tile_index=native_frontend_signed(r,node+30);
    if(texture_index>=0)texture=table+12u*(unsigned)texture_index;
    if(tile_index>=0)tile=native_word(r,model+28)+12u*(unsigned)tile_index;
    if(actor){
        uint32_t value=color&255;
        for(unsigned i=0;i<3;i++){
            unsigned shift=24-8*i,channel=(color>>shift)&255;
            value|=((channel*r[((actor+0x3c+i)&0x7fffff)^3])/255)<<shift;
        }color=value;
    }
    if(!ps2_native_aux_texture(r,table,native_frontend_signed(r,node+32),&texture))return false;
    gpr ra=c->r31,s0=c->r16;
    r[0x1261b0^3]=(uint8_t)shader;native_write(r,0x801278b4,color);
    native_write(r,0x801278bc,texture);native_write(r,0x801278c0,tile);native_write(r,0x801278c4,load);
    c->r4=(int32_t)node;native_invoke(r,c,func_8003A1C8,0x8003c1c4);
    c->r31=ra;c->r16=s0;++native_material_bindings;return true;
}
static bool native_material_import(uint8_t *r,NativeMaterialContext *out) {
    uint32_t active=native_word(r,0x80127aa8),view=native_word(r,0x800961F0),camera=native_word(r,0x800961E8);
    if(active<0x801278c8u||active>=0x80127aa8u||(active-0x801278c8u)%40||
       !native_scene_span(view,36)||!native_scene_span(camera,0xa8))return false;
    NativeMaterialContext value={};value.active_slot=(active-0x801278c8u)/40;
    value.active_mode=(int32_t)native_word(r,0x80127aac);value.cycle=native_word(r,0x801278a0);
    value.synchronized=native_word(r,0x801278a8);value.flags=native_word(r,0x801278a4);
    value.enabled=native_word(r,0x80096280)!=0;value.fog=r[((view+29)&0x7fffff)^3]!=0;
    value.fog_color=native_word(r,view+32);value.reflection=native_word(r,camera+0xa4);
    for(unsigned i=0;i<12;i++){
        uint32_t at=0x801278c8+40*i;auto &s=value.slots[i];
        uint32_t *words[]={&s.initialized,&s.start,&s.continuation,&s.matrix,&s.color,&s.environment,&s.texture,&s.tile,&s.load};
        for(unsigned j=0;j<9;j++)*words[j]=native_word(r,at+4*j);
        s.mode=r[((at+36)&0x7fffff)^3];s.shader=r[((at+37)&0x7fffff)^3];s.alpha=r[((at+38)&0x7fffff)^3];s.sphere=r[((at+39)&0x7fffff)^3];
    }
    std::memcpy(value.render_modes,r+0x949a4,sizeof(value.render_modes));
    for(unsigned i=0;i<15;i++)for(unsigned j=0;j<16;j++)value.combiners[i][j]=r[(0x94aac+16*i+j)^3];
    for(unsigned i=0;i<4;i++)value.texture_divisor[i]=(int16_t)native_frontend_signed(r,0x8009647c+2*i);
    *out=value;return true;
}
static bool native_material_destination(uint8_t *r,const NativeMaterialResult *result) {
    if(!native_render_room(r,result->plan.count*8))return false;
    uint32_t cursor=native_word(r,0x800d1c70);
    if(native_camera_overlap(cursor,result->plan.count*8,0x801278a0,0x214))return false;
    if(result->patch&&(!native_scene_span(result->patch,8)||(result->patch&7)||
       native_camera_overlap(result->patch,8,0x801278a0,0x214)||native_camera_overlap(result->patch,8,0x800d0500,0x50)))return false;
    uint32_t view=native_word(r,0x800961F0),camera=native_word(r,0x800961E8);
    unsigned prefix=result->plan.count&&result->plan.command[0].first==0xde010000u?8:0;
    for(uint32_t target:{cursor,result->patch}){
        if(!target)continue;unsigned bytes=target==cursor?result->plan.count*8:8;
        if(native_camera_overlap(target,bytes,view,36)||native_camera_overlap(target,bytes,camera,0xa8)||
           native_camera_overlap(target,bytes,0x80096284,512))return false;
        if(target==result->patch&&native_camera_overlap(target,bytes,cursor+prefix,result->plan.count*8-prefix))return false;
    }
    for(unsigned i=0;i<result->link_count;i++){
        uint32_t target=result->links[i].location;
        if(!native_scene_span(target,8)||(target&7)||native_camera_overlap(target,8,0x801278a0,0x214)||
           native_camera_overlap(target,8,0x800d0500,0x50)||native_camera_overlap(target,8,view,36)||
           native_camera_overlap(target,8,camera,0xa8)||native_camera_overlap(target,8,0x80096284,512)||
           native_camera_overlap(target,8,cursor+prefix,result->plan.count*8-prefix))return false;
    }
    return true;
}
static void native_material_publish(uint8_t *r,const NativeMaterialResult *result) {
    native_render_publish(r,&result->plan);
    if(result->patch){native_write(r,result->patch,0xde010000);native_write(r,result->patch+4,result->patch_target);}
    for(unsigned i=0;i<result->link_count;i++){
        native_write(r,result->links[i].location,0xde010000);native_write(r,result->links[i].location+4,result->links[i].target);
    }
    const auto &value=result->state;
    for(unsigned i=0;i<12;i++){
        uint32_t at=0x801278c8+40*i;const auto &s=value.slots[i];
        const uint32_t words[]={s.initialized,s.start,s.continuation,s.matrix,s.color,s.environment,s.texture,s.tile,s.load};
        for(unsigned j=0;j<9;j++)native_write(r,at+4*j,words[j]);
        r[((at+36)&0x7fffff)^3]=s.mode;r[((at+37)&0x7fffff)^3]=s.shader;
        r[((at+38)&0x7fffff)^3]=s.alpha;r[((at+39)&0x7fffff)^3]=s.sphere;
    }
    native_write(r,0x80127aac,(uint32_t)value.active_mode);native_write(r,0x80127aa8,0x801278c8+40*value.active_slot);
    native_write(r,0x801278a8,value.synchronized);
}
static bool native_material_setup(uint8_t *r,recomp_context *c) {
    if(!native_word(r,0x80096280)||(native_word(r,0x801278a4)&2)||!r[0x1261b1^3]){++native_material_draws;return true;}
    NativeMaterialContext context;NativeMaterialResult result;NativeMaterialDraw draw={};
    if(!native_material_import(r,&context))return false;
    draw.layer=(int16_t)(uint16_t)c->r4;draw.matrix=(uint32_t)c->r5;
    draw.shader=r[0x1261b0^3];draw.alpha=r[0x1261b1^3];draw.effect=r[0x1261b2^3];
    draw.color=native_word(r,0x801278b4);draw.environment=native_word(r,0x801278b8);
    draw.texture=native_word(r,0x801278bc);draw.tile=native_word(r,0x801278c0);draw.load=native_word(r,0x801278c4);
    unsigned mode=(uint16_t)draw.layer&15;if(draw.alpha<255){if(mode==1)mode=5;else if(mode==2)mode=7;else if(mode==3)mode=8;else if(mode==4)mode=6;}
    bool reflected=((draw.layer>0&&draw.layer<4)||draw.layer==0x84||draw.layer==7)&&draw.effect;
    bool flat=draw.shader==0||draw.shader==5||draw.shader==10;
    if(mode>=11)return false;
    const auto &slot=context.slots[(int32_t)mode==context.active_mode?context.active_slot:mode];
    if(!reflected&&!flat&&draw.texture&&draw.load&&(!slot.initialized||slot.sphere==1||slot.texture!=draw.texture||slot.load!=draw.load)) {
        if(!native_render_area(r,draw.texture,12)||native_camera_overlap(draw.texture,12,0x801278a0,0x214))return false;
        draw.format=r[(draw.texture&0x7fffff)^3];draw.size=r[((draw.texture+1)&0x7fffff)^3];
        draw.width=(int16_t)native_frontend_signed(r,draw.texture+2);draw.image=native_word(r,draw.texture+8);draw.texture_metadata=true;
        if(draw.tile){if(!native_render_area(r,draw.tile,12)||native_camera_overlap(draw.tile,12,0x801278a0,0x214))return false;draw.tile_command=native_word(r,draw.tile+8);}
    }
    if(!native_material_prepare(&context,&draw,native_word(r,0x800d1c70),&result)||!native_material_destination(r,&result))return false;
    if(draw.texture_metadata&&result.patch&&(native_camera_overlap(result.patch,8,draw.texture,12)||
       (draw.tile&&native_camera_overlap(result.patch,8,draw.tile,12))))return false;
    native_material_publish(r,&result);r[0x1261b3^3]=result.sphere;++native_material_draws;return true;
}
static bool native_material_clear(uint8_t *r,recomp_context *c) {
    (void)c;NativeMaterialContext context;NativeMaterialResult result;
    if(!native_material_import(r,&context)||!native_material_reset(&context,&result)||!native_material_destination(r,&result))return false;
    native_material_publish(r,&result);++native_material_resets;return true;
}
static bool native_material_pass(uint8_t *r,recomp_context *c,bool end){
    NativeMaterialContext context;NativeMaterialResult result;
    if(!native_material_import(r,&context))return false;
    if(!(end?native_material_pass_end(&context,native_word(r,0x800d1c70),&result):
         native_material_pass_begin(&context,(uint32_t)c->r4,(uint32_t)c->r5,native_word(r,0x800d1c70),&result))||
       !native_material_destination(r,&result))return false;
    native_material_publish(r,&result);native_write(r,0x80096280,result.state.enabled);
    if(end)++native_material_pass_ends;
    else{
        native_write(r,0x801278a0,result.state.cycle);native_write(r,0x801278a4,result.state.flags);
        native_write(r,0x801278b0,0x00ff0000);native_write(r,0x801278b4,UINT32_MAX);native_write(r,0x801278b8,0xffffff00);
        native_write(r,0x801278bc,0);native_write(r,0x801278c0,0);native_write(r,0x801278c4,0);++native_material_pass_begins;
    }return true;
}
static void native_material_submit(uint8_t *r,recomp_context *c) {
    if(!native_material_enabled){func_8003D920_original(r,c);return;}
    uint32_t address=(uint32_t)c->r4;bool clear=c->r5!=0;gpr ra=c->r31;
    if(native_word(r,0x80096280)&&!(native_word(r,0x801278a4)&2)&&r[0x1261b1^3]) {
        if(address){
            if(!native_render_room(r,8))ps2full_fail("Native material submission",native_word(r,0x800d1c70));
            uint32_t at=native_word(r,0x800d1c70);native_write(r,0x800d1c70,at+8);native_write(r,at,0xde000000);
            address=native_resource_module(r,address);
            native_write(r,at+4,address);
        }
        if(clear)native_invoke(r,c,func_8003CC84,0x8003d9e0);
    }
    c->r31=ra;++native_material_submissions;
}
