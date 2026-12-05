/* A complete custom-particle callback is planned before any guest write.
 * RNG, emissions, all ten draws, lifetimes and allocator changes commit once. */
static uint64_t native_particle_frame_calls,native_particle_frame_fallbacks;
struct NativeParticleFrame {
    NativeParticleDrawImport guard;
    uint32_t globals,node,particles,output,matrix;unsigned output_bytes,matrix_bytes;
};
static bool native_particle_frame_read(const NativeParticleFrame &f,uint32_t at,unsigned bytes){
    return native_scene_span(at,bytes)&&!native_camera_overlap(at,bytes,f.output,f.output_bytes)&&
        !native_camera_overlap(at,bytes,f.matrix,f.matrix_bytes)&&!native_camera_overlap(at,bytes,f.globals,16)&&
        !native_camera_overlap(at,bytes,f.node+24,4)&&!native_camera_overlap(at,bytes,f.particles,f.particles?440:0)&&
        !native_camera_overlap(at,bytes,0x800a2c70,4)&&!native_camera_overlap(at,bytes,0x800d0500,0x50)&&
        !native_camera_overlap(at,bytes,(uint32_t)f.guard.cpu->r29-0x900,0x980);
}
static void native_particle_load(uint8_t *r,uint32_t at,NativeParticle &v){
    v.active=native_frontend_half(r,at);v.age=(int16_t)native_frontend_signed(r,at+40);
    std::memcpy(v.position,r+((at+4)&0x7fffff),12);std::memcpy(v.velocity,r+((at+16)&0x7fffff),12);
    std::memcpy(v.scale,r+((at+28)&0x7fffff),12);
}
static void native_particle_store(uint8_t *r,uint32_t at,const NativeParticle &v){
    native_camera_half(r,at,v.active);native_camera_half(r,at+40,(uint16_t)v.age);
    std::memcpy(r+((at+4)&0x7fffff),v.position,12);std::memcpy(r+((at+16)&0x7fffff),v.velocity,12);
    std::memcpy(r+((at+28)&0x7fffff),v.scale,12);
}
static void native_particle_origin(uint8_t *r,uint32_t at,float out[3]){
    float value[16];std::memcpy(value,r+(at&0x7fffff),64);
    for(unsigned i=0;i<3;i++){
        volatile float first=value[i]*0.f,second=value[4+i]*0.f,third=value[8+i]*0.f;
        volatile float sum=first+second,next=sum+third,origin=next+value[12+i];out[i]=origin;
    }
}
static bool native_particle_frame_callback(uint8_t *r,recomp_context *c){
    uint32_t node=(uint32_t)c->r5,base=(uint32_t)section_addresses[83],actor=native_word(r,0x800961fc);
    if(!native_scene_span(node,24))return false;
    if((uint32_t)c->r4!=2){++native_particle_frame_calls;return true;}
    NativeParticleFrame f={};f.guard={r,c,0,0,0};f.node=node;f.globals=base+0x6780;
    if(!native_scene_span((uint32_t)c->r29-0x900,0x980)||
       !native_particle_draw_output(f.guard,f.globals,16)||!native_particle_draw_output(f.guard,node+24,4)||
       native_camera_overlap(f.globals,16,node+24,4)||native_camera_overlap(f.globals,16,0x800a2c70,4)||
       !native_particle_frame_read(f,node,24)||!native_particle_frame_read(f,actor,60))return false;
    uint32_t model=native_word(r,actor+12),descriptor=0,info=0;
    if(model){
        if(!native_particle_frame_read(f,model,48)||!native_model_effect_descriptor(r,native_word(r,model+44),&descriptor)||
           !native_particle_frame_read(f,descriptor,28))return false;
    }
    if(!native_model_effect_info(r,c,actor,&info))return false;
    if(!info){native_write(r,base+0x678c,0);c->r2=0;++native_particle_frame_calls;return true;}
    if(!native_particle_frame_read(f,info,12))return false;
    f.particles=native_word(r,info+8);
    if(!f.particles){native_write(r,base+0x678c,info);native_write(r,base+0x6780,0);c->r2=(int32_t)(base+0x6780);++native_particle_frame_calls;return true;}
    uint32_t top=native_word(r,0x800d1c80),cursor=native_word(r,0x800d1c70),pass=native_word(r,base+0x6788);
    f.output_bytes=pass?128:1280;f.matrix_bytes=pass?0:640;f.output=top-f.output_bytes;f.matrix=f.output-f.matrix_bytes;
    if((top&7)||!native_scene_span(cursor,4)||f.matrix<cursor||
       !native_particle_draw_output(f.guard,f.output,f.output_bytes)||
       (f.matrix_bytes&&!native_particle_draw_output(f.guard,f.matrix,f.matrix_bytes))||
       !native_particle_draw_output(f.guard,f.particles,440)||
       native_camera_overlap(f.output,f.output_bytes,node+24,4)||native_camera_overlap(f.output,f.output_bytes,f.globals,16)||
       native_camera_overlap(f.output,f.output_bytes,0x800a2c70,4)||native_camera_overlap(f.matrix,f.matrix_bytes,node+24,4)||
       native_camera_overlap(f.matrix,f.matrix_bytes,f.globals,16)||native_camera_overlap(f.matrix,f.matrix_bytes,0x800a2c70,4)||
       native_camera_overlap(f.particles,440,f.output,f.output_bytes)||native_camera_overlap(f.particles,440,f.matrix,f.matrix_bytes)||
       native_camera_overlap(f.particles,440,f.globals,16)||native_camera_overlap(f.particles,440,node,28)||
       native_camera_overlap(f.particles,440,0x800a2c70,4)||
       !native_particle_frame_read(f,node,24)||!native_particle_frame_read(f,actor,60)||
       !native_particle_frame_read(f,model,48)||!native_particle_frame_read(f,descriptor,28)||!native_particle_frame_read(f,info,12)||
       !native_particle_frame_read(f,base+0x6000,0x780))return false;
    uint32_t parameter=native_word(r,node+20),camera=native_word(r,0x800961E8),depth=native_word(r,0x80127708);
    if(depth==0||depth>=32||!native_particle_frame_read(f,0x80126668+64*(depth-1),128))return false;
    NativeParticleEmitterInput emitter={};emitter.species=(int16_t)native_frontend_signed(r,actor+26);
    emitter.clip=(int16_t)native_frontend_signed(r,actor+64);emitter.frame=(int16_t)(native_word(r,actor+72)>>16);
    if(!native_particle_frame_read(f,actor+60,16))return false;
    emitter.dirty=native_frontend_signed(r,info+6)!=0;emitter.pass=pass;emitter.seed=native_word(r,0x800a2c70);
    std::memcpy(emitter.actor_scale,r+((actor+48)&0x7fffff),12);
    std::memcpy(emitter.initial_scale,r+((base+0x6188)&0x7fffff),12);
    std::memcpy(emitter.spawn_scale,r+((base+0x62e8)&0x7fffff),12);
    std::memcpy(&emitter.cycle_start,r+((base+0x611c)&0x7fffff),4);
    native_particle_origin(r,0x80126668+64*(depth-1),emitter.parent);native_particle_origin(r,0x80126668+64*depth,emitter.origin);
    for(unsigned i=0;i<10;i++)native_particle_load(r,f.particles+44*i,emitter.particle[i]);
    if(emitter.dirty&&(emitter.species==109||emitter.species==110)){
        if((int32_t)pass<0)return false;
        if(pass<18){
            int index=native_frontend_signed(r,base+0x60f8+2*pass);uint32_t row=base+0x6020+12*index;
            if(!native_particle_frame_read(f,row,12))return false;
            for(unsigned i=0;i<6;i++)emitter.event[i]=(int16_t)native_frontend_signed(r,row+2*i);
        }
    }
    NativeParticleEmitterOutput emitted;
    if(!native_particle_emit(&emitter,&emitted))return false;
    NativeParticleDrawOutput draws[10];unsigned count=0,updates=0;uint32_t end=f.output,matrix=f.output;
    if(!pass){
        if(!native_particle_frame_read(f,camera+0x64,64)||!native_particle_frame_read(f,parameter,8))return false;
        NativeParticleDrawInput draw={};draw.species=emitter.species;draw.alpha=r[((actor+29)&0x7fffff)^3];
        draw.update=native_frontend_signed(r,info+6)==1;
        std::memcpy(draw.actor_scale,emitter.actor_scale,12);std::memcpy(draw.origin,emitter.origin,12);
        std::memcpy(draw.camera,r+((camera+0x64)&0x7fffff),64);
        std::memcpy(&draw.matrix_scale,r+((base+0x640c)&0x7fffff),4);
        std::memcpy(draw.expansion,r+((base+0x6640)&0x7fffff),16);
        std::memcpy(&draw.damping,r+((base+0x6650)&0x7fffff),4);std::memcpy(draw.cycle,r+((base+0x611c)&0x7fffff),48);
        draw.setup=native_word(r,parameter);draw.geometry=native_word(r,parameter+4);
        if(draw.species==92){
            uint32_t current=native_word(r,0x80096200),d=0;bool special=false;
            if(current){
                if(!native_particle_frame_read(f,current,48)||!native_model_effect_descriptor(r,native_word(r,current+44),&d)||
                   !native_particle_frame_read(f,d,4))return false;
                special=(r[((d+2)&0x7fffff)^3]&128)!=0;
            }
            draw.palette[0]=native_word(r,base+(special?0x619c:0x6194));draw.palette[1]=native_word(r,base+(special?0x61a0:0x6198));
        }
        for(unsigned i=0;i<10;i++)if(emitted.particle[i].active==1){
            draw.particle=emitted.particle[i];uint32_t sample=parameter+8+4*(draw.particle.age/2);
            if(!native_particle_frame_read(f,sample,4))return false;
            draw.texture=native_word(r,sample);draw.matrix=matrix-64;
            if(!native_particle_draw(&draw,&draws[count]))return false;
            emitted.particle[i]=draws[count].particle;updates+=draws[count].updated;matrix-=64;end+=draws[count].plan.count*8;count++;
        }
    }
    if(end+8>f.output+f.output_bytes)return false;
    /* All validation has finished. No generated producer or foreign service
     * can interleave with this publication. */
    uint32_t out=f.output;
    for(unsigned n=0;n<count;n++){
        for(unsigned i=0;i<16;i++)native_write(r,f.output-64*(n+1)+4*i,draws[n].matrix[i]);
        for(unsigned i=0;i<draws[n].plan.count;i++){
            native_write(r,out,draws[n].plan.command[i].first);native_write(r,out+4,draws[n].plan.command[i].second);out+=8;
        }
    }
    native_write(r,out,0xdf000000);native_write(r,out+4,0);
    for(unsigned i=0;i<10;i++)native_particle_store(r,f.particles+44*i,emitted.particle[i]);
    native_write(r,0x800a2c70,emitted.seed);native_write(r,0x800d1c80,matrix);native_write(r,node+24,f.output);
    native_write(r,base+0x6780,f.particles);native_write(r,base+0x6784,native_word(r,base+0x6784)+updates);
    native_write(r,base+0x6788,pass+1);native_write(r,base+0x678c,info);
    c->r2=(int32_t)(base+0x6788);++native_particle_frame_calls;return true;
}
