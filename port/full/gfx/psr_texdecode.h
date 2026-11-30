#ifndef PSR_TEXDECODE_H
#define PSR_TEXDECODE_H
/* Texture upload decode, a row at a time. Wrapping, masking and addressing
 * per column and per row are worked out once; the texel formulas are
 * psr_texture_pixel's own. tests/texdecode_host.c checks the output against
 * psr_texture_pixel for every format, size, mask and wrap mode. */
#include "psr_gfx.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* Only RGBA16 readbacks use the low bit as coverage. An old composed
 * address may now contain IA font data: white with zero alpha must stay
 * transparent, even when that address overlaps an earlier portrait. */
static inline bool psr_uses_composed_coverage(const PsrTile* t) {
    return t->fmt==0u && t->size==2u;
}

/* Bound the bytes the decoder reads, including odd-row XOR 4. TMEM starts
 * on an eight-byte boundary, so rounding the last row's end to eight also
 * contains every swapped word. Do not include an extra row: its stale
 * bytes can change the cache key even though the decoded tile is identical.
 * RGBA32 reads two bytes per texel in each 2 KiB bank. */
static inline unsigned psr_texture_span_bytes(const PsrTile* t,unsigned w,unsigned h) {
    const unsigned bits=4u<<t->size;
    const unsigned stride=t->line?(unsigned)t->line*8u:(w*bits+7u)/8u;
    const unsigned row_bytes=(t->fmt==0u&&t->size==3u)?w*2u:(w*bits+7u)/8u;
    return ((h-1u)*stride+row_bytes+7u)&~7u;
}

/* Our readback stores the rendered alpha in bit 0, where the RDP stores
 * coverage, so a composed image's alpha bit is not trustworthy: the Game Pak
 * Check bar's maroon field comes back with alpha 0 and only the repair below
 * keeps it visible. The clear is 0x0000 in both cases that matter, so the
 * value alone cannot say whether it is artwork or background:
 *   - A panel the RDP composed from rectangles was cleared to fill colour
 *     0x00000000 and that black IS the artwork -- the WARNING label's hazard
 *     stripes are exactly those texels (they vanished).
 *   - A portrait the RDP rendered from a model leaves its clear uncovered,
 *     and it has to reveal the versus grid underneath.
 * psr_gpu.c tells the two apart by how the image was composed -- triangles
 * mean a model render -- and passes that here. */
enum { PSR_COMPOSED_NONE=0u, PSR_COMPOSED_PANEL=1u, PSR_COMPOSED_MODEL=2u };
static inline uint32_t psr_composed_pixel(uint32_t rgba,bool zero_clear) {
    return (zero_clear&&!rgba) ? 0u : (rgba|255u);
}
/* Stadium 2's Mini-Game Park panels (cleared to FFFE, white with the coverage
 * bit clear) and minigame title banner (cleared to 0000) copy their artwork
 * with CVG_X_ALPHA, so every texel it leaves out keeps the clear: uncovered
 * on the RDP, transparent when the image is drawn by its texel alpha. A texel
 * equal to that clear with alpha 0 is background. clear: RRGGBB plus 1 in the
 * alpha byte (psr_gpu.c background_clear), 0 for none: images composed any
 * other way keep the rule above, where a black clear may be artwork. */
static inline uint32_t psr_composed_pixel_clear(uint32_t rgba,bool zero_clear,uint32_t clear) {
    /* Five bits a channel: the fill colour and the decoder round 5 to 8 bits
     * differently. Within two steps of the clear: our readback leaves the
     * banner's edge pixels a shade off black (0800, red 1 of 31) with alpha
     * 0, which the RDP never covered -- taken as artwork they drew opaque,
     * the dark specks along the top of the minigame title. */
    if(clear&&!(rgba&255u)) {
        const int dr=(int)(rgba>>27)-(int)(clear>>27);
        const int dg=(int)((rgba>>19)&31u)-(int)((clear>>19)&31u);
        const int db=(int)((rgba>>11)&31u)-(int)((clear>>11)&31u);
        if(dr>=-2&&dr<=2&&dg>=-2&&dg<=2&&db>=-2&&db<=2) return 0u;
    }
    return psr_composed_pixel(rgba,zero_clear);
}

static inline unsigned psr_morton(unsigned x,unsigned y,unsigned width) {
    unsigned z=0;
    for(unsigned i=0;i<3;++i) z|=((x>>i)&1)<<(i*2),z|=((y>>i)&1)<<(i*2+1);
    return ((y/8)*(width/8)+x/8)*64+z;
}
/* psr_gfx.c rdp_mask. */
static inline unsigned psr_decode_mask(unsigned c,unsigned mask,unsigned mode) {
    if(!mask) return c;
    unsigned m=1u<<mask,q=c&(2u*m-1u);
    if(mode&1u) return q<m?q:2u*m-1u-q;
    return c&(m-1u);
}
/* x*255/31 for every 5-bit channel value (no hardware divide). */
static const uint8_t psr_decode_5to8[32]={
      0,  8, 16, 24, 32, 41, 49, 57, 65, 74, 82, 90, 98,106,115,123,
    131,139,148,156,164,172,180,189,197,205,213,222,230,238,246,255};
static inline uint32_t psr_decode_rgba16(uint16_t v) {
    return ((uint32_t)psr_decode_5to8[(v>>11)&31]<<24)|((uint32_t)psr_decode_5to8[(v>>6)&31]<<16)|
           ((uint32_t)psr_decode_5to8[(v>>1)&31]<<8)|((v&1)?255u:0u);
}
/* a % m without the division when a < m (the ARM11 has no divide
 * instruction: each % is a library call, per column and row). */
static inline unsigned psr_decode_mod(unsigned a,unsigned m) { return a<m?a:a%m; }
/* Upload-side wrap of an allocation coordinate onto the tile (psr_gpu.c). */
static inline unsigned psr_decode_wrap(unsigned x,unsigned w,bool clamp,bool baked) {
    if(clamp) return x<w?x:w-1;
    if(baked) { unsigned m=psr_decode_mod(x,2*w); return m<w?m:2*w-1-m; }
    return psr_decode_mod(x,w);
}

/* pixels[psr_morton(x,ph-1-y,pw)] = psr_texture_pixel(d,tile,sx,sy) for every
 * 0<=x<pw, 0<=y<ph, with sx/sy from psr_decode_wrap. pw, ph <= 1024.
 * A row is decoded once into a line buffer and scattered into the 8x8 Morton
 * tiles; a row whose source row (after wrap and mask) is the previous one's
 * is only scattered again, and a column whose source column is the previous
 * one's copies its texel. Clamped padding (a 160x160 tile in a 256x256
 * allocation) repeats the last row and column: the minigames' entry frames
 * spent ~30 ms of a 125 ms task converting padding. tests/texdecode_host.c
 * checks it against the decoder before this. */
/* The last psr_decode_texture's padding (psr_mip.h): every column from
 * psr_decode_pad_x on equals column psr_decode_pad_x-1, and output rows
 * 0..ph-psr_decode_pad_y are equal (pw, ph: none found). */
static unsigned psr_decode_pad_x,psr_decode_pad_y;
static void psr_decode_texture(const PsrDrawState* d,unsigned tile,uint32_t* pixels,
                               unsigned w,unsigned h,unsigned pw,unsigned ph,
                               bool clamp_s,bool clamp_t,bool baked_s,bool baked_t) {
    static const uint8_t zbits[8]={0,1,4,5,16,17,20,21};
    static uint16_t col_byte[1024],col_rgba32[1024];
    static uint8_t col_nibble[1024],col_same[1024];
    static uint32_t line[1024];
    const PsrTile* t=&d->tiles[tile&7u];
    unsigned ew,eh; psr_texture_extent(t,&ew,&eh);
    const unsigned bits=4u<<t->size;
    unsigned stride=(unsigned)t->line*8u;
    if(!stride) stride=(ew*bits+7u)/8u;
    if(pw>1024u) pw=1024u;
    if(ph>1024u) ph=1024u;
    unsigned prev_mx=~0u;
    for(unsigned x=0;x<pw;++x) {
        /* psr_texture_pixel: x%=w, then the RDP mask. */
        const unsigned mx=psr_decode_mask(psr_decode_mod(psr_decode_wrap(x,w,clamp_s,baked_s),ew),t->masks,t->cms);
        col_byte[x]=(uint16_t)(((mx*bits)/8u)&4095u);
        col_rgba32[x]=(uint16_t)((mx*2u)&2047u);
        col_nibble[x]=(mx&1u)?0u:4u;
        col_same[x]=mx==prev_mx;
        prev_mx=mx;
    }
    const uint8_t* tm=d->tmem;
    const bool ia_palette=((d->other_h>>14)&3u)==3u;
    const unsigned blocks_per_row=pw>>3;
    static uint16_t row_my[1024];
    for(unsigned y=0;y<ph;++y)
        row_my[y]=(uint16_t)psr_decode_mask(psr_decode_mod(psr_decode_wrap(y,h,clamp_t,baked_t),eh),t->maskt,t->cmt);
    /* Padding that only repeats the last column or row (clamped, ~60 % of a
     * 160x160 tile in 256x256 or of the 376x4 strips in 512x8): pad_x is the
     * first whole block column from which every column repeats column
     * pad_x-1, pad_y the same for rows. Those 8x8 blocks are equal along a
     * band, and those bands equal each other, so they are copied whole
     * (contiguous memory) instead of scattered texel by texel. */
    unsigned pad_x=pw,pad_y=ph;
    if(!(pw&7u)&&!(ph&7u)) {
        unsigned x0=pw; while(x0>1u&&col_same[x0-1u]) --x0;
        pad_x=(x0+7u)&~7u; if(pad_x<8u) pad_x=8u;
        unsigned y0=ph; while(y0>1u&&row_my[y0-1u]==row_my[y0-2u]) --y0;
        pad_y=(y0+7u)&~7u; if(pad_y<8u) pad_y=8u;
    }
    psr_decode_pad_x=pad_x; psr_decode_pad_y=pad_y;
    const unsigned real_blocks=pad_x>>3,decode_w=pad_x;
    /* RGBA16 columns that read consecutive texels (no wrap, mask or repeat
     * among them): two at a time from one aligned 4-byte word, without the
     * per-texel column tables. */
    unsigned lin_w=0;
    if(t->fmt==0u&&t->size==2u) {
        lin_w=1u;
        while(lin_w<decode_w&&!col_same[lin_w]&&col_byte[lin_w]==((col_byte[0]+2u*lin_w)&4095u)) ++lin_w;
        lin_w&=~1u;
    }
    /* One band of padding rows is written normally, the rest copy it. */
    const unsigned y_end=pad_y+8u<ph?pad_y+8u:ph;
    unsigned prev_my=~0u;
    for(unsigned y=0;y<y_end;++y) {
        const unsigned my=row_my[y];
        if(my!=prev_my) {
            prev_my=my;
            const unsigned origin=(unsigned)t->tmem*8u+my*stride;
            const unsigned row=origin&4095u,row32=origin&2047u,flip=(my&1u)?4u:0u;
#define PSR_DECODE_SAME(x) if(col_same[x]) { line[x]=line[(x)-1u]; continue; }
            if(t->fmt==0u&&t->size==2u) {
                unsigned x0=0;
                const unsigned a0=row+col_byte[0];
                /* Rows start on 8 bytes; odd rows swap the words of each 8
                 * (flip), which keeps every aligned pair together. */
                if(!(a0&3u)&&a0+2u*lin_w<=4096u) {
                    for(;x0<lin_w;x0+=2u) {
                        uint32_t v; memcpy(&v,tm+((a0+2u*x0)^flip),4);
                        const uint8_t* q=(const uint8_t*)&v;
                        line[x0]=psr_decode_rgba16((uint16_t)((q[0]<<8)|q[1]));
                        line[x0+1u]=psr_decode_rgba16((uint16_t)((q[2]<<8)|q[3]));
                    }
                }
                for(unsigned x=x0;x<decode_w;++x) {
                    PSR_DECODE_SAME(x)
                    const unsigned a=((row+col_byte[x])&4095u)^flip;
                    line[x]=psr_decode_rgba16((uint16_t)((tm[a]<<8)|tm[(a+1u)&4095u]));
                }
            } else if(t->fmt==0u&&t->size==3u) {
                for(unsigned x=0;x<decode_w;++x) {
                    PSR_DECODE_SAME(x)
                    const unsigned a=((row32+col_rgba32[x])&2047u)^flip,b=(a+1u)&2047u;
                    line[x]=((uint32_t)tm[a]<<24)|((uint32_t)tm[b]<<16)|((uint32_t)tm[a+2048u]<<8)|tm[b+2048u];
                }
            } else if(t->fmt==2u) {
                for(unsigned x=0;x<decode_w;++x) {
                    PSR_DECODE_SAME(x)
                    const unsigned a=((row+col_byte[x])&4095u)^flip;
                    unsigned v=tm[a];
                    if(t->size==0u) v=((v>>col_nibble[x])&15u)+t->palette*16u;
                    const uint16_t p=d->palette[v&255u];
                    line[x]=ia_palette?(((uint32_t)(p>>8)*0x01010100u)|(p&255u)):psr_decode_rgba16(p);
                }
            } else if(t->fmt==3u) {
                for(unsigned x=0;x<decode_w;++x) {
                    PSR_DECODE_SAME(x)
                    const unsigned a=((row+col_byte[x])&4095u)^flip;
                    unsigned v=tm[a],i,alpha;
                    if(t->size==0u) { v=(v>>col_nibble[x])&15u; i=(v>>1)*255/7; alpha=(v&1u)*255u; }
                    else if(t->size==1u) { i=(v>>4)*17u; alpha=(v&15u)*17u; }
                    else { i=v; alpha=tm[(a+1u)&4095u]; }
                    line[x]=i*0x01010100u+alpha;
                }
            } else if(t->fmt==4u) {
                for(unsigned x=0;x<decode_w;++x) {
                    PSR_DECODE_SAME(x)
                    const unsigned a=((row+col_byte[x])&4095u)^flip;
                    unsigned v=tm[a];
                    if(t->size==0u) v=((v>>col_nibble[x])&15u)*17u;
                    line[x]=v*0x01010101u;
                }
            } else {
                for(unsigned x=0;x<decode_w;++x) line[x]=0xffffffffu;
            }
#undef PSR_DECODE_SAME
        }
        const unsigned oy=ph-1u-y,row_blocks=(oy>>3)*blocks_per_row,zy=(unsigned)zbits[oy&7u]*2u;
        if(!(pw&7u)) {
            for(unsigned bx=0;bx<real_blocks;++bx) {
                uint32_t* o=pixels+((row_blocks+bx)<<6)+zy;
                const uint32_t* l=line+bx*8u;
                o[0]=l[0]; o[1]=l[1]; o[4]=l[2]; o[5]=l[3]; o[16]=l[4]; o[17]=l[5]; o[20]=l[6]; o[21]=l[7];
            }
            if(real_blocks<blocks_per_row) {
                /* The band's first padding block, a row at a time; once its
                 * eight rows are in (oy%8==0, rows run upwards), the rest. */
                uint32_t* first=pixels+((row_blocks+real_blocks)<<6);
                const uint32_t c=line[pad_x-1u];
                uint32_t* o=first+zy;
                o[0]=c; o[1]=c; o[4]=c; o[5]=c; o[16]=c; o[17]=c; o[20]=c; o[21]=c;
                if(!(oy&7u))
                    for(unsigned bx=real_blocks+1u;bx<blocks_per_row;++bx) memcpy(first+((bx-real_blocks)<<6),first,64u*sizeof(*first));
            }
        } else {
            for(unsigned x=0;x<pw;++x) pixels[((row_blocks+(x>>3))<<6)+zbits[x&7u]+zy]=line[x];
        }
    }
    /* Bands of output rows [0, ph-y_end) repeat the band just written. */
    if(y_end<ph) {
        const size_t band=(size_t)pw*8u;
        const uint32_t* src=pixels+(size_t)((ph-y_end)>>3)*band;
        for(unsigned b=0;b<(ph-y_end)>>3;++b) memcpy(pixels+(size_t)b*band,src,band*sizeof(*pixels));
    }
}
#endif
