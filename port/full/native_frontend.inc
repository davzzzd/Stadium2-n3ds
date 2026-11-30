/* Actor placement and direct matrix consumers. Graphics-state/command
 * producers remain explicit compatibility calls. */
static bool native_frontend_enabled=true;
static uint64_t native_frontend_roots,native_frontend_filtered,native_frontend_suppressed;
static uint64_t native_frontend_named_draws,native_frontend_current_draws,native_frontend_depths,native_frontend_fallbacks;
static unsigned native_frontend_half(uint8_t *r,uint32_t at){return (r[(at&0x7fffff)^3]<<8)|r[((at+1)&0x7fffff)^3];}
static int native_frontend_signed(uint8_t *r,uint32_t at){unsigned x=native_frontend_half(r,at);return x<=32767?(int)x:-1-(int)(65535-x);}
static bool native_frontend_actor(uint8_t *r,recomp_context *c){
    uint32_t node=(uint32_t)c->r4,view=native_word(r,0x80094910);
    if(!native_scene_span(node,0xa8)||!native_scene_span(view,26))return false;
    int layer=native_frontend_signed(r,node+24);
    if(layer!=native_frontend_signed(r,view+24)&&layer!=10){++native_frontend_filtered;return true;}
    auto *s=native_state_current(r,c);unsigned depth=s?s->depth:native_word(r,0x80126008);
    if((node<0x8008ce50u&&node+0xa8>0x80087e50u)||depth>=31||(node<0x80126420u&&node+0xa8>0x80124d60u))return false;
    for(uint32_t at:{0x801263e0u,0x80126410u}){
        uint32_t clock_depth=native_word(r,at);
        if(clock_depth!=UINT32_MAX&&clock_depth>=INT32_MAX)return false;
    }
    unsigned flags=r[((node+2)&0x7fffff)^3];
    unsigned mode=flags&0x10?NATIVE_ACTOR_MATRIX:flags&8?NATIVE_ACTOR_CAMERA:flags&0x80?NATIVE_ACTOR_INVERSE_TR:NATIVE_ACTOR_TR;
    NativeJointTrs trs={};NativeJointCamera camera={};float parent[16],matrix[16];NativeJointState value={};
    if(s)std::memcpy(parent,s->world[depth],64);else std::memcpy(parent,r+0x124f68+64*depth,64);
    std::memcpy(trs.translation,r+((node+0x24)&0x7fffff),12);std::memcpy(trs.scale,r+((node+0x30)&0x7fffff),12);
    for(unsigned i=0;i<3;i++)trs.rotation[i]=(uint16_t)native_frontend_half(r,node+0x1e +2*i);
    if(mode==NATIVE_ACTOR_MATRIX)std::memcpy(matrix,r+((node+0x60)&0x7fffff),64);
    if(mode==NATIVE_ACTOR_CAMERA){
        if(!native_state_camera(r,c,&camera))return false;
        // Sampling writes actor clocks and descriptor globals. Keep those
        // writes disjoint from the camera matrix used for this placement.
        uint32_t cam=s?(uint32_t)s->camera:native_word(r,0x80094908);
        if((cam+0xa4>node&&cam<node+0xa8)||
           (cam<0x80126420u&&cam+0xa4>0x801263b0u))return false;
    }
    NativeJointTrig trig={(const float*)(r+0x87e50),(const float*)(r+0x88e50),4096};
    if(!native_actor_world(&trig,mode,&trs,parent,mode==NATIVE_ACTOR_MATRIX?matrix:nullptr,&camera,value.world))return false;
    // Actor TRS/matrix and the parent are disjoint from all clock/context
    // destinations. Admission and arithmetic finish before advancing clocks.
    gpr ra=c->r31,s0=c->r16,s1=c->r17;
    r[((node+0xa7)&0x7fffff)^3]=0;
    c->r4=(int32_t)(node+0x40);c->r5=native_frontend_half(r,0x80094904);c->r6=(flags&0x20)!=0;
    native_invoke(r,c,func_8003E7B0,0x8003bd0c);
    c->r4=(int32_t)(node+0x54);c->r5=native_frontend_half(r,0x80094904);c->r6=(flags&0x20)!=0;
    native_invoke(r,c,func_8003ED18,0x8003bd24);
    if(flags&4){
        if(s)std::memcpy(s->world[depth+1],value.world,64);
        std::memcpy(r+0x124f68+64*(depth+1),value.world,64);++native_frontend_suppressed;
    }else{
        native_general_publish(r,c,depth+1,0,&value);
        native_write(r,0x8009491c,node);if(s)s->actor=node;
        c->r4=(int32_t)native_word(r,node+0xa0);c->r5=r[((node+0x1d)&0x7fffff)^3];c->r6=r[((node+0x1c)&0x7fffff)^3];
        native_invoke(r,c,func_8003DAF0,0x8003be70);
        if(native_frontend_signed(r,node+0x1a)>=0){c->r4=(int32_t)node;native_invoke(r,c,func_800707D0,0x8003be84);}
        c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,0x8003be8c);
        if(native_frontend_signed(r,node+0x1a)>=0){c->r4=(int32_t)node;native_invoke(r,c,func_80070860,0x8003bea0);}
        c->r4=(int32_t)0xffffff00u;c->r5=255;c->r6=0;native_invoke(r,c,func_8003DAF0,0x8003beb8);
        native_write(r,0x8009491c,0);if(s)s->actor=0;
    }
    native_invoke(r,c,func_8003E8A8,0x8003bec8);native_invoke(r,c,func_8003EE00,0x8003bed0);
    native_state_pop(r,c,false);c->r31=ra;c->r16=s0;c->r17=s1;++native_frontend_roots;return true;
}
static bool native_frontend_draw(uint8_t *r,recomp_context *c,bool named){
    uint32_t node=(uint32_t)c->r4;if(!native_scene_span(node,named?30:28))return false;
    bool emit=native_word(r,node+24)||(!named&&native_word(r,node+16));
    NativeTransformRef fixed=0;auto *s=native_state_current(r,c);
    if(emit){
        if(named){int id=native_frontend_signed(r,node+28);if(id<0||id>=128)return false;
            fixed=s?s->bones[id]:native_word(r,0x80124d68+4*id);
        }else{unsigned depth=s?s->depth:native_word(r,0x80126008);if(depth>=32)return false;
            fixed=s?s->fixed[depth]:native_word(r,0x80125f68+4*depth);
        }
        if(fixed>UINT32_MAX)return false;
    }
    gpr ra=c->r31,s0=c->r16;
    if(emit){
        c->r4=r[((node+3)&0x7fffff)^3];c->r5=(int32_t)fixed;
        native_invoke(r,c,func_8003D888,named?0x8003bc80:0x8003c0c4);
        if(!named){uint32_t callback=native_word(r,node+16);if(callback){
            c->r4=5;c->r5=(int32_t)node;native_invoke(r,c,get_function((int32_t)callback),0x8003c0dc);
        }}
        c->r4=(int32_t)native_word(r,node+24);c->r5=(r[((node+2)&0x7fffff)^3]&4)!=0;
        native_invoke(r,c,func_8003DA20,named?0x8003bc98:0x8003c0f0);
    }
    c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,named?0x8003bca4:0x8003c0f8);
    c->r31=ra;c->r16=s0;
    if(named)++native_frontend_named_draws;else ++native_frontend_current_draws;return true;
}
static bool native_frontend_depth(uint8_t *r,recomp_context *c){
    uint32_t node=(uint32_t)c->r4;if(!native_scene_span(node,28))return false;
    auto *s=native_state_current(r,c);unsigned depth=s?s->depth:native_word(r,0x80126008);
    if(depth>=32)return false;float world[16];NativeJointCamera camera;int16_t z;
    if(s)std::memcpy(world,s->world[depth],64);else std::memcpy(world,r+0x124f68+64*depth,64);
    if(!native_state_camera(r,c,&camera)||!native_actor_camera_depth(world,&camera,&z))return false;
    gpr ra=c->r31;
    if(z>=native_frontend_signed(r,node+24)&&z<native_frontend_signed(r,node+26)){
        c->r4=(int32_t)node;native_invoke(r,c,func_8003A2C8,0x8003b524);
    }
    c->r31=ra;++native_frontend_depths;return true;
}
