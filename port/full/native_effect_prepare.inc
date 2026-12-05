/* General point preparation: typed vertices, transforms, stable grouping and
 * adjacency starts. Nothing is published until the whole plan is admitted. */
static uint64_t native_effect_prepare_calls,native_effect_prepare_fallbacks;
static bool native_effect_prepare_callback(uint8_t*r,recomp_context*c){
    uint32_t state=(uint32_t)c->r4,points=state+64,world=(uint32_t)c->r5,pre=(uint32_t)c->r6,stack=(uint32_t)c->r29-0x200;
    if(!native_scene_span(stack,0x240)||!native_scene_span(state,64)||native_camera_overlap(state,64,stack,0x240))return false;
    uint32_t descriptor=native_resource_resolve(r,native_word(r,state+4));
    if(!native_scene_span(descriptor,32)||native_camera_overlap(descriptor,32,stack,0x240))return false;
    unsigned count=native_frontend_half(r,descriptor+4);if(count>64)return false;
    if(!count){c->r2=0;++native_effect_prepare_calls;return true;}
    unsigned bytes=80*count;
    uint32_t vertices=native_resource_resolve(r,native_word(r,descriptor+24)),ids=native_resource_resolve(r,native_word(r,descriptor+16));
    uint32_t adjacency=native_resource_resolve(r,native_word(r,descriptor+12));
    if(!native_effect_model_output(r,c,points,bytes)||native_camera_overlap(points,bytes,stack,0x240)||
       native_camera_overlap(points,bytes,0x8009f7a0,0x1244)||
       !native_effect_initial_input(r,c,descriptor,32,points,bytes)||
       !native_effect_initial_input(r,c,vertices,16*count,points,bytes)||
       !native_effect_initial_input(r,c,ids,2*count,points,bytes))return false;
    float initial_matrix[16];
    if(pre){if(!native_effect_initial_input(r,c,pre,64,points,bytes))return false;std::memcpy(initial_matrix,r+(pre&0x7fffff),64);}
    NativeEffectFlamePoint result[64];uint16_t groups[64];unsigned cursor=0;
    for(unsigned i=0;i<count;i++){
        int id=native_frontend_signed(r,ids+2*i);if(id<0||id>=258)return false;
        groups[i]=native_frontend_half(r,0x8009f7a0+2*id);if(groups[i]>=16)return false;
        int category=native_effect_initial_category(r,id),bone=category==4?native_frontend_signed(r,0x800a03b8+2*id):0;
        if(bone<0||bone>=64)return false;
        uint32_t matrix=world+64*(unsigned)bone;if(!native_effect_initial_input(r,c,matrix,64,points,bytes))return false;
        NativeEffectSeedPoint seed={};uint32_t at=vertices+16*i;float value[16];std::memcpy(value,r+(matrix&0x7fffff),64);
        for(unsigned j=0;j<3;j++){
            seed.position[j]=(int16_t)native_frontend_signed(r,at+2*j);seed.color[j]=(int8_t)r[((at+12+j)&0x7fffff)^3];
        }
        seed.uv[0]=(int16_t)native_frontend_signed(r,at+8);seed.uv[1]=(int16_t)native_frontend_signed(r,at+10);seed.alpha=r[((at+15)&0x7fffff)^3];
        if(!native_effect_prepare_point(&seed,pre?initial_matrix:nullptr,value,&result[i]))return false;
        result[i].start=(int16_t)cursor;bool ended=false;
        for(;cursor<1024;){
            uint32_t cell=adjacency+2*cursor;
            if((cell&1)||!native_scene_span(cell&~3u,4)||native_camera_overlap(cell,2,stack,0x240)||native_camera_overlap(cell,2,points,bytes))return false;
            int entry=native_frontend_signed(r,cell);++cursor;
            if(entry==-1){ended=true;break;}
        }
        if(!ended)return false;
    }
    if(!native_effect_prepare_order(result,groups,count))return false;
    for(unsigned i=0;i<count;i++){
        uint32_t at=points+80*i;const auto &p=result[i];
        native_camera_half(r,at,(uint16_t)p.order);native_camera_half(r,at+2,(uint16_t)p.ordered_start);native_camera_half(r,at+4,(uint16_t)p.start);
        std::memcpy(r+((at+20)&0x7fffff),p.initial,12);std::memcpy(r+((at+32)&0x7fffff),p.position,12);
        std::memcpy(r+((at+44)&0x7fffff),p.velocity,12);std::memcpy(r+((at+56)&0x7fffff),p.color,12);
        native_camera_half(r,at+68,(uint16_t)p.uv[0]);native_camera_half(r,at+70,(uint16_t)p.uv[1]);
        r[((at+72)&0x7fffff)^3]=p.alpha;native_camera_half(r,at+74,0);native_camera_half(r,at+76,0);
    }
    c->r2=(int32_t)(points+80*(unsigned)result[count-1].order);++native_effect_prepare_calls;return true;
}
