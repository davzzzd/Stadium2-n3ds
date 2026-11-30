/* Stadium njpgdsp task HLE. CPU Huffman decode remains genuine guest code.
 * Input and quantizers are in JPEG zigzag order (3FB0.c/CE80.c/jpegutils.c).
 * IDCT is libjpeg's accurate integer one (jidctint.c); this is not bit-exact
 * RSP fixed-point rounding. The float version before it cost ~200 us a task:
 * every menu background is 300 tasks, ~60 ms of each screen change (the
 * STADIUM menus' 130-167 ms hitches). */
#include "psr_gfx.h"
#include <string.h>
static const unsigned char zig[64]={
 0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,
 12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,
 35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,
 58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};
static uint32_t w(const uint8_t* r,uint32_t a) { uint32_t v; memcpy(&v,r+a,4); return v; }
static int16_t h(const uint8_t* r,uint32_t a) { int16_t v; memcpy(&v,r+(a^2),2); return v; }
static int clamp(int x) { return x<0?0:x>255?255:x; }
enum { CONST_BITS=13, PASS1_BITS=2 };
#define FIX_0_298631336 2446
#define FIX_0_390180644 3196
#define FIX_0_541196100 4433
#define FIX_0_765366865 6270
#define FIX_0_899976223 7373
#define FIX_1_175875602 9633
#define FIX_1_501321110 12299
#define FIX_1_847759065 15137
#define FIX_1_961570560 16069
#define FIX_2_053119869 16819
#define FIX_2_562915447 20995
#define FIX_3_072711026 25172
#define DESCALE(x,n) (((x)+(1<<((n)-1)))>>(n))
/* One 8-point pass over in[k*stride], results to out[k*stride]. */
static inline void idct8(const int32_t* in,int32_t* out,int stride,int shift) {
    int32_t z2=in[2*stride],z3=in[6*stride];
    int32_t z1=(z2+z3)*FIX_0_541196100;
    const int32_t tmp2e=z1+z3*(-FIX_1_847759065),tmp3e=z1+z2*FIX_0_765366865;
    z2=in[0]; z3=in[4*stride];
    const int32_t tmp0e=(z2+z3)*(1<<CONST_BITS),tmp1e=(z2-z3)*(1<<CONST_BITS);
    const int32_t tmp10=tmp0e+tmp3e,tmp13=tmp0e-tmp3e,tmp11=tmp1e+tmp2e,tmp12=tmp1e-tmp2e;
    int32_t tmp0=in[7*stride],tmp1=in[5*stride],tmp2=in[3*stride],tmp3=in[1*stride];
    z1=tmp0+tmp3; z2=tmp1+tmp2; z3=tmp0+tmp2; int32_t z4=tmp1+tmp3;
    const int32_t z5=(z3+z4)*FIX_1_175875602;
    tmp0*=FIX_0_298631336; tmp1*=FIX_2_053119869; tmp2*=FIX_3_072711026; tmp3*=FIX_1_501321110;
    z1*=-FIX_0_899976223; z2*=-FIX_2_562915447; z3*=-FIX_1_961570560; z4*=-FIX_0_390180644;
    z3+=z5; z4+=z5;
    tmp0+=z1+z3; tmp1+=z2+z4; tmp2+=z2+z3; tmp3+=z1+z4;
    out[0]=DESCALE(tmp10+tmp3,shift); out[7*stride]=DESCALE(tmp10-tmp3,shift);
    out[1*stride]=DESCALE(tmp11+tmp2,shift); out[6*stride]=DESCALE(tmp11-tmp2,shift);
    out[2*stride]=DESCALE(tmp12+tmp1,shift); out[5*stride]=DESCALE(tmp12-tmp1,shift);
    out[3*stride]=DESCALE(tmp13+tmp0,shift); out[4*stride]=DESCALE(tmp13-tmp0,shift);
}
static void idct_block(const int32_t coeff[64],int32_t pixels[64]) {
    int32_t ws[64];
    for(int c=0;c<8;++c) {
        const int32_t* in=coeff+c;
        if(!(in[8]|in[16]|in[24]|in[32]|in[40]|in[48]|in[56])) {
            const int32_t dc=in[0]*(1<<PASS1_BITS);
            for(int k=0;k<8;++k) ws[k*8+c]=dc;
            continue;
        }
        idct8(in,ws+c,8,CONST_BITS-PASS1_BITS);
    }
    for(int r=0;r<8;++r) {
        const int32_t* in=ws+r*8;
        if(!(in[1]|in[2]|in[3]|in[4]|in[5]|in[6]|in[7])) {
            const int32_t dc=DESCALE(in[0],PASS1_BITS+3);
            for(int k=0;k<8;++k) pixels[r*8+k]=dc;
            continue;
        }
        idct8(in,pixels+r*8,1,CONST_BITS+PASS1_BITS+3);
    }
}
unsigned psr_jpeg_task_ranges(const uint8_t* ram,const uint32_t task[16],uint32_t lo[4],uint32_t hi[4]) {
    unsigned a=task[12]&0x1fffffff;
    if(a>0x800000-24 || (a&3)) return 0;
    const unsigned buf=w(ram,a)&0x1fffffff, count=w(ram,a+4), mode=w(ram,a+8);
    if((mode!=0 && mode!=2) || count>4096) return 0;
    lo[0]=a; hi[0]=a+24;
    lo[1]=buf; hi[1]=buf+count*(mode==2?6u:4u)*128u;
    for(unsigned i=0;i<2;++i) { lo[2+i]=w(ram,a+12+4*i)&0x1fffffff; hi[2+i]=lo[2+i]+128; }
    /* The third table (Cr) next to the second: one range for both is enough
     * when they touch; otherwise widen the last one to cover it. */
    const unsigned q2=w(ram,a+20)&0x1fffffff;
    if(q2<lo[3]) lo[3]=q2;
    if(q2+128>hi[3]) hi[3]=q2+128;
    return 4;
}
bool psr_jpeg_task(uint8_t* ram,const uint32_t task[16]) {
    unsigned a=task[12]&0x1fffffff;
    if(a>0x800000-24 || (a&3)) return false;
    unsigned buf=w(ram,a)&0x1fffffff, count=w(ram,a+4), mode=w(ram,a+8);
    unsigned q[3]={w(ram,a+12)&0x1fffffff,w(ram,a+16)&0x1fffffff,w(ram,a+20)&0x1fffffff};
    if(mode!=0 && mode!=2) return false;
    unsigned yblocks=mode==2?4:2, blocks=yblocks+2;
    if(count>4096 || (buf&1)) return false;
    for(unsigned i=0;i<3;++i) if(q[i]>0x800000-128 || (q[i]&1)) return false;
    int32_t quant[3][64];
    for(unsigned t=0;t<3;++t) for(unsigned i=0;i<64;++i) quant[t][i]=(uint16_t)h(ram,q[t]+i*2);
    for(unsigned m=0;m<count;++m) {
        if(buf>0x800000-blocks*128) return false;
        int32_t pixels[6][64];
        for(unsigned b=0;b<blocks;++b) {
            int32_t coeff[64]={0};
            const int32_t* table=quant[b<yblocks?0:b-yblocks+1];
            for(unsigned i=0;i<64;++i) coeff[zig[i]]=(int32_t)h(ram,buf+b*128+i*2)*table[i];
            idct_block(coeff,pixels[b]);
        }
        unsigned height=mode==2?16:8;
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<16;++x) {
            const int yy=pixels[(y/8)*2+x/8][(y%8)*8+x%8]+128;
            const unsigned ci=(mode==2?y/2:y)*8+x/2;
            const int cb=pixels[yblocks][ci],cr=pixels[yblocks+1][ci];
            /* 1.402, 0.344136, 0.714136, 1.772 in 16.16, rounded. */
            const int r=clamp(yy+((91881*cr+32768)>>16));
            const int g=clamp(yy+((-22554*cb-46802*cr+32768)>>16));
            const int b=clamp(yy+((116130*cb+32768)>>16));
            uint16_t v=((r>>3)<<11)|((g>>3)<<6)|((b>>3)<<1)|1;
            memcpy(ram+((buf+(y*16+x)*2)^2),&v,2);
        }
        buf+=blocks*128;
    }
    return true;
}
