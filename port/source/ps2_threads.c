#include "ps2_threads.h"
#include "ps2_boot.generated.h"
#include "ps2_game.generated.h"
#include "funcs.h"
#include <stdlib.h>
#include <string.h>
#ifndef __arm__
#include <ucontext.h>
#endif
extern void ps2_boot_fail(const char *,uint32_t);
#define STACK_BYTES 65536u
#define GUARD_BYTES 64u
#ifdef __arm__
typedef struct {void *sp;} Fiber;
extern void ps2_fiber_swap(Fiber *,Fiber *);
#else
typedef ucontext_t Fiber;
static void ps2_fiber_swap(Fiber *from,Fiber *to){if(swapcontext(from,to))ps2_boot_fail("Cambio de pila",0);}
#endif
typedef struct {
    Fiber fiber;
    uint8_t *allocation;
    recomp_context cpu;
    uint32_t thread,entry,guest_low,guest_high,fpcsr,blocks,resumes;
} Worker;
#ifdef PS2_VIDEO_DIAGNOSTIC
#define MAX_WORKERS 6
#elif defined(PS2_LOOP_DIAGNOSTIC)
#define MAX_WORKERS 5
#elif defined(PS2_GAME_DIAGNOSTIC)
#define MAX_WORKERS 4
#elif defined(PS2_DMA_DIAGNOSTIC)
#define MAX_WORKERS 3
#else
#define MAX_WORKERS 2
#endif
static Worker workers[MAX_WORKERS];
static unsigned worker_count;
#ifdef PS2_GAME_DIAGNOSTIC
static bool game_done;
static Ps2Rom *game_reader;
static void game_run(Ps2Rom *,unsigned,recomp_context *);
#ifdef PS2_RESOURCES_DIAGNOSTIC
static bool resources_mode;
#ifdef PS2_LOOP_DIAGNOSTIC
static bool loop_mode;
#ifdef PS2_FRAGMENT_DIAGNOSTIC
static bool fragment_mode;
#ifdef PS2_OVERLAY_DIAGNOSTIC
static bool overlay_mode,overlay_ready;
#ifdef PS2_BUFFERS_DIAGNOSTIC
static bool buffers_mode;
#ifdef PS2_CATALOGS_DIAGNOSTIC
static bool catalogs_mode;
#ifdef PS2_TEXTURE_DIAGNOSTIC
static bool texture_mode;
#ifdef PS2_FONTS_DIAGNOSTIC
static bool fonts_mode;
#ifdef PS2_SCENE_DIAGNOSTIC
static bool scene_mode;
#ifdef PS2_SCENE_INIT_DIAGNOSTIC
static bool scene_init_mode;
#ifdef PS2_AUDIO_DIAGNOSTIC
static bool audio_mode;
#ifdef PS2_AUDIO_STATE_DIAGNOSTIC
static bool audio_state_mode;
#ifdef PS2_AUDIO_QUEUE_DIAGNOSTIC
static bool audio_queue_mode;
#ifdef PS2_VIDEO_DIAGNOSTIC
static bool video_mode;
#ifdef PS2_VIDEO_SETUP_DIAGNOSTIC
static bool video_setup_mode;
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
static bool video_cycle_mode;
#ifdef PS2_FRAME_SETUP_DIAGNOSTIC
static bool frame_setup_mode;
#ifdef PS2_SCENE_DRAW_DIAGNOSTIC
static bool scene_draw_mode;
#endif
static void frame_setup_verify(void);
#endif
static void video_cycle_drive(void);
#endif
#endif
#endif
static void audio_queues_verify(bool);
#endif
#endif
#endif
#endif
static void scene_decode(uint8_t *,recomp_context *);
#endif
static void font_decode(uint8_t *,recomp_context *);
#endif
#endif
#endif
static void workspace_verify(void);
#endif
#endif
#endif
static void loop_extra_probe(recomp_context *);
#endif
#endif
#endif
#ifdef PS2_DMA_DIAGNOSTIC
static void dma_run(Ps2Rom *,recomp_context *);
#endif
static Fiber controller;
static int current=-1;
static bool enabled;
static uint8_t *ram;
static Ps2BootResult *report;
static const char *failure;
static uint32_t failure_detail;
static uint64_t ticks;
static uint32_t rd(uint32_t a){return *(uint32_t*)ps2_entry_mem(ram,a,4);}
static void wr(uint32_t a,uint32_t v){*(uint32_t*)ps2_entry_mem(ram,a,4)=v;}
static void state(uint32_t t,uint16_t v){*(uint16_t*)ps2_entry_mem(ram,(t+16)^2u,2)=v;}
static void enqueue(uint32_t head,uint32_t t){
    uint32_t queue=head;unsigned n=16;
    while(rd(head)!=PS2_ADDR___osThreadTail&&(int32_t)rd(rd(head)+4)>=(int32_t)rd(t+4)){
        if(!n--)ps2_boot_fail("Ciclo de cola de hilos",head);
        head=rd(head);
    }
    wr(t,rd(head));wr(head,t);wr(t+8,queue);
}
static void ready(uint32_t t){enqueue(PS2_ADDR___osRunQueue,t);wr(t+8,PS2_ADDR___osRunQueue);state(t,2);}
static void remove_ready(uint32_t t){
    uint32_t head=PS2_ADDR___osRunQueue;unsigned n=16;
    while(rd(head)!=t){if(!n--||rd(head)==PS2_ADDR___osThreadTail)ps2_boot_fail("Hilo fuera de cola",t);head=rd(head);}
    wr(head,rd(t));wr(t,PS2_ADDR___osThreadTail);wr(t+8,0);
}
bool ps2_threads_enabled(void){return enabled;}
void ps2_threads_fault(const char *stage,uint32_t detail){
    if(!enabled||current<0)return;
    failure=stage;failure_detail=detail;
    ps2_fiber_swap(&workers[current].fiber,&controller);
    abort();
}
static void guards(Worker *w){
    for(unsigned i=0;i<GUARD_BYTES;i++)if(w->allocation[i]!=0xa5||w->allocation[GUARD_BYTES+STACK_BYTES+i]!=0xa5)
        ps2_boot_fail("Limite pila anfitriona",w->thread);
    if(rd(w->guest_low)!=0x51a7c0deu||rd(w->guest_high)!=0x51a7c0deu)
        ps2_boot_fail("Limite pila N64",w->thread);
}
void ps2_threads_block(uint32_t q,bool sending,recomp_context *ctx){
    if(!enabled||current<0||ctx!=&workers[current].cpu)ps2_boot_fail("Espera sin hilo",q);
    Worker *w=&workers[current];uint32_t t=w->thread,head=q+(sending?4:0);
    enqueue(head,t);wr(t+8,head);state(t,8);wr(PS2_ADDR___osRunningThread,0);
    wr(t+0xf0,(uint32_t)(ctx->r29>>32));wr(t+0xf4,U32(ctx->r29));
    ++w->blocks;++report->thread_blocks;
    ps2_boot_yield();guards(w);ps2_fiber_swap(&w->fiber,&controller);
    set_cop1_cs(w->fpcsr);
    ++w->resumes;++report->thread_resumes;
}
void ps2_threads_wake(uint32_t q,bool sending){
    uint32_t head=q+(sending?4:0),t=rd(head);
    if(t==PS2_ADDR___osThreadTail)return;
    bool known=false;for(unsigned i=0;i<worker_count;i++)if(workers[i].thread==t)known=true;
    if(!known)ps2_boot_fail("Despertar no conectado",t);
    wr(head,rd(t));ready(t);++report->thread_wakes;
}
static void entry(void){
    Worker *w=&workers[current];set_cop1_cs(w->fpcsr);
    get_function((int32_t)w->entry)(ram,&w->cpu);
    ps2_boot_fail("Hilo retorno inesperado",w->thread);
}
static void init_worker(unsigned i,uint32_t t,uint32_t expected_entry,uint32_t guest_end){
    Worker *w=&workers[i];w->thread=t;w->entry=rd(t+0x11c);
    if(w->entry!=expected_entry)ps2_boot_fail("Entrada de trabajador",w->entry);
    w->guest_low=t+0x1b0;w->guest_high=guest_end-4;
#ifdef PS2_VIDEO_DIAGNOSTIC
    /* Thread5 stores its client queue below the actual 0x1E0 stack start. */
    if(i==5)w->guest_low=t+0x1e0;
#endif
    wr(w->guest_low,0x51a7c0deu);wr(w->guest_high,0x51a7c0deu);
    w->cpu=(recomp_context){0};w->cpu.r29=(gpr)(int32_t)rd(t+0xf4);
    w->cpu.r4=(gpr)(int32_t)rd(t+0x3c);w->cpu.r31=(gpr)(int32_t)rd(t+0x104);
    w->cpu.status_reg=rd(t+0x118);w->cpu.f_odd=&w->cpu.f0.u32h;w->fpcsr=rd(t+0x12c);
    w->allocation=malloc(STACK_BYTES+2*GUARD_BYTES);if(!w->allocation)ps2_boot_fail("Reserva de pilas",i);
    memset(w->allocation,0xa5,STACK_BYTES+2*GUARD_BYTES);
#ifdef __arm__
    w->fiber.sp=w->allocation+GUARD_BYTES+STACK_BYTES-112;
    memset(w->fiber.sp,0,112);((uint32_t*)w->fiber.sp)[27]=(uint32_t)(uintptr_t)entry;
#else
    if(getcontext(&w->fiber))ps2_boot_fail("Contexto de pila",i);
    w->fiber.uc_stack.ss_sp=w->allocation+GUARD_BYTES;w->fiber.uc_stack.ss_size=STACK_BYTES;
    w->fiber.uc_link=NULL;makecontext(&w->fiber,entry,0);
#endif
}
static void dispatch(unsigned i){
    if(++report->thread_dispatches>
#ifdef PS2_FONTS_DIAGNOSTIC
        192
#elif defined(PS2_RESOURCES_DIAGNOSTIC)
        128
#else
        64
#endif
    )ps2_boot_fail("Presupuesto de hilos",i);
    Worker *w=&workers[i];remove_ready(w->thread);state(w->thread,4);wr(PS2_ADDR___osRunningThread,w->thread);
    current=(int)i;ps2_fiber_swap(&controller,&w->fiber);current=-1;
    if(failure)ps2_boot_fail(failure,failure_detail);
    guards(w);
}
static void send(uint32_t q,uint32_t msg){recomp_context c={0};c.r4=q;c.r5=msg;osSendMesg_recomp(ram,&c);if(c.r2)ps2_boot_fail("Evento no entregado",q);}
void ps2_threads_run(uint8_t *memory,Ps2BootResult *out,Ps2Rom *reader,recomp_context *boot,unsigned mode){
    ram=memory;report=out;failure=NULL;failure_detail=0;ticks=0;current=-1;
    memset(workers,0,sizeof(workers));enabled=true;worker_count=2;
#ifndef PS2_DMA_DIAGNOSTIC
    (void)reader;(void)boot;(void)mode;
#endif
    init_worker(0,PS2_ADDR_D_800D05B0,0x80009e04u,0x800d0f60u);
    init_worker(1,PS2_ADDR_D_800CD020,0x800053d4u,0x800cd9d0u);
    ready(PS2_ADDR_gIdleThread);wr(PS2_ADDR___osRunningThread,0);
    dispatch(0);out->workers_started=1;dispatch(1);out->workers_started=2;
    /* No faulted thread: the original crash monitor consumes the notification
     * and returns to its wait without entering the fault display backend. */
    uint32_t table=PS2_ADDR___osEventStateTab;
    if(rd(table+10*8)!=0x800d0f60u||rd(table+12*8)!=0x800d0f60u)ps2_boot_fail("Enlaces de fallos",0);
    send(rd(table+10*8),rd(table+10*8+4));dispatch(0);
    for(unsigned frame=0;frame<10;frame++){
        uint32_t next=rd(PS2_ADDR___osViNext);
        if(rd(next+0x10)!=PS2_ADDR_D_800CDA10||rd(next+0x14)!=102)ps2_boot_fail("Enlace de retrace",next);
        ticks+=781250u;send(rd(next+0x10),rd(next+0x14));dispatch(1);
        if(rd(0x800cda54u)!=frame+1)ps2_boot_fail("Retrace no procesado",frame);
        ++out->retrace_processed;
    }
    if(workers[0].blocks!=2||workers[1].blocks!=11||rd(PS2_ADDR_D_800CDA10+8))ps2_boot_fail("Trabajadores sin espera",0);
    out->host_stack_bytes=2*(STACK_BYTES+2*GUARD_BYTES);out->stack_guards_ok=1;
    wr(PS2_ADDR___osRunningThread,0);
    out->stage="Dos hilos esperan; retrace procesado";
#ifdef PS2_DMA_DIAGNOSTIC
    if(mode>=3){
        out->stack_guards_ok=0;
        worker_count=3;init_worker(2,PS2_ADDR_D_800CE170,0x800068c4u,0x800d0320u);
        out->host_stack_bytes=worker_count*(STACK_BYTES+2*GUARD_BYTES);
        dispatch(2);out->workers_started=3;dma_run(reader,boot);
        guards(&workers[2]);out->stack_guards_ok=1;out->stage="Lecturas RSP/PI verificadas";
#ifdef PS2_GAME_DIAGNOSTIC
        if(mode>=4)game_run(reader,mode,boot);
#endif
    }
#endif
}
void ps2_threads_close(void){
    enabled=false;current=-1;
    for(unsigned i=0;i<MAX_WORKERS;i++){free(workers[i].allocation);workers[i].allocation=NULL;}
#ifdef PS2_GAME_DIAGNOSTIC
    game_reader=NULL;game_done=false;
#endif
    ram=NULL;report=NULL;
}
void __osSetFpcCsr_recomp(uint8_t *memory,recomp_context *ctx){
    (void)memory;if(current<0)ps2_boot_fail("FPCSR sin trabajador",0);
    Worker *w=&workers[current];ctx->r2=w->fpcsr;w->fpcsr=U32(ctx->r4);
    wr(w->thread+0x12c,w->fpcsr);set_cop1_cs(w->fpcsr);
}
void osGetTime_recomp(uint8_t *memory,recomp_context *ctx){(void)memory;ctx->r2=(uint32_t)(ticks>>32);ctx->r3=(uint32_t)ticks;}
void switch_error(const char *fn,uint32_t pc,uint32_t table){(void)fn;(void)table;ps2_boot_fail("Salto indirecto no valido",pc);}
#define UNSUPPORTED(name) void name##_recomp(uint8_t *memory,recomp_context *ctx){(void)memory;ps2_boot_fail(#name,U32(ctx->r4));}
UNSUPPORTED(osAfterPreNMI)
UNSUPPORTED(osStopThread)
UNSUPPORTED(func_800092C8)
UNSUPPORTED(func_80009940)
UNSUPPORTED(func_800050A0)
UNSUPPORTED(func_80004D4C)
UNSUPPORTED(func_80004EA8)
UNSUPPORTED(func_80005110)
UNSUPPORTED(func_80064DF4)
UNSUPPORTED(func_800353BC)
#ifdef PS2_DMA_DIAGNOSTIC
UNSUPPORTED(func_800065DC)
UNSUPPORTED(func_80006664)
UNSUPPORTED(func_80006778)
UNSUPPORTED(func_80006800)
UNSUPPORTED(func_80006870)
static void span(uint32_t a,uint32_t size){uint32_t off=a&0x1fffffffu;if(off>PS2_RAM_SIZE||size>PS2_RAM_SIZE-off)ps2_boot_fail("Rango DMA",a);}
void bzero_recomp(uint8_t *memory,recomp_context *ctx){uint32_t a=U32(ctx->r4),size=U32(ctx->r5);span(a,size);memset(memory+(a&0x1fffffffu),0,size);}
void osInvalDCache_recomp(uint8_t *memory,recomp_context *ctx){(void)memory;span(U32(ctx->r4),U32(ctx->r5));__sync_synchronize();++report->dma_cache_ranges;}
void osFlashReadId_recomp(uint8_t *memory,recomp_context *ctx){
    (void)memory;
    /* Identity-only virtual Flash device. Array reads/writes and saves remain
     * unsupported; initialization is the original SDK routine. */
    wr(U32(ctx->r4),0x11118001u);wr(U32(ctx->r5),0x00c2001du);
    wr(PS2_ADDR___osFlashID,0x11118001u);wr(PS2_ADDR___osFlashID+4,0x00c2001du);
}
static uint32_t receive(uint32_t q,uint32_t storage){
    recomp_context c={0};c.r4=q;c.r5=storage;osRecvMesg_recomp(ram,&c);
    if(c.r2)ps2_boot_fail("Respuesta ausente",q);
    return storage?rd(storage):0;
}
static void pi_service(Ps2Rom *reader){
    uint32_t q=rd(PS2_ADDR___osPiDevMgr+8),evt=rd(PS2_ADDR___osPiDevMgr+12),access=rd(PS2_ADDR___osPiDevMgr+16);
    if(rd(q+8)!=1)ps2_boot_fail("Solicitud PI ausente",q);
    uint32_t mb=rd(rd(q+20)+4*rd(q+12));receive(q,0);
    uint16_t type=*(uint16_t*)ps2_entry_mem(ram,mb^2u,2);
    uint32_t source=rd(mb+12),dest=rd(mb+8),size=rd(mb+16),handle=rd(mb+20),reply=rd(mb+4);
    if(type!=15||handle!=PS2_ADDR___CartRomHandle||reply!=PS2_ADDR_D_800D0474||
        ((source>=PS2_ROM_SIZE)&&(source<0xb0000000u||source>=0xb4000000u))||!size)
        ps2_boot_fail("Contrato DMA ROM",source);
    uint32_t offset=source>=0xb0000000u?source-0xb0000000u:source;
    if(size>PS2_ROM_SIZE-offset)ps2_boot_fail("Contrato DMA ROM",source);
    span(dest,size);
    if(rd(access+8)!=1)ps2_boot_fail("Acceso PI ocupado",access);
    receive(access,0);
    if(!ps2_rom_dma(reader,offset,ram,PS2_RAM_SIZE,dest&0x1fffffffu,size))ps2_boot_fail("Lectura SD fallo",source);
    ++report->dma_transfers;report->dma_bytes+=size;
    uint32_t binding=PS2_ADDR___osEventStateTab+8*8;
    if(rd(binding)!=evt||rd(evt+8))ps2_boot_fail("Evento PI invalido",evt);
    send(evt,rd(binding+4));receive(evt,0);++report->pi_events;
    send(reply,mb);send(access,0);
}
static void verify_bytes(Ps2Rom *reader,uint32_t source,uint32_t dest,uint32_t size){
    uint8_t expected[256];
    for(uint32_t off=0;off<size;){
        uint32_t chunk=size-off;if(chunk>sizeof(expected))chunk=sizeof(expected);
        if(!ps2_rom_read(reader,source+off,expected,chunk))ps2_boot_fail("Referencia ROM fallo",source+off);
        for(uint32_t i=0;i<chunk;i++)if(ram[((dest&0x1fffffffu)+off+i)^3u]!=expected[i])ps2_boot_fail("Bytes ROM distintos",source+off+i);
        off+=chunk;
    }
}
static void compare(Ps2Rom *reader,uint32_t source,uint32_t dest,uint32_t size){verify_bytes(reader,source,dest,size);++report->dma_verified;}
static void dma_run(Ps2Rom *reader,recomp_context *boot){
    /* Obtain diagnostic workspace from the game's own arena using the live
     * bootstrap stack, then give the client a separate guest stack. */
    boot->r4=0x1900;func_800033B4(ram,boot);uint32_t allocation=U32(boot->r2);
    if(!allocation)ps2_boot_fail("Workspace ROM",0);
    uint32_t work=(allocation+7u)&~7u,dest=work+0x480,q=work+0x1500,storage=work+0x1520;
    wr(work,0x51a7c0deu);wr(work+0x450,0x51a7c0deu);
    recomp_context client={0};client.r29=(gpr)(int32_t)(work+0x400-16);client.f_odd=&client.f0.u32h;
    client.r4=q;client.r5=q+24;client.r6=1;osCreateMesgQueue_recomp(ram,&client);
    uint32_t arena=rd(PS2_ADDR_D_800CCDF0),free_head=rd(arena+0x24),free_size=rd(free_head+4);
    const uint32_t sources[]={0xb70u,0x01fffff8u,0x02000000u,0x03ffff00u,0x1000u,0xb70u};
    const uint32_t sizes[]={256,16,256,256,4096,256};
    for(unsigned job=0;job<6;job++){
        uint32_t count=sizes[job];wr(dest-4,0x5da7c0deu);wr(dest+count,0x5da7c0deu);
        client.r4=0;client.r5=dest;client.r6=0xb0000000u+sources[job];client.r7=count;
        uint32_t sp=U32(client.r29);wr(sp+16,q);wr(sp+20,job==5?1:0);
        func_80006ACC(ram,&client);
        if(client.r2)ps2_boot_fail("Creacion de solicitud ROM",job);
        dispatch(2); /* worker enters osRecvMesg on DMA completion queue */
        if(rd(PS2_ADDR_D_800D0474)!=workers[2].thread)ps2_boot_fail("RSP no espera PI",job);
        pi_service(reader);dispatch(2); /* original handler replies and frees job */
        if(receive(q,storage)!=0)ps2_boot_fail("Resultado ROM distinto",job);
        if(rd(dest-4)!=0x5da7c0deu)ps2_boot_fail("Guarda inicial DMA",rd(dest-4));
        if(rd(dest+count)!=0x5da7c0deu)ps2_boot_fail("Guarda final DMA",rd(dest+count));
        compare(reader,sources[job],dest,count);
        if(rd(arena+0x24)!=free_head||rd(free_head+4)!=free_size)ps2_boot_fail("Arena no recuperada",job);
        if(rd(work)!=0x51a7c0deu||rd(work+0x450)!=0x51a7c0deu||U32(client.r29)!=work+0x400-16)ps2_boot_fail("Pila del cliente ROM",job);
        ++report->dma_jobs;
    }
    if(workers[2].blocks!=13||report->dma_transfers!=6||report->dma_bytes!=5136||report->dma_verified!=6)
        ps2_boot_fail("Contrato de lecturas",report->dma_jobs);
    client.r4=allocation;func_800033DC(ram,&client);
    for(unsigned i=0;i<worker_count;i++)guards(&workers[i]);
}
#endif
#ifdef PS2_GAME_DIAGNOSTIC
void _bzero_recomp(uint8_t *memory,recomp_context *ctx){bzero_recomp(memory,ctx);}
void osContInit_recomp(uint8_t *memory,recomp_context *ctx){
    (void)memory;uint32_t mask=U32(ctx->r5),status=U32(ctx->r6);span(mask,1);span(status,16);
    *(uint8_t*)ps2_entry_mem(ram,mask^3u,1)=1;
    for(unsigned i=0;i<4;i++){
        uint32_t a=status+4*i;
        *(uint16_t*)ps2_entry_mem(ram,a^2u,2)=i?0:5;
        *(uint8_t*)ps2_entry_mem(ram,(a+2)^3u,1)=0;
        *(uint8_t*)ps2_entry_mem(ram,(a+3)^3u,1)=i?8:0;
    }
    ctx->r2=0; /* Initialization-only virtual controller, no button polling yet. */
}
void osEepromProbe_recomp(uint8_t *memory,recomp_context *ctx){(void)memory;ctx->r2=0;}
void ps2_game_rom_copy(uint8_t *memory,recomp_context *ctx){
    if(current!=3||ctx!=&workers[3].cpu)ps2_boot_fail("Cliente ROM no conectado",current);
    uint32_t dest=U32(ctx->r4),source=U32(ctx->r5),end=U32(ctx->r6),count=end-source;
    bool allowed=source==0x437620u&&(count==24||count==80);
#ifdef PS2_RESOURCES_DIAGNOSTIC
    if(resources_mode){
        allowed|=source==0x1d70000u&&(count==24||count==32||count==5312);
        allowed|=source==0x1dc6fc0u&&(count==24||count==160);
        allowed|=source==0x1d714c0u&&(count==24||count==3120);
        allowed|=source==0x437670u&&(count==24||count==224);
    }
#endif
#ifdef PS2_FRAGMENT_DIAGNOSTIC
    if(fragment_mode)allowed|=source==0x10cf70u&&(count==24||count==1280);
#endif
#ifdef PS2_CATALOGS_DIAGNOSTIC
    if(catalogs_mode)allowed|=source==0x1898000u&&(count==24||count==32||count==7312);
#endif
#ifdef PS2_TEXTURE_DIAGNOSTIC
    if(texture_mode)allowed|=source==0x1b7c860u&&(count==24||count==7216);
#endif
#ifdef PS2_FONTS_DIAGNOSTIC
    if(fonts_mode){
        allowed|=source==0x437750u&&(count==24||count==32||count==112);
        allowed|=source==0x43f900u&&(count==24||count==19456);
        allowed|=source==0x43b060u&&(count==24||count==18592);
    }
#endif
#ifdef PS2_SCENE_DIAGNOSTIC
    if(scene_mode)allowed|=source==0x446e30u&&(count==24||count==3792);
#endif
    if(!allowed)ps2_boot_fail("Carga inicial inesperada",source);
    ps2_guest_rom_copy(memory,ctx);
    compare(game_reader,source,dest,count);++report->game_reads;report->game_bytes+=count;
}
static void game_pause(uint8_t *memory,recomp_context *ctx,uint32_t boundary){
    (void)memory;(void)ctx;
    uint32_t reads=2,bytes_count=104;
#ifdef PS2_RESOURCES_DIAGNOSTIC
    if(resources_mode){reads=12;bytes_count=9072;}
#endif
#ifdef PS2_FRAGMENT_DIAGNOSTIC
    if(fragment_mode){reads=14;bytes_count=10376;}
#endif
#ifdef PS2_CATALOGS_DIAGNOSTIC
    if(catalogs_mode){reads=22;bytes_count=23160;}
#endif
#ifdef PS2_TEXTURE_DIAGNOSTIC
    if(texture_mode){reads=24;bytes_count=30400;}
#endif
#ifdef PS2_FONTS_DIAGNOSTIC
    if(fonts_mode){reads=32;bytes_count=68688;}
#endif
#ifdef PS2_SCENE_DIAGNOSTIC
    if(scene_mode){reads=34;bytes_count=72504;}
#endif
    if(current!=3||report->game_reads!=reads||report->game_bytes!=bytes_count)ps2_boot_fail("Limite del hilo de juego",report->game_reads);
    uint8_t bytes[76];if(!ps2_rom_read(game_reader,0x437620u,bytes,sizeof(bytes)))ps2_boot_fail("Referencia tabla ROM",0);
    for(unsigned i=0;i<sizeof(bytes);i++)if(ram[((PS2_ADDR_D_80124D00&0x1fffffffu)+i)^3u]!=bytes[i])ps2_boot_fail("Tabla ROM distinta",i);
    report->game_table_ok=1;report->game_boundary=boundary;game_done=true;
    wr(workers[3].thread+0xf0,(uint32_t)(ctx->r29>>32));wr(workers[3].thread+0xf4,U32(ctx->r29));
    state(workers[3].thread,1);wr(PS2_ADDR___osRunningThread,0);
    ps2_fiber_swap(&workers[3].fiber,&controller);abort();
}
void func_8004C020_recomp(uint8_t *memory,recomp_context *ctx){
#ifdef PS2_RESOURCES_DIAGNOSTIC
    if(resources_mode){ps2_guest_assets_init(memory,ctx);return;}
#endif
    game_pause(memory,ctx,0x8004c020u);
}
static void game_run(Ps2Rom *reader,unsigned mode,recomp_context *boot){
#ifdef PS2_LOOP_DIAGNOSTIC
    loop_mode=mode>=6;
#ifdef PS2_FRAGMENT_DIAGNOSTIC
    fragment_mode=mode>=7;
#ifdef PS2_OVERLAY_DIAGNOSTIC
    overlay_mode=mode>=8;overlay_ready=false;
#ifdef PS2_BUFFERS_DIAGNOSTIC
    buffers_mode=mode>=9;
#ifdef PS2_CATALOGS_DIAGNOSTIC
    catalogs_mode=mode>=10;
#ifdef PS2_TEXTURE_DIAGNOSTIC
    texture_mode=mode>=11;
#ifdef PS2_FONTS_DIAGNOSTIC
    fonts_mode=mode>=12;
#ifdef PS2_SCENE_DIAGNOSTIC
    scene_mode=mode>=13;
#ifdef PS2_SCENE_INIT_DIAGNOSTIC
    scene_init_mode=mode>=14;
#ifdef PS2_AUDIO_DIAGNOSTIC
    audio_mode=mode>=15;
#ifdef PS2_AUDIO_STATE_DIAGNOSTIC
    audio_state_mode=mode>=16;
#ifdef PS2_AUDIO_QUEUE_DIAGNOSTIC
    audio_queue_mode=mode>=17;
#ifdef PS2_VIDEO_DIAGNOSTIC
    video_mode=mode>=18;
#ifdef PS2_VIDEO_SETUP_DIAGNOSTIC
    video_setup_mode=mode>=19;
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
    video_cycle_mode=mode>=20;
#ifdef PS2_FRAME_SETUP_DIAGNOSTIC
    frame_setup_mode=mode>=21;
#ifdef PS2_SCENE_DRAW_DIAGNOSTIC
    scene_draw_mode=mode==22;
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#else
    (void)boot;
#endif
#ifdef PS2_RESOURCES_DIAGNOSTIC
    resources_mode=mode>=5;
#else
    (void)mode;
#endif
    game_reader=reader;game_done=false;report->stack_guards_ok=0;worker_count=4;
    init_worker(3,PS2_ADDR_pThreads,PS2_ADDR_Game_Thread,PS2_ADDR_leoDiskID);
    report->host_stack_bytes=worker_count*(STACK_BYTES+2*GUARD_BYTES);
    report->game_started=1;report->workers_started=4;dispatch(3);
    unsigned budget=32;
#ifdef PS2_FONTS_DIAGNOSTIC
    if(fonts_mode)budget=64;
#endif
    while(!game_done){
#ifdef PS2_VIDEO_DIAGNOSTIC
        if(video_mode&&report->video_wait_started){
            if(worker_count!=5||rd(0x800ab3e4u)!=workers[3].thread||rd(0x800ab3ecu)||rd(0x800ab3d4u)!=1)ps2_boot_fail("Game no espera video",worker_count);
            if(rd(PS2_ADDR_leoDiskID+0x14)!=5||rd(PS2_ADDR_leoDiskID+4)!=40)ps2_boot_fail("Contrato hilo video",PS2_ADDR_leoDiskID);
            report->video_game_waiting=1;init_worker(5,PS2_ADDR_leoDiskID,0x80001b20u,0x800ab3c0u);worker_count=6;
            report->host_stack_bytes=worker_count*(STACK_BYTES+2*GUARD_BYTES);report->workers_started=6;report->video_worker_started=1;report->video_thread=workers[5].thread;report->video_entry=workers[5].entry;
            dispatch(5);
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
            if(video_cycle_mode&&!game_done)video_cycle_drive();
#endif
            if(!game_done)ps2_boot_fail("Limite hilo video no alcanzado",0);
            continue;
        }
#endif
        if(!budget--)ps2_boot_fail("Presupuesto carga Game",report->game_reads);
        if(rd(PS2_ADDR_D_800D045C+8)!=1||rd(PS2_ADDR_D_800CD000)!=workers[3].thread)ps2_boot_fail("Game no espera ROM",0);
        dispatch(2);pi_service(reader);dispatch(2);dispatch(3);
    }
    for(unsigned i=0;i<worker_count;i++)guards(&workers[i]);
    report->stack_guards_ok=1;report->stage="Game: primera tabla ROM verificada";
#ifdef PS2_RESOURCES_DIAGNOSTIC
    if(resources_mode)report->stage="Game: bancos y caracteres verificados";
#endif
#ifdef PS2_LOOP_DIAGNOSTIC
    if(loop_mode){loop_extra_probe(boot);report->stage="Game: bucle y quinto hilo verificados";}
#endif
    game_reader=NULL;
#ifdef PS2_FRAGMENT_DIAGNOSTIC
    if(fragment_mode)report->stage="Modulo: carga original verificada";
#ifdef PS2_OVERLAY_DIAGNOSTIC
    if(overlay_mode)report->stage="Entrada modulo: reubicacion y entrada verificadas";
#ifdef PS2_BUFFERS_DIAGNOSTIC
    if(buffers_mode)report->stage="Buffers: memoria y video inicializados";
#ifdef PS2_CATALOGS_DIAGNOSTIC
    if(catalogs_mode)report->stage="Catalogos: recursos graficos y texto verificados";
#ifdef PS2_TEXTURE_DIAGNOSTIC
    if(texture_mode)report->stage="Textura: logo Nintendo 64 verificado";
#ifdef PS2_FONTS_DIAGNOSTIC
    if(fonts_mode)report->stage="Fuentes: dos conjuntos originales verificados";
#ifdef PS2_SCENE_DIAGNOSTIC
    if(scene_mode)report->stage="Escena: recurso y segmento verificados";
#ifdef PS2_SCENE_INIT_DIAGNOSTIC
    if(scene_init_mode)report->stage="Inicio escena: estado y video verificados";
#ifdef PS2_AUDIO_DIAGNOSTIC
    if(audio_mode)report->stage="Audio: comandos iniciales verificados";
#ifdef PS2_AUDIO_STATE_DIAGNOSTIC
    if(audio_state_mode)report->stage="Estado audio: actualizacion verificada";
#ifdef PS2_AUDIO_QUEUE_DIAGNOSTIC
    if(audio_queue_mode)report->stage="Colas audio: lote enviado y verificado";
#ifdef PS2_VIDEO_DIAGNOSTIC
    if(video_mode)report->stage="Video: hilo y primera tarea preparados";
#ifdef PS2_VIDEO_SETUP_DIAGNOSTIC
    if(video_setup_mode)report->stage="Preparacion video: peticion y estado verificados";
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
    if(video_cycle_mode)report->stage="Ciclo video: respuesta original y Game reanudado";
#ifdef PS2_FRAME_SETUP_DIAGNOSTIC
    if(frame_setup_mode)report->stage="Primer cuadro: comandos iniciales verificados";
#ifdef PS2_SCENE_DRAW_DIAGNOSTIC
    if(scene_draw_mode)report->stage="Dibujo original: lista del logo preparada";
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
}
#endif
#ifdef PS2_RESOURCES_DIAGNOSTIC
void osInvalICache_recomp(uint8_t *memory,recomp_context *ctx){(void)memory;span(U32(ctx->r4),U32(ctx->r5));__sync_synchronize();}
void _bcopy_recomp(uint8_t *memory,recomp_context *ctx){
    uint32_t source=U32(ctx->r4),dest=U32(ctx->r5),size=U32(ctx->r6);
    span(source,size);span(dest,size);uint32_t a=source&0x1fffffffu,b=dest&0x1fffffffu;
    if(b>a&&b-a<size){for(uint32_t i=size;i;i--)memory[(b+i-1)^3u]=memory[(a+i-1)^3u];}
    else for(uint32_t i=0;i<size;i++)memory[(b+i)^3u]=memory[(a+i)^3u];
}
void func_80041B84_recomp(uint8_t *memory,recomp_context *ctx){
    if(!resources_mode)ps2_boot_fail("Limite de recursos inesperado",0);
    uint32_t bank65=rd(PS2_ADDR_D_80097124),bank0=rd(PS2_ADDR_D_80097128);
    if(!bank65||!bank0||rd(bank65)!=17||rd(bank0)!=253)ps2_boot_fail("Cabeceras bancos",bank65);
    verify_bytes(game_reader,0x1dc6fc0u,bank65,160);verify_bytes(game_reader,0x1d714c0u,bank0,3120);
    uint32_t table=PS2_ADDR_D_80126F58;
    if(rd(table)!=0x011000b0u||rd(table+4)!=0x80126f68u||rd(table+8)!=0x80126fc8u||rd(table+12))ps2_boot_fail("Tabla de caracteres",table);
    verify_bytes(game_reader,0x437680u,rd(table+4),96);verify_bytes(game_reader,0x4376e0u,rd(table+8),112);
    report->asset_banks=2;report->asset_records=270;report->charset_ok=1;
#ifdef PS2_LOOP_DIAGNOSTIC
    if(loop_mode){ps2_guest_extra_init(memory,ctx);return;}
#endif
    game_pause(memory,ctx,0x80041b84u);
}
#endif
#ifdef PS2_LOOP_DIAGNOSTIC
bool ps2_loop_start(uint32_t t){
    if(t!=PS2_ADDR_D_80126530)return false;
    if(!loop_mode||current!=3||worker_count!=4||rd(t+0x14)!=7||rd(t+4)!=10||rd(PS2_ADDR___osActiveQueue)!=t)
        ps2_boot_fail("Contrato quinto hilo",t);
    init_worker(4,t,0x80041a78u,0x80126ee0u);worker_count=5;ready(t);
    report->extra_created=1;report->host_stack_bytes=worker_count*(STACK_BYTES+2*GUARD_BYTES);
    ps2_boot_yield();return true;
}
void osSetIntMask_recomp(uint8_t *memory,recomp_context *ctx){
    (void)memory;if(current<0||ctx!=&workers[current].cpu)ps2_boot_fail("Mascara sin hilo",0);
    uint32_t global=rd(PS2_ADDR___OSGlobalIntMask),old=(ctx->status_reg&0xff01u)|((rd(workers[current].thread+0x128)&0x3fu)<<16),mask=U32(ctx->r4);
    if(global!=0x003fff01u)ps2_boot_fail("Mascara global no conectada",global);
    ctx->status_reg=(ctx->status_reg&~0xff01u)|(mask&0xff01u);
    wr(workers[current].thread+0x128,(mask>>16)&0x3fu);ctx->r2=old;++report->int_mask_calls;
}
void func_80064C20_recomp(uint8_t *memory,recomp_context *ctx){
    if(!loop_mode||current!=3)ps2_boot_fail("Consulta estado no conectada",0);
    ps2_guest_state_check(memory,ctx);
    if(S32(ctx->r2)!=17)ps2_boot_fail("Estado inicial del juego",U32(ctx->r2));
    report->initial_state=U32(ctx->r2);
}
void func_800354B4_recomp(uint8_t *memory,recomp_context *ctx){
    if(!loop_mode||report->initial_state!=17||!report->extra_created||U32(ctx->r4)||U32(ctx->r5)||U32(ctx->r6))ps2_boot_fail("Primera escena inesperada",U32(ctx->r4));
    if(rd(PS2_ADDR_D_8009DE94)!=17||rd(0x80128be0u)!=0xffffffffu||rd(0x8009de90u))ps2_boot_fail("Inicializacion Game incompleta",0);
    for(unsigned i=0;i<14;i++)if(*(uint8_t*)ps2_entry_mem(ram,(PS2_ADDR_D_80128BF0+i)^3u,1))ps2_boot_fail("Estado auxiliar Game",i);
    uint32_t snapshot=rd(PS2_ADDR_D_800CCDE0);
    if(!snapshot||rd(snapshot-4)!=0x47414d45u)ps2_boot_fail("Snapshot GAME ausente",snapshot);
    report->loop_reached=1;
#ifdef PS2_FRAGMENT_DIAGNOSTIC
    if(fragment_mode){
        if(rd(0x80094860u))ps2_boot_fail("Selector inicial inesperado",0);
        ps2_guest_scene_select(memory,ctx);
        if(U32(ctx->r2)||rd(0x80094860u))ps2_boot_fail("Selector inicial cambio",0);
        report->selector_unchanged=1;return;
    }
#endif
    game_pause(memory,ctx,0x800354b4u);
}
static void loop_extra_probe(recomp_context *boot){
    if(!report->loop_reached||worker_count<5||worker_count>MAX_WORKERS)ps2_boot_fail("Bucle Game pendiente",0);
    dispatch(4);report->workers_started=worker_count;
    if(rd(PS2_ADDR_D_80126F00)!=workers[4].thread)ps2_boot_fail("Quinto hilo no espera",0);
    boot->r4=0x100;func_800033B4(ram,boot);uint32_t work=U32(boot->r2);
    if(!work)ps2_boot_fail("Workspace quinto hilo",0);
    for(unsigned i=0;i<0x100;i++)*(uint8_t*)ps2_entry_mem(ram,(work+i)^3u,1)=0;
    uint32_t reply=work+0x40,buf=work+0x58;
    recomp_context c={0};c.r4=reply;c.r5=buf;c.r6=1;osCreateMesgQueue_recomp(ram,&c);
    /* The original worker ignores unknown operation 0 and acknowledges it.
     * Fill its reply queue to exercise a genuine blocking send and resume. */
    wr(work+8,reply);send(reply,0x12345678u);send(PS2_ADDR_D_80126F00,work);dispatch(4);
    if(rd(reply+4)!=workers[4].thread)ps2_boot_fail("Envio no bloqueado",reply);
    report->blocked_send_checked=1;
    if(receive(reply,work+0x60)!=0x12345678u)ps2_boot_fail("Respuesta anterior alterada",reply);
    dispatch(4);
    if(receive(reply,work+0x60)!=work)ps2_boot_fail("Respuesta quinto hilo",reply);
    if(rd(PS2_ADDR_D_80126F00)!=workers[4].thread||workers[4].blocks!=3||workers[4].resumes!=2)ps2_boot_fail("Quinto hilo no recuperado",0);
    report->extra_replies=1;report->extra_waiting=1;
    boot->r4=work;func_800033DC(ram,boot);
    for(unsigned i=0;i<worker_count;i++)guards(&workers[i]);
    report->stack_guards_ok=1;
}
#endif

#ifdef PS2_OVERLAY_DIAGNOSTIC
static void ps2_overlay_link(uint8_t *,recomp_context *);
#endif
#ifdef PS2_FRAGMENT_DIAGNOSTIC
void func_80004718_recomp(uint8_t *memory,recomp_context *ctx){
    uint32_t id=U32(ctx->r4),dest=U32(ctx->r5);
    if(!fragment_mode||current!=3||!report->selector_unchanged||id!=47||!dest)ps2_boot_fail("Contrato primer modulo",id);
    span(dest,1280);ps2_boot_yield();
    verify_bytes(game_reader,0x10cf70u,dest,1280);
    if(rd(dest)!=0x08fc00bdu||rd(dest+4)||rd(dest+8)!=0x46524147u||rd(dest+12)!=0x4d454e54u||rd(dest+16)!=0x20||rd(dest+20)!=0x400||rd(dest+24)!=0x500||rd(dest+28)!=0x410)ps2_boot_fail("Cabecera primer modulo",dest);
    report->fragment_loaded=1;report->fragment_id=id;report->fragment_bytes=1280;report->fragment_destination=dest;
#ifdef PS2_OVERLAY_DIAGNOSTIC
    if(overlay_mode){ps2_overlay_link(memory,ctx);return;}
#endif
    game_pause(memory,ctx,0x80004718u);
}
#endif

#ifdef PS2_OVERLAY_DIAGNOSTIC
#include "ps2_overlay_reference.generated.h"
#define OVERLAY_MAP (0x800cc630u+47u*8u)
static void overlay_verify(void){
    uint32_t base=report->fragment_destination;
    if(!base||rd(OVERLAY_MAP)!=base||rd(OVERLAY_MAP+4)!=0x410)ps2_boot_fail("Mapa primer modulo",base);
    span(base,0x410);
    for(unsigned i=0;i<256;i++)if(rd(base+i*4)!=ps2_overlay_expected_word(i,base))ps2_boot_fail("Reubicacion primer modulo",i*4);
    for(unsigned i=0x400;i<0x410;i+=4)if(rd(base+i))ps2_boot_fail("BSS primer modulo",i);
}
static void ps2_overlay_link(uint8_t *memory,recomp_context *ctx){
    ps2_guest_fragment_link(memory,ctx);overlay_verify();
    report->relocation_ok=1;report->relocation_records=60;report->overlay_mapping_ok=1;overlay_ready=true;
    ps2_boot_yield();
}
static void overlay_entry(uint8_t *memory,recomp_context *ctx){
    if(!overlay_mode||!overlay_ready||current!=3||U32(ctx->r4)||U32(ctx->r5)||U32(ctx->r31)!=0x80064d08u)ps2_boot_fail("Contrato entrada modulo",U32(ctx->r31));
    overlay_verify();report->overlay_entered=1;
    ps2_guest_overlay_trampoline(memory,ctx);
    if(ctx->tailcall_pending){
        if(ctx->tailcall_target!=0x83f002f4u||ctx->tailcall_func!=func_83F002F4)ps2_boot_fail("Salto entrada modulo",ctx->tailcall_target);
        ctx->tailcall_pending=0;ctx->tailcall_target=0;ctx->tailcall_func=NULL;func_83F002F4(memory,ctx);
    }
    ps2_boot_fail("Modulo retorno inesperado",U32(ctx->r2));
}
recomp_func_t *ps2_overlay_lookup(uint32_t address){
    if(!overlay_mode||!overlay_ready||!report)return NULL;
    uint32_t base=report->fragment_destination;
    if(address>=base&&address<base+0x410u){
        if(current!=3||rd(OVERLAY_MAP)!=base||rd(OVERLAY_MAP+4)!=0x410)ps2_boot_fail("Mapa entrada modulo",address);
        if(address==base)return overlay_entry;
        ps2_boot_fail("Entrada modulo no registrada",address);
    }
    return NULL;
}
void func_80006CD0_recomp(uint8_t *memory,recomp_context *ctx){
    if(!overlay_mode||current!=3||!report->overlay_entered||U32(ctx->r4)!=0x10000||U32(ctx->r5))ps2_boot_fail("Peticion recursos modulo",U32(ctx->r4));
    uint32_t snapshot=rd(PS2_ADDR_D_800CCDE0);
    if(!snapshot||rd(snapshot-4)!=0x4c475657u)ps2_boot_fail("Pool modulo no creado",snapshot);
    report->overlay_pool_ok=1;report->overlay_request=U32(ctx->r4);
#ifdef PS2_BUFFERS_DIAGNOSTIC
    if(buffers_mode){ps2_guest_workspace_init(memory,ctx);ps2_boot_yield();workspace_verify();report->workspace_ok=1;report->workspace_count=2;report->workspace_bytes=131072;return;}
#endif
    game_pause(memory,ctx,0x80006cd0u);
}
#endif


#ifdef PS2_BUFFERS_DIAGNOSTIC
static uint16_t half(uint32_t a){return *(uint16_t*)ps2_entry_mem(ram,a^2u,2);}
static uint8_t byte(uint32_t a){return *(uint8_t*)ps2_entry_mem(ram,a^3u,1);}
static void allocation_check(uint32_t a,uint32_t size){
    if(!a||(a&15u)||rd(a-12)<a||rd(a-12)-a<size)ps2_boot_fail("Reserva grafica invalida",a);
    span(a,size);
}
static void workspace_verify(void){
    uint32_t a=rd(0x800d0518u),b=rd(0x800d051cu);
    allocation_check(a,65536);allocation_check(b,65536);
    if((a<b?a+65536>b:b+65536>a)||rd(a-4)!=0x44594e30u||rd(b-4)!=0x44594e31u||rd(0x800d0524u)!=65536)ps2_boot_fail("Workspace grafico distinto",a);
    unsigned index=1;uint32_t cursor=b,limit=b+65536;
#ifdef PS2_FRAME_SETUP_DIAGNOSTIC
    if(frame_setup_mode&&report->frame_setup_ok){index=0;cursor=a+280;limit=a+65536;}
#ifdef PS2_SCENE_DRAW_DIAGNOSTIC
    if(scene_draw_mode&&report->scene_draw_ok)cursor=report->scene_draw_dl_end;
#endif
#endif
    if(half(0x800d0528u)!=index||rd(0x800d0510u)!=cursor||rd(0x800d0520u)!=limit)ps2_boot_fail("Cursor workspace distinto",rd(0x800d0510u));
}
static void video_verify(void){
    uint32_t v=report->video_descriptor;allocation_check(v,36);
    if(half(v)!=640||half(v+2)!=480||half(v+4)||half(v+6)!=639||half(v+8)||half(v+10)!=479||byte(v+12)!=1||byte(v+13)||byte(v+14)!=2||byte(v+15)||byte(v+16)!=2||byte(v+17)!=1||byte(v+22)||byte(v+23)!=2||rd(v+32))ps2_boot_fail("Descriptor video distinto",v);
    uint32_t profile=rd(0x800ab3c0u);
    if(!profile||half(v+20)!=half(rd(profile+8)))ps2_boot_fail("Perfil video distinto",v);
    uint32_t first=0,last=0;
    for(unsigned i=0;i<2;i++){
        uint32_t buffer=rd(v+24+i*4);allocation_check(buffer,614480);
        uint32_t pixels=rd(buffer+8);
        if(half(buffer)||half(buffer+2)!=2||half(buffer+4)!=640||half(buffer+6)!=480||rd(buffer+12)||!pixels||(pixels&63u)||pixels<buffer+16||pixels-buffer>79||rd(buffer-12)-pixels<614400)ps2_boot_fail("Buffer color distinto",buffer);
        span(pixels,614400);
        if(i&&((pixels<first?pixels+614400>first:first+614400>pixels)||buffer==last))ps2_boot_fail("Buffers color solapados",pixels);
        if(!i){first=pixels;last=buffer;}
    }
}
void func_800082E0_recomp(uint8_t *memory,recomp_context *ctx){
    if(!buffers_mode||current!=3||!report->workspace_ok||U32(ctx->r4)!=1||U32(ctx->r5)||U32(ctx->r6)!=2||U32(ctx->r7)||rd(U32(ctx->r29)+16)!=2||rd(U32(ctx->r29)+20)!=1)ps2_boot_fail("Contrato buffers video",U32(ctx->r4));
    ps2_guest_video_buffers(memory,ctx);report->video_descriptor=U32(ctx->r2);ps2_boot_yield();workspace_verify();video_verify();
    report->video_buffers_ok=1;report->color_buffers=2;report->width=640;report->height=480;report->pixel_bytes=1228800;
}
void func_8004C09C_recomp(uint8_t *memory,recomp_context *ctx){
    if(!buffers_mode||current!=3||!report->video_buffers_ok||U32(ctx->r4)!=3)ps2_boot_fail("Limite buffers video",U32(ctx->r4));
    workspace_verify();video_verify();
#ifdef PS2_CATALOGS_DIAGNOSTIC
    if(catalogs_mode){ps2_guest_graphics_catalogs(memory,ctx);return;}
#endif
    report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);game_pause(memory,ctx,0x8004c09cu);
}
#endif

#ifdef PS2_CATALOGS_DIAGNOSTIC
static void catalog_verify(uint32_t source,uint32_t dest,uint32_t size,bool text){
    allocation_check(dest,size);
    uint8_t expected[256];
    for(uint32_t off=0;off<size;off+=sizeof(expected)){
        uint32_t count=size-off;if(count>sizeof(expected))count=sizeof(expected);
        if(!ps2_rom_read(game_reader,source+off,expected,count))ps2_boot_fail("Referencia catalogo fallo",source+off);
        for(uint32_t i=0;i<count;i++){
            uint32_t pos=off+i;if(pos<2||(pos>=4&&pos<8)||(text&&((pos>=24&&pos<28)||(pos>=0x428&&pos<0x42c))))continue;
            if(byte(dest+pos)!=expected[i])ps2_boot_fail("Catalogo grafico distinto",pos);
        }
    }
    if(half(dest)!=2||rd(dest+4)!=source||rd(dest+12)!=(text?331u:456u))ps2_boot_fail("Cabecera catalogo grafico",dest);
    if(text&&(rd(dest+24)!=rd(PS2_ADDR_D_80097128)||rd(dest+0x428)!=rd(PS2_ADDR_D_80097124)))ps2_boot_fail("Bancos texto no enlazados",dest);
}
void func_8004C8C0_recomp(uint8_t *memory,recomp_context *ctx){
    if(!catalogs_mode||current!=3||!report->video_buffers_ok||U32(ctx->r4)!=237)ps2_boot_fail("Limite catalogos",U32(ctx->r4));
    workspace_verify();video_verify();uint32_t state=rd(0x80097120u);allocation_check(state,556);ps2_boot_yield();
    if(half(state)!=3)ps2_boot_fail("Estado catalogos",state);
    catalog_verify(0x1898000u,rd(state+4),7312,false);catalog_verify(0x1d70000u,rd(state+8),5312,true);
    for(uint32_t off=12;off<556;off+=4)if(rd(state+off))ps2_boot_fail("Slots catalogos no vacios",off);
    if(rd(0x80128080u)!=0xffff0000u||rd(0x80128084u))ps2_boot_fail("Seleccion recurso inicial",0);
    report->graphics_catalogs_ok=1;report->graphics_catalogs=2;report->graphics_records=787;report->graphics_catalog_bytes=12624;report->graphics_context=state;
    report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);
#ifdef PS2_TEXTURE_DIAGNOSTIC
    if(texture_mode){ps2_guest_texture_select(memory,ctx);return;}
#endif
    game_pause(memory,ctx,0x8004c8c0u);
}
#endif

#ifdef PS2_TEXTURE_DIAGNOSTIC
#include "ps2_texture_reference.generated.h"
static uint32_t texture_crc(uint32_t address,uint32_t size){
    uint32_t crc=0xffffffffu;
    for(uint32_t i=0;i<size;i++){
        crc^=byte(address+i);
        for(unsigned bit=0;bit<8;bit++)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1u)));
    }
    return ~crc;
}
void func_80003D00_recomp(uint8_t *memory,recomp_context *ctx){
    uint32_t source=U32(ctx->r4),dest=U32(ctx->r5);
#ifdef PS2_FONTS_DIAGNOSTIC
#ifdef PS2_SCENE_DIAGNOSTIC
    if(scene_mode&&rd(source+12)==8656u){scene_decode(memory,ctx);return;}
#endif
    if(fonts_mode&&(rd(source+12)==102128u||rd(source+12)==85056u)){font_decode(memory,ctx);return;}
#endif
    if(!texture_mode||current!=3||!report->graphics_catalogs_ok)ps2_boot_fail("Descompresion no conectada",source);
    allocation_check(source,7216);allocation_check(dest,114704);ps2_boot_yield();
    verify_bytes(game_reader,0x1b7c860u,source,7216);
    if(rd(source)!=0x50455253u||rd(source+4)!=0x2d535a50u||rd(source+8)!=24||rd(source+12)!=114704||rd(source+16)!=114704||rd(source+20))ps2_boot_fail("Cabecera SZP inesperada",source);
    if(source<dest?source+7216>dest:dest+114704>source)ps2_boot_fail("Reservas SZP solapadas",dest);
    ps2_guest_szp_decode(memory,ctx);ps2_boot_yield();
    uint32_t crc=texture_crc(dest,114704);
    if(crc!=PS2_TEXTURE_DECODED_CRC||rd(dest)!=1||rd(dest+4)!=0x8ff00010u||rd(dest+8)!=0x010000e0u)ps2_boot_fail("Textura descomprimida distinta",crc);
    report->texture_decoded=1;report->texture_address=dest;report->texture_bytes=114704;report->texture_source_bytes=7216;
}
void func_80047588_recomp(uint8_t *memory,recomp_context *ctx){
    if(!texture_mode||current!=3||!report->texture_decoded||U32(ctx->r4)!=24||U32(ctx->r5))ps2_boot_fail("Limite textura",U32(ctx->r4));
    uint32_t dest=report->texture_address,state=report->graphics_context,archive=rd(state+4),entry=archive+16+237*16;
    allocation_check(dest,114704);ps2_boot_yield();workspace_verify();video_verify();
    if(rd(entry)!=0x2e4860u||rd(entry+4)!=7216||rd(entry+8)!=dest||rd(dest)!=1||rd(dest+4)!=16||rd(dest+8)!=0x010000e0u||rd(dest-4)!=entry+8||rd(dest-8)!=0x8004c3a4u)ps2_boot_fail("Publicacion textura distinta",dest);
    uint32_t crc=texture_crc(dest,114704);if(crc!=PS2_TEXTURE_NORMALIZED_CRC)ps2_boot_fail("Textura publicada distinta",crc);
    report->texture_ok=1;report->texture_id=237;report->texture_width=256;report->texture_height=224;report->texture_crc=crc;
    report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);
#ifdef PS2_FONTS_DIAGNOSTIC
    if(fonts_mode){ps2_guest_font_init(memory,ctx);return;}
#endif
    game_pause(memory,ctx,0x80047588u);
}
#endif

#ifdef PS2_FONTS_DIAGNOSTIC
#include "ps2_font_reference.generated.h"
static void font_decode(uint8_t *memory,recomp_context *ctx){
    uint32_t source=U32(ctx->r4),dest=U32(ctx->r5),size=rd(source+12);
    bool large=size==102128u;uint32_t rom_source=large?0x43f900u:0x43b060u,compressed=large?19456u:18592u;
    if(current!=3||report->font_decoded!=(large?0u:1u))ps2_boot_fail("Orden fuentes inesperado",size);
    allocation_check(source,compressed);allocation_check(dest,size);ps2_boot_yield();verify_bytes(game_reader,rom_source,source,compressed);
    if(rd(source)!=0x50455253u||rd(source+4)!=0x2d535a50u||rd(source+8)!=24||rd(source+16)!=size||rd(source+20))ps2_boot_fail("Cabecera fuente SZP",source);
    if(source<dest?source+compressed>dest:dest+size>source)ps2_boot_fail("Reservas fuentes solapadas",dest);
    ps2_guest_szp_decode(memory,ctx);ps2_boot_yield();uint32_t crc=texture_crc(dest,size);
    if(crc!=(large?PS2_FONT24_CRC:PS2_FONT20_CRC))ps2_boot_fail("Fuente descomprimida distinta",crc);
    if(large)report->font24=dest;else report->font20=dest;
    ++report->font_decoded;report->font_bytes+=size;report->font_source_bytes+=compressed;
}
static void fonts_verify(void){
    uint32_t state=rd(0x80126f50u);allocation_check(state,128);ps2_boot_yield();workspace_verify();video_verify();
    uint32_t catalog=rd(state+0x48);allocation_check(catalog,112);
    if(half(catalog)!=6||rd(catalog+4)!=0x437750u||rd(catalog+12)!=6||rd(catalog+16+3*16+8)!=report->font20||rd(catalog+16+4*16+8)!=report->font24||byte(state+0x7a)!=4||byte(state+0x7e)!=8||rd(state-4)!=0x50524e54u||rd(state-8)!=0x80047348u||half(0x80094fb4u))ps2_boot_fail("Estado fuentes distinto",state);
    for(unsigned index=0;index<6;index++){
        uint32_t slot=state+index*12;
        if(index==3||index==4){
            uint32_t dest=index==4?report->font24:report->font20,size=index==4?102128u:85056u;
            allocation_check(dest,size);
            if(half(slot)!=24||half(slot+2)!=(index==4?24:20)||rd(slot+4)!=dest||rd(slot+8)!=dest+176||rd(dest-4)!=index||rd(dest-8)!=0x8004735cu)ps2_boot_fail("Enlace fuente distinto",index);
            if(texture_crc(dest,size)!=(index==4?PS2_FONT24_CRC:PS2_FONT20_CRC))ps2_boot_fail("Fuente publicada distinta",index);
        }else if(rd(slot)||rd(slot+4)||rd(slot+8))ps2_boot_fail("Fuente extra inesperada",index);
    }
    report->fonts_ok=1;report->font_sets=2;report->font_context=state;report->font_catalog=catalog;
}
void func_80004638_recomp(uint8_t *memory,recomp_context *ctx){
    if(!fonts_mode||current!=3||report->font_decoded!=2||U32(ctx->r4)!=1||U32(ctx->r5)!=0x446e30u||U32(ctx->r6)!=0x447d00u||U32(ctx->r7))ps2_boot_fail("Limite fuentes",U32(ctx->r4));
    fonts_verify();
#ifdef PS2_SCENE_DIAGNOSTIC
    if(scene_mode){ps2_guest_scene_load(memory,ctx);return;}
#endif
    report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);game_pause(memory,ctx,0x80004638u);
}
#endif

#ifdef PS2_SCENE_DIAGNOSTIC
#include "ps2_scene_reference.generated.h"
static void scene_decode(uint8_t *memory,recomp_context *ctx){
    uint32_t source=U32(ctx->r4),dest=U32(ctx->r5);
    if(!scene_mode||current!=3||report->scene_decoded||!report->fonts_ok)ps2_boot_fail("Orden escena inesperado",source);
    allocation_check(source,3792);allocation_check(dest,8656);ps2_boot_yield();verify_bytes(game_reader,0x446e30u,source,3792);
    if(rd(source)!=0x50455253u||rd(source+4)!=0x2d535a50u||rd(source+8)!=24||rd(source+12)!=8656||rd(source+16)!=8656||rd(source+20))ps2_boot_fail("Cabecera escena SZP",source);
    if(source<dest?source+3792>dest:dest+8656>source)ps2_boot_fail("Reservas escena solapadas",dest);
    ps2_guest_szp_decode(memory,ctx);ps2_boot_yield();uint32_t crc=texture_crc(dest,8656);
    if(crc!=PS2_SCENE_DECODED_CRC)ps2_boot_fail("Escena descomprimida distinta",crc);
    report->scene_decoded=1;report->scene_address=dest;report->scene_bytes=8656;report->scene_source_bytes=3792;report->scene_crc=crc;
}
void func_83F00020_recomp(uint8_t *memory,recomp_context *ctx){
    if(!scene_mode||current!=3||!report->scene_decoded||U32(ctx->r2)!=report->scene_address)ps2_boot_fail("Limite escena",U32(ctx->r2));
    fonts_verify();uint32_t dest=report->scene_address;allocation_check(dest,8656);ps2_boot_yield();
    if(rd(0x800cc5b8u)!=dest||rd(0x800cc5bcu)!=8656||rd(dest-4)!=0x82000001u||rd(dest-8)!=0x800045e0u)ps2_boot_fail("Enlace segmento escena distinto",dest);
    if(texture_crc(dest,8656)!=PS2_SCENE_DECODED_CRC)ps2_boot_fail("Escena publicada distinta",dest);
    report->scene_ok=1;report->scene_segment=1;
#ifdef PS2_SCENE_INIT_DIAGNOSTIC
    if(scene_init_mode){
        overlay_verify();ps2_guest_scene_reset(memory,ctx);
        if(report->overlay_data_accesses!=1||rd(report->fragment_destination+0x3f0))ps2_boot_fail("Estado escena no reiniciado",report->overlay_data_accesses);
        report->scene_reset_ok=1;report->scene_state_address=report->fragment_destination+0x3f0;return;
    }
#endif
    report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);game_pause(memory,ctx,0x83f00020u);
}
#endif

#ifdef PS2_SCENE_INIT_DIAGNOSTIC
uint32_t ps2_overlay_data_address(uint32_t address){
    if(!scene_init_mode||!overlay_ready||current!=3||!report->scene_ok||address!=0x83f003f0u)ps2_boot_fail("Dato modulo no conectado",address);
    uint32_t base=report->fragment_destination;
    if(rd(OVERLAY_MAP)!=base||rd(OVERLAY_MAP+4)!=0x410||base<0x80000000u||base>0x807ffbf0u)ps2_boot_fail("Mapa datos modulo distinto",base);
    ++report->overlay_data_accesses;return base+0x3f0;
}
void func_80008514_recomp(uint8_t *memory,recomp_context *ctx){
    if(!scene_init_mode||current!=3||!report->scene_reset_ok||U32(ctx->r4)!=report->video_descriptor)ps2_boot_fail("Contrato inicio video",U32(ctx->r4));
    video_verify();ps2_guest_video_begin(memory,ctx);
#ifdef PS2_FRAME_SETUP_DIAGNOSTIC
    if(frame_setup_mode&&report->frame_setup_ok)return;
#endif
    ps2_boot_fail("Inicio video retorno inesperado",0);
}
void func_8003539C_recomp(uint8_t *memory,recomp_context *ctx){
    if(!scene_init_mode||current!=3||!report->scene_reset_ok||!report->scene_ok)ps2_boot_fail("Preparacion audio no conectada",U32(ctx->r4));
    ps2_boot_yield();video_verify();workspace_verify();fonts_verify();
    if(rd(report->scene_state_address)||report->overlay_data_accesses!=1)ps2_boot_fail("Estado escena distinto",report->scene_state_address);
    if(rd(0x800d0554u)!=report->video_descriptor)ps2_boot_fail("Enlace inicio video distinto",rd(0x800d0554u));
    if(texture_crc(report->scene_address,8656)!=PS2_SCENE_DECODED_CRC)ps2_boot_fail("Escena publicada distinta",report->scene_address);
    overlay_verify();report->scene_video_context=rd(0x800d0554u);report->scene_init_ok=1;
#ifdef PS2_AUDIO_DIAGNOSTIC
    if(audio_mode){
        if(byte(0x80090094u)!=1||rd(0x80090098u)!=225||rd(0x80094570u)||byte(0x801221a4u)||byte(0x801221a5u))ps2_boot_fail("Estado audio inicial distinto",rd(0x80090098u));
        for(unsigned i=0;i<512;i++)if(rd(0x80122220u+i*4))ps2_boot_fail("Anillo audio no vacio",i);
#ifdef PS2_AUDIO_QUEUE_DIAGNOSTIC
        if(audio_queue_mode){unsigned before=report->queue_count;ps2_guest_audio_queue_init(memory,ctx);audio_queues_verify(false);report->audio_queue_count=report->queue_count-before;if(report->audio_queue_count!=3)ps2_boot_fail("Creacion colas audio distinta",report->audio_queue_count);report->audio_queue_ok=1;}
#endif
        ps2_guest_audio_prepare(memory,ctx);
#ifdef PS2_AUDIO_QUEUE_DIAGNOSTIC
        if(audio_queue_mode&&report->audio_batch_sent)return;
#endif
        ps2_boot_fail("Preparacion audio retorno inesperado",0);
    }
#endif
    report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);game_pause(memory,ctx,0x8003539cu);
}
#endif

#ifdef PS2_AUDIO_DIAGNOSTIC
/* Expected first commands derived from func_80021BBC and its initial ROM state. */
static const uint32_t audio_expected[12][2]={{0x82010000u,0},{0x82020600u,0},{0x41020000u,0x3f25e354u},{0x47010000u,113},{0x47030000u,113},{0x06040000u,0},{0x06040001u,0},{0x06040002u,0},{0x06040100u,0},{0x06040101u,0},{0x06040102u,0},{0x06040104u,0}};
void func_800186B8_recomp(uint8_t *memory,recomp_context *ctx){
    uint32_t n=report->audio_commands,payload=U32(ctx->r5);
    unsigned capacity=5;
#ifdef PS2_AUDIO_STATE_DIAGNOSTIC
    if(audio_state_mode)capacity=12;
#endif
    if(!audio_mode||current!=3||!report->scene_init_ok||n>=capacity||byte(0x801221a4u)!=n||byte(0x801221a5u)||payload<=workers[3].guest_low||payload>workers[3].guest_high-4)ps2_boot_fail("Limite comandos audio",n);
    if(U32(ctx->r4)!=audio_expected[n][0]||rd(payload)!=audio_expected[n][1])ps2_boot_fail("Comando audio inesperado",U32(ctx->r4));
    ps2_guest_audio_enqueue(memory,ctx);
    if(byte(0x801221a4u)!=n+1||rd(0x80122220u+n*8)!=audio_expected[n][0]||rd(0x80122224u+n*8)!=audio_expected[n][1])ps2_boot_fail("Comando audio no publicado",n);
    ++report->audio_commands;
}
static void audio_verify(unsigned count,unsigned submitted){
    ps2_boot_yield();
    if(byte(0x801221a4u)!=count||byte(0x801221a5u)!=submitted)ps2_boot_fail("Indices audio distintos",byte(0x801221a4u));
    for(unsigned i=0;i<count;i++)for(unsigned word=0;word<2;word++)if(rd(0x80122220u+i*8+word*4)!=audio_expected[i][word])ps2_boot_fail("Anillo audio distinto",i);
    for(unsigned i=count*2;i<512;i++)if(rd(0x80122220u+i*4))ps2_boot_fail("Comando audio extra",i);
    if(byte(0x80090094u)||byte(0x80090b80u)!=1||rd(0x80090098u)!=113||rd(0x80094570u)||byte(0x8009009cu)||byte(0x800900a0u))ps2_boot_fail("Estado audio publicado distinto",rd(0x80090098u));
    overlay_verify();video_verify();workspace_verify();fonts_verify();
    if(rd(report->scene_state_address)||rd(0x800d0554u)!=report->video_descriptor||texture_crc(report->scene_address,8656)!=PS2_SCENE_DECODED_CRC)ps2_boot_fail("Escena alterada por audio",0);
}
void func_80027490_recomp(uint8_t *memory,recomp_context *ctx){
    if(!audio_mode||current!=3||!report->scene_init_ok||report->audio_commands!=5)ps2_boot_fail("Limite preparacion audio",report->audio_commands);
    audio_verify(5,0);
    report->audio_ok=1;report->audio_ring=0x80122220u;report->audio_write_index=5;report->audio_read_index=0;report->audio_mode_value=113;report->audio_init_flag=byte(0x80090094u);
#ifdef PS2_AUDIO_STATE_DIAGNOSTIC
    if(audio_state_mode){
        if(report->audio_update_steps||byte(0x80090bb0u))ps2_boot_fail("Modo secuencias no conectado",byte(0x80090bb0u));
        ps2_guest_audio_sequences(memory,ctx);verify_bytes(game_reader,0x917b0u,0x80090bb0u,0x158);++report->audio_update_steps;return;
    }
#endif
    report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);game_pause(memory,ctx,0x80027490u);
}
#endif

#ifdef PS2_AUDIO_STATE_DIAGNOSTIC
void func_80028340_recomp(uint8_t *memory,recomp_context *ctx){
    if(!audio_state_mode||current!=3||report->audio_update_steps!=1||report->audio_commands!=5)ps2_boot_fail("Orden slots audio",report->audio_update_steps);
    for(unsigned i=0;i<5;i++)if(rd(0x800d1a70u+i*4))ps2_boot_fail("Slots audio iniciales distintos",i);
    ps2_guest_audio_slots(memory,ctx);++report->audio_update_steps;report->audio_slots_processed=2;
}
void func_80031638_recomp(uint8_t *memory,recomp_context *ctx){
    if(!audio_state_mode||current!=3||report->audio_update_steps!=2||report->audio_commands!=12)ps2_boot_fail("Orden streaming audio",report->audio_update_steps);
    if(byte(0x80091a0cu)!=1||byte(0x80091a10u)!=1||rd(0x80091a24u)||rd(0x80091a28u)||byte(0x80091a1cu))ps2_boot_fail("Streaming activo no conectado",0);
    ps2_guest_audio_streams(memory,ctx);++report->audio_update_steps;
}
void func_800239C8_recomp(uint8_t *memory,recomp_context *ctx){
    if(!audio_state_mode||current!=3||report->audio_update_steps!=3||rd(0x80090224u)!=0xffffffffu||rd(0x80090228u))ps2_boot_fail("Orden temporizador audio",report->audio_update_steps);
    ps2_guest_audio_delayed(memory,ctx);++report->audio_update_steps;
}
void func_800187AC_recomp(uint8_t *memory,recomp_context *ctx){
    if(!audio_state_mode||current!=3||report->audio_update_steps!=4||report->audio_commands!=12||report->audio_slots_processed!=2)ps2_boot_fail("Limite estado audio",report->audio_update_steps);
    audio_verify(12,0);
    for(unsigned i=0;i<4;i++)if(rd(0x800d1a70u+i*4)!=0xffffffffu)ps2_boot_fail("Slots audio publicados distintos",i);
    if(rd(0x800d1a80u)!=0x7f7f0000u)ps2_boot_fail("Parametros slots audio distintos",rd(0x800d1a80u));
    verify_bytes(game_reader,0x917b0u,0x80090bb0u,0x158);verify_bytes(game_reader,0x9260cu,0x80091a0cu,44);verify_bytes(game_reader,0x90e24u,0x80090224u,8);
#ifdef PS2_AUDIO_QUEUE_DIAGNOSTIC
    if(audio_queue_mode)audio_queues_verify(false);else
#endif
    if(rd(0x801221bcu))ps2_boot_fail("Cola audio inesperada",rd(0x801221bcu));
    report->audio_state_ok=1;report->audio_write_index=12;report->audio_flush_queue=0;
#ifdef PS2_AUDIO_QUEUE_DIAGNOSTIC
    if(audio_queue_mode){
        const uint32_t queue=0x801221d8u;
        /* Exercise original nonblocking rejection before publishing the real batch. */
        for(unsigned i=0;i<4;i++)send(queue,0x51465500u+i);
        ps2_guest_audio_flush(memory,ctx);
        if(U32(ctx->r2)!=0xffffffffu||byte(0x801221a5u)||rd(queue+8)!=4)ps2_boot_fail("Rechazo cola audio llena",U32(ctx->r2));
        for(unsigned i=0;i<4;i++){
            if(rd(rd(queue+20)+rd(queue+12)*4)!=0x51465500u+i)ps2_boot_fail("Mensaje cola llena alterado",i);
            receive(queue,0);
        }
        for(unsigned i=0;i<12;i++)for(unsigned word=0;word<2;word++)if(rd(0x80122220u+i*8+word*4)!=audio_expected[i][word])ps2_boot_fail("Lote audio perdido",i);
        report->audio_full_rejected=1;audio_queues_verify(false);
        ps2_guest_audio_flush(memory,ctx);
        if(U32(ctx->r2)||byte(0x801221a5u)!=12||byte(0x801221a6u))ps2_boot_fail("Envio lote audio distinto",U32(ctx->r2));
        audio_queues_verify(true);report->audio_batch_sent=1;report->audio_batch_message=12;report->audio_flush_queue=queue;report->audio_queue_pending=1;report->audio_submitted_index=12;report->audio_consumed_index=0;report->audio_read_index=12;return;
    }
#endif
    report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);game_pause(memory,ctx,0x800187acu);
}
#endif

#ifdef PS2_AUDIO_QUEUE_DIAGNOSTIC
static void audio_queues_verify(bool sent){
    const uint32_t queues[3]={0x801221c0u,0x801221d8u,0x801221f0u},buffers[3]={0x80122208u,0x80122210u,0x8012220cu},caps[3]={1,4,1};
    if(rd(0x801221b8u)!=queues[0]||rd(0x801221bcu)!=queues[1]||rd(0x801221b4u)!=queues[2])ps2_boot_fail("Enlaces colas audio distintos",rd(0x801221bcu));
    for(unsigned i=0;i<3;i++){
        uint32_t q=queues[i];
        if(rd(q)!=PS2_ADDR___osThreadTail||rd(q+4)!=PS2_ADDR___osThreadTail||rd(q+8)!=(sent&&i==1?1u:0u)||rd(q+12)||rd(q+16)!=caps[i]||rd(q+20)!=buffers[i])ps2_boot_fail("Descriptor cola audio distinto",q);
    }
    if(sent&&rd(buffers[1])!=12)ps2_boot_fail("Mensaje lote audio distinto",rd(buffers[1]));
}
void func_80001F34_recomp(uint8_t *memory,recomp_context *ctx){
    if(!audio_queue_mode||current!=3||!report->audio_batch_sent||!report->audio_full_rejected||U32(ctx->r4))ps2_boot_fail("Limite envio audio",U32(ctx->r4));
    audio_verify(12,12);audio_queues_verify(true);
    if(byte(0x801221a6u))ps2_boot_fail("Consumo audio inesperado",byte(0x801221a6u));
#ifdef PS2_VIDEO_DIAGNOSTIC
    if(video_mode){
        if(rd(0x800ab3ccu)!=PS2_ADDR___osThreadTail||rd(0x800ab3d0u)!=PS2_ADDR___osThreadTail||rd(0x800ab3d4u)||rd(0x800ab3d8u)||rd(0x800ab3dcu)!=1||rd(0x800ab3e0u)!=0x800ab3c4u||rd(0x800ab3e4u)!=PS2_ADDR___osThreadTail||rd(0x800ab3ecu))ps2_boot_fail("Colas video iniciales distintas",0);
        ps2_guest_video_request(memory,ctx);
        if(U32(ctx->r2)||rd(0x800ab3d4u)!=1||rd(0x800ab3c4u))ps2_boot_fail("Peticion video no publicada",U32(ctx->r2));
        report->video_request_sent=1;report->video_request_pending=1;return;
    }
#endif
    report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);game_pause(memory,ctx,0x80001f34u);
}
#endif

#ifdef PS2_VIDEO_DIAGNOSTIC
void func_80001F08_recomp(uint8_t *memory,recomp_context *ctx){
    if(!video_mode||current!=3||!report->video_request_sent||rd(0x800ab3d4u)!=1||rd(0x800ab3ecu))ps2_boot_fail("Contrato espera video",0);
    report->video_wait_started=1;ps2_guest_video_wait(memory,ctx);
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
    if(video_cycle_mode&&report->video_response_sent&&!U32(ctx->r2)&&!rd(0x800ab3ecu)){report->video_response_consumed=1;report->video_response_pending=0;report->video_game_waiting=0;return;}
#endif
    ps2_boot_fail("Respuesta video prematura",0);
}
static void video_prepared_verify(unsigned pending){ps2_boot_yield();
    uint32_t thread=PS2_ADDR_leoDiskID,client=thread+0x1c0,task=0x800ab400u;
    unsigned first=0;uint32_t waiter=workers[3].thread;
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
    if(video_cycle_mode&&report->video_handler_completed)first=report->video_retrace_events%4;
    if(video_cycle_mode&&report->video_response_consumed)waiter=PS2_ADDR___osThreadTail;
#endif
    if(rd(0x800cda30u)!=thread||rd(thread+0x1d8)||rd(thread+0x1dcu)||rd(client)!=PS2_ADDR___osThreadTail||rd(client+4)!=PS2_ADDR___osThreadTail||rd(client+8)||rd(client+12)!=first||rd(client+16)!=4||rd(client+20)!=thread+0x1b0)ps2_boot_fail("Registro hilo video distinto",thread);
    for(unsigned i=0;i<2;i++){
        uint32_t preset=0x800ab480u+i*16;
        uint32_t header=0x020001ffu;
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
        if(video_cycle_mode&&report->video_handler_completed&&i==0)header=0x02000100u;
#endif
        if(rd(preset)!=header||rd(preset+4)||rd(preset+8)||rd(preset+12))ps2_boot_fail("Preset video distinto",preset);
    }
    static const uint32_t expected[16]={1,0,0x800ab4a0u,256,0x800a63d0u,4096,0x800a7a00u,2048,0x800ab5a0u,1024,0x800ac5b0u,0x800cc5b0u,0,0,0x800ab9b0u,3072};
    for(unsigned i=0;i<16;i++)if(rd(task+0x20+i*4)!=expected[i])ps2_boot_fail("Tarea video distinta",i);
    uint32_t q=task+4;
    if(rd(task)||rd(q)!=PS2_ADDR___osThreadTail||rd(q+4)!=PS2_ADDR___osThreadTail||rd(q+8)||rd(q+12)||rd(q+16)!=1||rd(q+20)!=task)ps2_boot_fail("Cola tarea video distinta",q);
    if(rd(0x800ab3e4u)!=waiter||rd(0x800ab3ecu)||rd(0x800ab3d4u)!=pending||rd(0x800ab3c4u))ps2_boot_fail("Espera Game video distinta",0);
    audio_verify(12,12);audio_queues_verify(true);video_verify();workspace_verify();verify_bytes(game_reader,0xb70u,0x800ab4a0u,256);verify_bytes(game_reader,0x437620u,PS2_ADDR_D_80124D00,76);
}
void func_800015C0_recomp(uint8_t *memory,recomp_context *ctx){
    if(!video_mode||current!=5||!report->video_game_waiting||U32(ctx->r4)!=0x800ab400u)ps2_boot_fail("Contrato tarea inicial video",U32(ctx->r4));
    ps2_guest_video_task_init(memory,ctx);
    video_prepared_verify(1);uint32_t thread=PS2_ADDR_leoDiskID,task=0x800ab400u;
    report->video_ok=1;report->video_worker_registered=1;report->video_presets_ok=1;report->video_task_ok=1;report->video_task_address=task;report->game_table_ok=1;report->game_boundary=0x800015c0u;report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);
#ifdef PS2_VIDEO_SETUP_DIAGNOSTIC
    if(video_setup_mode){if(half(0x800cda58u))ps2_boot_fail("PreNMI video no conectado",0);return;}
#endif
    game_done=true;
    wr(thread+0xf0,(uint32_t)(ctx->r29>>32));wr(thread+0xf4,U32(ctx->r29));state(thread,1);wr(PS2_ADDR___osRunningThread,0);ps2_fiber_swap(&workers[5].fiber,&controller);abort();
}
#endif

#ifdef PS2_VIDEO_SETUP_DIAGNOSTIC
void func_8000A080_recomp(uint8_t *memory,recomp_context *ctx){
    unsigned n=report->video_profile_updates;uint32_t phase=U32(ctx->r4),base=0x800d0f98u;
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
    if(video_cycle_mode&&n==4&&phase==0&&report->video_handler_completed){
        ps2_boot_yield();
        if(rd(0x800ab3ecu)!=1||rd(0x800ab3c8u)!=0x444f4e45u||rd(0x800ab3e4u)!=PS2_ADDR___osThreadTail)ps2_boot_fail("Respuesta original video distinta",0);
        report->video_response_sent=1;report->video_response_pending=1;
        uint32_t thread=workers[5].thread;wr(thread+0xf0,(uint32_t)(ctx->r29>>32));wr(thread+0xf4,U32(ctx->r29));state(thread,1);wr(PS2_ADDR___osRunningThread,0);ps2_fiber_swap(&workers[5].fiber,&controller);abort();
    }
#endif
    unsigned capacity=3;
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
    if(video_cycle_mode)capacity=4;
#endif
    if(!video_setup_mode||current!=5||!report->video_task_ok||n>=capacity||phase!=n||half(0x800d11eau))ps2_boot_fail("Orden perfil video",phase);
    uint32_t hi=n?(uint32_t)(ticks>>32):rd(0x800cda28u),lo=n?(uint32_t)ticks:rd(0x800cda2cu);
    ps2_guest_video_profile(memory,ctx);
    if(rd(base+n*8)!=hi||rd(base+n*8+4)!=lo||half(0x800d11eau)!=(n==3?1u:0u))ps2_boot_fail("Registro perfil video distinto",phase);
    ++report->video_profile_updates;report->video_profile_address=base;
    if(n&&n<3){report->video_profile_clock_hi=hi;report->video_profile_clock_lo=lo;}
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
    if(n==3){report->video_cycle_clock_hi=hi;report->video_cycle_clock_lo=lo;}
#endif
}
void func_8000177C_recomp(uint8_t *memory,recomp_context *ctx){
    if(!video_setup_mode||current!=5||report->video_profile_updates!=3||U32(ctx->r4)||rd(0x800ab3d4u)||rd(0x800ab3e4u)!=workers[3].thread||rd(0x800ab3ecu)||byte(PS2_ADDR_leoDiskID+0xa8au))ps2_boot_fail("Contrato seleccion video",U32(ctx->r4));
    report->video_request_consumed=1;report->video_request_pending=0;ps2_guest_video_select(memory,ctx);report->video_selected_state=0x800ab470u;
}
void func_800017F8_recomp(uint8_t *memory,recomp_context *ctx){
    (void)memory;
    if(!video_setup_mode||current!=5||!report->video_request_consumed||report->video_selected_state!=0x800ab470u||report->video_profile_updates!=3)ps2_boot_fail("Limite preparacion video",0);
    video_prepared_verify(0);
    if(rd(0x800ab470u)!=0x02000100u||rd(0x800ab474u)||rd(0x800ab478u)||rd(0x800ab47cu))ps2_boot_fail("Seleccion video publicada distinta",rd(0x800ab470u));
    if(half(0x800d11eau)||rd(0x800d0f98u)!=rd(0x800cda28u)||rd(0x800d0f9cu)!=rd(0x800cda2cu))ps2_boot_fail("Perfil video publicado distinto",0);
    for(unsigned n=1;n<=2;n++)if(rd(0x800d0f98u+n*8)!=report->video_profile_clock_hi||rd(0x800d0f9cu+n*8)!=report->video_profile_clock_lo)ps2_boot_fail("Perfil video publicado distinto",n);
    report->video_setup_ok=1;
#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
    if(video_cycle_mode){
        if(rd(PS2_ADDR_leoDiskID+0xaa4u)||rd(PS2_ADDR_leoDiskID+0xaacu)||rd(0x800ab474u))ps2_boot_fail("Tarea grafica activa no conectada",0);
        report->video_cycle_initial_clock_hi=rd(0x800d0f98u);report->video_cycle_initial_clock_lo=rd(0x800d0f9cu);
        ps2_guest_video_display(memory,ctx);
        if(U32(ctx->r2)!=2||report->video_retrace_events!=2||!report->video_vi_swap_ok)ps2_boot_fail("Ciclo video incompleto",U32(ctx->r2));
        report->video_handler_completed=1;report->video_frame_retraces=2;return;
    }
#endif
    report->game_boundary=0x800017f8u;report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);game_done=true;
    uint32_t thread=workers[5].thread;wr(thread+0xf0,(uint32_t)(ctx->r29>>32));wr(thread+0xf4,U32(ctx->r29));state(thread,1);wr(PS2_ADDR___osRunningThread,0);ps2_fiber_swap(&workers[5].fiber,&controller);abort();
}
#endif

#ifdef PS2_VIDEO_CYCLE_DIAGNOSTIC
static void video_cycle_drive(void){
    uint32_t client=PS2_ADDR_leoDiskID+0x1c0;
    for(unsigned i=0;i<2;i++){
        if(rd(client)!=workers[5].thread||rd(client+8)||rd(PS2_ADDR_D_800CDA10)!=workers[1].thread)ps2_boot_fail("Video no espera retrace",i);
        ticks+=781250u;send(PS2_ADDR_D_800CDA10,102);dispatch(1);
        if(rd(0x800cda54u)!=11+i||rd(client+8)!=1||rd(rd(client+20)+rd(client+12)*4)!=0x56545245u)ps2_boot_fail("Retrace cliente no entregado",i);
        ++report->video_retrace_events;++report->retrace_processed;dispatch(5);
    }
    if(!report->video_response_sent||rd(0x800ab3ecu)!=1)ps2_boot_fail("DONE original ausente",0);
    dispatch(3);if(!game_done)ps2_boot_fail("Game no alcanzo limite video",0);
}
void osViSwapBuffer_recomp(uint8_t *memory,recomp_context *ctx){
    uint32_t buffer=rd(PS2_ADDR_leoDiskID+0x9e0),pixels=rd(buffer+8),frame=U32(ctx->r4);
    if(!video_cycle_mode||current!=5||report->video_vi_swap_ok||frame!=pixels||(frame&63u)||half(buffer+4)!=640||half(buffer+6)!=1)ps2_boot_fail("Buffer VI no conectado",frame);
    span(frame,1280);for(unsigned i=0;i<640;i++)if(half(frame+i*2)!=1)ps2_boot_fail("Linea inicial VI distinta",i);
    ps2_guest_vi_swap(memory,ctx);uint32_t next=rd(PS2_ADDR___osViNext);
    if(rd(next+4)!=frame||!(half(next)&0x10u)||rd(next+0x24)!=0x3f800000u)ps2_boot_fail("Publicacion VI distinta",frame);
    report->video_vi_swap_ok=1;report->video_vi_framebuffer=frame;report->video_vi_state=half(next);
}
void func_800080B8_recomp(uint8_t *memory,recomp_context *ctx){
    if(!video_cycle_mode||current!=3||!report->video_response_consumed||!report->video_handler_completed||report->video_profile_updates!=4||report->video_retrace_events!=2||report->video_game_waiting)ps2_boot_fail("Limite ciclo video",0);
    video_prepared_verify(0);
    if(rd(0x800d0f98u)!=report->video_cycle_initial_clock_hi||rd(0x800d0f9cu)!=report->video_cycle_initial_clock_lo||rd(0x800d0fb0u)!=report->video_cycle_clock_hi||rd(0x800d0fb4u)!=report->video_cycle_clock_lo||half(0x800d11eau)!=1)ps2_boot_fail("Perfil ciclo video distinto",0);
    for(unsigned n=1;n<=2;n++)if(rd(0x800d0f98u+n*8)!=report->video_profile_clock_hi||rd(0x800d0f9cu+n*8)!=report->video_profile_clock_lo)ps2_boot_fail("Perfil anterior video alterado",n);
    if(byte(PS2_ADDR_leoDiskID+0xa8bu)!=2||byte(report->video_descriptor+0x17)!=2)ps2_boot_fail("Retraces video distintos",0);
    uint32_t next=rd(PS2_ADDR___osViNext),pixels=report->video_vi_framebuffer;
    if(rd(next+4)!=pixels||half(next)!=report->video_vi_state||rd(0x800ab3ccu)!=PS2_ADDR___osThreadTail||rd(0x800ab3d4u)||rd(0x800ab3e4u)!=PS2_ADDR___osThreadTail||rd(0x800ab3ecu))ps2_boot_fail("Estado final VI distinto",0);
    uint32_t color=half(report->video_descriptor+0x14);for(unsigned i=0;i<640;i++)if(half(pixels+i*2)!=color)ps2_boot_fail("Linea Game VI distinta",i);
    report->video_clear_color=color;report->video_clear_pixels=640;report->video_cycle_ok=1;report->graphics_pool_free=rd(PS2_ADDR_D_800CCDB0+0x1cu);
#ifdef PS2_FRAME_SETUP_DIAGNOSTIC
    if(frame_setup_mode){
        ps2_guest_frame_begin(memory,ctx);report->frame_setup_ok=1;ps2_boot_yield();frame_setup_verify();return;
    }
#endif
    game_pause(memory,ctx,0x800080b8u);
}
#endif

#ifdef PS2_FRAME_SETUP_DIAGNOSTIC
void __osProbeTLB_recomp(uint8_t *memory,recomp_context *ctx){
    (void)memory;
    /* This bounded scene emits null for its fourteen unused segments. The
     * runtime has no TLB mappings: use the SDK's unmapped-address result. */
    if(!frame_setup_mode||current!=3||U32(ctx->r4))ps2_boot_fail("TLB grafico no conectado",U32(ctx->r4));
    ++report->frame_null_segments;ctx->r2=(gpr)(int32_t)-1;
}
static void frame_setup_verify(void){
    workspace_verify();video_verify();
    uint32_t base=rd(0x800d0518u),end=rd(0x800d0510u),segments=0x800cc5b0u;
    if(rd(segments)!=0x80000000u||rd(segments+4)!=PS2_RAM_SIZE||rd(segments+8)!=report->scene_address||rd(segments+12)!=8656||report->frame_null_segments!=14)ps2_boot_fail("Segmentos cuadro distintos",rd(segments));
    for(unsigned i=0;i<16;i++){
        uint32_t physical=i==0?0:i==1?(report->scene_address&0x1fffffffu):0xffffffffu;
        if(i>1&&(rd(segments+i*8)||rd(segments+i*8+4)))ps2_boot_fail("Segmento grafico activo inesperado",i);
        if(rd(base+i*8)!=(0xdb060000u+i*4)||rd(base+i*8+4)!=physical)ps2_boot_fail("Comando segmento distinto",i);
    }
    static const uint32_t states[][2]={
        {0xe7000000u,0},{0xe3000800u,0x00800000u},{0xe3000f00u,0},{0xe3001001u,0},{0xe3000d01u,0},{0xe3000c00u,0x00080000u},
        {0xe3001201u,0x2000},{0xe3001402u,0xc00},{0xe3001700u,0},{0xe2001e01u,0},{0xe3001801u,0},{0xe3001a01u,0},
        {0xe3000a01u,0},{0xe200001cu,0x0f0a4000u},{0xfcffffffu,0xfffe793cu},{0xe7000000u,0},
        {0xd9c0f9fbu,0},{0xd9ffffffu,0x00200404u},{0xd7000000u,0}
    };
    for(unsigned i=0;i<19;i++)for(unsigned j=0;j<2;j++)if(rd(base+(16+i)*8+j*4)!=states[i][j])ps2_boot_fail("Estado grafico emitido distinto",i);
    if(end!=base+280||rd(0x80087220u)||rd(0x800d0530u)||rd(0x800d0534u))ps2_boot_fail("Estado inicial cuadro distinto",end);
    report->frame_workspace_index=0;report->frame_dl_start=base;report->frame_dl_end=end;report->frame_dl_commands=35;
    report->frame_segment_commands=16;report->frame_state_commands=19;report->frame_dl_crc=texture_crc(base,280);
}
void func_83F00298_recomp(uint8_t *memory,recomp_context *ctx){
    if(!frame_setup_mode||current!=3||!report->frame_setup_ok||!report->video_cycle_ok||U32(ctx->r31)!=0x83f003a4u)ps2_boot_fail("Limite cuadro original",U32(ctx->r31));
    ps2_boot_yield();frame_setup_verify();video_prepared_verify(0);
    if(texture_crc(report->scene_address,8656)!=PS2_SCENE_DECODED_CRC)ps2_boot_fail("Escena cuadro alterada",report->scene_address);
#ifdef PS2_SCENE_DRAW_DIAGNOSTIC
    if(scene_draw_mode){report->scene_draw_started=1;ps2_guest_scene_draw(memory,ctx);ps2_boot_fail("Dibujo retorno inesperado",0);}
#endif
    game_pause(memory,ctx,0x83f00298u);
}
#endif

#ifdef PS2_SCENE_DRAW_DIAGNOSTIC
void func_80008648_recomp(uint8_t *memory,recomp_context *ctx){
    if(!scene_draw_mode||current!=3||!report->scene_draw_started||U32(ctx->r31)!=0x83f00118u)ps2_boot_fail("Limite dibujo original",U32(ctx->r31));
    ps2_boot_yield();uint32_t base=report->frame_dl_start,end=rd(0x800d0510u),buffer=rd(report->video_descriptor+24);
    if(end!=base+329*8||half(0x800d0528u)||rd(0x800d0520u)!=base+65536)ps2_boot_fail("Lista dibujo fuera workspace",end);
    if(texture_crc(base,280)!=report->frame_dl_crc)ps2_boot_fail("Prefijo cuadro alterado",base);
    if(rd(0x80087220u)!=buffer)ps2_boot_fail("Buffer dibujo distinto",rd(0x80087220u));
    if(texture_crc(report->texture_address,114704)!=PS2_TEXTURE_NORMALIZED_CRC)ps2_boot_fail("Textura dibujo alterada",report->texture_address);
    if(texture_crc(report->scene_address,8656)!=PS2_SCENE_DECODED_CRC)ps2_boot_fail("Escena dibujo alterada",report->scene_address);
    uint32_t head[][2]={{0xe7000000u,0},{0xff10027fu,rd(buffer+8)&0x1fffffffu},{0xe7000000u,0},{0xed000000u,0x00a00780u},
        {0xe3000a01u,0},{0xe7000000u,0},{0xe3000a01u,0x00300000u},{0xe200001cu,0},{0xe7000000u,0},
        {0xf7000000u,0x00010001u},{0xf69fc77cu,0},{0xde000000u,0x80094e38u},{0xe200001cu,0x0f0a4000u}};
    for(unsigned i=0;i<13;i++)for(unsigned j=0;j<2;j++)if(rd(base+(35+i)*8+j*4)!=head[i][j])ps2_boot_fail("Comando dibujo distinto",i);
    for(unsigned i=0;i<28;i++){
        uint32_t strip[][2]={{0xfd100000u,report->texture_address+16+i*4096},{0xf5100000u,0x07080200u},{0xe6000000u,0},
            {0xf3000000u,0x077ff000u},{0xe7000000u,0},{0xf5108000u,0x00080200u},{0xf2000000u,0x003fc01cu},
            {0xe4700000u+((136+i*8)*4),0x00300000u+((128+i*8)*4)},{0xe1000000u,0},{0xf1000000u,0x04000400u}};
        for(unsigned k=0;k<10;k++)for(unsigned j=0;j<2;j++)if(rd(base+(48+i*10+k)*8+j*4)!=strip[k][j])ps2_boot_fail("Franja textura distinta",i*10+k);
    }
    if(rd(base+328*8)!=0xde000000u||rd(base+328*8+4)!=0x80094f50u)ps2_boot_fail("Restauracion dibujo distinta",0);
    verify_bytes(game_reader,0x95a38u,0x80094e38u,64);verify_bytes(game_reader,0x95b50u,0x80094f50u,32);
    if(half(0x800d0530u)||half(0x800d0532u)!=639||half(0x800d0534u)!=479||half(0x800d0536u))ps2_boot_fail("Limites dibujo distintos",0);
    report->scene_draw_dl_end=end;report->scene_draw_commands=329;report->scene_draw_crc=texture_crc(base,end-base);
    report->scene_draw_color_buffer=buffer;report->scene_draw_texture_rects=28;report->scene_draw_calls=2;report->scene_draw_texture_bytes=114688;report->scene_draw_ok=1;
    workspace_verify();video_verify();video_prepared_verify(0);
    game_pause(memory,ctx,0x80008648u);
}
#endif
