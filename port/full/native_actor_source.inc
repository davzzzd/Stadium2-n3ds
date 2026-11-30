/* Source-bound scene adapter. Included after actor_expression in native_battle.c. */
typedef struct {const NativeSource *source;uint32_t module,generation;} SourceCache;
/* Verified clip identity per model. A hit re-checks one sixteenth of the clip
 * against hashes taken at full verification, so any change is caught within
 * 16 admissions and then the full search runs again. The clip index only
 * selects the frame range: the drawn pose comes from the captured traversal. */
enum {CLIP_SLICES=16};
typedef struct {const NativeSource *source;uint32_t generation,animation,base,head[7],slice[CLIP_SLICES];unsigned clip,next;} ClipCache;
static ClipCache clip_cache[PS2_NATIVE_MODELS];
static uint32_t clip_slice_hash(const uint8_t *r,uint32_t base,unsigned bytes,unsigned k) {
    unsigned words=bytes/4,from=words*k/CLIP_SLICES,to=words*(k+1)/CLIP_SLICES;uint32_t h=2166136261u;
    for(unsigned i=from;i<to;i++)h=(h^word(r,base+4*i))*16777619u;
    return h;
}
static SourceCache source_cache[PS2_NATIVE_MODELS];
void ps2_native_source_invalidate(uint32_t module,unsigned bytes) {
    for(unsigned i=0;i<PS2_NATIVE_MODELS;i++)if(source_cache[i].source) {
        uint32_t base=source_cache[i].module;
        if(!bytes||((uint64_t)module< (uint64_t)base+source_cache[i].source->header->body&&
                   (uint64_t)base<(uint64_t)module+bytes))source_cache[i]=(SourceCache){0};
    }
}
const Ps2NativeDrawModel *ps2_native_battle_register_source(uint32_t id,const NativeActor *actor,const NativeSource *source) {
    if(!source||!source->header)return NULL;NativeSource checked;
    if(!native_source_view(source->header,source->header->bytes,actor,&checked))return NULL;
    const Ps2NativeDrawModel *m=ps2_native_battle_register_actor(id,actor);
    if(m)((Ps2NativeDrawModel*)m)->source=source;return m;
}
static bool source_model(const uint8_t *r,uint32_t module,const Ps2NativeDrawModel *model) {
    unsigned slot=(unsigned)(model-draw_models);const NativeSource *s=model->source;
    if(source_cache[slot].source==s&&source_cache[slot].module==module&&source_cache[slot].generation==model->binding.generation)return true;
    if(!span(module,s->header->body)||!native_source_model(s,r+(module&0x7fffff),s->header->body,module))return false;
    source_cache[slot]=(SourceCache){s,module,model->binding.generation};return true;
}
/* Visited nodes: open-addressed set stamped per scan, so no per-call clearing. */
static uint32_t scan_seen_node[2048],scan_seen_mark[2048],scan_mark;
static bool scan_visit(uint32_t node) {
    for(uint32_t i=((node>>2)*2654435761u)>>21;;i=(i+1)&2047) {
        if(scan_seen_mark[i]!=scan_mark){scan_seen_mark[i]=scan_mark;scan_seen_node[i]=node;return true;}
        if(scan_seen_node[i]==node)return false;
    }
}
typedef struct {int last[256];unsigned nodes,bones,draws,materials,scales,forwards,row;int material;bool visibility;
    uint16_t forward[NATIVE_SOURCE_MAX_DRAWS];} SourceScan;
static bool source_scan(const uint8_t *r,uint32_t node,uint32_t module,int parent,unsigned depth,Ps2NativeActorCapture *capture,SourceScan *scan) {
    const NativeSource *s=capture->model->source;const NativeActor *a=capture->model->actor;
    if(depth>=32||!span(node,24)||node<module+s->header->body||node-module>s->header->body+0x20000||
       scan->nodes>=1024)return false;
    /* Visibility callbacks may leave a leaf effect node (0xF) disabled. */
    if(byte(r,node+1)!=0x11&&!(byte(r,node+1)==0x10&&scan->visibility&&byte(r,node)==0xf&&!word(r,node+12)))return false;
    unsigned ordinal=scan->nodes;bool v3=s->header->version==3;
    uint32_t want_type=0,want_flags=0,want_callback=0,want_param=0;
    /* Rows are sorted by preorder node and nodes are visited in that order. */
    if(scan->row<s->header->reserved[0]) {
        if(v3&&s->bindings[scan->row].node==ordinal){const NativeSourceBinding *b=&s->bindings[scan->row++];
            want_type=b->type;want_flags=b->flags;want_callback=b->callback;want_param=b->param?module+(b->param-0x8ff00000u):0;}
        else if(!v3&&s->initializers[scan->row].node==ordinal){
            want_type=s->initializers[scan->row].type;want_callback=s->initializers[scan->row].callback;scan->row++;}
    }
    uint32_t callback=word(r,node+16);
    if(want_type&&byte(r,node)!=want_type)return false;
    /* v3 binds the flag byte of every node; earlier versions only reject it on draws. */
    if(v3&&byte(r,node+2)!=want_flags)return false;
    if(want_callback) {
        /* Shared-fragment thunks must jump to the exact admitted body. The
         * loaded overlay mapping remains an explicit compatibility input. */
        static const uint32_t thunks[][2]={{0x80,0x5f80},{0x30,0x39cc},{0x40,0x3a74},{0x38,0x5ac0},{0x70,0x5524},
            {0x68,0x5f38},{0x48,0x5db4},{0x50,0x3b78},{0x140,0x33dc},{0x58,0x3c30},{0x60,0x3cc0},{0x88,0x3dac},{0x78,0x3680}};
        uint32_t base=word(r,0x800cc630),offset=want_callback-0x81000000u,target=0;
        for(unsigned i=0;i<sizeof thunks/sizeof*thunks;i++)if(thunks[i][0]==offset)target=thunks[i][1];
        if(!target||!span(base,0x5f88)||word(r,base+8)!=0x46524147||word(r,base+12)!=0x4d454e54||
           callback!=base+offset||word(r,base+offset)!=(0x08000000u|(((base+target)&0x0fffffffu)>>2))||
           word(r,base+offset+4))return false;
        /* 81003DAC keeps its material's expression channel in the parameter (phase 0). */
        uint32_t param=want_callback!=0x81000088u?want_param:
            scan->materials<s->header->materials?(uint32_t)s->materials[scan->materials].channel:UINT32_MAX;
        if(word(r,node+20)!=param||(want_callback==0x81000088u&&byte(r,node)!=0x1a))return false;
    } else if(callback)return false;
    if(!scan_visit(node))return false;
    scan->nodes++;unsigned type=byte(r,node);uint32_t handler;
    switch(type){case 0:handler=0x8003a2c8;break;case 0xe:handler=0x8003b350;break;case 0xf:handler=0x8003c390;break;
    case 0x13:handler=0x8003b600;break;case 0x14:handler=0x8003b6d8;break;case 0x15:handler=0x8003bc48;break;
    case 0x19:handler=0x8003c080;break;case 0x1a:handler=0x8003c10c;break;
    /* Light (op 0x14) and lighting-state (op 0x29) nodes; live light commands. */
    case 0xb:if(!v3||!span(node,44))return false;handler=0x8003ada4;break;
    case 0x1d:if(!v3||!span(node,24))return false;handler=0x8003b218;break;
    /* List-less billboard anchor (op 0x21); its callback is bound like any other. */
    case 0x18:if(!v3||!span(node,44)||word(r,node+24))return false;handler=0x8003bf9c;break;case 0x1b:handler=0x8003c344;break;default:return false;}
    if(word(r,0x80094924+4*type)!=handler)return false;
    if(type==0x13){if(scan->scales++||!span(node,36))return false;
        for(unsigned i=0;i<3;i++){float value,expected=(int32_t)word(r,module+s->header->scale+4+4*i)/65536.f;
            memcpy(&value,r+((node+24+4*i)&0x7fffff),4);if(value!=expected)return false;}}
    if(type==0x14){unsigned bone=scan->bones;if(bone>=a->header->bones||!span(node,52))return false;
        const NativeActorBone *b=&a->bones[bone];
        if(b->parent!=parent||b->id!=byte(r,node+48)||b->mode!=byte(r,node+49)||(b->channel<0?255:b->channel)!=(int)half(r,node+50))return false;
        capture->nodes[bone]=node;scan->last[b->id]=(int)bone;scan->bones++;parent=(int)bone;}
    if(type==0x1a){if(scan->materials>=s->header->materials||!span(node,40))return false;
        const NativeSourceMaterial *m=&s->materials[scan->materials];
        /* An expression-selected material (81003DAC) holds channel -1 and any
         * texture index after its first draw; the texture itself stays live. */
        bool selected=want_callback==0x81000088u&&m->channel>=0;
        int channel=(int16_t)half(r,node+32),texture=(int16_t)half(r,node+28);
        if(byte(r,node+34)!=m->kind||(selected?channel!=m->channel&&channel!=-1:channel!=m->channel)||
           (selected?texture<-1||texture>=256:texture!=m->texture)||
           (int16_t)half(r,node+30)!=m->palette||word(r,node+24)!=(m->setup?module+m->setup:0)||word(r,node+36)!=m->rgba)return false;
        scan->material=(int)scan->materials++;}
    /* A v3 list-less 0x19 node only carries its bound callback. */
    if((type==0x15||type==0x19)&&!(v3&&type==0x19&&span(node,32)&&!word(r,node+24))){
        if(!span(node,32)||scan->draws>=s->header->draws)return false;
        const NativeSourceDraw *d=&s->draws[scan->draws++];
        if(type!=d->type||word(r,node+24)!=module+d->dl||byte(r,node+3)!=d->layer||(!v3&&byte(r,node+2))||scan->material!=(int)d->material)return false;
        if(type==0x19){if(parent!=(int)d->bone)return false;}
        else if((int16_t)half(r,node+28)!=d->name)return false;
        else if(scan->last[d->name]!=(int)d->bone) {
            /* A joint named before its visit is read from the table filled by
             * the root's phase-6 pass; its owner is checked after the scan. */
            if(!(v3&&(s->header->reserved[2]&2))||scan->last[d->name]!=-1||scan->forwards>=NATIVE_SOURCE_MAX_DRAWS)return false;
            scan->forward[scan->forwards++]=(uint16_t)(scan->draws-1);
        }}
    uint32_t first=word(r,node+12),child=first;
    if(first)do{if(!source_scan(r,child,module,parent,depth+1,capture,scan))return false;child=word(r,child+8);}while(child!=first);
    return true;
}
bool ps2_native_source_capture_begin(const uint8_t *r,uint32_t node,Ps2NativeActorCapture *out) {
    /* Install background reads finished since the last frame. A host that
     * calls ps2_native_residency_frame once per retrace takes this off every
     * scene node (the poll scans the 282-record catalogue: 13-18 % of the
     * console's game thread went to this wrapper with every adapter off). */
    if(!residency_frame_driven)residency_poll();
    if(!ready||!r||!out||!span(node,0x168)||byte(r,node)!=0x16||!(byte(r,node+1)&1)||word(r,node+16)||
       word(r,0x8009491c)!=node||!word(r,0x800949a0)||(word(r,0x801261a4)&2)||!byte(r,0x801261b1)||
       byte(r,node+2)&0x9e)return false;
    unsigned depth=word(r,0x80126008);if(!depth||depth>=32)return false;
    uint32_t root=word(r,node+12);if(!span(root,48)||byte(r,root)!=0xe||word(r,root+8)!=root||half(r,root+40)>1)return false;
    uint32_t module=word(r,root+44);if(!span(module,64)||word(r,module+8)!=0x46524147||word(r,module+12)!=0x4d454e54)return false;
    const Ps2NativeDrawModel *model=NULL;
    for(unsigned i=0;i<draw_models_count;i++)if(draw_models[i].source){const NativeSourceHeader *h=draw_models[i].source->header;
        if(word(r,module+20)==h->body&&span(module,h->body)&&half(r,module+h->root)==h->record){model=&draw_models[i];break;}}
    if(!model||!source_model(r,module,model))return false;
    const NativeSource *s=model->source;
    if(s->header->version==3&&!span(module,s->header->body+(s->header->reserved[2]>>8)))return false;
    if(half(r,root+40)!=(s->header->version==3&&(s->header->reserved[2]&2)?1u:0u))return false;
    if(word(r,module+s->header->cache)!=root||word(r,module+s->header->root+20)!=module||
       word(r,root+24)!=word(r,module+s->header->resource+8)||word(r,root+28)!=word(r,module+s->header->resource+12)||
       word(r,root+32)!=word(r,module+s->header->resource+16)||byte(r,root+36)!=half(r,module+s->header->resource+2)||
       byte(r,root+37)!=half(r,module+s->header->resource+4)||half(r,root+38)!=half(r,module+s->header->resource+6))return false;
    uint32_t animation=word(r,node+0x44);int frame=(int16_t)(word(r,node+0x48)>>16);if(!span(animation,28)||frame<0)return false;
    unsigned clip=s->header->clips;ClipCache *cc=&clip_cache[model-draw_models];
    bool hit=cc->source==s&&cc->generation==model->binding.generation&&cc->animation==animation;
    for(unsigned i=0;hit&&i<7;i++)hit=word(r,animation+4*i)==cc->head[i];
    if(hit) {
        const NativeSourceClip *c=&s->clips[cc->clip];
        if(clip_slice_hash(r,cc->base,c->bytes,cc->next)==cc->slice[cc->next]){clip=cc->clip;cc->next=(cc->next+1)%CLIP_SLICES;}
    }
    if(clip==s->header->clips) {
        memset(cc,0,sizeof(*cc));
        for(unsigned i=0;i<s->header->clips;i++){const NativeSourceClip *c=&s->clips[i];
            if(half(r,animation)!=c->flags||half(r,animation+8)!=c->channels||half(r,animation+10)!=c->frames||animation<c->header)continue;
            uint32_t base=animation-c->header;if(span(base,c->bytes)&&native_source_clip(c,r+(base&0x7fffff),c->bytes,base)){clip=i;break;}}
        if(clip<s->header->clips) {
            const NativeSourceClip *c=&s->clips[clip];uint32_t base=animation-c->header;
            *cc=(ClipCache){s,model->binding.generation,animation,base,{0},{0},clip,0};
            for(unsigned i=0;i<7;i++)cc->head[i]=word(r,animation+4*i);
            for(unsigned k=0;k<CLIP_SLICES;k++)cc->slice[k]=clip_slice_hash(r,base,c->bytes,k);
        }
    }
    if(clip==s->header->clips||(unsigned)frame>=model->animation->clips[clip].frames)return false;
    Ps2NativeActorCapture value={0};value.model=model;value.binding=model->binding;
    value.stamp=(NativeActorDrawStamp){node,clip,(unsigned)frame,{NATIVE_EXPRESSION_NONE,0}};
    if(!actor_expression(r,node,model->actor,&value.stamp.expression))return false;
    SourceScan scan;memset(&scan,0,offsetof(SourceScan,forward));scan.material=-1;for(unsigned i=0;i<256;i++)scan.last[i]=-1;
    if(!++scan_mark){memset(scan_seen_mark,0,sizeof(scan_seen_mark));scan_mark=1;}
    for(unsigned i=0;s->header->version==3&&i<s->header->reserved[0];i++)
        scan.visibility|=s->bindings[i].callback==0x81000058u||s->bindings[i].callback==0x81000060u;
    if(!source_scan(r,root,module,-1,0,&value,&scan)||scan.bones!=model->binding.bones||scan.draws!=s->header->draws||
       scan.materials!=s->header->materials||scan.scales!=1||
       (s->header->version>=2&&(scan.nodes!=s->header->reserved[1]||scan.row!=s->header->reserved[0])))return false;
    for(unsigned i=0;i<scan.forwards;i++){const NativeSourceDraw *d=&s->draws[scan.forward[i]];
        if(scan.last[d->name]!=(int)d->bone)return false;}
    *out=value;return true;
}
