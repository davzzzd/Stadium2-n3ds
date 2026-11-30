#ifndef PSR_BACKGROUND_H
#define PSR_BACKGROUND_H
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
enum { PSR_BG_BLOCKS=300u, PSR_BG_RUN_BYTES=300u*80u, PSR_BG_TEX_W=512u, PSR_BG_TEX_H=256u };
/* A complete, contiguous 640x480 background run. No calls, state changes,
 * partial tiles or interleaved draws may be replaced. Commands are stored
 * word-swapped, as in RDRAM or a frozen DYN shadow. */
static inline uint32_t psr_bg_word(const uint8_t* p) { uint32_t w; memcpy(&w,p,4); return w; }
/* block: a block's size on screen in 10.2 (128 for 640x480 at half step,
 * 64 for a 320x240 picture at 1:1); step: the TexRect's dsdx/dtdy word. */
static inline bool psr_bg_match_scaled(const uint8_t* p,unsigned block,uint32_t step) {
    const uint32_t source=psr_bg_word(p+4);
    for(unsigned k=0;k<PSR_BG_BLOCKS;++k,p+=80) {
        const unsigned x=(k%20u)*block,y=(k/20u)*block;
        if(psr_bg_word(p)!=0xfd100000u || psr_bg_word(p+4)!=source+k*512u ||
           psr_bg_word(p+8)!=0xf5100000u || psr_bg_word(p+12)!=0x07080200u ||
           psr_bg_word(p+16)!=0xe6000000u || psr_bg_word(p+20)!=0u ||
           psr_bg_word(p+24)!=0xf3000000u || psr_bg_word(p+28)!=0x070ff200u ||
           psr_bg_word(p+32)!=0xe7000000u || psr_bg_word(p+36)!=0u ||
           psr_bg_word(p+40)!=0xf5100800u || psr_bg_word(p+44)!=0x00080200u ||
           psr_bg_word(p+48)!=0xf2000000u || psr_bg_word(p+52)!=0x0003c03cu ||
           psr_bg_word(p+56)!=(0xe4000000u|((x+block)<<12)|(y+block)) ||
           psr_bg_word(p+60)!=((x<<12)|y) ||
           psr_bg_word(p+64)!=0xe1000000u || psr_bg_word(p+68)!=0u ||
           psr_bg_word(p+72)!=0xf1000000u || psr_bg_word(p+76)!=step) return false;
    }
    return true;
}
static inline bool psr_bg_match(const uint8_t* p) { return psr_bg_match_scaled(p,128u,0x02000200u); }
/* The three selected HD images built into psr_hdbg_baked.c. */
static inline bool psr_bg_supported(uint32_t tag) {
    const unsigned id=(tag>>12)&0xfffu;
    return (tag&0x80000000u)&&(id==0u||id==3u||id==4u);
}
/* Prefilter the 640x480 baked picture to 320x240, the output's vertical
 * resolution. One 512x256 allocation including padding, instead of 1024x512.
 * The guest still addresses a 640x480 image: UV reciprocals stay 1/1024,
 * 1/512. RGBA words and bottom-up Morton layout match normal uploads. */
static inline unsigned psr_bg_index(unsigned x,unsigned y) {
    const unsigned a=x&7u,b=y&7u;
    const unsigned m=(a&1u)|((b&1u)<<1)|((a&2u)<<1)|((b&2u)<<2)|((a&4u)<<2)|((b&4u)<<3);
    return (((y>>3)*64u+(x>>3))<<6)|m;
}
/* Tile UVs address 16 texels across a 32-guest-pixel rectangle. */
static inline float psr_bg_u(float u,uint32_t tag) { return (u*2.0f+(float)((tag&0xfffu)%20u)*32.0f)/1024.0f; }
static inline float psr_bg_v(float v,uint32_t tag) { return (v*2.0f+(float)((tag&0xfffu)/20u)*32.0f)/512.0f; }
static inline void psr_bg_tile(uint32_t* pixels,const uint8_t* rgba,unsigned block) {
    const unsigned x0=(block%20u)*16u,y0=(block/20u)*16u;
    for(unsigned y=0;y<16u;++y) for(unsigned x=0;x<16u;++x) {
        const uint8_t* p=rgba+(y*2u*32u+x*2u)*4u;
        uint32_t c=0;
        for(unsigned k=0;k<4u;++k) {
            const unsigned avg=(p[k]+p[4u+k]+p[128u+k]+p[132u+k]+2u)>>2;
            c|=(uint32_t)avg<<(24u-k*8u);
        }
        pixels[psr_bg_index(x0+x,255u-y0-y)]=c;
    }
}
static inline void psr_bg_pad(uint32_t* pixels) {
    for(unsigned y=16u;y<256u;++y) {
        const uint32_t edge=pixels[psr_bg_index(319u,y)];
        for(unsigned x=320u;x<512u;++x) pixels[psr_bg_index(x,y)]=edge;
    }
    for(unsigned y=0;y<16u;++y) for(unsigned x=0;x<512u;++x)
        pixels[psr_bg_index(x,y)]=pixels[psr_bg_index(x,16u)];
}
#endif
