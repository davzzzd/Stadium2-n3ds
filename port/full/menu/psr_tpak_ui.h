/* Drawing primitives for the port menu: anti-aliased rounded shapes and
 * Comic Helvetic text into the two screens' BGR8 buffers, which are stored
 * rotated like the 3DS framebuffers (column-major, bottom row first). No
 * 3DS calls here, so tests/tpak_menu_host.c renders the same menu on a PC. */
#include "psr_tpak_font.h"
#include <math.h>
static uint8_t *ui_bottom_pixels,*ui_top_pixels;
static inline uint8_t* ui_at(bool top,int x,int y) {
    return (top?ui_top_pixels:ui_bottom_pixels)+3*(x*240+239-y);
}
/* Rows of the bottom screen drawing may touch (a scrolling list); the
 * whole screen unless set. */
static int ui_clip_y0=0,ui_clip_y1=240;
/* Lo que baja todo lo que se dibuja en la pantalla de abajo (las piezas que
 * entran o salen deslizándose); 0 si nada se mueve. */
static int ui_shift_y=0;
static void ui_pixel(bool top,int x,int y,uint32_t rgb) {
    if(!top)y+=ui_shift_y;
    if((unsigned)x>=(unsigned)(top?400:320)||(unsigned)y>=240u)return;
    if(!top&&(y<ui_clip_y0||y>=ui_clip_y1))return;
    uint8_t* p=ui_at(top,x,y);
    p[0]=(uint8_t)rgb;p[1]=(uint8_t)(rgb>>8);p[2]=(uint8_t)(rgb>>16);
}
static void ui_blend_pixel(bool top,int x,int y,uint32_t rgb,unsigned alpha) {
    if(!top)y+=ui_shift_y;
    if(!alpha||(unsigned)x>=(unsigned)(top?400:320)||(unsigned)y>=240u)return;
    if(!top&&(y<ui_clip_y0||y>=ui_clip_y1))return;
    if(alpha>=255u){uint8_t* q=ui_at(top,x,y);q[0]=(uint8_t)rgb;q[1]=(uint8_t)(rgb>>8);q[2]=(uint8_t)(rgb>>16);return;}
    uint8_t* p=ui_at(top,x,y);
    const unsigned inverse=255u-alpha;
    p[0]=(uint8_t)((p[0]*inverse+(rgb&255u)*alpha+127u)/255u);
    p[1]=(uint8_t)((p[1]*inverse+((rgb>>8)&255u)*alpha+127u)/255u);
    p[2]=(uint8_t)((p[2]*inverse+((rgb>>16)&255u)*alpha+127u)/255u);
}
static void ui_box(bool top,int x,int y,int w,int h,uint32_t rgb) {
    for(int j=0;j<h;++j)for(int i=0;i<w;++i)ui_pixel(top,x+i,y+j,rgb);
}
static void ui_blend_box(bool top,int x,int y,int w,int h,uint32_t rgb,unsigned alpha) {
    for(int j=0;j<h;++j)for(int i=0;i<w;++i)ui_blend_pixel(top,x+i,y+j,rgb,alpha);
}
/* Coverage of pixel (px,py) by a rounded rectangle, 0..255: the distance to
 * the nearest corner circle, one pixel of ramp. */
static unsigned ui_round_cover(int px,int py,int x,int y,int w,int h,float r) {
    const float cx=px+0.5f,cy=py+0.5f;
    const float qx=fabsf(cx-(x+w*0.5f))-(w*0.5f-r),qy=fabsf(cy-(y+h*0.5f))-(h*0.5f-r);
    const float ox=qx>0?qx:0,oy=qy>0?qy:0;
    const float inside=(qx>qy?qx:qy)<0?(qx>qy?qx:qy):0;
    const float d=sqrtf(ox*ox+oy*oy)+inside-r;
    const float c=0.5f-d;
    return c<=0?0u:c>=1?255u:(unsigned)(c*255.0f);
}
static void ui_round(bool top,int x,int y,int w,int h,int r,uint32_t rgb,unsigned alpha) {
    if(w<=0||h<=0)return;
    if(r*2>w)r=w/2;
    if(r*2>h)r=h/2;
    for(int j=0;j<h;++j)for(int i=0;i<w;++i) {
        const bool corner=(i<r||i>=w-r)&&(j<r||j>=h-r);
        const unsigned c=corner?ui_round_cover(x+i,y+j,x,y,w,h,(float)r):255u;
        ui_blend_pixel(top,x+i,y+j,rgb,c*alpha/255u);
    }
}
/* A ring of `width` pixels just inside the rectangle's edge. */
static void ui_round_ring(bool top,int x,int y,int w,int h,int r,int width,uint32_t rgb) {
    for(int j=0;j<h;++j)for(int i=0;i<w;++i) {
        const unsigned outer=ui_round_cover(x+i,y+j,x,y,w,h,(float)r);
        const unsigned inner=ui_round_cover(x+i,y+j,x+width,y+width,w-2*width,h-2*width,
                                            (float)(r>width?r-width:0));
        if(outer>inner)ui_blend_pixel(top,x+i,y+j,rgb,outer-inner);
    }
}
/* A quarter ring opening upwards around (cx,cy): radius r to the middle of a
 * stroke `width` thick, one pixel of ramp on every edge. */
static void ui_arc(bool top,int cx,int cy,float r,float width,uint32_t rgb,unsigned alpha) {
    const int reach=(int)(r+width*0.5f)+2;
    for(int y=cy-reach;y<=cy;++y)for(int x=cx-reach;x<=cx+reach;++x) {
        const float dx=x+0.5f-cx,dy=y+0.5f-cy,d=sqrtf(dx*dx+dy*dy);
        float cover=fminf(r+width*0.5f-d,d-(r-width*0.5f))+0.5f;
        const float wedge=(-dy-fabsf(dx))*0.70710678f+0.5f;
        if(wedge<cover) cover=wedge;
        if(cover<=0.0f) continue;
        if(cover>1.0f) cover=1.0f;
        ui_blend_pixel(top,x,y,rgb,(unsigned)(cover*(float)alpha+0.5f));
    }
}static void ui_circle(bool top,int cx,int cy,int r,uint32_t rgb) {
    ui_round(top,cx-r,cy-r,2*r,2*r,r,rgb,255u);
}
/* An RGBA image at 1:1, faded by `alpha`. */
static void ui_image_rgba(bool top,int x,int y,int w,int h,const unsigned char* rgba,unsigned alpha) {
    for(int j=0;j<h;++j)for(int i=0;i<w;++i) {
        const unsigned char* p=rgba+4*(j*w+i);
        ui_blend_pixel(top,x+i,y+j,((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2],p[3]*alpha/255u);
    }
}
/* An RGB image at 1:1 with rounded corners, faded by `alpha`. */
static void ui_image_rgb_round(bool top,int x,int y,int w,int h,int r,const unsigned char* rgb,unsigned alpha) {
    for(int j=0;j<h;++j)for(int i=0;i<w;++i) {
        const unsigned char* p=rgb+3*(j*w+i);
        const bool corner=(i<r||i>=w-r)&&(j<r||j>=h-r);
        const unsigned c=corner?ui_round_cover(x+i,y+j,x,y,w,h,(float)r):255u;
        ui_blend_pixel(top,x+i,y+j,((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2],c*alpha/255u);
    }
}
/* A coverage-only icon (A, B, START) in one colour. */
static void ui_icon(bool top,int x,int y,int w,int h,const unsigned char* coverage,uint32_t rgb) {
    for(int j=0;j<h;++j)for(int i=0;i<w;++i)ui_blend_pixel(top,x+i,y+j,rgb,coverage[j*w+i]);
}
static uint32_t ui_mix(uint32_t a,uint32_t b,float t) {
    uint32_t out=0;
    for(int shift=0;shift<24;shift+=8) {
        const float ca=(float)((a>>shift)&255u),cb=(float)((b>>shift)&255u);
        out|=(uint32_t)(ca+(cb-ca)*t+0.5f)<<shift;
    }
    return out;
}
/* Codes 32-126 and Latin-1 160-255 (psr_tpak_font.h); anything else is '?'. */
static const TpakGlyph* ui_glyph(unsigned font,unsigned c) {
    const unsigned index=c>=32u&&c<=126u?c-32u:c>=160u&&c<=255u?95u+c-160u:(unsigned)('?'-32);
    return &tpak_glyphs[font][index];
}
/* One character of a UTF-8 string (the menu's texts, Spanish included):
 * its Latin-1 code, *p moved past it. */
static unsigned ui_next_char(const unsigned char** p) {
    const unsigned char c=**p;
    if(c<0x80u){++*p;return c;}
    if((c==0xC2u||c==0xC3u)&&((*p)[1]&0xC0u)==0x80u){
        const unsigned code=((c&0x1Fu)<<6)|((*p)[1]&0x3Fu);*p+=2;return code;
    }
    /* Versión japonesa: kana, kanji y signos japoneses (3 bytes). */
    if((c&0xF0u)==0xE0u&&((*p)[1]&0xC0u)==0x80u&&((*p)[2]&0xC0u)==0x80u){
        const unsigned code=((c&0x0Fu)<<12)|(((*p)[1]&0x3Fu)<<6)|((*p)[2]&0x3Fu);*p+=3;return code;
    }
    ++*p;while((**p&0xC0u)==0x80u)++*p;
    return '?';
}
/* Set by the menu view while it draws in another language: every text passes
 * through it (a lookup by the English text). */
static const char* (*ui_translate)(const char*);
static const char* ui_tr(const char* value) { return ui_translate&&value?ui_translate(value):value; }
static int ui_text_width(const char* value,unsigned font) {
    int w=0;
    for(const unsigned char* c=(const unsigned char*)ui_tr(value);*c;)w+=ui_glyph(font,ui_next_char(&c))->advance;
    return w;
}
/* Top of the line cell that centres the font's capitals on `centre_y`. */
static int ui_text_top(unsigned font,int centre_y) {
    const TpakGlyph* h=ui_glyph(font,'H');
    return centre_y-(h->yoff+h->height/2);
}
/* align: 0 left of x, 1 centred on x, 2 right of x. Text past max_width is
 * cut at a whole character. */
static void ui_text(bool top,int x,int y,const char* value,uint32_t color,unsigned font,int max_width,int align) {
    value=ui_tr(value);
    const unsigned char* end=(const unsigned char*)value;
    int width=0;
    while(*end) {
        const unsigned char* next=end;
        const int advance=ui_glyph(font,ui_next_char(&next))->advance;
        if(width+advance>max_width)break;
        width+=advance;end=next;
    }
    if(align==1)x-=width/2;
    else if(align==2)x-=width;
    for(const unsigned char* c=(const unsigned char*)value;c<end;) {
        const TpakGlyph* g=ui_glyph(font,ui_next_char(&c));
        for(unsigned row=0;row<g->height;++row)for(unsigned col=0;col<g->width;++col)
            ui_blend_pixel(top,x+g->xoff+(int)col,y+g->yoff+(int)row,color,
                           tpak_font_bitmap[g->offset+row*g->width+col]);
        x+=g->advance;
    }
}
