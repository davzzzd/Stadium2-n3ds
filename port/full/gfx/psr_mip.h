#ifndef PSR_MIP_H
#define PSR_MIP_H
/* One mipmap level from the level above it, in 8x8 Morton tiles (psr_gpu.c
 * fill_mip_levels), apart so tests/mip_host.c can check it against the
 * whole computation. The includer defines PSR_MIP_BOX(a,b,c,d,plain), the
 * 2x2 box filter.
 *
 * In 8x8 Morton tiles a 2x2 quad is four consecutive texels, and a source
 * tile's 16 quads fill one 4x4 quadrant of a destination tile in order.
 *
 * Padding (psr_decode_texture's clamped edge, ~60 % of a 160x160 tile in
 * 256x256): every column from cx on is the same, and storage rows 0..rlast
 * are the same (rlast < 0: none). Both hold one level down, at
 * ceil(cx / 2) and floor((rlast - 1) / 2), since each texel there averages
 * equal texels. Only the tiles left of the first all-padding tile column,
 * that one included, and the bands from the last all-padding band down are
 * filtered; the other tiles copy those, which are equal to them. With
 * cx = sw and rlast = -1 every tile is filtered. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
/* sw x sh (multiples of 16) into (sw/2) x (sh/2); the padding of the new
 * level in *dcx_out, *drlast_out. */
static void psr_mip_level(const uint32_t* src,uint32_t* dst,unsigned sw,unsigned sh,
                          unsigned cx,int rlast,bool plain,unsigned* dcx_out,int* drlast_out) {
    const unsigned dw=sw>>1,dh=sh>>1;
    unsigned dcx=(cx+1u)>>1; if(dcx>dw) dcx=dw;
    const int drlast=rlast>=1?(rlast-1)>>1:-1;
    *dcx_out=dcx; *drlast_out=drlast;
    const unsigned stiles=sw>>3,dtiles=dw>>3,sth=sh>>3,dth=dh>>3;
    /* dxp: first tile column whose texels are all padding; dyp: last band
     * whose rows are all padding (-1: none). */
    const unsigned dxp=(dcx+7u)>>3;
    const int dyp=((drlast+1)>>3)-1;
    const unsigned dx_end=dxp<dtiles?dxp+1u:dtiles,dy0=dyp>0?(unsigned)dyp:0u;
    for(unsigned ty=dy0*2u;ty<sth;++ty) for(unsigned tx=0;tx<dx_end*2u&&tx<stiles;++tx) {
        const uint32_t* s=src+((ty*stiles+tx)<<6);
        uint32_t* o=dst+((((ty>>1)*dtiles+(tx>>1))<<6)+((tx&1u)<<4)+((ty&1u)<<5));
        for(unsigned i=0;i<16u;++i,s+=4) o[i]=PSR_MIP_BOX(s[0],s[1],s[2],s[3],plain);
    }
    if(dx_end<dtiles)
        for(unsigned b=dy0;b<dth;++b) {
            const uint32_t* first=dst+((b*dtiles+dxp)<<6);
            for(unsigned x=dx_end;x<dtiles;++x) memcpy(dst+((b*dtiles+x)<<6),first,64u*sizeof(*dst));
        }
    for(unsigned b=0;b<dy0;++b)
        memcpy(dst+((size_t)b*dtiles<<6),dst+((size_t)dy0*dtiles<<6),(size_t)dtiles*64u*sizeof(*dst));
}
#endif
