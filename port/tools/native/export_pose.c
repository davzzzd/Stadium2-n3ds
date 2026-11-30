/* Offline conversion of a supported lit Pokemon from a PS2D snapshot.
 * The 3DS viewer never links this converter, psr_gfx, RDP or librecomp. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "native_mesh.h"
#define PSR_GFX_NATIVE_EXPORT
#include "psr_gfx.c"
enum { MAX_VERTS=196608,MAX_BATCHES=4096,MAX_TEX=256 };
static NativeVertex vertices[MAX_VERTS];static NativeBatch batches[MAX_BATCHES];
static NativeTexture textures[MAX_TEX];static uint8_t *pixels[MAX_TEX];
static unsigned nv,nb,nt,rejected,unsupported;
static bool nonwhite_primitive;
typedef struct { float local[3]; uint32_t address; float model[16]; } SourceVertex;
static SourceVertex sources[65536],ordered_sources[MAX_VERTS];
static unsigned source_count;
static void die(const char *why) {fprintf(stderr,"export: %s\n",why);exit(2);}
void ps2_native_vertex(PsrVertex *v,const float *local,uint32_t address,const float *model) {
    if(source_count==65535)die("Too many source vertices");
    SourceVertex *p=&sources[++source_count];
    memcpy(p->local,local,12);p->address=address;memcpy(p->model,model,64);
    v->xform=(uint16_t)source_count;
}
void psr_log(const char *fmt,...) {(void)fmt;}
void psr_gpu_target(uint32_t a,unsigned w,unsigned size,unsigned h) {(void)a;(void)w;(void)size;(void)h;}
void psr_gpu_depth_clear(void) {}
void psr_gpu_clear_color(uint32_t rgba) {(void)rgba;}
void psr_gpu_triangle(const PsrVertex v[3],const PsrDrawState *d,bool rect) {(void)v;(void)d;(void)rect;}
void psr_gpu_sync_range(uint8_t *r,uint32_t a,uint32_t bytes) {(void)r;(void)a;(void)bytes;}
void psr_gpu_readback(uint8_t *r) {(void)r;}
static bool inverse(const float *m,double out[16]) {
    double a[4][8];
    for(unsigned i=0;i<4;i++)for(unsigned j=0;j<8;j++)a[i][j]=j<4?m[i*4+j]:j-4==i;
    for(unsigned c=0;c<4;c++) {
        unsigned p=c;for(unsigned i=c+1;i<4;i++)if(fabs(a[i][c])>fabs(a[p][c]))p=i;
        if(fabs(a[p][c])<1e-12)return false;
        for(unsigned j=0;j<8;j++){double t=a[c][j];a[c][j]=a[p][j];a[p][j]=t;}
        double div=a[c][c];for(unsigned j=0;j<8;j++)a[c][j]/=div;
        for(unsigned i=0;i<4;i++)if(i!=c){double k=a[i][c];for(unsigned j=0;j<8;j++)a[i][j]-=k*a[c][j];}
    }
    for(unsigned i=0;i<4;i++)for(unsigned j=0;j<4;j++)out[i*4+j]=a[i][j+4];
    return true;
}
static unsigned material_texture(const PsrDrawState *d) {
    unsigned w=1,h=1;
    const PsrTile *t=&d->tiles[d->tile];
    if(d->texture) {
        psr_gfx_tmem_sync();psr_texture_extent(t,&w,&h);
        if(!(t->cms&2)||!(t->cmt&2)||t->uls||t->ult||t->shifts||t->shiftt)
            die("This exporter supports clamp textures without tile transforms only");
    }
    size_t bytes=(size_t)w*h*4;
    uint8_t *p=malloc(bytes);if(!p)die("Texture allocation failed");
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++) {
        uint32_t word=d->texture?psr_texture_pixel(d,d->tile,x,y):0xffffffffu;
        for(unsigned ch=0;ch<4;ch++)p[4*(y*w+x)+ch]=(word>>(24-8*ch))&255;
    }
    for(unsigned i=0;i<nt;i++)if(textures[i].width==w&&textures[i].height==h&&!memcmp(p,pixels[i],bytes)){free(p);return i;}
    if(nt==MAX_TEX)die("Too many textures");
    textures[nt]=(NativeTexture){w,h,0,(uint32_t)bytes};pixels[nt]=p;return nt++;
}
void ps2_native_capture(const PsrVertex *v,const PsrDrawState *d,bool rect,const float *projection) {
    if(rect||(d->geometry&0x20001u)!=0x20001u){rejected++;return;}
    bool textured=d->texture&&d->combine_h==0x0011fe04u&&d->combine_l==0xfffff3f8u;
    bool plain=!d->texture&&d->combine_h==0x00fffe04u&&d->combine_l==0xfffdf7f8u;
    if((!textured&&!plain)||d->other_l!=0x0c192078u) {
        if(!unsupported++)fprintf(stderr,"unsupported lit material %08X/%08X mode %08X\n",d->combine_h,d->combine_l,d->other_l);
        return;
    }
    double inv[16];if(!inverse(projection,inv))die("Singular projection");
    if(d->primitive!=0xffffffffu)nonwhite_primitive=true;
    unsigned tex=material_texture(d);
    if(nv+3>MAX_VERTS)die("Too many vertices");
    if(!nb||batches[nb-1].texture!=tex) {
        if(nb==MAX_BATCHES)die("Too many batches");
        batches[nb++]=(NativeBatch){nv,0,tex,0};
    }
    for(unsigned i=0;i<3;i++) {
        ordered_sources[nv]=sources[v[i].xform];
        NativeVertex *out=&vertices[nv++];double p[4]={0};
        for(unsigned j=0;j<4;j++)for(unsigned k=0;k<4;k++)p[j]+=v[i].p[k]*inv[k*4+j];
        if(fabs(p[3])<1e-9)die("Non-affine model vertex");
        for(unsigned j=0;j<3;j++)out->position[j]=p[j]/p[3];
        for(unsigned j=0;j<2;j++)out->uv[j]=textured?(v[i].uv[j]+.5f)/(j?textures[tex].height:textures[tex].width):.5f;
        for(unsigned ch=0;ch<3;ch++)out->color[ch]=v[i].color[ch]*((d->primitive>>(24-8*ch))&255)/255.f;
        /* ALPHA_CVG_SEL without CVG_X_ALPHA: the body's coverage is opaque. */
        out->color[3]=1;
    }
    batches[nb-1].count+=3;
}
int main(int argc,char **argv) {
    if(argc!=3&&argc!=4){fprintf(stderr,"usage: export_pose snapshot.bin output.pnm [sources.bin]\n");return 2;}
    uint32_t head[20];uint8_t *r=malloc(0x800000);FILE *f=fopen(argv[1],"rb");
    if(!r||!f||fread(head,4,20,f)!=20||head[0]!=0x44325350u||fread(r,1,0x800000,f)!=0x800000||fgetc(f)!=EOF)die("Invalid PS2D dump");
    fclose(f);PsrGfxStats st={0};
    if(!psr_gfx_execute(r,head+4,&st)||st.errors||st.unknown||unsupported||!nv)die("Unsupported or incomplete snapshot; output not written");
    float lo[3]={INFINITY,INFINITY,INFINITY},hi[3]={-INFINITY,-INFINITY,-INFINITY};
    for(unsigned i=0;i<nv;i++)for(unsigned j=0;j<3;j++){float p=vertices[i].position[j];if(p<lo[j])lo[j]=p;if(p>hi[j])hi[j]=p;}
    float extent=0;for(unsigned j=0;j<3;j++)if(hi[j]-lo[j]>extent)extent=hi[j]-lo[j];
    if(!isfinite(extent)||extent<1e-6)die("Degenerate model");
    for(unsigned i=0;i<nv;i++)for(unsigned j=0;j<3;j++)vertices[i].position[j]=(vertices[i].position[j]-(hi[j]+lo[j])*.5f)*2/extent;
    NativeHeader h={0};h.magic=NATIVE_MAGIC;h.version=1;h.header_bytes=64;h.vertices=nv;h.batches=nb;h.textures=nt;h.vertex_offset=64;
    h.batch_offset=h.vertex_offset+nv*sizeof(NativeVertex);h.texture_offset=h.batch_offset+nb*sizeof(NativeBatch);
    h.pixel_offset=h.texture_offset+nt*sizeof(NativeTexture);
    for(unsigned i=0;i<nt;i++){textures[i].offset=h.pixel_bytes;h.pixel_bytes+=textures[i].bytes;}
    h.file_bytes=h.pixel_offset+h.pixel_bytes;
    f=fopen(argv[2],"wb");if(!f)die("Cannot create mesh");
    bool ok=fwrite(&h,sizeof(h),1,f)==1&&fwrite(vertices,sizeof(*vertices),nv,f)==nv&&fwrite(batches,sizeof(*batches),nb,f)==nb&&fwrite(textures,sizeof(*textures),nt,f)==nt;
    for(unsigned i=0;i<nt&&ok;i++)ok=fwrite(pixels[i],1,textures[i].bytes,f)==textures[i].bytes;
    if(fclose(f)||!ok)die("Cannot write complete mesh");
    if(argc==4) {
        f=fopen(argv[3],"wb");if(!f)die("Cannot create sources");
        ok=fwrite(ordered_sources,sizeof(*ordered_sources),nv,f)==nv;
        if(fclose(f)||!ok)die("Cannot write sources");
    }
    printf("{\"retrace\":%u,\"vertices\":%u,\"triangles\":%u,\"batches\":%u,\"textures\":%u,\"bytes\":%u,\"white_primitive\":%s,\"skipped_scene_triangles\":%u,\"source_bounds\":[[%g,%g,%g],[%g,%g,%g]]}\n",head[2],nv,nv/3,nb,nt,h.file_bytes,nonwhite_primitive?"false":"true",rejected,lo[0],lo[1],lo[2],hi[0],hi[1],hi[2]);
    return 0;
}
