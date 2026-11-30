/* Included in psr_gfx.c: native indexed poses, streamed triangles, and the
 * scene's real camera, scissor and lights. PNB1/PNB2 remain readable. */
#include "../native_battle.h"
static NativePose native_battle_pose;
static float native_battle_lights[NATIVE_DRAW_MAX_BONES][8][3];
static NativeDrawReflection native_battle_reflections[NATIVE_DRAW_MAX_BONES];
static bool native_battle_submit_model_batches(const Ps2NativeDrawModel *model,const Ps2NativePacket *p,
                                      const float (*shared)[3][4],const NativeExpressionState *expression,unsigned first_batch,unsigned batch_count,bool source_material) {
    if(!model||!p||!model->mesh||!model->animation||(!model->surface&&!model->actor)||!model->normals)return false;
    const NativeMesh *mesh=model->mesh;const NativeAnimation *animation=model->animation;
    if(mesh->header&&(mesh->header->reserved[0]&(NATIVE_MESH_LIVE_MATERIAL|NATIVE_MESH_LIVE_TEXTURE))&&(!source_material||!model->source))return false;
    bool live_texture=mesh->header&&(mesh->header->reserved[0]&NATIVE_MESH_LIVE_TEXTURE);
    const NativeSurface *surface=model->surface;
    unsigned bones=model->binding.bones,vertices=model->binding.vertices;
    if(!mesh->header||!animation->header||!bones||bones>NATIVE_DRAW_MAX_BONES||
       !vertices||vertices>NATIVE_DRAW_MAX_VERTICES||mesh->header->vertices!=vertices||
       animation->header->vertices!=vertices||animation->header->bones!=bones||p->clip>=animation->header->clips||
       p->texture>=mesh->header->textures||!isfinite(p->frame)||p->frame<0||
       p->frame>=animation->clips[p->clip].frames||s.nlights>7)return false;
    if(model->actor&&!shared)return false;
    if(!model->actor&&(!surface->header||surface->header->vertices!=vertices||surface->header->batches!=mesh->header->batches))return false;
    if(mesh->header->batches>4096)return false;
    if(first_batch>mesh->header->batches||batch_count>mesh->header->batches-first_batch)return false;
    unsigned end_batch=first_batch+batch_count;
    static unsigned batch_textures[4096];
    bool used[NATIVE_DRAW_MAX_BONES]={false};
    for(unsigned batch=first_batch;batch<end_batch;batch++) {
        const NativeBatch *b=&mesh->batches[batch];
        unsigned texture;
        if(model->actor) {if(!native_expression_texture(&model->actor->expressions,mesh,batch,expression,&texture))return false;}
        else texture=surface->animated[batch]?p->texture:b->texture;
        if(b->flags||texture>=mesh->header->textures||b->first>vertices||b->count>vertices-b->first||b->count%3)return false;
        for(unsigned i=b->first;i<b->first+b->count;i++){if(animation->skin[i].bone>=bones)return false;used[animation->skin[i].bone]=true;}
        batch_textures[batch]=texture;
    }
    if(!shared&&!native_animation_evaluate(animation,p->clip,p->frame,&native_battle_pose))return false;
    static unsigned logged;
    if(logged++<4)psr_log("native battle GPU: model=%lu bones=%u vertices=%u actor=%08lX clip=%lu frame=%.0f eye=%lu lights=%u camera=%u shared_pose=%u pose_evals=%u",
        (unsigned long)model->binding.model,bones,vertices,(unsigned long)p->actor,(unsigned long)p->clip,p->frame,
        (unsigned long)p->texture,s.nlights,s.d.camera,shared!=NULL,shared?0u:1u);
    PsrDrawState saved=s.d;
    Ps2NativeTextureSelection saved_texture=ps2_native_texture_selection;
    bool reflection=source_material&&(saved.geometry&0x60000u)==0x60000u;
    if(reflection){
        if(!shared)return false;
        for(unsigned bone=0;bone<bones;bone++)if(used[bone]&&
            !native_draw_reflection_basis(shared[bone],s.lookat,s.lookat_set,&native_battle_reflections[bone]))return false;
    }
    if(!source_material){
        s.d.geometry=0x20001u|(saved.geometry&0x10000u);
        s.d.combine_h=0x0011fe04u;s.d.combine_l=0xfffff3f8u;s.d.primitive=0xffffffff;
        s.d.other_l=0x0c192078;s.d.other_h=(s.d.other_h&~((3u<<20)|(3u<<12)))|(1u<<20)|(2u<<12);
        s.d.texture=true;
    }
    /* Source-bound submissions inherit the actual material selected for this
     * draw, including actor tint, alpha, blending and effects. Its decoded
     * texture bank supplies tile zero; positions already use world matrices. */
    if(!live_texture)s.d.tile=0;
    s.d.xform=0;
    float (*lights)[8][3]=native_battle_lights;
    for(unsigned bone=0;bone<bones;bone++)if(used[bone])for(unsigned l=0;l<s.nlights;l++) {
        float len=0;
        for(unsigned axis=0;axis<3;axis++) {
            float value=0;
            if(shared)for(unsigned row=0;row<3;row++)value+=s.directions[l][row]*shared[bone][row][axis];
            else for(unsigned row=0;row<3;row++)for(unsigned k=0;k<3;k++)
                value+=s.directions[l][row]*native_battle_pose.draw[bone][k][axis]*p->root[k*4+row]*p->root_scale;
            lights[bone][l][axis]=value;len+=value*value;
        }
        float inverse_len=len>1e-12f?1.f/sqrtf(len):0;
        for(unsigned j=0;j<3;j++)lights[bone][l][j]*=inverse_len;
    }
    for(unsigned batch=first_batch;batch<end_batch;batch++) {
        const NativeBatch *b=&mesh->batches[batch];
        unsigned texture=batch_textures[batch];
        if(model->actor)s.d.geometry=model->actor->geometry[batch]|(saved.geometry&(source_material?0x50000u:0x10000u));
        const NativeTexture *t=&mesh->textures[texture];
        /* Live texture keeps the TMEM, tile descriptors and tile chosen by the
         * original material commands, including scrolled tile sizes. */
        if(reflection||live_texture)ps2_native_texture_selection=(Ps2NativeTextureSelection){0};
        else{
            s.d.tiles[0]=(PsrTile){.fmt=0,.size=3,.cms=2,.cmt=2,.lrs=(t->width-1)*4,.lrt=(t->height-1)*4};
            ps2_native_texture_selection=(Ps2NativeTextureSelection){model,texture};
        }
        for(unsigned first=b->first;first<b->first+b->count;first+=3) {
            PsrVertex triangle[3]={0};
            for(unsigned corner=0;corner<3;corner++) {
                unsigned i=first+corner,bone=animation->skin[i].bone;PsrVertex *v=&triangle[corner];
                const float *local=animation->skin[i].position;
                float posed[3],world[4]={0,0,0,1};
                if(shared)for(unsigned j=0;j<3;j++) {
                    const float *m=shared[bone][j];world[j]=m[0]*local[0]+m[1]*local[1]+m[2]*local[2]+m[3];
                } else {
                    for(unsigned j=0;j<3;j++) {
                        const float *m=native_battle_pose.draw[bone][j];
                        posed[j]=(m[0]*local[0]+m[1]*local[1]+m[2]*local[2]+m[3])*p->root_scale;
                    }
                    for(unsigned j=0;j<3;j++){world[j]=p->root[12+j];for(unsigned k=0;k<3;k++)world[j]+=posed[k]*p->root[k*4+j];}
                }
                for(unsigned j=0;j<4;j++){v->p[j]=0;for(unsigned k=0;k<4;k++)v->p[j]+=world[k]*s.projection[k*4+j];}
                for(unsigned j=0;j<3;j++)v->color[j]=s.lights[s.nlights][j];
                for(unsigned l=0;l<s.nlights;l++) {
                    float dot=0;for(unsigned j=0;j<3;j++)dot+=model->normals[i][j]*lights[bone][l][j];
                    if(dot>0)for(unsigned j=0;j<3;j++)v->color[j]+=dot*s.lights[l][j];
                }
                for(unsigned j=0;j<3;j++)v->color[j]=clampf(v->color[j],0,1);
                v->color[3]=1;v->xform=0;
                /* Unlit batches: the vertex RGBA, with rgba()'s arithmetic on the source byte. */
                if(!(s.d.geometry&0x20000u))for(unsigned j=0;j<4;j++)
                    v->color[j]=(float)(unsigned)lrintf(mesh->vertices[i].color[j]*255.f)*inv255;
                if(s.d.geometry&0x10000u)v->color[3]=clampf(fabsf(v->p[3])>1e-6f?v->p[2]/v->p[3]*s.fog_mult+s.fog_offset:255,0,255)/255.f;
                if(live_texture){v->uv[0]=mesh->vertices[i].uv[0]*s.texscale[0];v->uv[1]=mesh->vertices[i].uv[1]*s.texscale[1];}
                else{v->uv[0]=mesh->vertices[i].uv[0]*t->width-.5f;v->uv[1]=mesh->vertices[i].uv[1]*t->height-.5f;}
                if(reflection&&!(s.d.geometry&0x20000u)){
                    /* vertex_impl generates coordinates only when lit: unlit batches keep
                     * the source S/T, rebuilt exactly from either mesh encoding. */
                    for(unsigned k=0;k<2;k++){
                        float st=live_texture?mesh->vertices[i].uv[k]:(mesh->vertices[i].uv[k]*(k?t->height:t->width)-.5f)/(65535.f/65536.f);
                        v->uv[k]=(int16_t)lrintf(st*32.f)*0.03125f*s.texscale[k];
                    }
                }else if(reflection){
                    float normal[3];
                    if(!native_draw_resource_normal(model->normals[i],normal)||
                       !native_draw_reflection_uv(&native_battle_reflections[bone],normal,s.texscale,v->uv)){
                        ps2_native_texture_selection=saved_texture;s.d=saved;return false;
                    }
                }
            }
            ++stats->triangles;draw(triangle,false,NULL,false);
        }
    }
    ps2_native_texture_selection=saved_texture;s.d=saved;return true;
}
static bool native_battle_submit_model_ex(const Ps2NativeDrawModel *model,const Ps2NativePacket *p,
    const float (*shared)[3][4],const NativeExpressionState *expression) {
    return model&&model->mesh&&model->mesh->header&&native_battle_submit_model_batches(model,p,shared,expression,0,model->mesh->header->batches,false);
}
static bool native_battle_submit_model(const Ps2NativeDrawModel *model,const Ps2NativePacket *p,const float (*shared)[3][4]) {
    if(model&&model->actor)return false;
    return native_battle_submit_model_ex(model,p,shared,NULL);
}
bool psr_native_actor_submit(const Ps2NativeDrawModel *model,unsigned clip,unsigned frame,
    const NativeExpressionState *expression,const float (*world)[3][4]) {
    if(!model||!model->actor||!world||((uintptr_t)world&3)||
       ps2_native_battle_draw_model(model->binding.model,model->binding.generation)!=model||
       clip>=model->animation->header->clips||frame>=model->animation->clips[clip].frames)return false;
    for(unsigned b=0;b<model->binding.bones;b++)for(unsigned r=0;r<3;r++)for(unsigned c=0;c<4;c++)
        if(!isfinite(world[b][r][c])||fabsf(world[b][r][c])>1e6f)return false;
    Ps2NativePacket packet={.clip=clip,.frame=(float)frame};
    return native_battle_submit_model_ex(model,&packet,world,expression);
}
/* Console counters: native source draws submitted, rejected, and those using live texture state. */
unsigned long long psr_native_source_counts[3];
static bool psr_native_source_submit(uint32_t address,unsigned draw_index) {
    if(!range(address,sizeof(NativeActorDrawHeader)))return false;NativeActorDrawHeader h;memcpy(&h,ram+address,sizeof(h));
    const Ps2NativeDrawModel *model=ps2_native_battle_draw_model(h.model,h.generation);NativeActorDrawView view;
    if(!model||!model->source||draw_index>=model->source->header->draws||!range(address,h.bytes)||
       !native_actor_draw_packet_view(ram+address,h.bytes,&model->binding,&view)||h.stamp.clip>=model->animation->header->clips||
       h.stamp.frame>=model->animation->clips[h.stamp.clip].frames||
       (h.stamp.expression.program!=NATIVE_EXPRESSION_NONE&&h.stamp.expression.program>=model->actor->expressions.header->programs))return false;
    const NativeSourceDraw *d=&model->source->draws[draw_index];unsigned first=0,count=0;
    while(first<model->mesh->header->batches&&model->mesh->batches[first].first<d->first)first++;
    unsigned next=d->first;
    while(first+count<model->mesh->header->batches&&next<d->first+d->vertices) {
        const NativeBatch *b=&model->mesh->batches[first+count];if(b->first!=next||b->count>d->first+d->vertices-next)return false;
        next+=b->count;count++;
    }
    if(next!=d->first+d->vertices)return false;
    Ps2NativePacket p={.clip=h.stamp.clip,.frame=(float)h.stamp.frame};
    if(d->vertices&&!native_battle_submit_model_batches(model,&p,view.world,&h.stamp.expression,first,count,true))return false;
    s.d.geometry=(s.d.geometry&d->geometry_and)|d->geometry_or;
    if(model->mesh->header->reserved[0]&NATIVE_MESH_LIVE_TEXTURE)++psr_native_source_counts[2];
    return true;
}
void psr_native_source_draw(uint32_t address,unsigned draw_index) {
    ++psr_native_source_counts[psr_native_source_submit(address,draw_index)?0:1];
}
void psr_native_battle_draw(uint32_t address) {
    if(!range(address,4))return;
    uint32_t magic;memcpy(&magic,ram+address,4);
    if(magic==NATIVE_ACTOR_DRAW_MAGIC) {
        if(!range(address,sizeof(NativeActorDrawHeader)))return;
        NativeActorDrawHeader h;memcpy(&h,ram+address,sizeof(h));
        const Ps2NativeDrawModel *model=ps2_native_battle_draw_model(h.model,h.generation);
        NativeActorDrawView view;
        if(!model||!model->actor||!range(address,h.bytes)||
           !native_actor_draw_packet_view(ram+address,h.bytes,&model->binding,&view))return;
        psr_native_actor_submit(model,h.stamp.clip,h.stamp.frame,&h.stamp.expression,view.world);return;
    }
    Ps2NativePacket p={0};const float (*shared)[3][4]=NULL;
    const Ps2NativeDrawModel *model;
    if(magic==NATIVE_DRAW_MAGIC) {
        if(!range(address,sizeof(NativeDrawHeader)))return;
        NativeDrawHeader h;memcpy(&h,ram+address,sizeof(h));
        model=ps2_native_battle_draw_model(h.model,h.generation);
        NativeDrawView view;
        if(!model||!range(address,h.bytes)||!native_draw_packet_view(ram+address,h.bytes,&model->binding,&view))return;
        p.magic=magic;p.actor=h.actor;p.clip=h.clip;p.texture=h.texture;p.frame=h.frame;shared=view.world;
    } else {
        model=ps2_native_battle_draw_model(1,0);
        if(!model||!range(address,sizeof(p)))return;
        memcpy(&p,ram+address,sizeof(p));
        if(p.magic!=PS2_NATIVE_PACKET&&p.magic!=PS2_NATIVE_SHARED_PACKET)return;
        for(unsigned j=0;j<16;j++)if(!isfinite(p.root[j]))return;
        if(p.root_scale!=6553.f/65536.f)return;
        if(p.magic==PS2_NATIVE_SHARED_PACKET) {
            if(model->binding.bones!=30||!range(address,sizeof(Ps2NativePosePacket)))return;
            const Ps2NativePosePacket *old=(const Ps2NativePosePacket*)(ram+address);
            if(old->bytes!=sizeof(*old)||old->bone_mask!=PS2_NATIVE_ALL_BONES)return;
            for(unsigned b=0;b<30;b++)for(unsigned r=0;r<3;r++)for(unsigned c=0;c<4;c++)
                if(!isfinite(old->world[b][r][c]))return;
            shared=old->world;
        }
    }
    native_battle_submit_model(model,&p,shared);
}
