/* Shared particle matrix helpers. Interleaved/aliased legacy writes retain
 * their original implementation; admitted calculations use the typed core. */
static bool native_particle_enabled=true;
static uint64_t native_particle_matrix_calls[4],native_particle_matrix_fallbacks;
static uint64_t native_particle_material_calls,native_particle_material_fallbacks;
static void native_particle_import_output(uint8_t *r,recomp_context *c,uint32_t output,unsigned bytes){
    if(auto *owner=native_state_owner(r,c)){
        if(native_camera_overlap(output,bytes,0x80124d60,0x16c0)||native_camera_overlap(output,bytes,0x800948d0,0xd4)||
           (owner->value.camera_valid&&native_camera_overlap(output,bytes,(uint32_t)owner->value.camera+0x64,64)))native_state_import(owner);
    }
}
static bool native_particle_matrix(uint8_t *r,recomp_context *c,unsigned kind){
    if(kind>=4)return false;
    uint32_t input=(uint32_t)(kind==1?c->r5:c->r4),output=(uint32_t)(kind==0?c->r5:c->r4);
    unsigned bytes=kind?64:12,frame=kind<2?0x28:0x110,stack_bytes=frame+(kind<2?0:4);
    uint32_t stack=(uint32_t)c->r29-frame;
    if(!native_scene_span(input,64)||!native_scene_span(output,bytes)||!native_scene_span(stack,stack_bytes)||
       native_camera_overlap(input,64,stack,stack_bytes)||native_camera_overlap(output,bytes,stack,stack_bytes)||
       (kind==1&&native_camera_overlap(input,64,output,bytes)))return false;
    float matrix[16],result[16];std::memcpy(matrix,r+(input&0x7fffff),64);
    bool ok=false;
    if(kind==0)ok=native_particle_scales(matrix,result);
    else if(kind==1)ok=native_particle_facing(matrix,result);
    else if(kind==2)ok=native_particle_unrotate(matrix,result);
    else{
        uint32_t camera=native_word(r,0x80094908)+0x64;float value[16];
        if(!native_scene_span(camera,64)||native_camera_overlap(camera,64,stack,stack_bytes))return false;
        std::memcpy(value,r+(camera&0x7fffff),64);ok=native_particle_camera(matrix,value,result);
    }
    if(!ok)return false;
    std::memcpy(r+(output&0x7fffff),result,bytes);
    native_particle_import_output(r,c,output,bytes);
    if(kind>=2){uint32_t bits;std::memcpy(&bits,result+10,4);c->r2=(int32_t)bits;}
    ++native_particle_matrix_calls[kind];return true;
}
static bool native_particle_material_callback(uint8_t *r,recomp_context *c){
    uint32_t output=(uint32_t)c->r4,actor=native_word(r,0x8009491c);
    if(!native_scene_span(output,24)||!native_scene_span(actor,32)||
       native_camera_overlap(output,24,actor,32)||native_camera_overlap(output,24,0x80094904,0x1c))return false;
    NativeRenderPlan plan;
    if(!native_particle_material((int16_t)native_frontend_signed(r,actor+26),r[((actor+29)&0x7fffff)^3],
                                native_frontend_half(r,0x80094904),&plan))return false;
    for(unsigned i=0;i<plan.count;i++){
        native_write(r,output+8*i,plan.command[i].first);native_write(r,output+8*i+4,plan.command[i].second);
    }
    native_particle_import_output(r,c,output,24);c->r2=(int32_t)(output+24);++native_particle_material_calls;return true;
}
#include "native_particle_draw.inc"
#include "native_particle_frame.inc"
