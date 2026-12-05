/* Initial placement and connection construction for the general engine. */
static uint64_t native_effect_initial_calls[2],native_effect_initial_fallbacks;
static int native_effect_initial_category(uint8_t*r,int id){
    static const uint32_t tables[]={0x8009fdac,0x8009fba8,0x8009ffb0,0x800a01b4,0x800a03b8,0x800a05bc,0x800a07c0};
    for(unsigned t=0;t<7;t++)if(native_frontend_signed(r,tables[t]+2*id)>0)return (int)t;
    return id;
}
static bool native_effect_initial_input(uint8_t*r,recomp_context*c,uint32_t at,unsigned size,uint32_t output,unsigned bytes){
    (void)r;return native_scene_span(at,size)&&!native_camera_overlap(at,size,(uint32_t)c->r29-0x200,0x240)&&
        !native_camera_overlap(at,size,output,bytes);
}
static bool native_effect_initial_transform_callback(uint8_t*r,recomp_context*c){
    uint32_t descriptor=(uint32_t)c->r4,matrices=(uint32_t)c->r5,points=(uint32_t)c->r6,stack=(uint32_t)c->r29-0x200;
    if(!native_scene_span(stack,0x240)||!native_scene_span(descriptor,32)||native_camera_overlap(descriptor,32,stack,0x240))return false;
    unsigned count=native_frontend_half(r,descriptor+4);if(count>64)return false;
    uint32_t ids=native_resource_resolve(r,native_word(r,descriptor+16)),mapping=native_resource_resolve(r,native_word(r,descriptor+20));
    if(!count){c->r2=(int32_t)mapping;++native_effect_initial_calls[0];return true;}
    unsigned bytes=80*count;
    if(!native_effect_model_output(r,c,points,bytes)||native_camera_overlap(points,bytes,stack,0x240)||
       native_camera_overlap(points,bytes,0x8009f7a0,0x1244)||
       !native_effect_initial_input(r,c,descriptor,32,points,bytes)||!native_effect_initial_input(r,c,ids,2*count,points,bytes))return false;
    float position[64][3];int returned=0;
    for(unsigned i=0;i<count;i++){
        int id=native_frontend_signed(r,ids+2*i);if(id<0||id>=258)return false;
        returned=native_effect_initial_category(r,id);int bone=returned==4?native_frontend_signed(r,0x800a03b8+2*id):0;
        if(bone<0||bone>=64)return false;
        uint32_t matrix=matrices+64*(unsigned)bone;
        if(!native_effect_initial_input(r,c,matrix,64,points,bytes))return false;
        float initial[3],value[16];std::memcpy(initial,r+((points+80*i+20)&0x7fffff),12);std::memcpy(value,r+(matrix&0x7fffff),64);
        if(!native_effect_initial_transform(initial,value,position[i]))return false;
        if(returned==4)returned=bone;
    }
    for(unsigned i=0;i<count;i++){
        uint32_t at=points+80*i;std::memcpy(r+((at+32)&0x7fffff),position[i],12);
        for(unsigned j=0;j<3;j++)native_write(r,at+44+4*j,0);
    }
    c->r2=(int32_t)returned;++native_effect_initial_calls[0];return true;
}
static bool native_effect_connections_callback(uint8_t*r,recomp_context*c){
    uint32_t state=(uint32_t)c->r4,points=state+64,stack=(uint32_t)c->r29-0x200;
    if(!native_scene_span(stack,0x240)||!native_scene_span(state,64)||native_camera_overlap(state,64,stack,0x240))return false;
    uint32_t descriptor=native_resource_resolve(r,native_word(r,state+4));
    if(!native_scene_span(descriptor,32)||native_camera_overlap(descriptor,32,stack,0x240))return false;
    NativeEffectConnectionsInput in={};in.count=native_frontend_half(r,descriptor+4);if(in.count>64)return false;
    uint32_t ids=native_resource_resolve(r,native_word(r,descriptor+16)),mapping=native_resource_resolve(r,native_word(r,descriptor+20));
    uint32_t adjacency=native_resource_resolve(r,native_word(r,descriptor+12));
    unsigned read_bytes=80*in.count;
    if(in.count&&(!native_scene_span(points,read_bytes)||native_camera_overlap(points,read_bytes,stack,0x240)||
       !native_scene_span(ids,2*in.count)||!native_scene_span(mapping,2*in.count)||
       native_camera_overlap(ids,2*in.count,stack,0x240)||native_camera_overlap(mapping,2*in.count,stack,0x240)))return false;
    std::memcpy(in.distance_epsilon,r+0xa5990,12);
    for(unsigned i=0;i<in.count;i++){
        uint32_t at=points+80*i;int id=native_frontend_signed(r,ids+2*i);if(id<0||id>=258)return false;
        in.group[i]=(int16_t)native_frontend_signed(r,0x8009f7a0+2*id);
        in.weight[i]=(int16_t)std::max(0,native_frontend_signed(r,0x8009f9a4+2*id));in.category[i]=(int16_t)native_effect_initial_category(r,id);
        in.order[i]=(int16_t)native_frontend_signed(r,at);in.start[i]=(int16_t)native_frontend_signed(r,at+2);
        in.mapping[i]=(int16_t)native_frontend_signed(r,mapping+2*i);std::memcpy(in.position[i],r+((at+32)&0x7fffff),12);
        if(in.start[i]<0||in.start[i]>=1024)return false;
        bool ended=false;
        for(unsigned j=(unsigned)in.start[i];j<1024;j++){
            uint32_t cell=adjacency+2*j;
            if((cell&1)||!native_scene_span(cell&~3u,4)||native_camera_overlap(cell,2,stack,0x240))return false;
            int value=native_frontend_signed(r,cell);in.adjacency[j]=(int16_t)value;in.adjacency_count=std::max(in.adjacency_count,j+1);
            if(value==-1){ended=true;break;}
        }
        if(!ended)return false;
    }
    NativeEffectConnectionsOutput result;if(!native_effect_connections(&in,&result))return false;
    unsigned bytes=80*std::max(in.count,result.count+1);
    if(!native_effect_model_output(r,c,points,bytes)||native_camera_overlap(points,bytes,stack,0x240)||
       native_camera_overlap(points,bytes,0x8009f7a0,0x1244)||native_camera_overlap(points,bytes,0x800a7200,12)||
       !native_effect_initial_input(r,c,descriptor,32,points,bytes)||
       (in.count&&(!native_effect_initial_input(r,c,ids,2*in.count,points,bytes)||
       !native_effect_initial_input(r,c,mapping,2*in.count,points,bytes))))return false;
    for(unsigned i=0;i<in.adjacency_count;i++)if(native_camera_overlap(adjacency+2*i,2,points,bytes))return false;
    for(unsigned i=0;i<=result.count;i++){
        uint32_t at=points+80*i;const auto &e=result.edge[i];native_camera_half(r,at+8,(uint16_t)e.first);native_camera_half(r,at+10,(uint16_t)e.second);
        if(i<result.count){native_camera_half(r,at+12,(uint16_t)e.weight[0]);native_camera_half(r,at+14,(uint16_t)e.weight[1]);}
        uint32_t bits;std::memcpy(&bits,&e.length,4);native_write(r,at+16,bits);
    }
    c->r2=(int32_t)(in.count?0xffffffff:adjacency);++native_effect_initial_calls[1];return true;
}
