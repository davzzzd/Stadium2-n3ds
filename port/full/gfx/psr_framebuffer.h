#ifndef PSR_FRAMEBUFFER_H
#define PSR_FRAMEBUFFER_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
/* Seed a new offscreen surface from an existing guest color image. Render
 * targets share the texture's 8x8 Morton layout, with guest row 0 at the
 * last allocated GPU row. Padding is transparent, not neighboring RAM.
 * This is the inverse of readback below; retain the guest's alpha bit. */
static inline bool psr_framebuffer_load_tiled(const uint8_t* ram,size_t ram_size,uint32_t base,
    unsigned w,unsigned h,unsigned size,uint32_t* tiled,unsigned stride,unsigned rows) {
    const unsigned bpp=size==2u?2u:size==3u?4u:0u;
    if(!bpp||!w||!h||!stride||!rows||stride>1024u||rows>1024u||
       (stride&7u)||(rows&7u)||w>stride||h>rows||base>ram_size||base%bpp||
       (size_t)w*h>(ram_size-base)/bpp) return false;
    static const uint8_t expand[32]={0,8,16,24,32,41,49,57,65,74,82,90,98,106,115,123,
        131,139,148,156,164,172,180,189,197,205,213,222,230,238,246,255};
    static const unsigned zbits[8]={0,1,4,5,16,17,20,21};
    for(unsigned i=0;i<stride*rows;++i) tiled[i]=0;
    for(unsigned y=0;y<h;++y) {
        const unsigned gy=rows-1u-y,blocks=(gy>>3)*(stride>>3),zy=zbits[gy&7u]*2u;
        for(unsigned x=0;x<w;++x) {
            const uint32_t a=base+(y*w+x)*bpp;
            uint32_t p;
            if(size==2u) {
                const uint16_t v=(uint16_t)((uint16_t)ram[a^3u]<<8|ram[(a+1u)^3u]);
                p=((uint32_t)expand[v>>11]<<24)|((uint32_t)expand[(v>>6)&31u]<<16)|
                  ((uint32_t)expand[(v>>1)&31u]<<8)|((v&1u)?255u:0u);
            } else p=((uint32_t)ram[a^3u]<<24)|((uint32_t)ram[(a+1u)^3u]<<16)|
                     ((uint32_t)ram[(a+2u)^3u]<<8)|ram[(a+3u)^3u];
            tiled[((blocks+(x>>3))<<6)+zbits[x&7u]+zy]=p;
        }
    }
    return true;
}
/* GPU_RGBA8 transfer words are RRGGBBAA. A Citro3D render target reaches the
 * linear transfer buffer upside down relative to the N64 color-image layout:
 * only the rows are reversed, over the allocated rows (multiples of 8), since
 * guest row 0 lands on the last allocated row.
 * Copies just the declared guest image, excluding GPU row padding and
 * neighboring guest allocations. */
/* Copies only [x0,x1) x [y0,y1) of the image, leaving the rest of the guest
 * buffer alone: an offscreen color image the game draws a part of keeps the
 * content it already had. */
static inline bool psr_framebuffer_copy_rect(uint8_t* ram,size_t ram_size,uint32_t base,
    unsigned w,unsigned h,unsigned size,const uint32_t* rgba,unsigned stride,unsigned rows,
    unsigned x0,unsigned y0,unsigned x1,unsigned y1) {
    unsigned bpp=size==2?2u:size==3?4u:0u;
    if(!bpp||!w||!h||w>stride||h>rows||base>ram_size||base%bpp||
       (size_t)w*h>(ram_size-base)/bpp) return false;
    if(x1>w) x1=w;
    if(y1>h) y1=h;
    if(x0>=x1||y0>=y1) return true;
    for(unsigned y=y0;y<y1;++y) {
        const uint32_t* src=rgba+(size_t)(rows-1u-y)*stride;
        unsigned x=x0;
        if(size==2) {
            /* RDRAM is held word-swapped (byte at address a is ram[a^3]), so a
             * 4-byte-aligned pair of texels is one native word: the high half
             * is the texel at the lower address. Writing the pair at once cut
             * the eight panel readbacks of a menu change, ~120k texels, from
             * two byte stores and two XORs each. */
            if(x<x1&&((base+(y*w+x)*2u)&3u)) {
                const uint32_t p=src[x],a=base+(y*w+x)*2u;
                const uint16_t v=(uint16_t)(((p>>27)<<11)|(((p>>19)&31)<<6)|(((p>>11)&31)<<1)|((p&255)>127));
                ram[a^3u]=(uint8_t)(v>>8);ram[(a+1u)^3u]=(uint8_t)v;
                ++x;
            }
            for(;x+1u<x1;x+=2u) {
                const uint32_t p0=src[x],p1=src[x+1u],a=base+(y*w+x)*2u;
                const uint32_t v0=((p0>>27)<<11)|(((p0>>19)&31)<<6)|(((p0>>11)&31)<<1)|((p0&255)>127);
                const uint32_t v1=((p1>>27)<<11)|(((p1>>19)&31)<<6)|(((p1>>11)&31)<<1)|((p1&255)>127);
                /* One native store: the bytes at a..a+3 are the word's, low first. */
                const uint32_t word=(v0<<16)|v1;
                memcpy(ram+a,&word,4);
            }
        }
        for(;x<x1;++x) {
            const uint32_t p=src[x],a=base+(y*w+x)*bpp;
            if(size==2) {
                const uint16_t v=(uint16_t)(((p>>27)<<11)|(((p>>19)&31)<<6)|(((p>>11)&31)<<1)|((p&255)>127));
                ram[a^3u]=(uint8_t)(v>>8);ram[(a+1u)^3u]=(uint8_t)v;
            } else for(unsigned k=0;k<4;++k) ram[(a+k)^3u]=(uint8_t)(p>>(24-8*k));
        }
    }
    return true;
}
static inline bool psr_framebuffer_copy(uint8_t* ram,size_t ram_size,uint32_t base,
    unsigned w,unsigned h,unsigned size,const uint32_t* rgba,unsigned stride,unsigned rows) {
    return psr_framebuffer_copy_rect(ram,ram_size,base,w,h,size,rgba,stride,rows,0,0,w,h);
}
#endif
