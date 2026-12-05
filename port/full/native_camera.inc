/* Native camera preparation/publication. Post-camera overlays and the frame
 * allocator retain explicit compatibility calls. */
static bool native_camera_enabled=true;
static uint64_t native_camera_calls,native_camera_fallbacks;
static bool native_camera_overlap(uint32_t a,unsigned an,uint32_t b,unsigned bn) {
    return an&&bn&&a<b+bn&&b<a+an;
}
static void native_camera_half(uint8_t *r,uint32_t a,unsigned v) {
    r[(a&0x7fffff)^3]=(uint8_t)(v>>8);r[((a+1)&0x7fffff)^3]=(uint8_t)v;
}
static void native_camera_command(uint8_t *r,uint32_t a,uint32_t b) {
    uint32_t at=native_word(r,0x800d0510);
    native_write(r,at,a);native_write(r,at+4,b);native_write(r,0x800d0510,at+8);
}
static bool native_camera_node(uint8_t *r,recomp_context *c) {
    uint32_t node=(uint32_t)c->r4,top=native_word(r,0x800d0520),commands=native_word(r,0x800d0510);
    if(!native_scene_span(node,0xce)||!native_scene_span(commands,16)||(commands&7)||
       !native_scene_span(top-240,240)||(top&7)||top-240<commands+16)return false;
    // All arithmetic/admission precedes allocations, pointer writes and
    // command publication. In particular, outputs cannot alias camera inputs.
    if(native_camera_overlap(node,0xce,top-240,240)||native_camera_overlap(node,0xce,commands,16))return false;
    for(uint32_t at:{node,top-240,commands}) {
        unsigned bytes=at==node?0xce:at==commands?16:240;
        if(native_camera_overlap(at,bytes,0x800d0500,0x50)||
           native_camera_overlap(at,bytes,0x80124d60,0x6c0)||
           native_camera_overlap(at,bytes,(uint32_t)c->r29-0x200,0x280))return false;
    }
    NativeCameraInput input={};NativeCameraOutput output;
    for(unsigned i=0;i<4;i++)input.viewport[i]=(int16_t)native_frontend_signed(r,node+0x1c+2*i);
    std::memcpy(input.ortho,r+((node+0x44)&0x7fffff),28);
    std::memcpy(input.perspective,r+((node+0x2c)&0x7fffff),20);
    std::memcpy(input.eye,r+((node+0xa8)&0x7fffff),12);
    std::memcpy(input.target,r+((node+0xb4)&0x7fffff),12);
    std::memcpy(input.up,r+((node+0xc0)&0x7fffff),12);
    if(!native_camera_prepare(&input,&output))return false;
    gpr ra=c->r31,s0=c->r16,s1=c->r17,s2=c->r18,s3=c->r19;
    uint32_t buffers[5];unsigned sizes[]={16,64,64,64,32},offsets[]={0x18,0x40,0x24,0x60,0xa4};
    uint32_t returns[]={0x8003a4f0,0x8003a500,0x8003a510,0x8003a524,0x8003a534};
    for(unsigned i=0;i<5;i++) {
        c->r4=sizes[i];native_invoke(r,c,func_80006DEC,returns[i]);buffers[i]=(uint32_t)c->r2;
        top-=sizes[i];if(buffers[i]!=top)ps2full_fail("Native camera allocation",buffers[i]);
        native_write(r,node+offsets[i],buffers[i]);
    }
    for(unsigned i:{0u,1u,2u,4u,5u,6u})native_camera_half(r,buffers[0]+2*i,output.viewport[i]);
    native_camera_command(r,0xdc080008u,buffers[0]&0x1fffffffu);
    native_camera_command(r,output.scissor[0],output.scissor[1]);
    std::memcpy(r+(buffers[1]&0x7fffff),output.ortho_fixed,64);
    std::memcpy(r+(buffers[2]&0x7fffff),output.perspective_fixed,64);
    native_camera_half(r,node+0x28,output.normalization);
    std::memcpy(r+((node+0x64)&0x7fffff),output.view,64);
    std::memcpy(r+(buffers[3]&0x7fffff),output.view_fixed,64);
    for(unsigned axis=0;axis<2;axis++) {
        uint32_t at=buffers[4]+16*axis;
        for(unsigned i=0;i<8;i++)r[((at+i)&0x7fffff)^3]=(axis&&(i==1||i==5))?128:0;
        for(unsigned i=0;i<3;i++)r[((at+8+i)&0x7fffff)^3]=(uint8_t)output.reflection[axis][i];
    }
    native_write(r,0x80094908,node);
    if(auto *s=native_state_current(r,c)) {
        s->camera=node;s->camera_valid=true;std::memcpy(s->camera_view.matrix,output.view,64);
        std::memcpy(s->camera_view.rotation_origin,r+0x948d0,12);
    }
    if(native_frontend_half(r,node+0xcc)!=1&&native_word(r,node+12)) {
        c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,0x8003a790);
    }
    // This finalizer draws post-camera overlays; keep it as a live boundary
    // after callbacks, including changes to its mode and the ortho descriptor.
    c->r4=(int32_t)(node+0xcc);c->r5=(int32_t)(node+0x40);
    native_invoke(r,c,func_8003A14C,0x8003a79c);
    c->r4=(int32_t)0x800d0510;native_invoke(r,c,func_80007090,0x8003a7a8);
    native_write(r,0x80094908,0);
    if(auto *s=native_state_current(r,c)){s->camera=0;s->camera_valid=false;}
    c->r31=ra;c->r16=s0;c->r17=s1;c->r18=s2;c->r19=s3;++native_camera_calls;return true;
}
