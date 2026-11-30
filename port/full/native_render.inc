/* Render/effect producers use typed plans. The compatibility backend and
 * unconverted transition shapes remain visible, explicit dependencies. */
static bool native_render_enabled=true;
static uint64_t native_render_closures,native_render_scissors,native_render_fades,native_render_fallbacks;
static uint64_t native_render_fade_draws,native_render_wipes,native_render_wipe_draws;
static uint64_t native_render_clears[4];
static bool native_render_area(uint8_t *r,uint32_t pointer,unsigned bytes) {
    if(!native_scene_span(pointer,bytes))return false;
    uint32_t cursor=native_word(r,0x800d0510);
    return !native_camera_overlap(pointer,bytes,cursor,512)&&
           !native_camera_overlap(pointer,bytes,0x800d0500,0x50);
}
static bool native_render_room(uint8_t *r,unsigned bytes,uint32_t cursor_pointer=0x800d0510) {
    if(!native_scene_span(cursor_pointer,4))return false;
    uint32_t cursor=native_word(r,cursor_pointer);
    return !(cursor&7)&&native_scene_span(cursor,bytes)&&
           !native_camera_overlap(cursor,bytes,cursor_pointer,4)&&
           !native_camera_overlap(cursor,bytes,0x800d0500,0x50);
}
static void native_render_publish(uint8_t *r,const NativeRenderPlan *plan,uint32_t cursor_pointer=0x800d0510) {
    if(!native_render_room(r,plan->count*8,cursor_pointer))ps2full_fail("Native render output",native_word(r,cursor_pointer));
    uint32_t cursor=native_word(r,cursor_pointer);
    for(unsigned i=0;i<plan->count;i++){
        native_write(r,cursor+8*i,plan->command[i].first);native_write(r,cursor+8*i+4,plan->command[i].second);
    }
    native_write(r,cursor_pointer,cursor+8*plan->count);
}
static bool native_render_close(uint8_t *r,recomp_context *c) {
    uint32_t settings=(uint32_t)c->r4,ortho=(uint32_t)c->r5;
    if(!native_scene_span(settings,2))return false;
    if(!native_frontend_half(r,settings)){++native_render_closures;return true;}
    if(!native_render_area(r,settings,2)||!native_render_area(r,ortho,4)||!native_render_room(r,64))return false;
    NativeRenderPlan plan;gpr ra=c->r31;
    native_render_overlay_begin(native_word(r,ortho),0x80094890,&plan);native_render_publish(r,&plan);
    unsigned mode=native_frontend_half(r,settings);
    c->r4=(int32_t)settings;c->r5=(int32_t)ortho;
    native_invoke(r,c,mode>=1&&mode<=3?func_80039700:func_80039D20,mode>=1&&mode<=3?0x8003a264:0x8003a278);
    native_render_overlay_end(&plan);native_render_publish(r,&plan);
    c->r31=ra;++native_render_closures;return true;
}
static bool native_render_clip(uint8_t *r,recomp_context *c) {
    if(!native_word(r,0x80087220)){++native_render_scissors;return true;}
    uint32_t cursor=(uint32_t)c->r4;if(!native_render_room(r,16,cursor))return false;
    NativeRenderClip clip={(int16_t)native_frontend_signed(r,0x800d0530),(int16_t)native_frontend_signed(r,0x800d0532),
        (int16_t)native_frontend_signed(r,0x800d0534),(int16_t)native_frontend_signed(r,0x800d0536)};
    NativeRenderPlan plan;native_render_scissor(&clip,&plan);native_render_publish(r,&plan,cursor);
    ++native_render_scissors;return true;
}
static bool native_render_fade_vertices(uint8_t *r,recomp_context *c) {
    uint32_t settings=(uint32_t)c->r4,ortho=(uint32_t)c->r5,top=native_word(r,0x800d0520);
    if(!native_render_area(r,settings,12)||!native_render_area(r,ortho,20)||
       !native_scene_span(top-64,64)||(top&7)||top-64<native_word(r,0x800d0510))return false;
    if(native_camera_overlap(top-64,64,settings,12)||native_camera_overlap(top-64,64,ortho,20)||
       native_camera_overlap(top-64,64,0x800d0500,0x50))return false;
    NativeFade fade={};fade.mode=(uint16_t)native_frontend_half(r,settings);fade.duration=(uint16_t)native_frontend_half(r,settings+8);
    fade.elapsed=(uint16_t)native_frontend_half(r,settings+10);
    for(unsigned i=0;i<3;i++)fade.rgb[i]=r[((settings+4+i)&0x7fffff)^3];
    float bounds[4];std::memcpy(bounds,r+((ortho+4)&0x7fffff),16);NativeEffectVertex vertices[4];
    if(!native_render_fade(&fade,bounds,vertices))return false;
    gpr ra=c->r31;c->r4=64;native_invoke(r,c,func_80006DEC,0x80039490);uint32_t target=(uint32_t)c->r2;
    if(target!=top-64)ps2full_fail("Native fade allocation",target);
    for(unsigned i=0;i<4;i++){
        uint32_t at=target+16*i;const auto &v=vertices[i];
        native_camera_half(r,at,(uint16_t)v.x);native_camera_half(r,at+2,(uint16_t)v.y);native_camera_half(r,at+4,(uint16_t)v.z);
        native_camera_half(r,at+6,0);native_camera_half(r,at+8,(uint16_t)v.s);native_camera_half(r,at+10,(uint16_t)v.t);
        for(unsigned j=0;j<4;j++)r[((at+12+j)&0x7fffff)^3]=v.rgba[j];
    }
    c->r2=(int32_t)target;c->r31=ra;++native_render_fades;return true;
}
static void native_render_vertices(uint8_t *r,uint32_t target,const NativeEffectVertex *vertices,unsigned count){
    for(unsigned i=0;i<count;i++){
        uint32_t at=target+16*i;const auto &v=vertices[i];
        native_camera_half(r,at,(uint16_t)v.x);native_camera_half(r,at+2,(uint16_t)v.y);native_camera_half(r,at+4,(uint16_t)v.z);
        native_camera_half(r,at+6,0);native_camera_half(r,at+8,(uint16_t)v.s);native_camera_half(r,at+10,(uint16_t)v.t);
        for(unsigned j=0;j<4;j++)r[((at+12+j)&0x7fffff)^3]=v.rgba[j];
    }
}
static bool native_render_wipe_vertices(uint8_t *r,recomp_context *c){
    uint32_t settings=(uint32_t)c->r4,top=native_word(r,0x800d0520);
    if(!native_render_area(r,settings,32)||!native_scene_span(top-128,128)||(top&7)||
       top-128<native_word(r,0x800d0510)||native_camera_overlap(settings,32,top-128,128)||
       native_camera_overlap(top-128,128,0x800d0500,0x50)||
       native_camera_overlap(top-128,128,0x80087e50,8192))return false;
    NativeWipe input={};input.fade.mode=(uint16_t)native_frontend_half(r,settings);
    input.fade.duration=(uint16_t)native_frontend_half(r,settings+8);input.fade.elapsed=(uint16_t)native_frontend_half(r,settings+10);
    for(unsigned i=0;i<3;i++)input.fade.rgb[i]=r[((settings+4+i)&0x7fffff)^3];
    for(unsigned i=0;i<2;i++){
        input.radius[i]=(int16_t)native_frontend_signed(r,settings+12+2*i);
        input.x[i]=(int16_t)native_frontend_signed(r,settings+16+4*i);
        input.y[i]=(int16_t)native_frontend_signed(r,settings+18+4*i);
    }
    input.angle=(uint16_t)native_frontend_half(r,settings+24);input.angle_step=(uint16_t)native_frontend_half(r,settings+26);
    NativeEffectVertex vertices[8];
    if(!native_render_wipe(&input,(const float*)(r+0x87e50),(const float*)(r+0x88e50),vertices))return false;
    gpr ra=c->r31,saved[7]={c->r16,c->r17,c->r18,c->r19,c->r20,c->r21,c->r22};
    c->r4=128;native_invoke(r,c,func_80006DEC,0x80039928);uint32_t target=(uint32_t)c->r2;
    if(target!=top-128)ps2full_fail("Native wipe allocation",target);
    native_render_vertices(r,target,vertices,8);native_camera_half(r,settings+24,input.angle+input.angle_step);
    c->r2=(int32_t)target;c->r31=ra;c->r16=saved[0];c->r17=saved[1];c->r18=saved[2];c->r19=saved[3];c->r20=saved[4];c->r21=saved[5];c->r22=saved[6];
    ++native_render_wipes;return true;
}
static bool native_render_shape(uint8_t *r,recomp_context *c,bool wipe){
    uint32_t settings=(uint32_t)c->r4,top=native_word(r,0x800d0520);unsigned bytes=wipe?128:64;
    if(!native_render_area(r,settings,wipe?32:12))return false;
    NativeRenderPlan plan;
    if(wipe)native_render_wipe_draw(top-bytes,native_word(r,settings+28),native_frontend_half(r,settings+2),&plan);
    else native_render_fade_draw(top-bytes,&plan);
    uint32_t cursor=native_word(r,0x800d0510);
    if(!native_render_room(r,plan.count*8)||top<cursor||top-cursor<bytes+plan.count*8)return false;
    gpr ra=c->r31,s0=c->r16;
    // Vertex admission completes before allocation/publication. A failed
    // shape can still run its complete original without repeating effects.
    if(!(wipe?native_render_wipe_vertices(r,c):native_render_fade_vertices(r,c)))return false;
    native_render_publish(r,&plan);
    unsigned mode=native_frontend_half(r,settings);
    if(wipe||mode!=1){
        unsigned elapsed=(native_frontend_half(r,settings+10)+1)&65535;
        native_camera_half(r,settings+10,elapsed);
        if(elapsed==native_frontend_half(r,settings+8))native_camera_half(r,settings,mode==(wipe?4:2)?0:1);
    }
    c->r31=ra;c->r16=s0;if(wipe)++native_render_wipe_draws;else ++native_render_fade_draws;return true;
}
static bool native_render_target(uint8_t *r,uint32_t at,NativeRenderTarget *out){
    if(!native_render_area(r,at,12))return false;
    out->format=(uint16_t)native_frontend_half(r,at);out->size=(uint16_t)native_frontend_half(r,at+2);
    out->width=(uint16_t)native_frontend_half(r,at+4);out->image=native_word(r,at+8);return true;
}
static bool native_render_clear_plan(uint8_t *r,bool depth,int32_t x,int32_t y,int32_t w,int32_t h,unsigned fill,NativeRenderPlan *plan){
    uint32_t target=native_word(r,0x80087220);NativeRenderTarget color={},z={};
    if(!target)return native_render_clear(nullptr,nullptr,depth,x,y,w,h,(uint16_t)fill,plan);
    if(!native_render_area(r,target,16))return false;
    uint32_t depth_target=native_word(r,target+12);
    if(depth&&!depth_target)return native_render_clear(nullptr,nullptr,depth,x,y,w,h,(uint16_t)fill,plan);
    if(!native_render_target(r,target,&color)||(depth_target&&!native_render_target(r,depth_target,&z)))return false;
    return native_render_clear(&color,depth_target?&z:nullptr,depth,x,y,w,h,(uint16_t)fill,plan);
}
static bool native_render_clear_call(uint8_t *r,recomp_context *c,bool depth){
    NativeRenderPlan plan;uint32_t sp=(uint32_t)c->r29,cursor=(uint32_t)c->r4;
    if(!native_scene_span(sp+16,depth?4:8))return false;
    if(!native_render_clear_plan(r,depth,(int32_t)c->r5,(int32_t)c->r6,(int32_t)c->r7,(int32_t)native_word(r,sp+16),depth?0:native_frontend_half(r,sp+22),&plan)||
       (plan.count&&!native_render_room(r,plan.count*8,cursor)))return false;
    if(plan.count){
        uint32_t at=native_word(r,cursor),color=native_word(r,0x80087220),z=color?native_word(r,color+12):0;unsigned bytes=plan.count*8;
        if(native_camera_overlap(at,bytes,0x80087220,4)||native_camera_overlap(at,bytes,color,16)||
           (z&&native_camera_overlap(at,bytes,z,12))||native_camera_overlap(at,bytes,sp+16,depth?4:8))return false;
    }
    if(plan.count){native_render_publish(r,&plan,cursor);c->r2=(int32_t)native_word(r,cursor);}
    ++native_render_clears[depth?1:0];return true;
}
static bool native_render_clear_node(uint8_t *r,recomp_context *c,bool depth){
    uint32_t node=(uint32_t)c->r4,camera=native_word(r,0x80094908);
    if(!native_render_area(r,camera,36)||(!depth&&!native_render_area(r,node,28)))return false;
    NativeRenderPlan plan;
    if(!native_render_clear_plan(r,depth,native_frontend_signed(r,camera+28),native_frontend_signed(r,camera+30),
       native_frontend_signed(r,camera+32),native_frontend_signed(r,camera+34),depth?0:native_frontend_half(r,node+26),&plan)||
       !native_render_room(r,plan.count*8+16))return false;
    native_render_publish(r,&plan);native_camera_command(r,0xe7000000,0);native_camera_command(r,0xe3000a01,0x100000);
    ++native_render_clears[depth?3:2];return true;
}
