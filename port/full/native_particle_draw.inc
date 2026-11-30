/* Particle draw/update producer. No generated matrix or draw routine runs
 * after admission; the frame allocator is published with the complete plan. */
static uint64_t native_particle_draw_calls,native_particle_draw_fallbacks;
struct NativeParticleDrawImport {
    uint8_t *ram;recomp_context *cpu;uint32_t output,matrix,particle;
};
static bool native_particle_draw_output(const NativeParticleDrawImport &s,uint32_t at,unsigned bytes){
    return native_scene_span(at,bytes)&&!native_camera_overlap(at,bytes,0x800d0500,0x50)&&
        !native_camera_overlap(at,bytes,0x800948d0,0xd4)&&!native_camera_overlap(at,bytes,0x80124d60,0x16c0)&&
        !native_camera_overlap(at,bytes,(uint32_t)s.cpu->r29-0x700,0x780);
}
static bool native_particle_draw_read(const NativeParticleDrawImport &s,uint32_t at,unsigned bytes,bool particle=false){
    return native_scene_span(at,bytes)&&!native_camera_overlap(at,bytes,s.output,128)&&
        !native_camera_overlap(at,bytes,s.matrix,64)&&!native_camera_overlap(at,bytes,0x800d0500,0x50)&&
        !native_camera_overlap(at,bytes,(uint32_t)s.cpu->r29-0x700,0x780)&&
        (particle||!native_camera_overlap(at,bytes,s.particle,44));
}
static bool native_particle_draw_callback(uint8_t *r,recomp_context *c){
    uint32_t top=native_word(r,0x800d0520),cursor=native_word(r,0x800d0510),base=(uint32_t)section_addresses[83];
    NativeParticleDrawImport s={r,c,(uint32_t)c->r4,top-64,(uint32_t)c->r5};
    uint32_t actor=native_word(r,0x8009491c),camera=native_word(r,0x80094908),parameter=(uint32_t)c->r6;
    if((top&7)||!native_scene_span(cursor,4)||s.matrix<cursor||
       !native_scene_span((uint32_t)c->r29-0x700,0x780)||
       !native_particle_draw_output(s,s.output,128)||!native_particle_draw_output(s,s.matrix,64)||
       !native_particle_draw_output(s,s.particle,44)||native_camera_overlap(s.output,128,s.matrix,64)||
       !native_particle_draw_read(s,s.particle,44,true)||!native_particle_draw_read(s,actor,60)||
       !native_particle_draw_read(s,camera+0x64,64)||!native_particle_draw_read(s,parameter,8)||
       !native_particle_draw_read(s,base+0x6194,16)||!native_particle_draw_read(s,base+0x640c,4)||
       !native_particle_draw_read(s,base+0x6640,20)||!native_particle_draw_read(s,base+0x611c,48)||
       !native_particle_draw_read(s,base+0x678c,4)||!native_particle_draw_read(s,base+0x6784,4))return false;
    if(!native_particle_draw_output(s,base+0x6784,4))return false;
    NativeParticleDrawInput input={};input.species=(int16_t)native_frontend_signed(r,actor+26);
    input.alpha=r[((actor+29)&0x7fffff)^3];input.particle.active=native_frontend_half(r,s.particle);
    input.particle.age=(int16_t)native_frontend_signed(r,s.particle+40);
    std::memcpy(input.particle.position,r+((s.particle+4)&0x7fffff),12);
    std::memcpy(input.particle.velocity,r+((s.particle+16)&0x7fffff),12);
    std::memcpy(input.particle.scale,r+((s.particle+28)&0x7fffff),12);
    std::memcpy(input.actor_scale,r+((actor+48)&0x7fffff),12);
    std::memcpy(input.camera,r+((camera+0x64)&0x7fffff),64);
    std::memcpy(&input.matrix_scale,r+((base+0x640c)&0x7fffff),4);
    std::memcpy(input.expansion,r+((base+0x6640)&0x7fffff),16);
    std::memcpy(&input.damping,r+((base+0x6650)&0x7fffff),4);
    std::memcpy(input.cycle,r+((base+0x611c)&0x7fffff),48);
    input.setup=native_word(r,parameter);input.geometry=native_word(r,parameter+4);input.matrix=s.matrix;
    uint32_t sample=parameter+8+4*(input.particle.age/2),info=native_word(r,base+0x678c);
    if(!native_particle_draw_read(s,sample,4)||!native_particle_draw_read(s,info,8))return false;
    input.texture=native_word(r,sample);input.update=native_frontend_signed(r,info+6)==1;
    if(native_camera_overlap(base+0x6784,4,info,8)||native_camera_overlap(base+0x6784,4,s.particle,44)||
       native_camera_overlap(base+0x6784,4,s.output,128)||native_camera_overlap(base+0x6784,4,s.matrix,64))return false;
    if(input.species==92){
        uint32_t depth=native_word(r,0x80126008);if(depth>=32)return false;
        uint32_t world=0x80124f68+64*depth;
        if(!native_particle_draw_read(s,world,64))return false;
        float value[16];std::memcpy(value,r+(world&0x7fffff),64);
        for(unsigned i=0;i<3;i++){
            volatile float first=value[i]*0.f,second=value[4+i]*0.f,third=value[8+i]*0.f;
            volatile float sum=first+second,next=sum+third,origin=next+value[12+i];input.origin[i]=origin;
        }
        uint32_t model=native_word(r,0x80094920),descriptor=0;bool special=false;
        if(model){
            if(!native_particle_draw_read(s,model,48)||!native_model_effect_descriptor(r,native_word(r,model+44),&descriptor)||
               !native_particle_draw_read(s,descriptor,4))return false;
            special=(r[((descriptor+2)&0x7fffff)^3]&128)!=0;
        }
        input.palette[0]=native_word(r,base+(special?0x619c:0x6194));
        input.palette[1]=native_word(r,base+(special?0x61a0:0x6198));
    }
    NativeParticleDrawOutput result;
    if(!native_particle_draw(&input,&result))return false;
    for(unsigned i=0;i<16;i++)native_write(r,s.matrix+4*i,result.matrix[i]);
    for(unsigned i=0;i<result.plan.count;i++){
        native_write(r,s.output+8*i,result.plan.command[i].first);native_write(r,s.output+8*i+4,result.plan.command[i].second);
    }
    if(result.updated){
        native_camera_half(r,s.particle,result.particle.active);native_camera_half(r,s.particle+40,(uint16_t)result.particle.age);
        std::memcpy(r+((s.particle+4)&0x7fffff),result.particle.position,12);
        std::memcpy(r+((s.particle+16)&0x7fffff),result.particle.velocity,12);
        std::memcpy(r+((s.particle+28)&0x7fffff),result.particle.scale,12);
        native_write(r,base+0x6784,native_word(r,base+0x6784)+1);
    }
    native_write(r,0x800d0520,s.matrix);c->r2=(int32_t)(s.output+result.plan.count*8);++native_particle_draw_calls;return true;
}
