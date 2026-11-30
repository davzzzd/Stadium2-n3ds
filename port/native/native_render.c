#include "native_render.h"
#include <math.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("rounding-math", "fp-contract=off")
#endif
static void append(NativeRenderPlan *p,uint32_t a,uint32_t b) {
    p->command[p->count++]=(NativeRenderCommand){a,b};
}
bool native_render_overlay_begin(uint32_t projection,uint32_t identity,NativeRenderPlan *out) {
    if(!out)return false;
    NativeRenderPlan value={0};
    append(&value,0xe7000000,0);append(&value,0xe3000a01,0);
    append(&value,0xd9fdfffe,0);append(&value,0xdb0e0000,65535);
    append(&value,0xda380007,projection&0x1fffffffu);append(&value,0xda380003,identity&0x1fffffffu);
    *out=value;return true;
}
bool native_render_overlay_end(NativeRenderPlan *out) {
    if(!out)return false;
    NativeRenderPlan value={0};append(&value,0xe7000000,0);append(&value,0xe3000a01,0x100000);
    *out=value;return true;
}
bool native_render_scissor(const NativeRenderClip *clip,NativeRenderPlan *out) {
    if(!clip||!out)return false;
    NativeRenderPlan value={0};
    uint32_t start=(((uint32_t)((int)clip->left*4)&4095u)<<12)|((uint32_t)((int)clip->top*4)&4095u);
    uint32_t end=(((uint32_t)(((int)clip->right+1)*4)&4095u)<<12)|((uint32_t)(((int)clip->bottom+1)*4)&4095u);
    append(&value,0xe7000000,0);append(&value,0xed000000u|start,end);*out=value;return true;
}
static bool coordinate(float x,int16_t *out) {
    if(!isfinite(x)||x< -2147483648.f||x>=2147483648.f)return false;
    uint16_t low=(uint16_t)(int32_t)x;
    *out=(int16_t)(low<=32767?(int)low:-1-(int)(65535-low));return true;
}
bool native_render_fade(const NativeFade *fade,const float bounds[4],NativeEffectVertex out[4]) {
    if(!fade||!bounds||!out||fade->mode<1||fade->mode>3)return false;
    if(fade->mode!=1&&!fade->duration)return false;
    int16_t edge[4];for(unsigned i=0;i<4;i++)if(!coordinate(bounds[i],&edge[i]))return false;
    unsigned ratio=fade->mode==1?0:((unsigned)fade->elapsed*255)/fade->duration;
    uint8_t alpha=(uint8_t)(fade->mode==1?255:fade->mode==2?255-ratio:ratio);
    NativeEffectVertex value[4]={0};
    for(unsigned i=0;i<4;i++) {
        value[i].x=edge[i>=2?1:0];value[i].y=edge[i==0||i==3?3:2];value[i].z=-1;
        memcpy(value[i].rgba,fade->rgb,3);value[i].rgba[3]=alpha;
    }
    memcpy(out,value,sizeof(value));return true;
}
static int16_t low_half(int32_t x){
    unsigned low=(uint16_t)x;return (int16_t)(low<=32767?(int)low:-1-(int)(65535-low));
}
static int interpolate(int16_t start,int16_t end,unsigned elapsed,unsigned duration){
    uint32_t bits=(uint32_t)((int32_t)end-start)*elapsed;int32_t product;
    memcpy(&product,&bits,4);return low_half(start+product/(int32_t)duration);
}
bool native_render_wipe(const NativeWipe *wipe,const float *sine,const float *cosine,NativeEffectVertex out[8]){
    if(!wipe||!sine||!cosine||!out||!wipe->fade.duration)return false;
    int x=interpolate(wipe->x[0],wipe->x[1],wipe->fade.elapsed,wipe->fade.duration);
    int y=interpolate(wipe->y[0],wipe->y[1],wipe->fade.elapsed,wipe->fade.duration);
    int radius=interpolate(wipe->radius[0],wipe->radius[1],wipe->fade.elapsed,wipe->fade.duration);
    int neg=low_half(-radius),low=wipe->fade.mode==2?-31:0,high=wipe->fade.mode==2?31:63;
    int px[8]={neg,radius,radius,neg,-2000,2000,2000,-2000};
    int py[8]={neg,neg,radius,radius,-2000,-2000,2000,2000};
    int st[8][2]={{low,63},{high,63},{high,0},{low,0},{0,0},{0,0},{0,0},{0,0}};
    float sn=sine[wipe->angle>>4],cs=cosine[wipe->angle>>4];
    if(!isfinite(sn)||!isfinite(cs))return false;
    NativeEffectVertex value[8]={0};
    for(unsigned i=0;i<8;i++){
        float a=(float)px[i]*cs,b=sn*(float)py[i],c=cs*(float)py[i],d=(float)px[i]*sn;
        float rx=a-b,ry=c+d;
        if(!isfinite(rx)||!isfinite(ry)||rx< -2147483648.f||rx>=2147483648.f||ry< -2147483648.f||ry>=2147483648.f)return false;
        value[i].x=low_half((int32_t)((uint32_t)(int32_t)rx+(uint32_t)x));
        value[i].y=low_half((int32_t)((uint32_t)(int32_t)ry+(uint32_t)y));value[i].z=-1;
        value[i].s=low_half(st[i][0]*32);value[i].t=low_half(st[i][1]*32);
        memcpy(value[i].rgba,wipe->fade.rgb,3);value[i].rgba[3]=255;
    }
    memcpy(out,value,sizeof(value));return true;
}
bool native_render_fade_draw(uint32_t vertices,NativeRenderPlan *out){
    if(!out)return false;
    NativeRenderPlan value={0};append(&value,0xfcffffff,0xfffe793c);append(&value,0xe200001c,0x005041c8);
    append(&value,0x01004008,vertices&0x1fffffffu);append(&value,0x06000204,0x406);*out=value;return true;
}
bool native_render_wipe_draw(uint32_t vertices,uint32_t texture,unsigned kind,NativeRenderPlan *out){
    if(!out)return false;
    NativeRenderPlan value={0};uint32_t v=vertices&0x1fffffffu;
    append(&value,0xfcffffff,0xfffe793c);append(&value,0xe200001c,0x00552048);append(&value,0x01008010,v);
    append(&value,0x06000802,0x0002080a);append(&value,0x06020a04,0x00040a0c);
    append(&value,0x06040c0e,0x00040e06);append(&value,0x06060800,0x00060e08);
    append(&value,0xe7000000,0);append(&value,0xfc127e24,0xfffff3f9);append(&value,0xe200001c,0x005041c8);
    append(&value,0xe3001201,0x2000);append(&value,0xfd700000,texture);
    append(&value,0xf5700000,kind?0x07058150:0x07098260);append(&value,0xe6000000,0);
    append(&value,0xf3000000,kind?0x073ff200:0x077ff100);append(&value,0xe7000000,0);
    append(&value,kind?0xf5680800:0xf5681000,kind?0x00058150:0x00098260);
    append(&value,0xf2000000,kind?0x0007c0fc:0x000fc0fc);append(&value,0xd7000002,UINT32_MAX);
    append(&value,0x01004008,v);append(&value,0x06000204,0x406);append(&value,0xd7000000,UINT32_MAX);
    append(&value,0xe3001201,0x2000);*out=value;return true;
}
static void target(NativeRenderPlan *p,const NativeRenderTarget *t){
    append(p,0xff000000u|((t->format&7u)<<21)|((t->size&3u)<<19)|((uint32_t)(t->width-1)&4095u),t->image&0x1fffffffu);
}
bool native_render_clear(const NativeRenderTarget *color,const NativeRenderTarget *depth,bool depth_only,
                        int32_t x,int32_t y,int32_t width,int32_t height,uint16_t fill,NativeRenderPlan *out){
    if(!out)return false;
    NativeRenderPlan v={0};
    if(!color||(depth_only&&!depth)){*out=v;return true;}
    uint32_t end=0xf6000000u|((((uint32_t)x+(uint32_t)width-1)&1023u)<<14)|((((uint32_t)y+(uint32_t)height-1)&1023u)<<2);
    uint32_t start=(((uint32_t)x&1023u)<<14)|(((uint32_t)y&1023u)<<2);
    append(&v,0xe7000000,0);append(&v,0xe3000a01,0x300000);append(&v,0xe200001c,0);
    if(depth){
        target(&v,depth);append(&v,0xf7000000,0xfffcfffc);append(&v,end,start);
        append(&v,0xe7000000,0);target(&v,color);
    }
    if(!depth_only){append(&v,0xe7000000,0);append(&v,0xf7000000,((uint32_t)fill<<16)|fill);append(&v,end,start);}
    *out=v;return true;
}
