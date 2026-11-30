/* Standalone experiment. Links Citro3D/libctru, native mesh and animation.
 * No guest memory, F3DEX2 interpreter, RDP planner or game runtime. */
#include <3ds.h>
#include <citro3d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "native_mesh.h"
#include "native_animation.h"
#include "native_surface.h"
#define DIR "sdmc:/3ds/PokemonStadium2/native-viewer/"
#define TRANSFER (GX_TRANSFER_FLIP_VERT(0)|GX_TRANSFER_OUT_TILED(0)|GX_TRANSFER_RAW_COPY(0)|GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8)|GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8)|GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))
extern const uint8_t viewer_shbin[],viewer_shbin_end[];
extern void C3Di_RenderQueueWaitDone(void);
static NativeMesh mesh;
static NativeAnimation animation;
static NativeSurface surface;
static NativePose pose;
static NativeVertex *vertices;
static C3D_Tex *textures;
static unsigned texture_count;
static DVLB_s *binary;
static shaderProgram_s program;
static bool program_ready;
static C3D_RenderTarget *target;
static int projection_uniform,model_uniform;
static unsigned shot_index;
static bool screenshot(void) {
    uint32_t *rgba=linearAlloc(240*400*4);if(!rgba)return false;
    C3Di_RenderQueueWaitDone();
    const uint32_t mark=0x5a17c3e1;
    rgba[240*400-1]=mark;GSPGPU_FlushDataCache(rgba,240*400*4);
    C3D_SyncDisplayTransfer(target->frameBuf.colorBuf,GX_BUFFER_DIM(240,400),rgba,GX_BUFFER_DIM(240,400),
        GX_TRANSFER_OUT_TILED(0)|GX_TRANSFER_RAW_COPY(0)|GX_TRANSFER_FLIP_VERT(0)|GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8)|GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8));
    GSPGPU_InvalidateDataCache(rgba,240*400*4);
    unsigned waits=0;
    while(rgba[240*400-1]==mark&&waits++<80){svcSleepThread(25000);GSPGPU_InvalidateDataCache(rgba,240*400*4);}
    if(rgba[240*400-1]==mark){linearFree(rgba);return false;}
    char path[160];FILE *f=NULL;
    /* Preserve screenshots across launches. */
    do {snprintf(path,sizeof(path),DIR "native-%03u.bmp",++shot_index);f=fopen(path,"rb");if(f)fclose(f);}while(f&&shot_index<10000);
    if(f){linearFree(rgba);return false;}
    f=fopen(path,"wb");if(!f){linearFree(rgba);return false;}
    static const uint8_t header[54]={'B','M',0x36,0x65,0x04,0,0,0,0,0,54,0,0,0,40,0,0,0,
        0x90,1,0,0,0xf0,0,0,0,1,0,24,0,0,0,0,0,0,0x65,4,0,0x13,0x0b,0,0,0x13,0x0b,0,0,0,0,0,0,0,0,0,0};
    bool ok=fwrite(header,1,54,f)==54;uint8_t row[1200];
    for(unsigned y=0;y<240&&ok;y++) {
        for(unsigned x=0;x<400;x++){uint32_t p=rgba[x*240+y];row[3*x]=p>>8;row[3*x+1]=p>>16;row[3*x+2]=p>>24;}
        ok=fwrite(row,1,1200,f)==1200;
    }
    if(fclose(f))ok=false;linearFree(rgba);return ok;
}
static void cleanup(void) {
    for(unsigned i=0;i<texture_count;i++)C3D_TexDelete(&textures[i]);
    free(textures);if(vertices)linearFree(vertices);
    if(program_ready)shaderProgramFree(&program);
    if(binary)DVLB_Free(binary);
    if(target)C3D_RenderTargetDelete(target);
    native_mesh_free(&mesh);
    native_animation_free(&animation);
    native_surface_free(&surface);
}
static bool scene_init(char *error,size_t cap) {
    if(!native_mesh_load(DIR "bulbasaur.psnm",&mesh,error,cap))return false;
    if(!native_animation_load(DIR "bulbasaur.psna",mesh.header->vertices,&animation,error,cap))return false;
    if(!native_surface_load(DIR "bulbasaur.psns",&mesh,&animation,&surface,error,cap))return false;
    target=C3D_RenderTargetCreate(240,400,GPU_RB_RGBA8,GPU_RB_DEPTH24_STENCIL8);
    if(!target){snprintf(error,cap,"No render target");return false;}
    C3D_RenderTargetSetOutput(target,GFX_TOP,GFX_LEFT,TRANSFER);
    binary=DVLB_ParseFile((uint32_t*)viewer_shbin,viewer_shbin_end-viewer_shbin);
    if(!binary||shaderProgramInit(&program)<0){snprintf(error,cap,"No shader program");return false;}
    program_ready=true;
    if(shaderProgramSetVsh(&program,&binary->DVLE[0])<0){snprintf(error,cap,"Invalid vertex shader");return false;}
    C3D_BindProgram(&program);
    projection_uniform=shaderInstanceGetUniformLocation(program.vertexShader,"projection");
    model_uniform=shaderInstanceGetUniformLocation(program.vertexShader,"modelView");
    if(projection_uniform<0||model_uniform<0){snprintf(error,cap,"Missing shader uniforms");return false;}
    vertices=linearAlloc(mesh.header->vertices*sizeof(*vertices));
    textures=calloc(mesh.header->textures,sizeof(*textures));
    if(!vertices||!textures){snprintf(error,cap,"No mesh GPU memory");return false;}
    memcpy(vertices,mesh.vertices,mesh.header->vertices*sizeof(*vertices));
    for(unsigned i=0;i<mesh.header->textures;i++) {
        const NativeTexture *t=&mesh.textures[i];unsigned w=native_texture_size(t->width),h=native_texture_size(t->height);
        if(!C3D_TexInit(&textures[i],w,h,GPU_RGBA8)){snprintf(error,cap,"No texture memory");return false;}
        texture_count++;
        if(!native_texture_swizzle(t,mesh.pixels+t->offset,textures[i].data,(size_t)w*h)){snprintf(error,cap,"Invalid texture layout");return false;}
        C3D_TexSetWrap(&textures[i],GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
        C3D_TexSetFilter(&textures[i],GPU_LINEAR,GPU_LINEAR);C3D_TexFlush(&textures[i]);
    }
    for(unsigned i=0;i<mesh.header->batches;i++) {
        const NativeBatch *b=&mesh.batches[i];const NativeTexture *t=&mesh.textures[b->texture];
        for(unsigned j=b->first;j<b->first+b->count;j++) {
            native_texture_uv(t,mesh.vertices[j].uv,vertices[j].uv);
        }
    }
    GSPGPU_FlushDataCache(vertices,mesh.header->vertices*sizeof(*vertices));
    C3D_AttrInfo *a=C3D_GetAttrInfo();AttrInfo_Init(a);
    AttrInfo_AddLoader(a,0,GPU_FLOAT,3);AttrInfo_AddLoader(a,1,GPU_FLOAT,2);AttrInfo_AddLoader(a,2,GPU_FLOAT,4);
    C3D_BufInfo *b=C3D_GetBufInfo();BufInfo_Init(b);BufInfo_Add(b,vertices,sizeof(*vertices),3,0x210);
    for(unsigned i=0;i<6;i++)C3D_TexEnvInit(C3D_GetTexEnv(i));
    C3D_TexEnv *e=C3D_GetTexEnv(0);C3D_TexEnvSrc(e,C3D_RGB,GPU_TEXTURE0,GPU_PRIMARY_COLOR,0);C3D_TexEnvFunc(e,C3D_RGB,GPU_MODULATE);
    C3D_TexEnvSrc(e,C3D_Alpha,GPU_PRIMARY_COLOR,0,0);C3D_TexEnvFunc(e,C3D_Alpha,GPU_REPLACE);
    C3D_TexEnvBufUpdate(C3D_Both,0);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);C3D_DepthMap(true,-1,0);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
    return true;
}
int main(void) {
    gfxInitDefault();consoleInit(GFX_BOTTOM,NULL);gfxSet3D(false);osSetSpeedupEnable(true);
    bool gpu=C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);char error[160]="Citro3D init failed";
    if(!gpu||!scene_init(error,sizeof(error))) {
        printf("Visor nativo: error\n%s\n\nSTART para salir.\n",error);
        while(aptMainLoop()){hidScanInput();if(hidKeysDown()&KEY_START)break;gspWaitForVBlank();}
        if(gpu){cleanup();C3D_Fini();}gfxExit();return 1;
    }
    FILE *log=fopen(DIR "viewer.log","a");
    if(log){fprintf(log,"native viewer v6 (inline light clamps): bones=%lu clips=%lu animation_bytes=%lu vertices=%lu triangles=%lu batches=%lu textures=%lu bytes=%lu\n",
        (unsigned long)animation.header->bones,(unsigned long)animation.header->clips,(unsigned long)animation.header->bytes,
        (unsigned long)mesh.header->vertices,(unsigned long)mesh.header->vertices/3,(unsigned long)mesh.header->batches,
        (unsigned long)mesh.header->textures,(unsigned long)mesh.size);fflush(log);}
    C3D_Mtx projection;Mtx_PerspTilt(&projection,C3D_AngleFromDegrees(40),C3D_AspectRatioTop,.1f,50,false);
    float yaw=0,pitch=.12f,distance=3.7f,frame=0,animation_ms=0,light_ms=0,azimuth=-.5f;
    float idle_clock=0,blink_age=-1,blink_frame=-1;bool spin=false,linear=true,paused=false;unsigned clip=0,eye_texture=7;
    uint64_t last=osGetTime(),window=last;unsigned frames=0;float fps=0;const char *shot="";
    while(aptMainLoop()) {
        hidScanInput();u32 down=hidKeysDown(),held=hidKeysHeld();if(down&KEY_START)break;
        uint64_t now=osGetTime();float dt=(now-last)/1000.f;if(dt>.1f)dt=.1f;last=now;
        circlePosition pad;hidCircleRead(&pad);
        yaw+=dt*(pad.dx/156.f*2+(held&KEY_DRIGHT?1.5f:0)-(held&KEY_DLEFT?1.5f:0)+(spin?.6f:0));
        pitch+=dt*(-pad.dy/156.f*1.5f+(held&KEY_DDOWN?1:0)-(held&KEY_DUP?1:0));
        if(pitch>1.4f)pitch=1.4f;if(pitch<-1.4f)pitch=-1.4f;
        distance+=dt*((held&KEY_L?2:0)-(held&KEY_R?2:0));if(distance<2.4f)distance=2.4f;if(distance>8)distance=8;
        if(down&KEY_A)spin=!spin;
        if(down&KEY_B){yaw=0;pitch=.12f;distance=3.7f;spin=false;azimuth=-.5f;frame=animation.clips[clip].start;idle_clock=0;blink_age=-1;}
        if(down&KEY_X){clip=(clip+1)%animation.header->clips;frame=animation.clips[clip].start;idle_clock=0;blink_age=-1;}
        if(down&KEY_SELECT)paused=!paused;
        if(!paused)frame=native_animation_frame(&animation.clips[clip],frame+dt*30);
        if(!paused){idle_clock=fmodf(idle_clock+dt,4.f);if(blink_age>=0)blink_age+=dt*30;}
        if(down&KEY_ZL)blink_age=0;
        if(blink_age>=surface.tracks[surface.header->blink_track].frames)blink_age=-1;
        blink_frame=blink_age;
        /* Native viewer demo cadence; the original battle's blink scheduler
         * is not linked. The 11-frame expression itself comes from the ROM. */
        if(blink_frame<0&&clip==0&&idle_clock>=3.6f)blink_frame=(idle_clock-3.6f)*30;
        if(held&KEY_TOUCH){touchPosition touch;hidTouchRead(&touch);azimuth=(touch.px/320.f)*6.283185307179586f-3.141592653589793f;}
        if(down&KEY_Y){linear=!linear;for(unsigned i=0;i<texture_count;i++)C3D_TexSetFilter(&textures[i],linear?GPU_LINEAR:GPU_NEAREST,linear?GPU_LINEAR:GPU_NEAREST);}
        if(!C3D_FrameBegin(C3D_FRAME_SYNCDRAW))continue;
        uint64_t animation_tick=svcGetSystemTick();
        native_animation_evaluate(&animation,clip,frame,&pose);native_animation_apply(&animation,&pose,vertices);
        uint64_t light_tick=svcGetSystemTick();
        NativeLight light={{0,0,0},{.35f,.35f,.35f},{.65f,.65f,.65f}};native_light_direction(yaw,pitch,azimuth,light.direction);
        native_surface_light(&surface,&animation,&pose,&light,vertices);
        light_ms=(svcGetSystemTick()-light_tick)*1000.f/SYSCLOCK_ARM11;
        GSPGPU_FlushDataCache(vertices,mesh.header->vertices*sizeof(*vertices));
        animation_ms=(svcGetSystemTick()-animation_tick)*1000.f/SYSCLOCK_ARM11;
        C3D_RenderTargetClear(target,C3D_CLEAR_ALL,0x202833ff,0);C3D_FrameDrawOn(target);
        C3D_Mtx model;Mtx_Identity(&model);Mtx_Translate(&model,0,0,-distance,true);Mtx_RotateX(&model,pitch,true);Mtx_RotateY(&model,yaw,true);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,projection_uniform,&projection);C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,model_uniform,&model);
        for(unsigned i=0;i<mesh.header->batches;i++) {
            const NativeBatch *b=&mesh.batches[i];unsigned texture=native_surface_texture(&surface,&mesh,i,clip,frame,blink_frame);
            if(surface.animated[i])eye_texture=texture;
            C3D_TexBind(0,&textures[texture]);C3D_DrawArrays(GPU_TRIANGLES,b->first,b->count);
        }
        C3D_FrameEnd(0);
        if(down&KEY_ZR)shot=screenshot()?"Captura guardada":"Fallo al guardar captura";
        frames++;
        if(now-window>=1000) {
            fps=frames*1000.f/(now-window);frames=0;window=now;
            printf("\x1b[HVisor nativo v6 - Bulbasaur\n\n30 huesos / luz dinamica\nClip %u/7 | frame %.1f/%lu %s  \n%lu triangulos / %lu texturas\n%.1f FPS | GPU %.3f ms\nCitro3D CPU %.3f ms\nPose+luz+cache %.3f ms\nLuz CPU %.3f ms | ojos %u  \n\nStick / cruceta: girar\nL/R: zoom | A: giro %s\nX: clip | SELECT: pausa\nB: reiniciar | Y: %s\nTocar abajo: mover luz\nZL: parpadeo | ZR: captura\nSTART: salir\n\n%-32s\n",
                clip+1,frame,(unsigned long)animation.clips[clip].frames,paused?"PAUSA":"     ",
                (unsigned long)mesh.header->vertices/3,(unsigned long)mesh.header->textures,fps,C3D_GetDrawingTime(),C3D_GetProcessingTime(),animation_ms,light_ms,eye_texture,spin?"SI":"NO",linear?"lineal":"pixel",shot);
            if(log){fprintf(log,"fps=%.2f gpu_ms=%.4f cpu_ms=%.4f anim_ms=%.4f light_ms=%.4f clip=%u frame=%.3f paused=%u yaw=%.3f pitch=%.3f distance=%.3f lamp=%.3f eye=%u blink=%.3f\n",fps,C3D_GetDrawingTime(),C3D_GetProcessingTime(),animation_ms,light_ms,clip,frame,paused,yaw,pitch,distance,azimuth,eye_texture,blink_frame);fflush(log);}
        }
    }
    C3Di_RenderQueueWaitDone();if(log)fclose(log);cleanup();C3D_Fini();gfxExit();return 0;
}
