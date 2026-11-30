#ifndef PSR_BLEED_H
#define PSR_BLEED_H
/* psr_gpu.c's edge bleed, apart so tests/bleed_host.c can check it against
 * the per-texel version it replaced. Needs morton_fast. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
/* An alpha-0 texel beside a visible one takes their average colour, so the
 * filter does not darken the edge. Filled texels keep alpha 0, so they never
 * count as neighbours and the order does not matter: the neighbours are read
 * from a row-major copy (three rows at a time) instead of per texel Morton
 * addresses, and only the changed texels are written back. */
static void bleed_edge_colors(uint32_t* px,unsigned pw,unsigned ph) {
    static const uint8_t zx[8]={0,1,4,5,16,17,20,21};
    uint32_t rows[3][1024+2];
    if(pw>1024u) return;
    bool any=false;
    for(unsigned i=0;i<pw*ph;++i) if(!(px[i]&255u)) { any=true; break; }
    if(!any) return;
    /* rows[k][x+1] = texel (x, y-1+k); columns 0 and pw+1 and rows outside
     * the image hold 0 (alpha 0: never a neighbour). */
#define BLEED_LOAD(dst,yy) do { uint32_t* d_=(dst); d_[0]=d_[pw+1u]=0u; \
        if((yy)<0||(unsigned)(yy)>=ph) { memset(d_,0,(pw+2u)*4u); break; } \
        const unsigned y_=(unsigned)(yy),base_=(y_>>3)*(pw>>3),zy_=(unsigned)zx[y_&7u]<<1; \
        for(unsigned bx=0;bx<(pw>>3);++bx) { const uint32_t* s_=px+((base_+bx)<<6)+zy_; uint32_t* o_=d_+1u+bx*8u; \
            o_[0]=s_[0]; o_[1]=s_[1]; o_[2]=s_[4]; o_[3]=s_[5]; o_[4]=s_[16]; o_[5]=s_[17]; o_[6]=s_[20]; o_[7]=s_[21]; } } while(0)
    /* floor(v/n) = (v*bleed_recip[n])>>16 for every v <= 8*255 and n 1..8
     * (tests/bleed_host.c checks all of them): the ARM11 has no divide
     * instruction, and three library divisions per edge texel were most of
     * the cost of text and sprites with transparent backgrounds. */
    static const uint32_t bleed_recip[9]={0,65536,32768,21846,16384,13108,10923,9363,8192};
    /* vis[k][x+1]: texel (x, row k) is visible; a texel whose three rows of
     * three columns hold none (most of a transparent background) is skipped
     * after one test of the column sums. */
    uint8_t vis[3][1024+2];
#define BLEED_VIS(k) do { const uint32_t* r_=rows[k]; uint8_t* v_=vis[k];         for(unsigned i_=0;i_<pw+2u;++i_) v_[i_]=(r_[i_]&255u)!=0u; } while(0)
    BLEED_LOAD(rows[0],-1); BLEED_LOAD(rows[1],0); BLEED_LOAD(rows[2],1);
    BLEED_VIS(0); BLEED_VIS(1); BLEED_VIS(2);
    for(unsigned y=0;y<ph;++y) {
        const unsigned ku=y%3u,km=(y+1u)%3u,kd=(y+2u)%3u;
        const uint32_t *up=rows[ku],*mid=rows[km],*dn=rows[kd];
        const uint8_t *vu=vis[ku],*vm=vis[km],*vd=vis[kd];
        unsigned c0=vu[0]|vm[0]|vd[0],c1=vu[1]|vm[1]|vd[1];
        for(unsigned x=0;x<pw;++x) {
            const unsigned c2=vu[x+2u]|vm[x+2u]|vd[x+2u];
            const unsigned near=c0|c1|c2;
            c0=c1; c1=c2;
            if(!near||vm[x+1u]) continue;
            unsigned r=0,g=0,b=0,n=0;
            const uint32_t q[8]={up[x],up[x+1u],up[x+2u],mid[x],mid[x+2u],dn[x],dn[x+1u],dn[x+2u]};
            for(unsigned k=0;k<8u;++k) if(q[k]&255u) { r+=q[k]>>24; g+=(q[k]>>16)&255u; b+=(q[k]>>8)&255u; ++n; }
            const uint32_t m=bleed_recip[n];
            px[morton_fast(x,y,pw)]=(((r*m)>>16)<<24)|(((g*m)>>16)<<16)|(((b*m)>>16)<<8);
        }
        BLEED_LOAD(rows[ku],(int)y+2);
        BLEED_VIS(ku);
    }
#undef BLEED_VIS
#undef BLEED_LOAD
}
#endif
