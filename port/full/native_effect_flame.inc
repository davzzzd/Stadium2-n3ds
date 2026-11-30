/* The shared ten-vertex flame mesh has a complete typed producer. The
 * immutable resident profile is validated before using its native data. */
#include "../native/native_effect_flame_profile.h"
static uint64_t native_effect_flame_calls,native_effect_flame_fallbacks;
struct NativeEffectFlameImport {
    uint8_t *ram;recomp_context *cpu;
    struct Range{uint32_t at;unsigned bytes;} writes[9];unsigned count;
};
static bool native_effect_flame_write(NativeEffectFlameImport &s,uint32_t at,unsigned bytes){
    if(s.count==9||!native_effect_model_output(s.ram,s.cpu,at,bytes)||
       native_camera_overlap(at,bytes,(uint32_t)s.cpu->r29-0x500,0x580))return false;
    for(unsigned i=0;i<s.count;i++)if(native_camera_overlap(at,bytes,s.writes[i].at,s.writes[i].bytes))return false;
    s.writes[s.count++]={at,bytes};return true;
}
static bool native_effect_flame_read(const NativeEffectFlameImport &s,uint32_t at,unsigned bytes){
    if(!native_scene_span(at,bytes)||native_camera_overlap(at,bytes,(uint32_t)s.cpu->r29-0x500,0x580)||
       native_camera_overlap(at,bytes,0x800d0500,0x50))return false;
    for(unsigned i=0;i<s.count;i++)if(native_camera_overlap(at,bytes,s.writes[i].at,s.writes[i].bytes))return false;
    return true;
}
static void native_effect_flame_point(uint8_t *r,uint32_t at,NativeEffectFlamePoint &p,bool store){
    if(store){
        native_camera_half(r,at,p.order);native_camera_half(r,at+2,p.ordered_start);native_camera_half(r,at+4,p.start);
        std::memcpy(r+((at+20)&0x7fffff),p.initial,12);std::memcpy(r+((at+32)&0x7fffff),p.position,12);
        std::memcpy(r+((at+44)&0x7fffff),p.velocity,12);std::memcpy(r+((at+56)&0x7fffff),p.color,12);
        native_camera_half(r,at+68,p.uv[0]);native_camera_half(r,at+70,p.uv[1]);r[((at+72)&0x7fffff)^3]=p.alpha;
        native_camera_half(r,at+74,p.flags);native_camera_half(r,at+76,p.counter);
    }else{
        p.order=(int16_t)native_frontend_signed(r,at);p.ordered_start=(int16_t)native_frontend_signed(r,at+2);p.start=(int16_t)native_frontend_signed(r,at+4);
        std::memcpy(p.initial,r+((at+20)&0x7fffff),12);std::memcpy(p.position,r+((at+32)&0x7fffff),12);
        std::memcpy(p.velocity,r+((at+44)&0x7fffff),12);std::memcpy(p.color,r+((at+56)&0x7fffff),12);
        p.uv[0]=(int16_t)native_frontend_signed(r,at+68);p.uv[1]=(int16_t)native_frontend_signed(r,at+70);
        p.alpha=r[((at+72)&0x7fffff)^3];p.flags=native_frontend_half(r,at+74);p.counter=native_frontend_half(r,at+76);
    }
}
static bool native_effect_flame_callback(uint8_t *r,recomp_context *c){
    if((uint32_t)c->r4!=2){++native_effect_flame_calls;return true;}
    uint32_t actor=native_word(r,0x8009491c),info;
    if(!native_model_effect_info(r,c,actor,&info))return false;
    if(!info){c->r2=0;++native_effect_flame_calls;return true;}
    uint32_t node=(uint32_t)c->r5;
    if(!native_scene_span(node,28)||!native_scene_span(info,24))return false;
    int index=native_frontend_signed(r,info);if(index<0||index>=3)return false;
    uint32_t state=native_word(r,info+12+4*index),top=native_word(r,0x800d0520),cursor=native_word(r,0x800d0510);
    uint32_t output=top-320,vertices=output-160;
    NativeEffectFlameImport s={};s.ram=r;s.cpu=c;
    if((top&7)||vertices<cursor||!native_scene_span(cursor,4)||!native_scene_span((uint32_t)c->r29-0x500,0x580)||
       !native_scene_span(state,864))return false;
    bool initialize=native_frontend_signed(r,state+2)==0||native_frontend_signed(r,info+6)==0;
    if(!native_effect_flame_write(s,state,864)||!native_effect_flame_write(s,output,320)||!native_effect_flame_write(s,vertices,160)||
       !native_effect_flame_write(s,node+24,4)||!native_effect_flame_write(s,0x80129120,64)||
       (initialize&&(!native_effect_flame_write(s,0x80129038,64)||!native_effect_flame_write(s,0x80128c70,4))))return false;
    /* The info index is a halfword updated after geometry publication. Its
     * enclosing input may overlap this one write, but no other output. */
    if(!native_effect_flame_read(s,info,24)||!native_effect_flame_read(s,node,24)||!native_effect_flame_read(s,actor,32))return false;
    uint32_t model=native_word(r,actor+12),descriptor;
    if(!native_effect_flame_read(s,model,48)||!native_model_effect_descriptor(r,native_word(r,model+44),&descriptor)||
       !native_effect_flame_read(s,descriptor,28))return false;
    uint32_t parameter=native_word(r,node+20),camera=native_word(r,0x80094908),depth=native_word(r,0x80126008);
    if(depth>=32||!native_effect_flame_read(s,parameter,40)||!native_effect_flame_read(s,camera+0x64,64)||
       !native_effect_flame_read(s,0x80124f68+64*depth,64)||!native_effect_flame_read(s,0x8009f228,sizeof(flame_profile_bytes))||
       !native_effect_flame_read(s,0x800a5960,4)||!native_effect_flame_read(s,0x800a5990,40))return false;
    for(unsigned i=0;i<sizeof(flame_profile_bytes);i++)if(r[((0x9f228+i)&0x7fffff)^3]!=flame_profile_bytes[i])return false;
    for(const auto &cell:flame_profile_cells){
        if(!native_effect_flame_read(s,cell.at&~3u,4)||native_frontend_half(r,cell.at)!=cell.value)return false;
    }
    if(!initialize){
        uint32_t copy=native_resource_resolve(r,native_word(r,state+4));
        if(copy!=state+8||std::memcmp(r+((state+8)&0x7fffff),r+0x9f3b0,32))return false;
    }
    /* The only remaining write added after source validation must not alias
     * any source except its own info record. */
    if(!native_effect_flame_write(s,info,2))return false;
    for(uint32_t at:{node,actor,model,descriptor,parameter,camera+0x64,0x80124f68+64*depth}){
        unsigned bytes=at==node?24:at==actor?32:at==model?48:at==descriptor?28:at==parameter?40:64;
        if(native_camera_overlap(info,2,at,bytes))return false;
    }
    if(native_camera_overlap(info,2,0x8009dfc0,0x1410)||native_camera_overlap(info,2,0x800a5960,0x58))return false;
    NativeEffectFlameInput input={};input.initialize=initialize;float world[16],view[16],stripped[16];
    std::memcpy(world,r+((0x80124f68+64*depth)&0x7fffff),64);std::memcpy(view,r+((camera+0x64)&0x7fffff),64);
    if(!native_particle_unrotate(world,stripped)||!native_particle_camera(stripped,view,input.world))return false;
    for(unsigned i=0;i<10;i++)native_effect_flame_point(r,state+64+80*i,input.point[i],false);
    for(unsigned i=0;i<9;i++){
        uint32_t at=state+64+80*i+8;auto &e=input.edge[i];
        e.first=(int16_t)native_frontend_signed(r,at);e.second=(int16_t)native_frontend_signed(r,at+2);
        e.weight[0]=(int16_t)native_frontend_signed(r,at+4);e.weight[1]=(int16_t)native_frontend_signed(r,at+6);
        std::memcpy(&e.length,r+((at+8)&0x7fffff),4);
    }
    std::memcpy(input.distance_epsilon,r+0xa5990,12);std::memcpy(input.position_epsilon,r+0xa59a4,12);
    std::memcpy(&input.length_epsilon,r+0xa59a0,4);std::memcpy(&input.velocity_epsilon,r+0xa59b0,4);std::memcpy(&input.damping,r+0xa59b4,4);
    NativeEffectFlameOutput result;if(!native_effect_flame(&input,&result))return false;
    NativeEffectVertex encoded[10];
    for(unsigned i=0;i<10;i++){
        NativeEffectModelVertex value={};std::memcpy(value.position,result.point[i].position,12);std::memcpy(value.color,result.point[i].color,12);
        value.uv[0]=result.point[i].uv[0];value.uv[1]=result.point[i].uv[1];value.alpha=result.point[i].alpha;
        if(!native_effect_model_vertex(&value,&encoded[i]))return false;
    }
    uint32_t fixed[16];float scale;std::memcpy(&scale,r+0xa5960,4);
    if(initialize&&!native_effect_model_fixed(scale,fixed))return false;
    NativeRenderPlan plan={};unsigned epoch=native_frontend_half(r,0x80094904)&7;
    plan.command[plan.count++]={0xfd700000,native_word(r,parameter+8+4*epoch)};
    for(auto cmd:{NativeRenderCommand{0xf5700000,0x07080200},{0xe6000000,0},{0xf3000000,0x073ff200},
                  {0xe7000000,0},{0xf5680800,0x00080200},{0xf2000000,0x0007c0fc},{0xda380002,0x8009f3d0}})plan.command[plan.count++]=cmd;
    NativeRenderPlan material,geometry;
    if(!native_particle_material((int16_t)native_frontend_signed(r,actor+26),r[((actor+29)&0x7fffff)^3],native_frontend_half(r,0x80094904),&material)||
       !native_effect_model_geometry(vertices,native_word(r,0x8009f3cc),&geometry))return false;
    for(unsigned i=0;i<material.count;i++)plan.command[plan.count++]=material.command[i];
    for(unsigned i=0;i<geometry.count;i++)plan.command[plan.count++]=geometry.command[i];
    for(auto cmd:{NativeRenderCommand{0xd8380002,64},{0xde000000,0x8009f410},{0xd9ffffff,0x20000},{0xdf000000,0}})plan.command[plan.count++]=cmd;
    /* Publication is transactional: all state, metadata and numeric guards
     * above finish before commands, mesh, counters or allocator can change. */
    for(unsigned i=0;i<10;i++)native_effect_flame_point(r,state+64+80*i,result.point[i],true);
    for(unsigned i=0;i<9;i++){
        uint32_t at=state+64+80*i+8;const auto &e=result.edge[i];
        native_camera_half(r,at,e.first);native_camera_half(r,at+2,e.second);native_camera_half(r,at+4,e.weight[0]);native_camera_half(r,at+6,e.weight[1]);
        std::memcpy(r+((at+8)&0x7fffff),&e.length,4);
    }
    if(initialize){
        native_camera_half(r,state,1);native_camera_half(r,state+2,1);native_write(r,state+4,state+8);
        std::memcpy(r+((state+8)&0x7fffff),r+0x9f3b0,32);native_write(r,0x80128c70,0x80129080);
        for(unsigned i=0;i<16;i++)native_write(r,0x80129038+4*i,fixed[i]);
    }
    std::memcpy(r+0x129120,input.world,64);
    for(unsigned i=0;i<10;i++){
        uint32_t at=vertices+16*i;auto &v=encoded[i];native_camera_half(r,at,v.x);native_camera_half(r,at+2,v.y);native_camera_half(r,at+4,v.z);
        native_camera_half(r,at+8,v.s);native_camera_half(r,at+10,v.t);for(unsigned j=0;j<4;j++)r[((at+12+j)&0x7fffff)^3]=v.rgba[j];
    }
    for(unsigned i=0;i<plan.count;i++){native_write(r,output+8*i,plan.command[i].first);native_write(r,output+8*i+4,plan.command[i].second);}
    native_write(r,0x800d0520,vertices);native_write(r,node+24,output);native_camera_half(r,info,index+1);
    c->r2=(int32_t)(output+plan.count*8);++native_effect_flame_calls;return true;
}
