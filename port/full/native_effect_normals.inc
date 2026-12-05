/* Scratch accumulation and averaged normals, prepared before any RAM writes. */
static uint64_t native_effect_normals_calls,native_effect_normals_fallbacks;
static bool native_effect_normals_callback(uint8_t*r,recomp_context*c){
    uint32_t descriptor=(uint32_t)c->r4,points=(uint32_t)c->r5,stack=(uint32_t)c->r29-0x200;
    if(!native_scene_span(stack,0x240)||!native_scene_span(descriptor,32)||native_camera_overlap(descriptor,32,stack,0x240))return false;
    int count=native_frontend_signed(r,descriptor+4),triangles=native_frontend_signed(r,descriptor+6);
    if(count<0||count>64||triangles>1024)return false;
    uint32_t geometry=native_resource_resolve(r,native_word(r,descriptor+8)),mapping=native_resource_resolve(r,native_word(r,descriptor+20));
    unsigned ntri=(unsigned)std::max(0,triangles);uint32_t scratch=native_word(r,0x8012a2b0);
    unsigned point_bytes=80*(unsigned)count,scratch_bytes=16*(unsigned)count;
    auto read=[&](uint32_t at,unsigned bytes){return native_scene_span(at&~3u,(at&3)+bytes)&&!(at&1)&&
        !native_camera_overlap(at,bytes,stack,0x240)&&!native_camera_overlap(at,bytes,scratch,scratch_bytes)&&
        !native_camera_overlap(at,bytes,points,point_bytes);};
    if(count&&(!native_effect_model_output(r,c,points,point_bytes)||!native_effect_model_output(r,c,scratch,scratch_bytes)||
       native_camera_overlap(points,point_bytes,stack,0x240)||native_camera_overlap(scratch,scratch_bytes,stack,0x240)||
       native_camera_overlap(points,point_bytes,scratch,scratch_bytes)||native_camera_overlap(points,point_bytes,0x8012a2b0,4)||
       native_camera_overlap(scratch,scratch_bytes,0x8012a2b0,4)||!read(descriptor,32)))return false;
    if(ntri&&(!count||!read(geometry,ntri*6)||!read(mapping,(unsigned)count*2)))return false;
    NativeEffectNormalsInput input={};input.count=(unsigned)count;input.triangles=ntri;
    for(unsigned i=0;i<input.count;i++){
        std::memcpy(input.position[i],r+((points+80*i+32)&0x7fffff),12);
        if(ntri)input.mapping[i]=(int16_t)native_frontend_signed(r,mapping+2*i);
    }
    for(unsigned i=0;i<ntri;i++)for(unsigned j=0;j<3;j++)input.triangle[i][j]=(int16_t)native_frontend_signed(r,geometry+6*i+2*j);
    NativeEffectNormalsOutput result;if(!native_effect_normals(&input,&result))return false;
    for(unsigned i=0;i<input.count;i++){
        uint32_t at=scratch+16*i;std::memcpy(r+(at&0x7fffff),result.sum[i],12);native_camera_half(r,at+12,result.count[i]);
        if(result.count[i])std::memcpy(r+((points+80*i+56)&0x7fffff),result.normal[i],12);
    }
    c->r2=(int32_t)(count?result.count[count-1]:mapping);++native_effect_normals_calls;return true;
}
