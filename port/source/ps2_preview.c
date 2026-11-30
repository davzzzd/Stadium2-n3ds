#include "ps2_preview.h"
#include <string.h>
static bool draw(unsigned width,const uint8_t *ram,size_t ram_size,uint32_t address,uint8_t *frame,size_t frame_size){
    if(!frame||frame_size<width*240u*3u)return false;
    memset(frame,0,width*240u*3u);
    if(!address)return true;
    uint32_t offset=address&0x1fffffffu;
    if(!ram||(offset&3u)||ram_size<114704u||offset>ram_size-114704u)return false;
    uint32_t count,pointer,dimensions;
    memcpy(&count,ram+offset,4);memcpy(&pointer,ram+offset+4,4);memcpy(&dimensions,ram+offset+8,4);
    if(count!=1||pointer!=16||dimensions!=0x010000e0u)return false;
    for(unsigned y=0;y<224;y++)for(unsigned x=0;x<256;x++){
        uint16_t pixel;memcpy(&pixel,ram+((offset+16+(y*256+x)*2)^2u),2);
        if(!(pixel&1u))continue;
        uint8_t *dest=frame+((x+(width-256)/2)*240+239-(y+8))*3;
        dest[0]=((pixel>>1)&31u)*255u/31u;dest[1]=((pixel>>6)&31u)*255u/31u;dest[2]=((pixel>>11)&31u)*255u/31u;
    }
    return true;
}

bool ps2_preview_draw(const uint8_t *ram,size_t size,uint32_t address,uint8_t *frame,size_t capacity){return draw(320,ram,size,address,frame,capacity);}
bool ps2_preview_draw_top(const uint8_t *ram,size_t size,uint32_t address,uint8_t *frame,size_t capacity){return draw(400,ram,size,address,frame,capacity);}
