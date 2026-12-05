/* View/light storage remains an interoperability boundary. Every admitted
 * light, ambient, restore and fog calculation is a typed C operation. */
static bool native_lighting_enabled=true;
static uint64_t native_lighting_calls[4],native_lighting_fallbacks;
static bool native_lighting_node(uint8_t *r,recomp_context *c,unsigned kind){
    uint32_t node=(uint32_t)c->r4,view=native_word(r,0x800961F0);
    if(!native_scene_span(view,40))return false;
    if(kind==3){
        if(!native_render_area(r,node,32)||!native_render_area(r,view,36)||native_camera_overlap(node,32,view,36))return false;
        NativeRenderPlan plan;uint32_t color=native_word(r,node+28);
        if(!native_lighting_fog((int16_t)native_frontend_signed(r,node+24),(int16_t)native_frontend_signed(r,node+26),color,&plan)||!native_render_room(r,plan.count*8))return false;
        r[((view+29)&0x7fffff)^3]=1;native_write(r,view+32,color);native_render_publish(r,&plan);
    }else{
        unsigned count=r[((view+28)&0x7fffff)^3],saved=r[((view+30)&0x7fffff)^3],points=r[((view+31)&0x7fffff)^3];
        if(count>127||saved>127||points>127)return false;
        if(kind==0&&count>=7){++native_lighting_calls[kind];return true;}
        if(kind==2&&count==saved){++native_lighting_calls[kind];return true;}
        uint32_t buffer=native_word(r,view+36);NativeLighting state={};NativeLightingResult result;
        if(!native_render_area(r,view,40)||!native_render_area(r,buffer,120)||native_camera_overlap(view,40,buffer,120))return false;
        state.count=count;state.saved=saved;state.points=points;state.resource=buffer;
        for(unsigned i=0;i<8;i++)state.ambient[i]=r[((buffer+i)&0x7fffff)^3];
        for(unsigned i=0;i<7;i++)for(unsigned j=0;j<16;j++)state.lights[i][j]=r[((buffer+8+16*i+j)&0x7fffff)^3];
        if(kind!=2&&(!native_render_area(r,node,kind==0?44:28)||native_camera_overlap(node,kind==0?44:28,view,40)||native_camera_overlap(node,kind==0?44:28,buffer,120)))return false;
        if(kind==0){
            NativeLightInput input={};input.color=native_word(r,node+24);input.point=r[((node+43)&0x7fffff)^3]!=0;
            input.submit=(r[((node+2)&0x7fffff)^3]&1)!=0;
            input.elevation=(uint16_t)native_frontend_half(r,node+28);input.azimuth=(uint16_t)native_frontend_half(r,node+30);
            for(unsigned i=0;i<3;i++){input.position[i]=(int16_t)native_frontend_signed(r,node+32+2*i);input.attenuation[i]=r[((node+40+i)&0x7fffff)^3];}
            if(!native_lighting_add(&state,&input,(const float*)(r+0x87e50),(const float*)(r+0x88e50),&result))return false;
        }else if(kind==1){
            uint8_t rgb[3];for(unsigned i=0;i<3;i++)rgb[i]=r[((node+24+i)&0x7fffff)^3];
            if(!native_lighting_ambient(&state,rgb,&result))return false;
        }else if(!native_lighting_restore(&state,&result))return false;
        if(!native_render_room(r,result.plan.count*8))return false;
        for(unsigned i=0;i<8;i++)r[((buffer+i)&0x7fffff)^3]=result.state.ambient[i];
        for(unsigned i=0;i<7;i++)for(unsigned j=0;j<16;j++)r[((buffer+8+16*i+j)&0x7fffff)^3]=result.state.lights[i][j];
        r[((view+28)&0x7fffff)^3]=(uint8_t)result.state.count;r[((view+30)&0x7fffff)^3]=(uint8_t)result.state.saved;
        r[((view+31)&0x7fffff)^3]=(uint8_t)result.state.points;native_render_publish(r,&result.plan);
    }
    ++native_lighting_calls[kind];return true;
}
