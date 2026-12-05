/* Atomic whole-frame update. All resolution/validation precedes publication;
 * no guest-context calls or RAM mirror are used by the typed C engine. */
static uint64_t native_effect_frame_calls,native_effect_frame_fallbacks;
static bool native_effect_frame_callback(uint8_t*r,recomp_context*c){
    uint32_t state=(uint32_t)c->r4,matrices=(uint32_t)c->r5,stack=(uint32_t)c->r29-0x400;
    if(!native_scene_span(stack,0x440)||!native_scene_span(state,64)||native_camera_overlap(state,64,stack,0x440))return false;
    uint32_t descriptor=native_resource_resolve(r,native_word(r,state+4));
    if(!native_scene_span(descriptor,32)||native_camera_overlap(descriptor,32,stack,0x440))return false;
    unsigned type=native_frontend_half(r,descriptor);
    static const uint32_t branches[]={0x8006fe10,0x8006fe40,0x8006fc20,0x8006fc78,0x8006fe80,0x8006feb0,
        0x8006ff68,0x8006ff68,0x8006ff68,0x8006fd7c,0x8006fdc4,0x8006fcdc,0x8006fcb8,0x8006fd34};
    if(type>=1&&type<=14&&native_word(r,0x800a59b8+4*(type-1))!=branches[type-1])return false;
    if(!type||type>14||(type>=7&&type<=9)){c->r2=(int32_t)descriptor;++native_effect_frame_calls;return true;}
    unsigned count=native_frontend_half(r,descriptor+4);if(count>64)return false;
    uint32_t points=state+64,ids=native_resource_resolve(r,native_word(r,descriptor+16)),
        mapping=native_resource_resolve(r,native_word(r,descriptor+20)),scratch=native_word(r,0x80128c70);
    bool normals=type!=10&&type!=11,constraints=type==3||type==10||type==11||type==12||type==14;
    unsigned point_bytes=80*count,scratch_bytes=normals?16*count:0;
    if(!native_scene_span(state,64+std::max(80u,point_bytes))||
       !native_effect_model_output(r,c,points,std::max(80u,point_bytes))||native_camera_overlap(points,std::max(80u,point_bytes),stack,0x440))return false;
    if(scratch_bytes&&(!native_effect_model_output(r,c,scratch,scratch_bytes)||native_camera_overlap(scratch,scratch_bytes,stack,0x440)||
        native_camera_overlap(scratch,scratch_bytes,state,64+std::max(80u,point_bytes))))return false;
    struct Read{uint32_t at;unsigned bytes;} reads[150];unsigned read_count=0;
    auto read=[&](uint32_t at,unsigned bytes,bool half=false){
        if(read_count==150||(at&(half?1u:3u))||!native_scene_span(at&~3u,(at&3)+bytes)||
           native_camera_overlap(at,bytes,points,point_bytes)||native_camera_overlap(at,bytes,scratch,scratch_bytes)||
           native_camera_overlap(at,bytes,stack,0x440))return false;
        reads[read_count++]={at,bytes};return true;
    };
    if(!read(state,64)||!read(descriptor,32)||!read(0x8009dfc0,0x1268)||!read(0x800a5964,0x8c)||
       !read(0x800cc5b0,0x100)||!read(0x800cc630,0x100)||!read(0x80128c70,4))return false;
    if(count&&(!read(ids,2*count,true)||!read(mapping,2*count,true)))return false;
    NativeEffectFrameInput input={};input.type=type;input.count=count;input.normals.count=count;
    std::memcpy(input.distance_epsilon,r+0xa5990,12);std::memcpy(input.position_epsilon,r+0xa59a4,12);
    std::memcpy(&input.length_epsilon,r+(type==10||type==11?0xa59a0:0xa599c),4);
    std::memcpy(&input.velocity_epsilon,r+0xa59b0,4);std::memcpy(&input.damping,r+0xa59b4,4);
    if(normals){
        int triangles=native_frontend_signed(r,descriptor+6);if(triangles>1024)return false;
        input.normals.triangles=(unsigned)std::max(0,triangles);
        if(input.normals.triangles){
            uint32_t geometry=native_resource_resolve(r,native_word(r,descriptor+8));
            if(!count||!read(geometry,6*input.normals.triangles,true))return false;
            for(unsigned i=0;i<input.normals.triangles;i++)for(unsigned j=0;j<3;j++)
                input.normals.triangle[i][j]=(int16_t)native_frontend_signed(r,geometry+6*i+2*j);
        }
    }
    bool controls[17]={};
    static const uint32_t targets[2][6]={{0x8006ebf8,0x8006ec30,0x8006ec60,0x8006ec9c,0x8006ec0c,0},
        {0x8006edc0,0x8006edf8,0x8006ee50,0x8006ee8c,0x8006edd4,0x8006ee24}};
    for(unsigned i=0;i<count;i++){
        uint32_t at=points+80*i;auto &p=input.point[i];int id=native_frontend_signed(r,ids+2*i);
        if(id<0||id>=258)return false;
        input.normals.mapping[i]=(int16_t)native_frontend_signed(r,mapping+2*i);
        input.category[i]=(int16_t)native_effect_initial_category(r,id);input.gravity[i]=(int16_t)native_frontend_signed(r,0x8009efe0+2*id);
        std::memcpy(p.initial,r+((at+20)&0x7fffff),12);std::memcpy(p.position,r+((at+32)&0x7fffff),12);
        std::memcpy(p.velocity,r+((at+44)&0x7fffff),12);std::memcpy(p.color,r+((at+56)&0x7fffff),12);
        p.alpha=r[((at+72)&0x7fffff)^3];p.flags=native_frontend_half(r,at+74);p.counter=native_frontend_half(r,at+76);
        int category=input.category[i];if(input.normals.mapping[i]!=(int)i||category>=(type==14?6:5))continue;
        if(native_word(r,(type==14?0x800a5978:0x800a5964)+4*category)!=targets[type==14][category])return false;
        int index=0;
        if(category==1||category==5){
            index=category==5?native_frontend_signed(r,0x8009dfc0+2*id):(int16_t)(native_frontend_half(r,0x8009e3c8+2*id)-1);
            if(index<-1||index>16)return false;std::memcpy(&input.coefficient[i],r+((0x8009f1e4+4*index)&0x7fffff),4);
        }else if(category==4){index=native_frontend_signed(r,0x8009ebd8+2*id);if(index<0||index>=64)return false;}
        uint32_t matrix=matrices+(category==4?64*(unsigned)index:0);if(!read(matrix,64))return false;
        std::memcpy(input.matrix[i],r+(matrix&0x7fffff),64);
        if(category==2||category==3){
            index=native_frontend_signed(r,(category==2?0x8009e7d0:0x8009e9d4)+2*id);if(index<0||index>16)return false;
            input.control[i]=(int16_t)index;controls[index]=true;
        }
    }
    if(constraints){
        bool ended=false;
        for(unsigned i=0;i<64;i++){
            uint32_t at=points+80*i;if(i&&i>=count)return false;
            int first=native_frontend_signed(r,at+8);if(first==-1){ended=true;break;}if(i==63)return false;
            auto &e=input.edge[input.edges++];e.first=(int16_t)first;e.second=(int16_t)native_frontend_signed(r,at+10);
            e.weight[0]=(int16_t)native_frontend_signed(r,at+12);e.weight[1]=(int16_t)native_frontend_signed(r,at+14);
            std::memcpy(&e.length,r+((at+16)&0x7fffff),4);
            if(e.first<0||(unsigned)e.first>=count||e.second<0||(unsigned)e.second>=count)return false;
        }
        if(!ended)return false;
    }
    for(unsigned i=0;i<17;i++)if(controls[i]){
        uint32_t at=0x80128c78+60*i;
        if(!native_effect_model_output(r,c,at,60)||native_camera_overlap(at,60,state,64+std::max(80u,point_bytes))||
            native_camera_overlap(at,60,scratch,scratch_bytes)||native_camera_overlap(at,60,stack,0x440))return false;
        for(unsigned j=0;j<read_count;j++)if(native_camera_overlap(at,60,reads[j].at,reads[j].bytes))return false;
    }
    NativeEffectFrameOutput result;if(!native_effect_frame(&input,&result))return false;
    /* Snapshots belong to the transform phase, before force/normals/integration. */
    for(unsigned i=0;i<17;i++)if(result.control_source[i]>=0){
        uint32_t at=0x80128c78+60*i,source=points+80*(unsigned)result.control_source[i]+20;
        std::memcpy(r+(at&0x7fffff),r+(source&0x7fffff),60);std::memcpy(r+((at+12)&0x7fffff),result.control_position[i],12);
    }
    uint32_t returned=mapping;
    for(unsigned i=0;i<count;i++){
        uint32_t at=points+80*i;auto &p=result.point[i];
        std::memcpy(r+((at+32)&0x7fffff),p.position,12);std::memcpy(r+((at+44)&0x7fffff),p.velocity,12);
        std::memcpy(r+((at+56)&0x7fffff),p.color,12);r[((at+72)&0x7fffff)^3]=p.alpha;
        if(type!=13)native_camera_half(r,at+76,p.counter);
        if(normals){std::memcpy(r+((scratch+16*i)&0x7fffff),result.normals.sum[i],12);native_camera_half(r,scratch+16*i+12,result.normals.count[i]);}
        if(input.normals.mapping[i]!=(int)i)returned=points+80*(unsigned)input.normals.mapping[i];
    }
    c->r2=(int32_t)returned;++native_effect_frame_calls;return true;
}
