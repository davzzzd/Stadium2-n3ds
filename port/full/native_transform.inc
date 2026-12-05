/* General scale/bone consumers. Typed math and temporaries live on the host
 * stack; this boundary mirrors results for unconverted scene/effect handlers.
 * The optimized Bulbasaur bridge retains its separate instrumentation. */
static bool native_general_enabled=true;
static uint64_t native_general_bones,native_general_bone_inits,native_general_scales;
static uint64_t native_general_scale_inits,native_general_fallbacks,native_general_encoder_legacy;
static bool native_general_cached(uint8_t *r,recomp_context *c,bool initialize,bool *out) {
    *out=false;if(initialize)return true;
    auto *s=native_state_current(r,c);
    uint32_t model=s?(uint32_t)s->model:native_word(r,0x80096200);if(!model)return true;
    if(!native_scene_span(model,42))return false;
    *out=(r[((model+41)&0x7fffff)^3]&1)!=0;return true;
}
static bool native_general_buffer(uint32_t buffer) {
    if(!buffer)return true;
    if(!native_scene_span(buffer,64))return false;
    /* Aliases of stack/allocator metadata retain the original sequential
     * producer. Reject before any allocation, publication or callback. */
    if(buffer<0x80127B20u&&buffer+64>0x80126460u)return false;
    if(buffer<0x800d1c90u&&buffer+64>0x800d0500u)return false;
    return true;
}
static uint32_t native_general_publish(uint8_t *r,recomp_context *c,unsigned next,
                                       uint32_t buffer,const NativeJointState *value) {
    uint32_t matrix=0x80126668+64*next;
    auto *s=native_state_current(r,c);
    if(s){
        if(!native_transform_push(s,value,buffer)||s->depth!=next)ps2full_fail("Native state push",next);
        ++native_state_pushes;
    }
    if(value->separate_scale){
        unsigned sd=s?s->scale_depth:native_word(r,0x80127890)+1;
        std::memcpy(r+0x125768+64*next,value->unscaled,64);
        std::memcpy(r+0x126010+12*sd,value->inherited_scale,12);native_write(r,0x80127890,sd);
    }
    native_write(r,0x80127708,next);std::memcpy(r+(matrix&0x7fffff),value->world,64);
    r[(0x125fe8+next)^3]=0;
    if(!buffer){c->r4=64;native_invoke(r,c,func_80006D0C,0x80039160);buffer=(uint32_t)c->r2;}
    if(!native_scene_span(buffer,64))ps2full_fail("Native transform allocation",buffer);
    if(s)s->fixed[next]=buffer;
    native_write(r,0x80125f68+4*next,buffer);
    if(!ps2_native_matrix_encode_value(r,buffer,s?s->world[next]:value->world)) {
        // Encoding exceptional fixed values preserves its own original path;
        // the complete node must never be restarted after publishing state.
        c->r4=(int32_t)buffer;c->r5=(int32_t)matrix;
        native_invoke(r,c,func_80036E0C_original,0x800391a8);++native_general_encoder_legacy;
    }
    return buffer;
}
static bool native_general_scale_push(uint8_t *r,recomp_context *c,uint32_t source,uint32_t buffer) {
    auto *s=native_state_current(r,c);unsigned depth=s?s->depth:native_word(r,0x80127708);
    if(depth>=31||!native_scene_span(source,12)||!native_general_buffer(buffer))return false;
    NativeJointState value={};float parent[16],scale[3];
    if(s)std::memcpy(parent,s->world[depth],64);else std::memcpy(parent,r+0x124f68+64*depth,64);
    std::memcpy(scale,r+(source&0x7fffff),12);
    if(!native_joint_scale(parent,scale,value.world))return false;
    gpr ra=c->r31;
    uint32_t fixed=native_general_publish(r,c,depth+1,buffer,&value);
    c->r2=(int32_t)fixed;c->r31=ra;return true;
}
static bool native_general_scale(uint8_t *r,recomp_context *c,bool initialize) {
    uint32_t node=(uint32_t)c->r4;bool cached;
    if(!native_scene_span(node,36)||!native_general_cached(r,c,initialize,&cached))return false;
    auto *s=native_state_current(r,c);
    uint32_t buffer=cached?(s?(uint32_t)s->model_scale:native_word(r,0x8009627c)):0;gpr ra=c->r31;
    if(!native_general_scale_push(r,c,node+24,buffer))return false;
    if(!cached){native_write(r,0x8009627c,(uint32_t)c->r2);if(s)s->model_scale=(uint32_t)c->r2;}
    c->r4=(int32_t)node;
    native_invoke(r,c,initialize?func_8003A270:func_8003A1C8,initialize?0x8003b5b8:0x8003b570);
    native_state_pop(r,c,false);c->r31=ra;
    if(initialize)++native_general_scale_inits;else ++native_general_scales;return true;
}
static bool native_general_bone(uint8_t *r,recomp_context *c,bool initialize) {
    auto *s=native_state_current(r,c);
    uint32_t node=(uint32_t)c->r4;unsigned depth=s?s->depth:native_word(r,0x80127708);bool cached;
    if(!native_scene_span(node,52)||depth>=31||!native_general_cached(r,c,initialize,&cached))return false;
    unsigned id=r[((node+48)&0x7fffff)^3],mode=r[((node+49)&0x7fffff)^3];
    if(id>=128||mode>3)return false;
    unsigned sd=0;uint32_t buffer=cached?(s?(uint32_t)s->bones[id]:native_word(r,0x80126468+4*id)):0;
    if(!native_general_buffer(buffer))return false;
    NativeJointTrs trs={};NativeJointState parent={},value={};NativeJointCamera camera={};
    for(unsigned i=0;i<3;i++) {
        unsigned t=(node+24+2*i)&0x7fffff,a=(node+30+2*i)&0x7fffff;
        trs.translation[i]=(float)(int16_t)((r[t^3]<<8)|r[(t+1)^3]);
        trs.rotation[i]=(uint16_t)((r[a^3]<<8)|r[(a+1)^3]);parent.inherited_scale[i]=1;
    }
    std::memcpy(trs.scale,r+((node+36)&0x7fffff),12);
    unsigned at=(node+50)&0x7fffff;int channel=(int16_t)((r[at^3]<<8)|r[(at+1)^3]);
    if(!ps2_native_body_merge(r,channel*3,&trs))return false;
    if(s){if(!native_transform_parent(s,mode,&parent))return false;++native_state_parents;}
    else {
    std::memcpy(parent.world,r+0x124f68+64*depth,64);std::memcpy(parent.unscaled,parent.world,64);
    if(mode==0) {
        sd=native_word(r,0x80127890);if(sd>=31)return false;
        parent.separate_scale=r[(0x125fe8+depth)^3]==1;
        if(parent.separate_scale)std::memcpy(parent.unscaled,r+0x125768+64*depth,64);
        std::memcpy(parent.inherited_scale,r+0x126010+12*sd,12);
    }
    }
    if(mode&NATIVE_JOINT_BILLBOARD) {
        if(!native_state_camera(r,c,&camera))return false;
    }
    NativeJointTrig trig={(const float*)(r+0x87e50),(const float*)(r+0x88e50),4096};
    if(!native_joint_evaluate(&trig,mode,&trs,&parent,&camera,&value))return false;
    gpr ra=c->r31;
    // All rejection paths precede externally visible changes.
    uint32_t fixed=native_general_publish(r,c,depth+1,buffer,&value);
    if(value.separate_scale)r[(0x125fe8+depth+1)^3]=1;
    if(!cached){native_write(r,0x80126468+4*id,fixed);if(s)s->bones[id]=fixed;}
    c->r4=(int32_t)node;
    native_invoke(r,c,initialize?func_8003A270:func_8003A1C8,initialize?0x8003bb0c:0x8003b8b4);
    native_state_pop(r,c,value.separate_scale);
    c->r31=ra;if(initialize)++native_general_bone_inits;else ++native_general_bones;return true;
}
