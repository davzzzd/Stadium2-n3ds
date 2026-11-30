#include "ps2_boot.h"
#include "ps2_boot.generated.h"
#include "ps2_game.generated.h"
#include "recomp.h"
#include "funcs.h"
#include <setjmp.h>
#include <string.h>
#include <stdlib.h>
#ifdef PS2_THREADS_DIAGNOSTIC
#include "ps2_threads.h"
#endif
static jmp_buf stop;
static bool active,cart_initialized;
static Ps2BootResult result;
static recomp_context cpu;
static Ps2Rom *rom;
static uint8_t *memory;
static unsigned diagnostic_mode;
#ifdef PS2_LOOP_DIAGNOSTIC
static uint32_t pi_status_shadow,cart_word_shadow;
#endif
#ifdef PS2_IDLE_DIAGNOSTIC
static bool idle_running;
static uint32_t idle_threads,idle_dma,idle_cache,idle_events;
static void idle_start(uint32_t);
#endif
void ps2_boot_fail(const char *service,uint32_t detail){
#ifdef PS2_THREADS_DIAGNOSTIC
    ps2_threads_fault(service,detail);
#endif
    if(!active)abort();
    result.ready=false;result.stage=service;result.detail=detail;longjmp(stop,2);
}
void *ps2_entry_mem(uint8_t *ram,uint32_t address,unsigned width){
#ifdef PS2_LOOP_DIAGNOSTIC
    if(ram==memory&&diagnostic_mode>=6&&width==4){
        if(address==0xa4600010u){++result.pi_status_accesses;return &pi_status_shadow;}
        if(address==0xb0000e38u){++result.cart_word_accesses;return &cart_word_shadow;}
    }
#endif
#ifdef PS2_SCENE_INIT_DIAGNOSTIC
    if(ram==memory&&diagnostic_mode>=14&&width==4&&address==0x83f003f0u)address=ps2_overlay_data_address(address);
#endif
    uint32_t offset=address&0x1fffffffu;
    if(ram!=memory||!width||width>8||(width&(width-1u))||offset>PS2_RAM_SIZE-width||(offset&(width-1u)))ps2_boot_fail("Acceso de memoria",address);
    return ram+offset;
}
static uint32_t rd(uint32_t a){return *(uint32_t*)ps2_entry_mem(memory,a,4);}
static void wr(uint32_t a,uint32_t v){*(uint32_t*)ps2_entry_mem(memory,a,4)=v;}
static uint16_t rh(uint32_t a){return *(uint16_t*)ps2_entry_mem(memory,a^2u,2);}
static void wh(uint32_t a,uint16_t v){*(uint16_t*)ps2_entry_mem(memory,a^2u,2)=v;}
static void wb(uint32_t a,uint8_t v){*(uint8_t*)ps2_entry_mem(memory,a^3u,1)=v;}
static void range(uint32_t a,size_t size){uint32_t offset=a&0x1fffffffu;if(offset>PS2_RAM_SIZE||size>PS2_RAM_SIZE-offset)ps2_boot_fail("Rango de memoria",a);}
void ps2_boot_checkpoint(uint32_t pc){if(++result.checkpoints>1000000u)ps2_boot_fail("Presupuesto de ejecucion",pc);if(!(result.checkpoints&1023u))ps2_boot_yield();}
void recomp_cf_note(const char *kind,uint32_t a,uint32_t b,uint32_t c,recomp_context *ctx){(void)b;(void)c;(void)ctx;ps2_boot_fail(kind,a);}
void recomp_handle_tailcalls(uint8_t *ram,recomp_context *ctx){
    unsigned budget=64;
    while(ctx->tailcall_pending){
        if(!budget--)ps2_boot_fail("Demasiados saltos",ctx->tailcall_target);
        uint32_t target=ctx->tailcall_target;recomp_func_t *fn=ctx->tailcall_func?ctx->tailcall_func:get_function((int32_t)target);
        ctx->tailcall_pending=0;ctx->tailcall_target=0;ctx->tailcall_func=NULL;fn(ram,ctx);
    }
}
void __osInitialize_common_recomp(uint8_t *ram,recomp_context *ctx){
    (void)ram;result.stage="Sistema inicializado";ctx->status_reg|=0x20000000u;ctx->cop0_regs[18]=0x04900000u;
    wr(0x80000300u,1);wr(0x8000030cu,0);wr(0x80000318u,PS2_RAM_SIZE);memset(memory+0x31cu,0,64);
    uint64_t clock=((uint64_t)rd(PS2_ADDR_osClockRate)<<32)|rd(PS2_ADDR_osClockRate+4);clock=clock*3u/4u;
    wr(PS2_ADDR_osClockRate,(uint32_t)(clock>>32));wr(PS2_ADDR_osClockRate+4,(uint32_t)clock);
    wr(PS2_ADDR_osViClock,48681812u);wr(PS2_ADDR___OSGlobalIntMask,0x003fff01u);
    const uint32_t vectors[]={0,0x80,0x100,0x180};
    for(unsigned i=0;i<4;i++)memcpy(memory+vectors[i],memory+(PS2_ADDR___osExceptionPreamble&0x1fffffffu),16);
    const uint32_t domains[]={PS2_ADDR___Dom1SpeedParam,PS2_ADDR___Dom2SpeedParam};
    for(unsigned i=0;i<2;i++){range(domains[i],0x74);wb(domains[i]+4,7);wb(domains[i]+5,0x40);wb(domains[i]+6,7);wb(domains[i]+7,3);wb(domains[i]+8,0x12);}
}
void osCartRomInit_recomp(uint8_t *ram,recomp_context *ctx){
    (void)ram;if(cart_initialized){ctx->r2=(gpr)(int32_t)PS2_ADDR___CartRomHandle;return;}
    uint8_t header[4];if(!ps2_rom_read(rom,0,header,4))ps2_boot_fail("Cabecera de cartucho",0);
    uint32_t timing=(uint32_t)header[0]<<24|(uint32_t)header[1]<<16|(uint32_t)header[2]<<8|header[3];
    uint32_t handle=PS2_ADDR___CartRomHandle;range(handle,0x74);memset(memory+(handle&0x1fffffffu),0,0x74);
    wb(handle+4,0);wb(handle+5,(uint8_t)timing);wb(handle+6,(timing>>16)&15);wb(handle+7,(timing>>20)&15);wb(handle+8,(timing>>8)&255);wb(handle+9,0);
    wr(handle+12,0xb0000000u);wr(handle,rd(PS2_ADDR___osPiTable));wr(PS2_ADDR___osPiTable,handle);
    ctx->r2=(gpr)(int32_t)handle;result.stage="Cartucho preparado";cart_initialized=true;
}
void osGetMemSize_recomp(uint8_t *ram,recomp_context *ctx){(void)ram;ctx->r2=PS2_RAM_SIZE;}
void __osDisableInt_recomp(uint8_t *ram,recomp_context *ctx){(void)ram;ctx->r2=ctx->status_reg&1u;ctx->status_reg&=~1u;}
void __osRestoreInt_recomp(uint8_t *ram,recomp_context *ctx){(void)ram;ctx->status_reg|=U32(ctx->r4)&1u;}
void osCreateMesgQueue_recomp(uint8_t *ram,recomp_context *ctx){
    (void)ram;uint32_t q=U32(ctx->r4),buffer=U32(ctx->r5),count=U32(ctx->r6);range(q,24);
    if(!count||count>1024)ps2_boot_fail("Tamano de cola",count);
    range(buffer,(size_t)count*4);wr(q,PS2_ADDR___osThreadTail);wr(q+4,PS2_ADDR___osThreadTail);wr(q+8,0);wr(q+12,0);wr(q+16,count);wr(q+20,buffer);++result.queue_count;
}
static void queue_values(uint32_t q,uint32_t *count,uint32_t *first,uint32_t *cap,uint32_t *buffer){
    range(q,24);*count=rd(q+8);*first=rd(q+12);*cap=rd(q+16);*buffer=rd(q+20);
    if(!*cap||*cap>1024||*count>*cap||*first>=*cap)ps2_boot_fail("Estado de cola",q);
    range(*buffer,(size_t)*cap*4);
}
void osSendMesg_recomp(uint8_t *ram,recomp_context *ctx){
    (void)ram;uint32_t q=U32(ctx->r4),count,first,cap,buffer;queue_values(q,&count,&first,&cap,&buffer);
#ifdef PS2_THREADS_DIAGNOSTIC
    while(count==cap&&U32(ctx->r6)&&ps2_threads_enabled()){ps2_threads_block(q,true,ctx);queue_values(q,&count,&first,&cap,&buffer);}
#endif
    if(count==cap){if(U32(ctx->r6))ps2_boot_fail("Espera de cola no conectada",q);ctx->r2=(gpr)(int32_t)-1;return;}
    if(rd(rd(q))
#ifdef PS2_THREADS_DIAGNOSTIC
        &&!ps2_threads_enabled()
#endif
    )ps2_boot_fail("Despertar de hilo pendiente",q);
    wr(buffer+4*((first+count)%cap),U32(ctx->r5));wr(q+8,count+1);ctx->r2=0;++result.send_count;
#ifdef PS2_THREADS_DIAGNOSTIC
    if(ps2_threads_enabled())ps2_threads_wake(q,false);
#endif
}
void osRecvMesg_recomp(uint8_t *ram,recomp_context *ctx){
    (void)ram;uint32_t q=U32(ctx->r4),count,first,cap,buffer;queue_values(q,&count,&first,&cap,&buffer);
#ifdef PS2_THREADS_DIAGNOSTIC
    while(!count&&U32(ctx->r6)&&ps2_threads_enabled()){ps2_threads_block(q,false,ctx);queue_values(q,&count,&first,&cap,&buffer);}
#endif
    if(!count){if(U32(ctx->r6))ps2_boot_fail("Espera de cola no conectada",q);ctx->r2=(gpr)(int32_t)-1;return;}
    if(rd(rd(q+4))
#ifdef PS2_THREADS_DIAGNOSTIC
        &&!ps2_threads_enabled()
#endif
    )ps2_boot_fail("Despertar de hilo pendiente",q);
    if(U32(ctx->r5))wr(U32(ctx->r5),rd(buffer+4*first));
    wr(q+12,(first+1)%cap);wr(q+8,count-1);ctx->r2=0;++result.recv_count;
#ifdef PS2_THREADS_DIAGNOSTIC
    if(ps2_threads_enabled())ps2_threads_wake(q,true);
#endif
}
void osStartThread_recomp(uint8_t *ram,recomp_context *ctx){
    (void)ram;uint32_t t=U32(ctx->r4);range(t,0x1b0);
#ifdef PS2_IDLE_DIAGNOSTIC
#ifdef PS2_LOOP_DIAGNOSTIC
    if(diagnostic_mode>=6&&ps2_loop_start(t))return;
#endif
    if(idle_running){idle_start(t);return;}
#endif
    if(t!=PS2_ADDR_gIdleThread||rh(t+16)!=1||rd(PS2_ADDR___osActiveQueue)!=t)ps2_boot_fail("Contrato del primer hilo",t);
    if(rd(PS2_ADDR___osRunningThread)||rd(PS2_ADDR___osRunQueue)!=PS2_ADDR___osThreadTail)ps2_boot_fail("Planificador ya activo",t);
    result.thread=t;result.entry=rd(t+0x11c);result.stack=rd(t+0xf4);result.priority=rd(t+4);
    result.pool_start=rd(PS2_ADDR_D_800CCDB0+0x20);result.pool_end=rd(PS2_ADDR_D_800CCDB0+0x24);result.pool_free=rd(PS2_ADDR_D_800CCDB0+0x1c);result.arena=rd(PS2_ADDR_D_800CCDF0);
    result.watch_lo=ctx->cop0_regs[18];result.watch_hi=ctx->cop0_regs[19];
    if(result.entry!=PS2_ADDR_Idle_ThreadEntry||result.stack!=PS2_ADDR_pThreads-16||result.priority!=100||!result.arena||result.pool_start>=result.pool_end||result.watch_lo||result.watch_hi)ps2_boot_fail("Datos iniciales del hilo",t);
    wh(t+16,2);wr(t,PS2_ADDR___osThreadTail);wr(t+8,PS2_ADDR___osRunQueue);wr(PS2_ADDR___osRunQueue,t);result.ready=true;result.stage="Primer hilo listo";
#ifdef PS2_IDLE_DIAGNOSTIC
    if(diagnostic_mode){idle_running=true;wr(PS2_ADDR___osRunQueue,PS2_ADDR___osThreadTail);wr(PS2_ADDR___osRunningThread,t);wh(t+16,4);wr(t+8,0);*ctx=(recomp_context){0};ctx->r29=(gpr)(int32_t)result.stack;ctx->status_reg=rd(t+0x118);ctx->f_odd=&ctx->f0.u32h;Idle_ThreadEntry(memory,ctx);ps2_boot_fail("Idle retorno inesperado",0);}
#endif
    longjmp(stop,1);
}
static bool probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out,unsigned mode){
    if(!out)return false;
    *out=(Ps2BootResult){.stage="Memoria o lector invalidos"};if(!r||!ram||((uintptr_t)ram&3u)||size<PS2_RAM_SIZE||active)return false;
    diagnostic_mode=mode;
#ifdef PS2_IDLE_DIAGNOSTIC
    idle_running=false;idle_threads=idle_dma=idle_cache=idle_events=0;
#endif
    memset(ram,0,PS2_RAM_SIZE);if(!ps2_rom_prepare(r,ram,size)){out->stage="Carga inicial fallida";return false;}
#ifdef PS2_LOOP_DIAGNOSTIC
    pi_status_shadow=0;cart_word_shadow=0;
    if(mode>=6){uint8_t word[4];if(!ps2_rom_read(r,0xe38u,word,4)){out->stage="Chequeo cartucho fallo";return false;}
        cart_word_shadow=(uint32_t)word[0]<<24|(uint32_t)word[1]<<16|(uint32_t)word[2]<<8|word[3];}
#endif
    result=(Ps2BootResult){.stage="Entrada del ROM"};cpu=(recomp_context){0};memory=ram;rom=r;active=true;cart_initialized=false;
    int reason=setjmp(stop);
    if(!reason){recomp_entrypoint(memory,&cpu);if(!cpu.tailcall_pending||cpu.tailcall_target!=PS2_MAIN)ps2_boot_fail("Salto inicial",cpu.tailcall_target);cpu.tailcall_pending=0;cpu.tailcall_target=0;Main(memory,&cpu);ps2_boot_fail("Main termino sin iniciar hilo",0);}
#ifdef PS2_THREADS_DIAGNOSTIC
    ps2_threads_close();
#endif
    active=false;*out=result;memory=NULL;rom=NULL;return reason==1&&result.ready;
}
bool ps2_boot_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,0);}
#ifdef PS2_IDLE_DIAGNOSTIC
static void make_queue(uint32_t q,uint32_t buffer,uint32_t cap){recomp_context c={0};c.r4=q;c.r5=buffer;c.r6=cap;osCreateMesgQueue_recomp(memory,&c);}
static void bind_event(unsigned e,uint32_t q,uint32_t msg){if(e>=15)ps2_boot_fail("Evento invalido",e);wr(PS2_ADDR___osEventStateTab+e*8,q);wr(PS2_ADDR___osEventStateTab+e*8+4,msg);}
static void event_roundtrip(unsigned e){
    uint32_t q=rd(PS2_ADDR___osEventStateTab+e*8),msg=rd(PS2_ADDR___osEventStateTab+e*8+4);if(!q||rd(q+8))ps2_boot_fail("Cola de evento inicial",e);
    recomp_context c={0};c.r4=q;c.r5=msg;osSendMesg_recomp(memory,&c);if(c.r2||rd(rd(q+20)+rd(q+12)*4)!=msg)ps2_boot_fail("Entrega de evento",e);
    c.r4=q;c.r5=0;osRecvMesg_recomp(memory,&c);if(c.r2||rd(q+8))ps2_boot_fail("Consumo de evento",e);++idle_events;
}
void osCreateViManager_recomp(uint8_t *ram,recomp_context *ctx){
    (void)ram;ps2_boot_yield();if(U32(ctx->r4)!=254||rd(PS2_ADDR___osViDevMgr))ps2_boot_fail("Gestor VI",U32(ctx->r4));
    make_queue(0x80134400u,0x80134418u,5);wh(0x80134430u,13);wr(0x80134434u,0);wh(0x80134448u,14);wr(0x8013444cu,0);
    bind_event(7,0x80134400u,0x80134430u);bind_event(3,0x80134400u,0x80134448u);wr(PS2_ADDR___osViDevMgr,1);wr(PS2_ADDR___osViDevMgr+8,0x80134400u);wr(PS2_ADDR___osViDevMgr+12,0x80134400u);
    uint32_t curr=rd(PS2_ADDR___osViCurr),next=rd(PS2_ADDR___osViNext);if(curr==next)ps2_boot_fail("Contextos VI",curr);
    range(curr,0x30);range(next,0x30);memset(memory+(curr&0x1fffffffu),0,0x30);memset(memory+(next&0x1fffffffu),0,0x30);wh(curr+2,1);wh(next+2,1);wr(curr+4,0x80000000u);wr(next+4,0x80000000u);wh(next,0x20);wr(next+8,PS2_ADDR_osViModeTable);wr(next+12,rd(PS2_ADDR_osViModeTable+4));
}
void osCreatePiManager_recomp(uint8_t *ram,recomp_context *ctx){
    (void)ram;if(U32(ctx->r4)!=150||rd(PS2_ADDR___osPiDevMgr))ps2_boot_fail("Gestor PI",U32(ctx->r4));
    make_queue(U32(ctx->r5),U32(ctx->r6),U32(ctx->r7));make_queue(0x8012de50u,0x8012de68u,1);make_queue(0x8012b648u,0x8012b640u,1);wr(0x800a0180u,1);
    recomp_context c={0};c.r4=0x8012b648u;osSendMesg_recomp(memory,&c);bind_event(8,0x8012de50u,0x22222222u);wr(PS2_ADDR___osPiDevMgr,1);wr(PS2_ADDR___osPiDevMgr+8,U32(ctx->r5));wr(PS2_ADDR___osPiDevMgr+12,0x8012de50u);wr(PS2_ADDR___osPiDevMgr+16,0x8012b648u);
}
static void idle_start(uint32_t t){
    if(rh(t+16)!=1||t==PS2_ADDR_gIdleThread||idle_threads>=7)ps2_boot_fail("Nuevo hilo invalido",t);
    uint32_t head=PS2_ADDR___osRunQueue;unsigned budget=8;
    while(rd(head)!=PS2_ADDR___osThreadTail&&((int32_t)rd(rd(head)+4)>=(int32_t)rd(t+4))){if(!budget--)ps2_boot_fail("Ciclo en hilos",t);head=rd(head);}
    wr(t,rd(head));wr(head,t);wr(t+8,PS2_ADDR___osRunQueue);wh(t+16,2);++idle_threads;
}
void osWritebackDCache_recomp(uint8_t *ram,recomp_context *ctx){(void)ram;range(U32(ctx->r4),U32(ctx->r5));__sync_synchronize();++idle_cache;}
void func_80003F74_recomp(uint8_t *ram,recomp_context *ctx){
#ifdef PS2_GAME_DIAGNOSTIC
    if(ps2_threads_enabled()){ps2_game_rom_copy(ram,ctx);return;}
#endif
    uint32_t begin=U32(ctx->r5),end=U32(ctx->r6),dest=U32(ctx->r4);if(U32(ctx->r7)||begin<0xb0000000u||end<begin||end>0xb4000000u)ps2_boot_fail("Lectura inicial ROM",begin);
    if(!ps2_rom_dma(rom,begin-0xb0000000u,ram,PS2_RAM_SIZE,dest&0x1fffffffu,end-begin))ps2_boot_fail("DMA inicial ROM",dest);
    idle_dma+=end-begin;ctx->r2=0;
}
void osSetThreadPri_recomp(uint8_t *ram,recomp_context *ctx){
    (void)ram;if(!idle_running||U32(ctx->r4)||U32(ctx->r5)||idle_threads!=7||idle_dma!=256||!idle_cache)ps2_boot_fail("Limite de Idle",idle_threads);
    uint32_t next=rd(PS2_ADDR___osViNext),mode=rd(next+8);if(!(rh(next)&0x20)||rd(next+0x24)!=0x3f800000u||mode<PS2_ADDR_osViModeTable||mode>=PS2_ADDR_osViModeTable+56*80)ps2_boot_fail("Configuracion VI",mode);
    event_roundtrip(7);event_roundtrip(3);event_roundtrip(8);wr(PS2_ADDR_gIdleThread+4,0);
    result.child_threads=idle_threads;result.rom_bytes=idle_dma;result.cache_ranges=idle_cache;result.event_checks=idle_events;result.vi_mode=mode;result.vi_control=rd(next+12);result.pool_free=rd(PS2_ADDR_D_800CCDB0+0x1c);result.ready=true;result.stage="Idle inicializado (aislado)";
#ifdef PS2_THREADS_DIAGNOSTIC
    if(diagnostic_mode>=2)ps2_threads_run(memory,&result,rom,ctx,diagnostic_mode);
#endif
    longjmp(stop,1);
}
bool ps2_idle_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,1);}
void pause_self(uint8_t *ram){(void)ram;ps2_boot_fail("Bucle de Idle inesperado",0);}
#endif
#ifdef PS2_THREADS_DIAGNOSTIC
bool ps2_threads_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,2);}
#endif
#ifdef PS2_DMA_DIAGNOSTIC
bool ps2_dma_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,3);}
void osJamMesg_recomp(uint8_t *ram,recomp_context *ctx){
    (void)ram;uint32_t q=U32(ctx->r4),count,first,cap,buffer;queue_values(q,&count,&first,&cap,&buffer);
    while(count==cap&&U32(ctx->r6)&&ps2_threads_enabled()){ps2_threads_block(q,true,ctx);queue_values(q,&count,&first,&cap,&buffer);}
    if(count==cap){if(U32(ctx->r6))ps2_boot_fail("Espera jam sin hilo",q);ctx->r2=(gpr)(int32_t)-1;return;}
    first=(first+cap-1)%cap;wr(buffer+first*4,U32(ctx->r5));wr(q+12,first);wr(q+8,count+1);ctx->r2=0;++result.send_count;if(ps2_threads_enabled())ps2_threads_wake(q,false);
}
#endif
#ifdef PS2_GAME_DIAGNOSTIC
bool ps2_game_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,4);}
#endif
#ifdef PS2_RESOURCES_DIAGNOSTIC
bool ps2_resources_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,5);}
#endif

#ifdef PS2_LOOP_DIAGNOSTIC
bool ps2_loop_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,6);}
#endif

#ifdef PS2_FRAGMENT_DIAGNOSTIC
bool ps2_fragment_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,7);}
#endif

#ifdef PS2_OVERLAY_DIAGNOSTIC
bool ps2_overlay_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,8);}
#endif

#ifdef PS2_BUFFERS_DIAGNOSTIC
bool ps2_buffers_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,9);}
#endif

#ifdef PS2_CATALOGS_DIAGNOSTIC
bool ps2_catalogs_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,10);}
#endif

#ifdef PS2_TEXTURE_DIAGNOSTIC
bool ps2_texture_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,11);}
#endif

#ifdef PS2_FONTS_DIAGNOSTIC
bool ps2_fonts_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,12);}
#endif

#ifdef PS2_SCENE_DIAGNOSTIC
bool ps2_scene_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,13);}
#endif

#ifdef PS2_SCENE_INIT_DIAGNOSTIC
bool ps2_scene_init_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,14);}
#endif

#ifdef PS2_AUDIO_DIAGNOSTIC
bool ps2_audio_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,15);}
#endif

#ifdef PS2_AUDIO_STATE_DIAGNOSTIC
bool ps2_audio_state_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,16);}
#endif

#ifdef PS2_AUDIO_QUEUE_DIAGNOSTIC
bool ps2_audio_queue_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,17);}
#endif

#ifdef PS2_VIDEO_DIAGNOSTIC
bool ps2_video_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,18);}
#endif

#ifdef PS2_VIDEO_SETUP_DIAGNOSTIC
bool ps2_video_setup_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,19);}
#endif

#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
bool ps2_video_cycle_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,20);}
#endif

#ifdef PS2_FRAME_SETUP_DIAGNOSTIC
bool ps2_frame_setup_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,21);}
#endif

#ifdef PS2_SCENE_DRAW_DIAGNOSTIC
bool ps2_scene_draw_probe(Ps2Rom *r,uint8_t *ram,size_t size,Ps2BootResult *out){return probe(r,ram,size,out,22);}
#endif

void do_break(uint32_t vram){ps2_boot_fail("BREAK del codigo original",vram);}
