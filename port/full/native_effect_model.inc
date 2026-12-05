/* Native vertex encoding and geometry publication for the general effect
 * model engine. Typed C owns admitted init/update calculations; the RAM
 * interfaces and generated alternatives remain compatibility dependencies. */
static bool native_effect_model_enabled=true;
static uint64_t native_effect_model_calls[2],native_effect_model_fallbacks;
static bool native_effect_model_output(uint8_t *r,recomp_context *c,uint32_t at,unsigned bytes){
    uint32_t camera=native_word(r,0x80094908);
    return native_scene_span(at,bytes)&&!native_camera_overlap(at,bytes,0x800d0500,0x50)&&
        !native_camera_overlap(at,bytes,0x800948d0,0xd4)&&!native_camera_overlap(at,bytes,0x80124d60,0x16c0)&&
        !native_camera_overlap(at,bytes,(uint32_t)c->r29-0x100,0x140)&&
        !native_camera_overlap(at,bytes,camera+0x64,64);
}
static bool native_effect_model_callback(uint8_t *r,recomp_context *c,bool geometry){
    uint32_t state=(uint32_t)(geometry?c->r5:c->r4),vertices=(uint32_t)(geometry?c->r6:c->r5),output=(uint32_t)c->r4;
    if(!native_scene_span(state,8)||!native_scene_span((uint32_t)c->r29-0x100,0x140)||
       native_camera_overlap(state,8,(uint32_t)c->r29-0x100,0x140))return false;
    uint32_t descriptor=native_resource_resolve(r,native_word(r,state+4));
    if(!native_scene_span(descriptor,32)||native_camera_overlap(descriptor,32,(uint32_t)c->r29-0x100,0x140))return false;
    unsigned type=native_frontend_half(r,descriptor),count=native_frontend_half(r,descriptor+4);
    if(type>=15){c->r2=(int32_t)(geometry?output:descriptor);++native_effect_model_calls[geometry];return true;}
    if(count>64||!native_scene_span(state,64+80*count)||
       native_camera_overlap(state,64+80*count,(uint32_t)c->r29-0x100,0x140))return false;
    if(count&&(!native_effect_model_output(r,c,vertices,16*count)||
       native_camera_overlap(vertices,16*count,state,64+80*count)||native_camera_overlap(vertices,16*count,descriptor,32)))return false;
    if(geometry&&(!native_effect_model_output(r,c,output,32)||native_camera_overlap(output,32,state,64+80*count)||
       native_camera_overlap(output,32,descriptor,32)||native_camera_overlap(output,32,vertices,16*count)))return false;
    NativeEffectVertex result[64];
    for(unsigned i=0;i<count;i++){
        uint32_t at=state+64+80*i;NativeEffectModelVertex value={};
        std::memcpy(value.position,r+((at+32)&0x7fffff),12);std::memcpy(value.color,r+((at+56)&0x7fffff),12);
        value.uv[0]=(int16_t)native_frontend_signed(r,at+68);value.uv[1]=(int16_t)native_frontend_signed(r,at+70);
        value.alpha=r[((at+72)&0x7fffff)^3];if(!native_effect_model_vertex(&value,&result[i]))return false;
    }
    NativeRenderPlan plan;
    if(geometry&&!native_effect_model_geometry(vertices,native_word(r,descriptor+28),&plan))return false;
    for(unsigned i=0;i<count;i++){
        uint32_t at=vertices+16*i;const auto &v=result[i];
        native_camera_half(r,at,(uint16_t)v.x);native_camera_half(r,at+2,(uint16_t)v.y);native_camera_half(r,at+4,(uint16_t)v.z);
        /* The original leaves the two vertex flag bytes untouched. */
        native_camera_half(r,at+8,(uint16_t)v.s);native_camera_half(r,at+10,(uint16_t)v.t);
        for(unsigned j=0;j<4;j++)r[((at+12+j)&0x7fffff)^3]=v.rgba[j];
    }
    if(geometry){
        for(unsigned i=0;i<plan.count;i++){native_write(r,output+8*i,plan.command[i].first);native_write(r,output+8*i+4,plan.command[i].second);}
        c->r2=(int32_t)(output+32);
    }else c->r2=(int32_t)(count%4?count%4:descriptor);
    ++native_effect_model_calls[geometry];return true;
}
#include "native_effect_motion.inc"
#include "native_effect_constraint.inc"
#include "native_effect_initial.inc"
#include "native_effect_prepare.inc"
#include "native_effect_initialize.inc"
#include "native_effect_update_transform.inc"
#include "native_effect_normals.inc"
#include "native_effect_frame.inc"
#include "native_effect_flame.inc"
