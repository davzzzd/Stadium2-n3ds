/* Both general constraint passes terminate on the in-record -1 sentinel. */
static uint64_t native_effect_constraint_calls[2],native_effect_constraint_fallbacks;
static bool native_effect_constraint_callback(uint8_t*r,recomp_context*c,bool velocity){
    uint32_t points=(uint32_t)c->r5,stack=(uint32_t)c->r29-0x100;
    if(!native_scene_span(stack,0x140))return false;
    NativeEffectConstraintInput input={};input.velocity=velocity;unsigned records=0;bool ended=false;
    uint32_t strength=(uint32_t)c->r7;std::memcpy(&input.strength,&strength,4);
    std::memcpy(input.distance_epsilon,r+0xa5990,12);
    std::memcpy(&input.length_epsilon,r+(velocity?0xa59a0:0xa599c),4);
    std::memcpy(input.position_epsilon,r+0xa59a4,12);
    for(unsigned i=0;i<64;i++){
        uint32_t at=points+80*i;
        if(!native_scene_span(at,80)||native_camera_overlap(at,80,stack,0x140))return false;
        int first=native_frontend_signed(r,at+8);records=i+1;
        if(first==-1){ended=true;break;}
        if(i==63)return false;
        auto &e=input.edge[i];e.first=(int16_t)first;e.second=(int16_t)native_frontend_signed(r,at+10);
        e.weight[0]=(int16_t)native_frontend_signed(r,at+12);e.weight[1]=(int16_t)native_frontend_signed(r,at+14);
        std::memcpy(&e.length,r+((at+16)&0x7fffff),4);
        if(e.first<0||e.first>=64||e.second<0||e.second>=64)return false;
        input.count=std::max(input.count,(unsigned)std::max(e.first,e.second)+1);++input.edges;
    }
    if(!ended)return false;
    unsigned span=80*std::max(records,input.count);
    if(!native_effect_model_output(r,c,points,span)||native_camera_overlap(points,span,0x800a7200,32))return false;
    for(unsigned i=0;i<input.count;i++){
        uint32_t at=points+80*i;auto &p=input.point[i];
        std::memcpy(p.position,r+((at+32)&0x7fffff),12);std::memcpy(p.velocity,r+((at+44)&0x7fffff),12);
        p.flags=native_frontend_half(r,at+74);
    }
    NativeEffectConstraintOutput result;if(!native_effect_constraint(&input,&result))return false;
    for(unsigned i=0;i<input.count;i++){
        uint32_t at=points+80*i;
        std::memcpy(r+((at+32)&0x7fffff),result.point[i].position,12);
        if(velocity)std::memcpy(r+((at+44)&0x7fffff),result.point[i].velocity,12);
    }
    c->r2=(int32_t)(points+80*input.edges+8);++native_effect_constraint_calls[velocity];return true;
}
