/* Scene orchestration uses host locals. Unconverted handlers and callbacks
 * still cross the compatibility ABI; the C walker itself is independent. */
static bool native_scene_enabled=true;
static uint64_t native_scene_lists,native_scene_nodes,native_scene_callbacks;
static uint64_t native_scene_roots,native_scene_root_fallbacks,native_scene_inits;
static unsigned native_scene_depth;
static bool native_graph_enabled=true;
static bool native_bones_enabled=true;
static bool native_temporaries_enabled=true;
static bool native_pose_enabled=true;
static bool native_clips_enabled=true;
static unsigned native_clip_samples,native_clip_legacy;
static bool native_pose_ready;
static bool native_scene_model_shadow(uint8_t *,recomp_context *);
static NativeMatrixPose native_pose;
static unsigned native_pose_bones,native_pose_legacy,native_pose_captures;
static unsigned native_lists,native_nodes,native_callbacks,native_pushes;
static unsigned native_bones,native_bone_fallbacks;
static unsigned native_host_trs,native_guest_scratch;
static void native_invoke(uint8_t *r,recomp_context *c,recomp_func_t *fn,uint32_t ret) {
    NativeStateForeign boundary(r,c,!native_state_known(fn));
    gpr sp=c->r29;uint32_t host=c->host_return_target;
    c->r31=ret;c->host_return_target=ret;fn(r,c);
    if(c->tailcall_pending&&c->tailcall_target==ret) {
        c->tailcall_pending=0;c->tailcall_target=0;c->tailcall_func=nullptr;
    } else if(c->tailcall_pending) {
        // A known wrapper can forward to an original handler whose remaining
        // tail calls execute after the wrapper's own boundary has returned.
        NativeStateForeign tail_boundary(r,c);recomp_handle_tailcalls(r,c);
    }
    c->host_return_target=host;
    if(c->tailcall_pending||c->r29!=sp)ps2full_fail("Native graph call ABI",ret);
}
static recomp_func_t *native_handler(uint32_t target) {
    /* These are resident handlers. A changed table or an unfamiliar handler
     * still goes through the regular dispatcher, including overlay selection. */
    switch(target) {
    case 0x8003a2c8:return func_8003A2C8;
    case 0x8003ab68:return func_8003AB68;
    case 0x8003abfc:return func_8003ABFC;

    case 0x8003a7f4:return func_8003A7F4;
    case 0x8003a9cc:return func_8003A9CC;
    case 0x8003aa58:return func_8003AA58;

    case 0x8003ada4:return func_8003ADA4;
    case 0x8003b044:return func_8003B044;
    case 0x8003b218:return func_8003B218;
    case 0x8003ac8c:return func_8003AC8C;

    case 0x8003a440:return func_8003A440;
    case 0x8003a7cc:return func_8003A7CC;
    case 0x8003c370:return func_8003C370;
    case 0x8003b534:return func_8003B534;
    case 0x8003b5ac:return func_8003B5AC;
    case 0x8003bef0:return func_8003BEF0;
    case 0x8003bf9c:return func_8003BF9C;
    case 0x8003c2d8:return func_8003C2D8;
    case 0x8003ac84:return func_8003AC84;
    case 0x8003b03c:return func_8003B03C;

    case 0x8003a4cc:return func_8003A4CC;
    case 0x8003bcb4:return func_8003BCB4;
    case 0x8003b48c:return func_8003B48C;
    case 0x8003b350:return func_8003B350;
    case 0x8003b600:return func_8003B600;
    case 0x8003b6d8:return func_8003B6D8;
    case 0x8003bc48:return func_8003BC48;
    case 0x8003c080:return func_8003C080;
    case 0x8003c10c:return func_8003C10C;
    case 0x8003c344:return func_8003C344;
    case 0x8003c390:return func_8003C390;
    default:return get_function((int32_t)target);
    }
}
struct NativeSceneBridge {uint8_t *ram;recomp_context *cpu;};
static bool native_scene_span(NativeSceneId id,unsigned bytes) {
    return id<=UINT32_MAX&&((uint32_t)id&0xff800003u)==0x80000000u&&
           ((uint32_t)id&0x7fffffu)<=0x800000u-bytes;
}
static bool native_scene_first(void *user,NativeSceneId id,NativeSceneId *out) {
    if(!native_scene_span(id,16))return false;
    *out=native_word(((NativeSceneBridge*)user)->ram,(uint32_t)id+12);return true;
}
static bool native_scene_read(void *user,NativeSceneId id,NativeSceneNode *out) {
    if(!native_scene_span(id,20))return false;
    uint8_t *r=((NativeSceneBridge*)user)->ram;uint32_t node=(uint32_t)id;
    out->enabled=(r[((node+1)&0x7fffff)^3]&1)!=0;
    out->callback=out->enabled?native_word(r,node+16):0;return true;
}
static bool native_scene_callback(void *user,NativeSceneId id,NativeSceneId cb,unsigned phase) {
    auto *b=(NativeSceneBridge*)user;auto *c=b->cpu;uint8_t *r=b->ram;
    native_write(r,0x80124d60,0);
    if(cb) {
        c->r4=phase;c->r5=(int32_t)id;
        native_invoke(r,c,get_function((int32_t)cb),phase==6?0x8003a3d4:0x8003a328);
        native_write(r,0x80124d60,(uint32_t)c->r2);
    }
    return true;
}
static bool native_scene_visit(void *user,NativeSceneId id,unsigned phase) {
    auto *b=(NativeSceneBridge*)user;auto *c=b->cpu;uint8_t *r=b->ram;
    unsigned type=r[((uint32_t)id&0x7fffff)^3];c->r4=(int32_t)id;
    if(phase==6) {
        if(type==0x13)native_invoke(r,c,func_8003B690,0x8003a404);
        else if(type==0x14)native_invoke(r,c,func_8003B9F0,0x8003a414);
        else native_invoke(r,c,func_8003A370,0x8003a3f4);
    } else {
        uint32_t target=native_word(r,0x80094924+4*type);
        native_invoke(r,c,native_handler(target),0x8003a348);
    }
    return true;
}
static bool native_scene_next(void *user,NativeSceneId id,NativeSceneId *out) {
    if(!native_scene_span(id,12))return false;
    *out=native_word(((NativeSceneBridge*)user)->ram,(uint32_t)id+8);return true;
}
static bool native_scene_children(uint8_t *r,recomp_context *c,unsigned phase) {
    uint32_t parent=(uint32_t)c->r4;
    if(!native_scene_span(parent,16))return false; // before any effects
    if(native_scene_depth>=128)ps2full_fail("Native scene recursion",parent);
    static const NativeSceneOps ops={native_scene_first,native_scene_read,native_scene_callback,
                                    native_scene_visit,native_scene_next};
    gpr saved[6]={c->r16,c->r17,c->r18,c->r19,c->r20,c->r31};
    NativeSceneBridge bridge={r,c};NativeSceneStats stats={};++native_scene_depth;
    NativeSceneResult result=native_scene_walk(&ops,&bridge,parent,phase,65536,&stats);
    --native_scene_depth;++native_scene_lists;native_scene_nodes+=stats.nodes;
    native_scene_callbacks+=stats.callbacks;if(phase==6)++native_scene_inits;
    if(native_actor&&phase==2){++native_lists;native_nodes+=stats.nodes;native_callbacks+=stats.callbacks;}
    if(result!=NATIVE_SCENE_OK)ps2full_fail("Native scene walk",(uint32_t)result);
    c->r16=saved[0];c->r17=saved[1];c->r18=saved[2];c->r19=saved[3];
    c->r20=saved[4];c->r31=saved[5];return true;
}
static void native_children(uint8_t *r,recomp_context *c) {
    if(!native_scene_children(r,c,2))ps2full_fail("Native graph parent",(uint32_t)c->r4);
}
static bool native_scene_model(uint8_t *r,recomp_context *c) {
    uint32_t node=(uint32_t)c->r4,actor=native_word(r,0x8009491c);
    if(!native_scene_span(node,42)||!native_scene_span(actor,36))return false;
    if((r[((actor+2)&0x7fffff)^3]&2)&&!native_scene_model_shadow(r,c))return false;
    gpr s0=c->r16,ra=c->r31;
    if(auto *s=native_state_current(r,c))native_transform_model_begin(s,node);
    native_write(r,0x80094920,node);std::memset(r+0x124d68,0,512);
    unsigned flags=(r[((node+40)&0x7fffff)^3]<<8)|r[((node+41)&0x7fffff)^3];
    if(flags&1){c->r4=(int32_t)node;native_invoke(r,c,func_8003A370,0x8003b46c);}
    c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,0x8003b474);
    if(auto *s=native_state_current(r,c))native_transform_model_end(s);
    native_write(r,0x80094920,0);c->r16=s0;c->r31=ra;++native_scene_roots;return true;
}
/* Common local-matrix push (80039204). Retain the real frame allocator and
 * fixed-buffer table: the GPU, effects and following original actors use them. */
static bool native_push(uint8_t *r,recomp_context *c) {
    uint32_t source=(uint32_t)c->r4,buffer=(uint32_t)c->r5,depth=native_word(r,0x80126008);
    if(!native_math_enabled||depth>=31||(source&0xff800003u)!=0x80000000u||
       (source&0x7fffff)>0x7fffc0u)return false;
    uint32_t next=depth+1,matrix=0x80124f68+64*next;
    gpr ra=c->r31;
    native_write(r,0x80126008,next);
    c->r4=(int32_t)matrix;c->r5=(int32_t)source;c->r6=(int32_t)(matrix-64);
    native_invoke(r,c,func_80036A38,0x8003923c);
    r[(0x125fe8+next)^3]=0;
    if(!buffer) {
        c->r4=64;native_invoke(r,c,func_80006DEC,0x80039260);buffer=(uint32_t)c->r2;
    }
    native_write(r,0x80125f68+4*next,buffer);
    c->r2=next;c->r4=(int32_t)buffer;c->r5=(int32_t)matrix;
    native_invoke(r,c,func_80036F0C,0x800392a8);
    c->r31=ra;++native_pushes;return true;
}
static bool native_bone_host(uint8_t *r,recomp_context *c,uint32_t node,uint32_t depth) {
    Ps2NativeTrs trs={};float local[16],world[16];
    unsigned mode=r[((node+49)&0x7fffff)^3];
    bool separate=false;uint32_t scale_depth=0;NativeJointState joint={};
    for(unsigned i=0;i<3;i++) {
        unsigned t=(node+24+2*i)&0x7fffff,a=(node+30+2*i)&0x7fffff;
        trs.translation[i]=(float)(int16_t)((r[t^3]<<8)|r[(t+1)^3]);
        trs.rotation[i]=(uint16_t)((r[a^3]<<8)|r[(a+1)^3]);
    }
    std::memcpy(trs.scale,r+((node+36)&0x7fffff),12);
    unsigned at=(node+50)&0x7fffff;
    int channel=(int16_t)((r[at^3]<<8)|r[(at+1)^3]);
    bool animated=channel>=0&&channel<18;
    int bone=ps2_native_battle_bone_index(r[((node+48)&0x7fffff)^3]);
    /* Prepare everything in host memory before publishing any game state.
     * Unsupported tracks or non-finite math leave the original path intact. */
    /* The original sampler leaves vectors unchanged for channels outside
     * this actor's 54-track table (static bones use index 255). */
    if(animated) {
        /* One live C sample is authoritative. It observes callback edits;
         * there is no second exported lookup or per-bone value comparison. */
        bool decoded=native_clips_enabled?ps2_native_body_decode(r,channel*3,&trs):
            ps2_native_channels_decode(r,native_packet.base.actor,channel*3,&trs);
        if(!decoded){if(native_clips_enabled)++native_clip_legacy;return false;}
        if(native_clips_enabled)++native_clip_samples;
    }
    const float *shared_parent=(const float*)(r+0x124f68+64*depth);
    if(mode!=NATIVE_JOINT_NORMAL) {
        /* Preserve the original scale stack at this compatibility boundary.
         * Evaluation itself has no guest pointers or frame allocations. */
        scale_depth=native_word(r,0x80126190);
        if(scale_depth>=32||(mode==0&&scale_depth>=31))return false;
        NativeJointState parent={};NativeJointCamera camera={};
        std::memcpy(parent.world,shared_parent,64);
        parent.separate_scale=r[(0x125fe8+depth)^3]==1;
        std::memcpy(parent.unscaled,parent.separate_scale?r+0x125768+64*depth:(const uint8_t*)shared_parent,64);
        std::memcpy(parent.inherited_scale,r+0x126010+12*scale_depth,12);
        if(mode&NATIVE_JOINT_BILLBOARD) {
            uint32_t at=native_word(r,0x80094908);
            if((at&0xff800003u)!=0x80000000u||(at&0x7fffff)>0x7fff5cu)return false;
            std::memcpy(camera.matrix,r+((at+0x64)&0x7fffff),64);
            std::memcpy(camera.rotation_origin,r+0x948d0,12);
        }
        NativeJointTrig trig={(const float*)(r+0x87e50),(const float*)(r+0x88e50),4096};
        if(!native_joint_evaluate(&trig,mode,&trs,&parent,&camera,&joint))return false;
        std::memcpy(world,joint.world,64);separate=joint.separate_scale;
    } else if(!ps2_native_trs_matrix(r,PS2_NATIVE_LOCAL,&trs,local))return false;
    const NativeSkeleton *skeleton=ps2_native_battle_skeleton();
    /* Import the skeleton root once, after the original model-scale node.
     * The packet's actor root precedes that node and is a different matrix. */
    if(mode==NATIVE_JOINT_NORMAL&&native_pose_enabled&&!native_pose_ready&&bone>=0&&skeleton&&skeleton->parents[bone]==-1)
        native_pose_ready=native_matrix_pose_begin(skeleton,shared_parent,&native_pose);
    const float *parent=native_pose_ready&&bone>=0?
        native_matrix_pose_parent(skeleton,&native_pose,(unsigned)bone):nullptr;
    /* The adapter verifies the live parent. Callbacks, intermediate matrix
     * nodes and original alternate modes may change it. In that case retain
     * v9 for this bone and its dependent subtree, without caching stale data.
     * Only this boundary reads a guest parent; the pose core has no RDRAM ABI. */
    bool own_pose=mode==NATIVE_JOINT_NORMAL&&parent&&!std::memcmp(parent,shared_parent,64)&&
        native_matrix_pose_step(skeleton,&native_pose,(unsigned)bone,local);
    if(own_pose) {
        std::memcpy(world,native_pose.world[bone],64);++native_pose_bones;
    } else {
        if(mode==NATIVE_JOINT_NORMAL&&!ps2_native_concat_matrix(local,shared_parent,world))return false;
        if(native_pose_enabled)++native_pose_legacy;
    }
    gpr ra=c->r31;
    uint32_t next=depth+1,matrix=0x80124f68+64*next;
    native_write(r,0x80126008,next);std::memcpy(r+(matrix&0x7fffff),world,64);
    r[(0x125fe8+next)^3]=0;
    if(separate) {
        std::memcpy(r+0x125768+64*next,joint.unscaled,64);
        std::memcpy(r+0x126010+12*(scale_depth+1),joint.inherited_scale,12);
        native_write(r,0x80126190,scale_depth+1);
    }
    c->r4=64;native_invoke(r,c,func_80006DEC,0x80039260);
    uint32_t buffer=(uint32_t)c->r2;
    native_write(r,0x80125f68+4*next,buffer);
    c->r2=next;c->r4=(int32_t)buffer;c->r5=(int32_t)matrix;
    native_invoke(r,c,func_80036F0C,0x800392a8);
    if(separate)r[(0x125fe8+next)^3]=1;
    unsigned id=r[((node+48)&0x7fffff)^3];native_write(r,0x80124d68+4*id,buffer);
    /* The renderer consumes the native pose directly. The shared world/fixed
     * matrices above remain published for effects and original consumers.
     * The ordinary joint hook sees the completed bit and skips its readback. */
    if(own_pose&&ps2_native_battle_matrix_joint(world,(unsigned)bone,&native_packet))++native_pose_captures;
    native_channels+=animated;native_transforms+=2;++native_pushes;
    c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,0x8003b9b4);
    native_write(r,0x80126008,native_word(r,0x80126008)-1);
    if(separate)native_write(r,0x80126190,native_word(r,0x80126190)-1);
    c->r31=ra;++native_bones;++native_host_trs;return true;
}
static bool native_bone(uint8_t *r,recomp_context *c) {
    uint32_t node=(uint32_t)c->r4,entry_sp=(uint32_t)c->r29;
    uint32_t depth=native_word(r,0x80126008),model=native_word(r,0x80094920);
    /* Known normal, inherited-scale and billboard modes use the native math
     * core. Cached buffers and unknown flag bits retain the original handler. */
    /* Runtime nodes occupy the model's constructed tail, after its code/data
     * extent. Use the same 64-KiB ownership window as shared-pose capture. */
    if(!native_math_enabled||node<native_module||node-native_module>=0x10000||
       (node&0xff800003u)!=0x80000000u||(node&0x7fffff)>0x7fffccu||
       r[(node&0x7fffff)^3]!=0x14||r[((node+49)&0x7fffff)^3]>3||
       r[((node+48)&0x7fffff)^3]>=30||depth>=31||
       (entry_sp&0xff800003u)!=0x80000000u||(entry_sp&0x7fffff)<0xa0)return false;
    if(model) {
        if((model&0xff800003u)!=0x80000000u||(model&0x7fffff)>0x7fffd4u||
           (r[((model+41)&0x7fffff)^3]&1))return false;
    }
    if(native_temporaries_enabled)return native_bone_host(r,c,node,depth);
    if(r[((node+49)&0x7fffff)^3]!=1)return false; /* Historical guest-scratch test path. */
    uint32_t sp=entry_sp-0xa0,t=sp+0x8c,angles=sp+0x98,scale=sp+0x80,matrix=sp+0x40;
    gpr ra=c->r31;
    /* Preserve guest-address temporaries for the existing math/callback ABI.
     * This is a scratch frame, not simulated s-register saves and restores. */
    for(unsigned i=0;i<3;i++) {
        unsigned at=(node+24+2*i)&0x7fffff;
        float value=(float)(int16_t)((r[at^3]<<8)|r[(at+1)^3]);
        std::memcpy(r+((t+4*i)&0x7fffff),&value,4);
    }
    for(unsigned i=0;i<6;i++)r[((angles+i)&0x7fffff)^3]=r[((node+30+i)&0x7fffff)^3];
    std::memcpy(r+(scale&0x7fffff),r+((node+36)&0x7fffff),12);
    unsigned channel_at=(node+50)&0x7fffff;
    int channel=(int16_t)((r[channel_at^3]<<8)|r[(channel_at+1)^3]);
    c->r29=(int32_t)sp;c->r4=(int32_t)t;c->r5=(int32_t)angles;c->r6=(int32_t)scale;c->r7=channel*3;
    native_invoke(r,c,func_8003E8C8,0x8003b778);
    c->r4=(int32_t)matrix;c->r5=(int32_t)t;c->r6=(int32_t)angles;c->r7=(int32_t)scale;
    native_invoke(r,c,func_80036430,0x8003b820);
    c->r4=(int32_t)matrix;c->r5=0;
    native_invoke(r,c,func_80039204,0x8003b860);
    uint32_t current=native_word(r,0x80126008);
    unsigned id=r[((node+48)&0x7fffff)^3];
    native_write(r,0x80124d68+4*id,native_word(r,0x80125f68+4*current));
    c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,0x8003b9b4);
    native_write(r,0x80126008,native_word(r,0x80126008)-1);
    c->r29=(int32_t)entry_sp;c->r31=ra;++native_bones;native_guest_scratch+=0xa0;return true;
}
