/* Whole general initialization transaction. The independent adapters publish
 * their results; this coordinator instead shares their pure C planners. */
static uint64_t native_effect_initialize_calls,native_effect_initialize_fallbacks;
static bool native_effect_initialize_callback(uint8_t*r,recomp_context*c){
    uint32_t stack=(uint32_t)c->r29-0x300;
    if(!native_scene_span(stack,0x340))return false;
    uint32_t state=native_resource_resolve(r,(uint32_t)c->r4),controller=native_resource_resolve(r,(uint32_t)c->r5);
    uint32_t world=native_resource_resolve(r,(uint32_t)c->r6),descriptor=native_resource_resolve(r,(uint32_t)c->r7);
    uint32_t pre=native_word(r,(uint32_t)c->r29+16);if(pre)pre=native_resource_resolve(r,pre);
    struct Read {uint32_t at;unsigned bytes;} reads[80];unsigned read_count=0;
    auto read=[&](uint32_t at,unsigned bytes,bool half=false){
        if(read_count==80||(at&(half?1u:3u))||!native_scene_span(at&~3u,(at&3)+bytes)||native_camera_overlap(at,bytes,stack,0x340))return false;
        reads[read_count++]={at,bytes};return true;
    };
    if(!native_scene_span(state,64)||!read(descriptor,32)||!read(0x800a5960,4)||!read(0x800a5990,12))return false;
    NativeEffectConnectionsInput in={};in.count=native_frontend_half(r,descriptor+4);if(in.count>64)return false;
    uint32_t header[8];for(unsigned i=0;i<8;i++)header[i]=native_word(r,descriptor+4*i);
    uint32_t vertices=native_resource_resolve(r,header[6]),ids=native_resource_resolve(r,header[4]);
    uint32_t mapping=native_resource_resolve(r,header[5]),adjacency=native_resource_resolve(r,header[3]);
    float scale;std::memcpy(&scale,r+0xa5960,4);uint32_t fixed[16];if(!native_effect_model_fixed(scale,fixed))return false;
    std::memcpy(in.distance_epsilon,r+0xa5990,12);
    NativeEffectFlamePoint points[64];uint16_t groups[64];float initial_matrix[16];
    if(in.count){
        if(!read(vertices,16*in.count)||!read(ids,2*in.count,true)||!read(mapping,2*in.count,true))return false;
        if(pre){if(!read(pre,64))return false;std::memcpy(initial_matrix,r+(pre&0x7fffff),64);}
    }
    unsigned cursor=0;
    for(unsigned i=0;i<in.count;i++){
        int id=native_frontend_signed(r,ids+2*i);if(id<0||id>=258)return false;
        groups[i]=native_frontend_half(r,0x8009dfc0+2*id);if(groups[i]>=16)return false;
        in.group[i]=(int16_t)groups[i];in.weight[i]=(int16_t)std::max(0,native_frontend_signed(r,0x8009e1c4+2*id));
        int category=native_effect_initial_category(r,id),bone=category==4?native_frontend_signed(r,0x8009ebd8+2*id):0;
        if(bone<0||bone>=64)return false;
        uint32_t matrix=world+64*(unsigned)bone;if(!read(matrix,64))return false;
        in.category[i]=(int16_t)category;in.mapping[i]=(int16_t)native_frontend_signed(r,mapping+2*i);
        NativeEffectSeedPoint seed={};uint32_t at=vertices+16*i;float value[16];std::memcpy(value,r+(matrix&0x7fffff),64);
        for(unsigned j=0;j<3;j++){
            seed.position[j]=(int16_t)native_frontend_signed(r,at+2*j);seed.color[j]=(int8_t)r[((at+12+j)&0x7fffff)^3];
        }
        seed.uv[0]=(int16_t)native_frontend_signed(r,at+8);seed.uv[1]=(int16_t)native_frontend_signed(r,at+10);seed.alpha=r[((at+15)&0x7fffff)^3];
        if(!native_effect_prepare_point(&seed,pre?initial_matrix:nullptr,value,&points[i]))return false;
        std::memcpy(in.position[i],points[i].position,12);points[i].start=(int16_t)cursor;bool ended=false;
        for(;cursor<1024;){
            uint32_t cell=adjacency+2*cursor;
            if((cell&1)||!native_scene_span(cell&~3u,(cell&3)+2)||native_camera_overlap(cell,2,stack,0x340))return false;
            int entry=native_frontend_signed(r,cell);in.adjacency[cursor++]=(int16_t)entry;
            if(entry==-1){ended=true;break;}
        }
        if(!ended)return false;
    }
    in.adjacency_count=cursor;
    if(cursor&&!read(adjacency,2*cursor,true))return false;
    if(!native_effect_prepare_order(points,groups,in.count))return false;
    for(unsigned i=0;i<in.count;i++){in.order[i]=points[i].order;in.start[i]=points[i].ordered_start;}
    NativeEffectConnectionsOutput connections;if(!native_effect_connections(&in,&connections))return false;
    unsigned bytes=64+80*std::max(in.count,connections.count+1);
    if(!native_effect_model_output(r,c,state,bytes)||native_camera_overlap(state,bytes,stack,0x340)||
       native_camera_overlap(state,bytes,0x8009dfc0,0x1244)||native_camera_overlap(state,bytes,0x800a5960,0x3c)||
       native_camera_overlap(state,bytes,0x80129038,64)||native_camera_overlap(state,bytes,0x80128c70,4))return false;
    for(unsigned i=0;i<read_count;i++){
        const auto &v=reads[i];
        if(native_camera_overlap(v.at,v.bytes,0x80129038,64)||native_camera_overlap(v.at,v.bytes,0x80128c70,4)||
           (native_camera_overlap(v.at,v.bytes,state,bytes)&&!(v.at==descriptor&&descriptor==state+8&&v.bytes==32)))return false;
    }
    /* Publication begins only after both planners and every alias check pass. */
    native_write(r,0x80128c70,controller);
    for(unsigned i=0;i<16;i++)native_write(r,0x80129038+4*i,fixed[i]);
    for(unsigned i=0;i<8;i++)native_write(r,state+8+4*i,header[i]);
    native_camera_half(r,state,1);native_write(r,state+4,state+8);
    for(unsigned i=0;i<in.count;i++){
        uint32_t at=state+64+80*i;const auto &p=points[i];
        native_camera_half(r,at,(uint16_t)p.order);native_camera_half(r,at+2,(uint16_t)p.ordered_start);native_camera_half(r,at+4,(uint16_t)p.start);
        std::memcpy(r+((at+20)&0x7fffff),p.initial,12);std::memcpy(r+((at+32)&0x7fffff),p.position,12);
        std::memcpy(r+((at+44)&0x7fffff),p.velocity,12);std::memcpy(r+((at+56)&0x7fffff),p.color,12);
        native_camera_half(r,at+68,(uint16_t)p.uv[0]);native_camera_half(r,at+70,(uint16_t)p.uv[1]);
        r[((at+72)&0x7fffff)^3]=p.alpha;native_camera_half(r,at+74,0);native_camera_half(r,at+76,0);
    }
    for(unsigned i=0;i<=connections.count;i++){
        uint32_t at=state+64+80*i;const auto &e=connections.edge[i];
        native_camera_half(r,at+8,(uint16_t)e.first);native_camera_half(r,at+10,(uint16_t)e.second);
        if(i<connections.count){native_camera_half(r,at+12,(uint16_t)e.weight[0]);native_camera_half(r,at+14,(uint16_t)e.weight[1]);}
        uint32_t bits;std::memcpy(&bits,&e.length,4);native_write(r,at+16,bits);
    }
    c->r2=(int32_t)(in.count?0xffffffff:adjacency);++native_effect_initialize_calls;return true;
}
