#ifndef PSR_GPU_ALLOC_H
#define PSR_GPU_ALLOC_H
/* tex must be independent of textures[]: eviction compacts that array.
 * A byte budget does not guarantee room in the shared linear heap. */
static bool init_cached_texture(C3D_Tex* tex,unsigned w,unsigned h,bool* mips,Texture** pinned) {
    const bool want_mips=*mips;
    unsigned reclaimed=0,victims=0,attempts=0;
    bool fenced=false;
    for(;;) {
        memset(tex,0,sizeof(*tex));
        ++attempts;
        bool ok=want_mips?C3D_TexInitMipmap(tex,w,h,GPU_RGBA8):C3D_TexInit(tex,w,h,GPU_RGBA8);
        *mips=want_mips;
        if(!ok&&want_mips) {
            if(tex->data) C3D_TexDelete(tex);
            memset(tex,0,sizeof(*tex));
            ++attempts; ok=C3D_TexInit(tex,w,h,GPU_RGBA8); *mips=false;
        }
        if(ok) {
#ifdef PSR_GPU_ALLOC_REPORT
            PSR_GPU_ALLOC_REPORT(true,reclaimed,victims,attempts);
#else
            if(victims) {
                static unsigned logged;
                if(logged++<32u) psr_log("PICA texture recovered: %ux%u reclaimed=%u victims=%u mips=%u",w,h,reclaimed,victims,(unsigned)*mips);
            }
#endif
            return true;
        }
        if(tex->data) C3D_TexDelete(tex);
        memset(tex,0,sizeof(*tex));
        if(!ntextures) {
#ifdef PSR_GPU_ALLOC_REPORT
            PSR_GPU_ALLOC_REPORT(false,reclaimed,victims,attempts);
#endif
            return false;
        }
        if(!fenced) { fence(); ++texture_generation; fenced=true; }
        /* Make progress even below half the cache budget. Batch small victims
         * to avoid an allocation attempt for every glyph; pinned readers live. */
        const unsigned before=texture_bytes;
        unsigned count=0;
        while(ntextures&&before-texture_bytes<256u*1024u) {
            if(!evict_lru_texture(pinned)) break;
            ++count;
        }
        reindex_textures();
        reclaimed+=before-texture_bytes; victims+=count;
        if(!count) {
#ifdef PSR_GPU_ALLOC_REPORT
            PSR_GPU_ALLOC_REPORT(false,reclaimed,victims,attempts);
#endif
            return false;
        }
    }
}
#endif
