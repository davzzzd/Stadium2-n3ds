/* Update transforms and controller snapshots. Position/velocity calculations
 * are pure C; the complete frame is checked before publishing any write. */
static uint64_t native_effect_update_transform_calls,native_effect_update_transform_alt_calls,native_effect_update_transform_fallbacks;
static bool native_effect_update_transform_callback(uint8_t*r,recomp_context*c,bool alternate=false){
    uint32_t descriptor=(uint32_t)c->r4,matrices=(uint32_t)c->r5,points=(uint32_t)c->r6,stack=(uint32_t)c->r29-0x200;
    if(!native_scene_span(stack,0x240)||!native_scene_span(descriptor,32)||native_camera_overlap(descriptor,32,stack,0x240))return false;
    unsigned count=native_frontend_half(r,descriptor+4);if(count>64)return false;
    uint32_t ids=native_resource_resolve(r,native_word(r,descriptor+16)),mapping=native_resource_resolve(r,native_word(r,descriptor+20));
    if(!count){c->r2=(int32_t)mapping;++(alternate?native_effect_update_transform_alt_calls:native_effect_update_transform_calls);return true;}
    unsigned bytes=80*count;
    if(!native_effect_model_output(r,c,points,bytes)||native_camera_overlap(points,bytes,stack,0x240)||
       native_camera_overlap(points,bytes,0x8009dfc0,0x1268)||native_camera_overlap(points,bytes,0x80128c78,17*60)||
       native_camera_overlap(points,bytes,0x800a5964,44))return false;
    struct Read {uint32_t at;unsigned bytes;} reads[140];unsigned read_count=0;
    auto read=[&](uint32_t at,unsigned n,bool half=false){
        if(read_count==140||(at&(half?1u:3u))||!native_scene_span(at&~3u,(at&3)+n)||
           native_camera_overlap(at,n,stack,0x240)||native_camera_overlap(at,n,points,bytes))return false;
        reads[read_count++]={at,n};return true;
    };
    if(!read(descriptor,32)||!read(ids,2*count,true)||!read(mapping,2*count,true))return false;
    NativeEffectTransformPoint result[64];bool publish[64]={},interpolate[64]={},velocity_only[64]={},controls[17]={};uint8_t payload[17][60];
    int returned=(int32_t)mapping;
    static const uint32_t targets[2][6]={{0x8006ebf8,0x8006ec30,0x8006ec60,0x8006ec9c,0x8006ec0c,0},{0x8006edc0,0x8006edf8,0x8006ee50,0x8006ee8c,0x8006edd4,0x8006ee24}};
    for(unsigned i=0;i<count;i++){
        if(native_frontend_signed(r,mapping+2*i)!=(int)i)continue;
        int id=native_frontend_signed(r,ids+2*i);if(id<0||id>=258)return false;
        int category=native_effect_initial_category(r,id);returned=category;if(category>=(alternate?6:5))continue;
        if(native_word(r,(alternate?0x800a5978:0x800a5964)+4*category)!=targets[alternate][category])return false;
        int index=0;float coefficient=0;
        if(category==1||category==5){
            index=category==5?native_frontend_signed(r,0x8009dfc0+2*id):(int16_t)(native_frontend_half(r,0x8009e3c8+2*id)-1);
            if(index<-1||index>16||!read(0x8009f1e4+4*index,4))return false;
            std::memcpy(&coefficient,r+((0x8009f1e4+4*index)&0x7fffff),4);returned=index;
        }else if(category==4){index=native_frontend_signed(r,0x8009ebd8+2*id);returned=index;if(index<0||index>=64)return false;}
        uint32_t matrix=matrices+(category==4?64*(unsigned)index:0);if(!read(matrix,64))return false;
        NativeEffectTransformPoint value;float m[16];std::memcpy(&value,r+((points+80*i+20)&0x7fffff),sizeof(value));std::memcpy(m,r+(matrix&0x7fffff),64);
        if(category==5){if(!native_effect_transform_velocity(&value,m,coefficient,&result[i]))return false;}
        else if(!native_effect_transform_point(&value,m,category==1,coefficient,&result[i]))return false;
        publish[i]=true;interpolate[i]=category==1||category==5;velocity_only[i]=category==5;
        if(category==2||category==3){
            index=native_frontend_signed(r,(category==2?0x8009e7d0:0x8009e9d4)+2*id);returned=index;
            if(index<0||index>16)return false;
            uint32_t target=0x80128c78+60*(unsigned)index;
            if(!native_effect_model_output(r,c,target,60)||native_camera_overlap(target,60,stack,0x240))return false;
            std::memcpy(payload[index],r+((points+80*i+20)&0x7fffff),60);std::memcpy(payload[index]+12,result[i].position,12);controls[index]=true;
        }
    }
    for(unsigned i=0;i<17;i++)if(controls[i]){
        uint32_t at=0x80128c78+60*i;
        for(unsigned j=0;j<read_count;j++)if(native_camera_overlap(at,60,reads[j].at,reads[j].bytes))return false;
    }
    for(unsigned i=0;i<count;i++)if(publish[i]){
        uint32_t at=points+80*i;if(!velocity_only[i])std::memcpy(r+((at+32)&0x7fffff),result[i].position,12);
        if(interpolate[i])std::memcpy(r+((at+44)&0x7fffff),result[i].velocity,12);
    }
    for(unsigned i=0;i<17;i++)if(controls[i])std::memcpy(r+((0x80128c78+60*i)&0x7fffff),payload[i],60);
    c->r2=(int32_t)returned;++(alternate?native_effect_update_transform_alt_calls:native_effect_update_transform_calls);return true;
}
