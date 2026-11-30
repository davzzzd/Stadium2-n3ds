/* Typed general effect motion; no generated metadata or physics calls. */
static uint64_t native_effect_motion_calls[4],native_effect_motion_fallbacks;
static bool native_effect_motion_callback(uint8_t*r,recomp_context*c,unsigned kind){
    uint32_t descriptor=(uint32_t)c->r4,points=(uint32_t)c->r5,stack=(uint32_t)c->r29-0x100;
    if(kind>3||!native_scene_span(stack,0x140)||!native_scene_span(descriptor,32)||
       native_camera_overlap(descriptor,32,stack,0x140))return false;
    unsigned count=native_frontend_half(r,descriptor+4);
    uint32_t ids=native_resource_resolve(r,native_word(r,descriptor+16));
    uint32_t mapping=native_resource_resolve(r,native_word(r,descriptor+20));
    if(count>64)return false;
    if(!count){c->r2=(int32_t)mapping;++native_effect_motion_calls[kind];return true;}
    if(!native_effect_model_output(r,c,points,80*count)||!native_scene_span(ids,2*count)||
       !native_scene_span(mapping,2*count)||native_camera_overlap(ids,2*count,stack,0x140)||
       native_camera_overlap(mapping,2*count,stack,0x140)||
       native_camera_overlap(points,80*count,descriptor,32)||native_camera_overlap(points,80*count,ids,2*count)||
       native_camera_overlap(points,80*count,mapping,2*count)||
       native_camera_overlap(points,80*count,0x8009dfc0,0x1244)||
       native_camera_overlap(points,80*count,0x800a59b0,8))return false;
    NativeEffectMotionPoint result[64];uint32_t returned=mapping;
    float amount,epsilon,damping;uint32_t bits=(uint32_t)c->r6;
    std::memcpy(&amount,&bits,4);std::memcpy(&epsilon,r+0xa59b0,4);std::memcpy(&damping,r+0xa59b4,4);
    static const uint32_t tables[]={0x8009e5cc,0x8009e3c8,0x8009e7d0,0x8009e9d4,0x8009ebd8,0x8009eddc,0x8009efe0};
    for(unsigned i=0;i<count;i++){
        int id=native_frontend_signed(r,ids+2*i);if(id<0||id>=258)return false;
        NativeEffectMotionPoint value={};value.category=(int16_t)id;
        for(unsigned t=0;t<7;t++)if(native_frontend_signed(r,tables[t]+2*id)>0){value.category=(int16_t)t;break;}
        value.mapped=native_frontend_signed(r,mapping+2*i)==(int)i;
        value.gravity=(int16_t)native_frontend_signed(r,0x8009efe0+2*id);
        uint32_t at=points+80*i;
        std::memcpy(value.position,r+((at+32)&0x7fffff),12);std::memcpy(value.velocity,r+((at+44)&0x7fffff),12);
        value.counter=native_frontend_half(r,at+76);
        if(!native_effect_motion(kind,&value,amount,epsilon,damping,&result[i]))return false;
        returned=(uint32_t)(int32_t)value.category;
        if(kind!=3&&value.category&&value.mapped){
            if(kind==2)returned=value.counter;
            else if(value.gravity==1||value.gravity==2)returned=at+20;
            else returned=(uint32_t)(int32_t)value.gravity;
        }
    }
    for(unsigned i=0;i<count;i++){
        uint32_t at=points+80*i;const auto &p=result[i];
        if(p.category&&p.mapped){
            if(kind==2||(kind==3&&p.category>1)||(kind<2&&(p.gravity==1||p.gravity==2)))std::memcpy(r+((at+32)&0x7fffff),p.position,12);
            if(kind==2)std::memcpy(r+((at+44)&0x7fffff),p.velocity,12);
        }
        if(kind==2)native_camera_half(r,at+76,0);
    }
    c->r2=(int32_t)returned;++native_effect_motion_calls[kind];return true;
}
