/* Included after the common cache, allocator and write tracker. Native RGBA
 * uploads share its budget and fence-before-eviction lifetime rules. There is
 * no separate bank that can grow outside TEXTURE_BUDGET. */
static uint64_t native_texture_key(uint32_t model,uint32_t generation,unsigned index) {
    uint64_t h=(UINT64_C(0x504e4d3100000000)^model)*UINT64_C(0x9e3779b97f4a7c15);h^=h>>29;
    h=(h^generation)*UINT64_C(0x9e3779b97f4a7c15);h^=h>>29;
    h=(h^index)*UINT64_C(0x9e3779b97f4a7c15);
    return h^(h>>29);
}
static Texture *native_texture_cached(const Ps2NativeTextureSelection *selection,Texture **pinned) {
    const Ps2NativeDrawModel *model=selection->model;
    if(!model||!model->binding.model||!model->binding.generation||!model->mesh||
       selection->texture>=model->mesh->header->textures)return NULL;
    uint64_t key=native_texture_key(model->binding.model,model->binding.generation,selection->texture);
    unsigned slot=slot_of(key);
    for(unsigned probe=0;probe<TEXTURE_SLOTS;probe++) {
        uint16_t i=texture_slots[(slot+probe)&(TEXTURE_SLOTS-1)];if(!i)break;
        Texture *e=&textures[i-1];
        if(e->key==key&&e->native_model==model->binding.model&&e->native_generation==model->binding.generation&&
           e->native_texture==selection->texture) {e->last_used=++texture_use_serial;++frame_hits;return e;}
    }
    const NativeTexture *t=&model->mesh->textures[selection->texture];
    unsigned w=native_texture_size(t->width),h=native_texture_size(t->height),bytes=w*h*4u;
    if(!w||!h||bytes>TEXTURE_BUDGET)return NULL;
    if(ntextures==MAX_TEXTURES||texture_bytes+bytes>TEXTURE_BUDGET) {
        fence();++texture_generation;
        while(ntextures&&(ntextures>MAX_TEXTURES*3u/4u||texture_bytes+bytes>TEXTURE_BUDGET-1024u*1024u))
            if(!evict_lru_texture(pinned)){reindex_textures();return NULL;}
        reindex_textures();
    }
    C3D_Tex allocation;bool mips=false;
    if(!init_cached_texture(&allocation,w,h,&mips,pinned)) {
        static unsigned logged;
        if(logged++<16)psr_log("native texture allocation failed: model=%lu generation=%lu texture=%u %ux%u",
            (unsigned long)model->binding.model,(unsigned long)model->binding.generation,selection->texture,w,h);
        return NULL;
    }
    if(!native_texture_swizzle(t,model->mesh->pixels+t->offset,allocation.data,(size_t)w*h)) {
        C3D_TexDelete(&allocation);return NULL;
    }
    C3D_TexSetWrap(&allocation,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    C3D_TexSetFilter(&allocation,GPU_LINEAR,GPU_LINEAR);
    Texture *e=&textures[ntextures];memset(e,0,sizeof(*e));e->tex=allocation;
    e->key=key;e->w=w;e->h=h;e->bytes=bytes;e->inv_w=1.f/w;e->inv_h=1.f/h;
    e->native_model=model->binding.model;e->native_generation=model->binding.generation;e->native_texture=selection->texture;
    e->source=0xf0000000u|selection->texture;e->last_used=++texture_use_serial;
    note_texture_write(e->tex.data,bytes);index_texture(ntextures++);texture_bytes+=bytes;++frame_uploads;
    return e;
}
