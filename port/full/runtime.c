/* Runtime general del juego completo.
 *
 * Modelo: cada hilo de libultra es un fiber cooperativo. Un controlador elige
 * siempre el hilo listo de mayor prioridad. El tiempo es virtual (contador de
 * 46,875 MHz): avanza con los checkpoints de bucle del código recompilado y,
 * cuando ningún hilo puede ejecutarse, salta al siguiente evento (retrace,
 * temporizador o fin de tarea). Las colas viven en la memoria del juego con el
 * formato de OSMesgQueue; las esperas se registran en el anfitrión. */
#include "ps2full.h"
#include "audio_hle.h"
#include "ps2_transferpak.h"
#include "ps2_flash.h"
#include "ps2full_symbols.h"
#include "recomp.h"
#include "funcs.h"
#include "../include/ps2_game.generated.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef __arm__
#include <ucontext.h>
#endif

enum {
    MAX_THREADS = 32,
    MAX_PENDING = 64,
    MAX_TIMERS = 16,
    STACK_BYTES = 256 * 1024,
    COUNT_PER_RETRACE = 781250,     /* 46 875 000 / 60 */
    CHECKPOINT_BATCH = 256,
    COUNT_PER_BATCH = 2048,         /* coste aproximado de 256 vueltas de bucle */
    SP_TASK_COUNT = 20000,          /* ~0,4 ms hasta el fin de tarea SP */
    SI_COUNT = 10000,
    FLASH_BYTES = PS2_FLASH_BYTES,
};
enum { T_FREE, T_STOPPED, T_READY, T_RUNNING, T_WAITING, T_DEAD };
enum { OS_EVENT_SP = 4, OS_EVENT_SI = 5, OS_EVENT_VI = 7, OS_EVENT_DP = 9, OS_EVENTS = 15 };

#ifdef __arm__
typedef struct { void *sp; } Fiber;
extern void ps2_fiber_swap(Fiber *, Fiber *);
#else
typedef ucontext_t Fiber;
static void ps2_fiber_swap(Fiber *from, Fiber *to) { if (swapcontext(from, to)) abort(); }
#endif

typedef struct {
    int state;
    uint32_t addr, entry, arg, sp;
    int32_t pri;
    uint32_t wait_mq, wait_send, wait_seq, fpcsr;
    uint64_t wait_t0, wait_v0;   /* ps2full_wait_take: inicio de la espera (real y virtual) */
    uint32_t woke_by;            /* ps2full_wait_take: quién la despertó (post_source) */
    bool boot;
    uint8_t *stack;
    Fiber fiber;
    recomp_context cpu;
} GThread;

typedef struct { uint64_t when; uint32_t mq, msg; int kind; } Pending; /* kind: PS2_BUSY_* si es el fin de una tarea del anfitrión */
typedef struct { bool used; uint32_t addr; uint64_t when, interval; uint32_t mq, msg; } Timer;

static uint8_t *ram;
static Ps2Rom *rom;
static Ps2Hooks hooks;
static Ps2Status status;
static GThread threads[MAX_THREADS];
static GThread *current;
static Fiber controller;
static bool started, failed, stop_requested, in_run;
static jmp_buf run_jmp;
static uint32_t wait_counter, retrace_goal;
static uint64_t now, next_retrace;
static Pending pending[MAX_PENDING];
static unsigned pending_count;
static Timer timers[MAX_TIMERS];
static uint32_t events[OS_EVENTS][2];
static uint32_t vi_mq, vi_msg, vi_every = 1, vi_next_fb, vi_cur_fb;
static uint32_t int_mask = 0x3fffff, batch_counter;
static uint8_t flash_page[128];
static uint32_t io_scratch[4];
static bool trace;
#define TRACE(...) do { if (trace) { fprintf(stderr, "[%8u t=%08X] ", status.retraces, current ? current->addr : 0); fprintf(stderr, __VA_ARGS__); fputc(10, stderr); } } while (0)
uint16_t ps2full_buttons;
int8_t ps2full_stick_x, ps2full_stick_y;

/* ---------- lockstep y hash de sincronía (ps2full.h) ---------- */
static bool lockstep;
static uint64_t sync_hash = 0xcbf29ce484222325ull;
static void sync_mix(uint32_t v) {
    for (unsigned i = 0; i < 4; i++) { sync_hash ^= (v >> (8 * i)) & 0xffu; sync_hash *= 0x100000001b3ull; }
}
uint64_t ps2full_sync_hash(void) { return sync_hash; }
void (*ps2full_sync_note)(char kind, uint32_t a, uint32_t b, uint32_t c, uint64_t when);
#define SYNC_NOTE(k, a, b, c) do { if (ps2full_sync_note) ps2full_sync_note((k), (a), (b), (c), now); } while (0)
bool ps2full_lockstep(void) { return lockstep; }
/* DAC virtual del modo lockstep: muestras encoladas en unidades de
 * muestra x 46 875 000 (el reloj virtual), consumidas a la frecuencia del AI. */
static uint64_t vdac_queue, vdac_last, vdac_t;
static uint32_t vdac_rate;
static void vdac_advance(uint64_t t) {
    if (t > vdac_t && vdac_rate) {
        const uint64_t used = (t - vdac_t) * vdac_rate;
        vdac_queue = used >= vdac_queue ? 0 : vdac_queue - used;
    }
    vdac_t = t;
}

/* ---------- memoria del juego ---------- */
static uint32_t off(uint32_t a, unsigned width) {
    uint32_t o = a & 0x1fffffffu;
    if (o > PS2_RDRAM_BYTES - width) ps2full_fail("Acceso fuera de RDRAM", a);
    return o;
}
static uint32_t rd(uint32_t a) { return *(uint32_t *)(ram + off(a, 4)); }
static void wr(uint32_t a, uint32_t v) { *(uint32_t *)(ram + off(a, 4)) = v; }
static inline uint16_t rh(uint32_t a) { return *(uint16_t *)(ram + off(a ^ 2u, 2)); }
static void wh(uint32_t a, uint16_t v) { *(uint16_t *)(ram + off(a ^ 2u, 2)) = v; }
static uint8_t rb(uint32_t a) { return ram[off(a ^ 3u, 1)]; }
static void wb(uint32_t a, uint8_t v) { ram[off(a ^ 3u, 1)] = v; }
static uint32_t arg_stack(recomp_context *ctx, unsigned index) { return rd(U32(ctx->r29) + 16 + 4 * index); }

/* Registros del AI. El juego escribe AI_DRAM_ADDR y AI_LEN por cada buffer;
 * un AI_LEN pendiente se entrega al anfitrión (on_audio) en el siguiente acceso
 * al AI o en el siguiente retrace. AI_STATUS siempre libre. */
static uint32_t ai_regs[8];
static void ai_flush(void) {
    static bool end_8k;
    uint32_t len = ai_regs[1] & 0x3fff8u;
    ai_regs[1] = 0;
    if (!len) return;
    status.audio_buffers++;
    uint32_t freq = ai_regs[4] ? 48681812u / (ai_regs[4] + 1u) : 32000u;
    /* Fallo del AI de la N64: tras un buffer que acaba justo en un límite de
     * 8 KiB, el siguiente se lee 0x2000 bytes más allá de lo programado.
     * osAiSetNextBuffer lo compensa restando 0x2000; sin imitarlo se leía
     * memoria vieja (el "galope" del canal izquierdo en el GB Tower). */
    uint32_t addr = ai_regs[0] + (end_8k ? 0x2000u : 0u);
    end_8k = ((addr + len) & 0x1fffu) == 0;
    if (lockstep) {
        vdac_advance(now);
        vdac_rate = freq; vdac_last = (uint64_t)(len / 4) * 46875000u; vdac_queue += vdac_last;
    }
    if (hooks.on_audio) hooks.on_audio(ram, addr & 0x7ffff8u, len, freq, hooks.user);
}

/* SP_STATUS como lo ve la CPU: bits reales (HALT, BROKE, SIG0-7). Las
 * escrituras del microcódigo llegan por ps2_sp_status_write; las de la CPU se
 * detectan como un cambio de la palabra publicada en su siguiente acceso. */
static uint32_t sp_status = 0x1u, sp_word = 0x1u; /* HALT */
static uint32_t sp_apply_write(uint32_t s, uint32_t w) {
    if (w & 0x1u) s &= ~0x1u;
    if (w & 0x2u) s |= 0x1u;
    if (w & 0x4u) s &= ~0x2u;
    if (w & 0x20u) s &= ~0x20u;
    if (w & 0x40u) s |= 0x20u;
    if (w & 0x80u) s &= ~0x40u;
    if (w & 0x100u) s |= 0x40u;
    for (unsigned k = 0; k < 8u; ++k) {
        if (w & (0x200u << (2u * k))) s &= ~(0x80u << k);
        if (w & (0x400u << (2u * k))) s |= 0x80u << k;
    }
    return s;
}
/* El microcódigo del GB Tower puede escribir desde el hilo del audio (núcleo
 * del dibujo) mientras el emulador lee y escribe la palabra: un cerrojo para
 * el estado y, al publicar, comparar-e-intercambiar para no pisar una
 * escritura de la CPU hecha entre la lectura y la publicación. */
uint32_t ps2_gbt_depth; /* recomp.h: anidamiento de manejadores del GB Tower */
#ifndef __3DS__
/* PS2FULL_GBT_STATS (PC): frecuencia de opcodes, sub-opcodes CB y valores del
 * hook $t8 del intérprete del GB Tower, para planear su núcleo nativo. */
int ps2_gbt_stats_on = -1;
static uint64_t gbt_ops[256], gbt_cb[256], gbt_total, gbt_pc[65536];
static struct { uint32_t hook; uint64_t n; } gbt_hooks[64];
static uint32_t gbt_link(uint32_t a) {
    uint32_t base = ps2full_section_base(276);
    return base && a - base < 0x2E950u ? a - base + 0x81500000u : a;
}
static void gbt_stats_report(void) {
    if (!gbt_total) return;
    fprintf(stderr, "[gbt stats] %llu instrucciones GB\n", (unsigned long long)gbt_total);
    for (int pass = 0; pass < 2; pass++) {
        uint64_t *t = pass ? gbt_cb : gbt_ops, sum = 0;
        for (int i = 0; i < 256; i++) sum += t[i];
        fprintf(stderr, "[gbt stats] %s (%llu):", pass ? "CB" : "opcodes", (unsigned long long)sum);
        for (int k = 0; k < 40 && sum; k++) {
            int best = 0; for (int i = 1; i < 256; i++) if (t[i] > t[best]) best = i;
            if (!t[best]) break;
            fprintf(stderr, " %02X:%.2f%%", best, 100.0 * t[best] / sum); t[best] = 0;
        }
        fprintf(stderr, "\n");
    }
    for (int k = 0; k < 30; k++) {
        int best = 0; for (int i = 1; i < 65536; i++) if (gbt_pc[i] > gbt_pc[best]) best = i;
        if (!gbt_pc[best]) break;
        fprintf(stderr, "[gbt stats] pc %04X: %.2f%%\n", best, 100.0 * gbt_pc[best] / gbt_total); gbt_pc[best] = 0;
    }
    extern uint64_t ps2_gbt_folded, ps2_gbt_native, ps2_gbt_exits, ps2_gbt_nested, ps2_gbt_exit_kind[3];
    fprintf(stderr, "[gbt stats] anidadas %llu, salidas por hook otro/umbral %llu/%llu\n", (unsigned long long)ps2_gbt_nested, (unsigned long long)ps2_gbt_exit_kind[0], (unsigned long long)ps2_gbt_exit_kind[2]); fprintf(stderr, "[gbt stats] fin de linea %llu\n", (unsigned long long)ps2_gbt_exit_kind[1]);
    fprintf(stderr, "[gbt stats] vueltas de espera plegadas: %llu; instrucciones en el bucle C: %llu; vueltas al MIPS: %llu\n",
            (unsigned long long)ps2_gbt_folded, (unsigned long long)ps2_gbt_native, (unsigned long long)ps2_gbt_exits);
    {
        extern uint64_t ps2_gbt_run_ns, ps2_gbt_op_ns[256];
        uint64_t all = 0; for (int i = 0; i < 256; i++) all += ps2_gbt_op_ns[i];
        fprintf(stderr, "[gbt stats] tiempo en el bucle C %.1f ms (manejadores %.1f ms); por opcode:", ps2_gbt_run_ns / 1e6, all / 1e6);
        for (int k = 0; k < 20; k++) {
            int best = 0; for (int i = 1; i < 256; i++) if (ps2_gbt_op_ns[i] > ps2_gbt_op_ns[best]) best = i;
            if (!ps2_gbt_op_ns[best]) break;
            fprintf(stderr, " %02X:%.1fms", best, ps2_gbt_op_ns[best] / 1e6); ps2_gbt_op_ns[best] = 0;
        }
        fprintf(stderr, "\n");
    }
    for (int i = 0; i < 64; i++) if (gbt_hooks[i].n)
        fprintf(stderr, "[gbt stats] hook %08X: %.2f%%\n", gbt_hooks[i].hook, 100.0 * gbt_hooks[i].n / gbt_total);
}
void ps2_gbt_stat(void *p) {
    recomp_context *ctx = p;
    if (ps2_gbt_stats_on < 0) { ps2_gbt_stats_on = getenv("PS2FULL_GBT_STATS") != NULL; if (ps2_gbt_stats_on) atexit(gbt_stats_report); }
    if (!ps2_gbt_stats_on) return;
    uint32_t op = U32(ctx->r14) & 0xFF, gp = U32(ctx->r28), pc = (U32(ctx->r22) - 1) & 0xFFFF;
    gbt_total++; gbt_ops[op]++; gbt_pc[pc]++;
    if (op == 0xCB) gbt_cb[rb(rd(gp + 0x5538 + (pc >> 12) * 4) + pc)]++;
    uint32_t hook = gbt_link(U32(ctx->r24));
    for (int i = 0; i < 64; i++) if (gbt_hooks[i].hook == hook || !gbt_hooks[i].n) { gbt_hooks[i].hook = hook; gbt_hooks[i].n++; break; }
}
#endif
static volatile uint8_t sp_lock_flag;
static void sp_lock(void) { while (__atomic_test_and_set(&sp_lock_flag, __ATOMIC_ACQUIRE)) {} }
static void sp_unlock(void) { __atomic_clear(&sp_lock_flag, __ATOMIC_RELEASE); }
/* Con el cerrojo: incorpora una escritura de la CPU y publica `next(estado)`. */
static void sp_publish_locked(uint32_t value, bool apply) {
    for (;;) {
        uint32_t w = __atomic_load_n(&sp_word, __ATOMIC_ACQUIRE);
        uint32_t s = w != sp_status ? sp_apply_write(sp_status, w) : sp_status;
        uint32_t next = apply ? sp_apply_write(s, value) : s;
        if (__atomic_compare_exchange_n(&sp_word, &w, next, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            sp_status = next;
            return;
        }
    }
}
static void sp_sync(void) { sp_lock(); sp_publish_locked(0, false); sp_unlock(); }
uint64_t ps2_gbt_sig3_tick;   /* GB Tower: cuándo subió SIG3 el microcódigo (gbtower_rsp.cpp) */
bool ps2_gbt_hide_load;       /* recomp.h: sin el recuadro "Switch: Load Max / Load Little" (prepare_full.py) */
bool ps2_gbt_cpu_paused;      /* recomp.h: la torre no corre su CPU GB (prepare_full.py, 0x81508490) */
void ps2_sp_status_write(uint32_t value) {
    if (value & 0x10000u && ps2full_ticks) ps2_gbt_sig3_tick = ps2full_ticks();   /* SET_SIG3 */
    sp_lock(); sp_publish_locked(value, true); sp_unlock();
}

/* GB Tower: su emulador copia el RTC MBC3 del cartucho al cargar y luego lo
 * avanza por cuadros emulados (0x8150665C: +0x53 por cuadro, un segundo cada
 * 0x1030), así que con el emulador lento o en el menú HOME se atrasa. El port
 * le vuelve a copiar el del cartucho, que va con la hora real. La estructura
 * del emulador la apunta un global del módulo 276 (+0x2EA30) y el RTC vivo
 * está en +0x5D65 (S, M, H, DL, DH: bit 0 día alto, 0x40 parado, 0x80 acarreo). */
enum { GBT_SECTION = 276, GBT_STATE_PTR = 0x2EA30, GBT_RTC = 0x5D65 };
static uint32_t gbtower_rtc_address(void) {
    uint32_t base = ps2full_section_base(GBT_SECTION);
    if (!ram || !base) return 0;
    uint32_t st = rd(base + GBT_STATE_PTR);
    return st - 0x80000000u < PS2_RDRAM_BYTES - 0x6000u ? st + GBT_RTC : 0;
}
bool ps2_gbtower_rtc_get(uint8_t rtc[5]) {
    uint32_t r = gbtower_rtc_address();
    if (!r) return false;
    for (unsigned i = 0; i < 5; i++) rtc[i] = rb(r + i);
    return rtc[0] < 60 && rtc[1] < 60 && rtc[2] < 24;   /* ya inicializado */
}
bool ps2_gbtower_rtc_set(const uint8_t rtc[5]) {
    uint32_t r = gbtower_rtc_address();
    if (!r || rtc[0] >= 60 || rtc[1] >= 60 || rtc[2] >= 24) return false;
    for (unsigned i = 0; i < 5; i++) wb(r + i, rtc[i]);
    return true;
}
/* La estructura del emulador GB del GB Tower (ps2_gbnative.cpp lee de ella la
 * tabla de páginas de la memoria GB, en +0x5538). 0 si no está cargado. */
uint32_t ps2_gbtower_state(void) {
    uint32_t r = gbtower_rtc_address();
    return r ? r - GBT_RTC : 0;
}
/* El menú del GB Tower (C arriba): 0 cerrado; abierto, la opción señalada,
 * 1 Continuar, 2 Salir, 3 Ayuda/Opciones. Un byte tras los datos del módulo,
 * hallado comparando la RDRAM con el menú cerrado y en cada opción. */
enum { GBT_MENU = 0x2FC82 };
unsigned ps2_gbtower_menu(void) {
    uint32_t base = ps2full_section_base(GBT_SECTION);
    return ram && base ? rb(base + GBT_MENU) : 0;
}
/* La velocidad elegida en la torre: 0 normal, 1 Torre Doduo, 2 Torre Dodrio
 * (se desbloquean en Stadium). La lee la torre en 0x8150898C para decidir
 * cuántos cuadros de Game Boy corre en cada vuelta (estructura + 0x549A). */
enum { GBT_SPEED = 0x2FC5A };
unsigned ps2_gbtower_speed(void) {
    uint32_t base = ps2full_section_base(GBT_SECTION);
    const unsigned v = ram && base ? rb(base + GBT_SPEED) : 0;
    return v <= 2 ? v : 0;
}
/* Cambiarla desde el port (la barra de la pantalla inferior): la torre la lee
 * en cada vuelta, como si se hubiera elegido en ella. */
void ps2_gbtower_set_speed(unsigned v) {
    uint32_t base = ps2full_section_base(GBT_SECTION);
    if (ram && base && v <= 2) wb(base + GBT_SPEED, (uint8_t)v);
}
static uint32_t rtc_seconds(const uint8_t r[5]) {
    return r[0] + 60u * (r[1] + 60u * (r[2] + 24u * (r[3] | (r[4] & 1u) << 8)));
}
/* Entre cuadros (la CPU GB no corre): copia al GB Tower el RTC del cartucho
 * del Transfer Pak, el más cercano a su hora si hay dos con reloj. Devuelve
 * cuántos segundos se adelantó (negativo si atrasó), 0 si no hizo nada. */
int32_t ps2_gbtower_rtc_sync(void) {
    uint8_t tower[5], cart[5], best[5];
    if (!status.gbtower_retrace || status.retraces - status.gbtower_retrace >= 30) return 0;
    if (!ps2_gbtower_rtc_get(tower) || (tower[4] & 0x40)) return 0;   /* parado: el juego lo está ajustando */
    const uint32_t cycle = 512u * 86400u, now = rtc_seconds(tower);
    uint32_t best_gap = UINT32_MAX;
    for (unsigned i = 0; i < 2; i++) {
        if (!ps2_tpak_rtc_now(i, cart)) continue;
        uint32_t d = (rtc_seconds(cart) + cycle - now) % cycle, gap = d < cycle - d ? d : cycle - d;
        if (gap < best_gap) { best_gap = gap; memcpy(best, cart, 5); }
    }
    if (best_gap == UINT32_MAX || !memcmp(best, tower, 5)) return 0;
    int32_t d = (int32_t)((rtc_seconds(best) + cycle - now) % cycle);
    if (d > (int32_t)(cycle / 2)) d -= (int32_t)cycle;
    /* Si el emulador va algo adelantado no se le hace retroceder segundo a
     * segundo: solo se corrige un adelanto de 10 s o más. */
    if (d < 0 && d > -10) return 0;
    return ps2_gbtower_rtc_set(best) ? d : 0;
}

/* Esperas de la CPU GB: HALT se re-ejecuta (longitud 0, 0x1B ciclos) hasta que
 * una interrupción lo saca, y bucles como `BIT 0,(HL); JR Z` sondean memoria.
 * Las interrupciones y la E/S solo cambian en los hooks de $t8 (modo LCD) y al
 * acabar la línea ($t7 >= 0), así que mientras ninguno de los dos llegue cada
 * iteración repite exactamente la anterior: se suman sus ciclos sin ejecutarla.
 * El bucle GB llama aquí si el PC no avanzó (HALT) o retrocedió (prepare_full.py). */
uint64_t ps2_gbt_folded;
static struct { uint32_t r[13]; int32_t t7; bool valid; } gbt_wait;
static uint8_t gbt_byte(uint32_t gp, uint32_t a) { return rb(rd(gp + 0x5538 + ((a >> 10) & 0x3Cu)) + (a & 0xFFFFu)); }
/* Longitud de una instrucción que no escribe memoria ni E/S; 0 si no lo es. */
static unsigned gbt_pure_len(uint32_t gp, uint32_t a) {
    uint8_t op = gbt_byte(gp, a);
    if (op == 0x00 || op == 0x0A || op == 0x1A || op == 0xF2 || (op >= 0xA0 && op <= 0xBF)) return 1;
    if (op >= 0x40 && op <= 0x7F) return op >= 0x70 && op <= 0x77 ? 0 : 1;   /* 70-77: LD (HL),r y HALT */
    if (op == 0xF0 || op == 0xE6 || op == 0xEE || op == 0xF6 || op == 0xFE || (op & 0xE7) == 0x20 || op == 0x18) return 2;
    if (op == 0xCB) { uint8_t cb = gbt_byte(gp, a + 1); return cb >= 0x40 && cb <= 0x7F ? 2 : 0; }   /* BIT */
    if (op == 0xFA || op == 0xC3 || (op & 0xE7) == 0xC2) return 3;
    return 0;
}
void ps2_gbt_loop(void *p, uint32_t op, uint32_t pc0) {
    recomp_context *ctx = p;
    int32_t t7 = (int32_t)U32(ctx->r15), lim = 0;
    uint32_t gp = U32(ctx->r28), hook = U32(ctx->r24), c;
#ifndef __3DS__
    static int off = -1;   /* PS2FULL_GBT_NOFOLD: referencia sin plegar */
    if (off < 0) off = getenv("PS2FULL_GBT_NOFOLD") != NULL;
    if (off) return;
#endif
    if (t7 >= 0) return;
    /* El hook de cada instrucción: o ninguno (lbu $t6; sll $at,$t6,3, 0x8150A830)
     * o uno de umbral (lbu $t6; addiu $t0,$t7,K; bltz $t0 → sigue sin evento),
     * que salta cuando $t7 + K >= 0. Cualquier otro no se pliega. $t8 puede
     * traer una dirección de enlace (copiada de un $ra): se pasa a la copia. */
    if (hook - 0x81500000u < 0x2E950u) hook = hook - 0x81500000u + ps2full_section_base(GBT_SECTION);
    if (hook - 0x80000000u > PS2_RDRAM_BYTES - 12u) return;
    uint32_t w1 = rd(hook + 4), w2 = rd(hook + 8);
    if (rd(hook) != 0x904E0000u) return;
    if ((w1 & 0xFFFF0000u) == 0x25E80000u && (w2 & 0xFFFF0000u) == 0x05000000u) lim = -(int32_t)(int16_t)w1 < 0 ? -(int32_t)(int16_t)w1 : 0;
    else if (w1 != 0x000E08C0u) return;
    if (op == 0x76) {
        c = rb(gp + 0x4B90 + 0x76 * 8);   /* ciclos de la tabla (doble velocidad incluida) */
    } else {
        /* Salto atrás a un cuerpo corto que solo lee: el coste de una vuelta es
         * lo que avanzó $t7 desde la vez anterior en este salto con los mismos
         * registros, hook y línea. */
        if (op != 0x18 && (op & 0xE7) != 0x20 && op != 0xC3 && (op & 0xE7) != 0xC2) return;
        uint32_t target = U32(ctx->r22) & 0xFFFFu, jump = pc0 - (op == 0x18 || (op & 0xE7) == 0x20 ? 2 : 3), a = target;
        if (jump - target > 16u) return;
        while (a != jump) { unsigned n = gbt_pure_len(gp, a); if (!n || a - target > 16u) return; a += n; }
        uint32_t r[13] = { U32(ctx->r16), U32(ctx->r17), U32(ctx->r18), U32(ctx->r19), U32(ctx->r20), U32(ctx->r21),
                           U32(ctx->r23), U32(ctx->r30), hook, U32(ctx->r25), rd(gp + 0x53E8), gp, jump << 16 | target };
        bool same = gbt_wait.valid && !memcmp(r, gbt_wait.r, sizeof r);
        int32_t prev = gbt_wait.t7;
        memcpy(gbt_wait.r, r, sizeof r); gbt_wait.t7 = t7; gbt_wait.valid = true;
        if (!same || t7 <= prev) return;
        c = (uint32_t)(t7 - prev);
    }
    /* Siguiente evento en $t7 = lim: se suman vueltas enteras mientras la
     * siguiente acabe antes (los hooks se comprueban con $t7 creciente). */
    if (!c || t7 + (int32_t)c >= lim) return;
    uint32_t n = (uint32_t)(lim - 1 - t7) / c;
    t7 += (int32_t)(n * c);
    ctx->r15 = (gpr)t7;
    gbt_wait.t7 = t7;
    ps2_gbt_folded += n;
}

/* Bucle de la CPU GB en C (fase 2 del núcleo nativo). El bucle MIPS
 * (0x8150A81C-A854) llama por cada instrucción al hook de $t8 y luego al
 * manejador del opcode. Aquí, desde el punto A854 tras un manejador, se sigue
 * en C mientras el hook no tenga nada que hacer: se lee el opcode, se cargan
 * ciclos, longitud y manejador de la tabla del estado y se llama al manejador
 * recompilado, dejando los registros como el MIPS ($v0, $t6, $at, $ra, $t0,
 * $t1, $t7, $s6, $v1). Se vuelve al MIPS en A854 al acabar la línea ($t7 >= 0)
 * o si el hook dispara o es de otro tipo. Devuelve 1 si el llamante debe
 * salir (salto de cola pendiente fuera del bucle). */
uint32_t ps2_gbt_tail_return;
uint64_t ps2_gbt_native, ps2_gbt_exits, ps2_gbt_nested, ps2_gbt_exit_kind[3];
static struct { uint32_t value; int kind; int32_t k; } gbt_hook = { 1, 0, 0 };   /* kind: 0 otro, 1 ninguno, 2 umbral */
static void gbt_hook_decode(uint32_t value) {
    uint32_t h = value;
    gbt_hook.value = value; gbt_hook.kind = 0;
    if (h - 0x81500000u < 0x2E950u) h = h - 0x81500000u + ps2full_section_base(GBT_SECTION);
    if (h - 0x80000000u > PS2_RDRAM_BYTES - 12u || rd(h) != 0x904E0000u) return;
    uint32_t w1 = rd(h + 4), w2 = rd(h + 8);
    if (w1 == 0x000E08C0u) gbt_hook.kind = 1;
    else if ((w1 & 0xFFFF0000u) == 0x25E80000u && (w2 & 0xFFFF0000u) == 0x05000000u) { gbt_hook.kind = 2; gbt_hook.k = (int16_t)w1; }
}
static int gbt_run(uint8_t *rdram, recomp_context *ctx);
#ifndef __3DS__
uint64_t ps2_gbt_run_ns, ps2_gbt_op_ns[256];
static uint64_t gbt_now(void) { return ps2full_ticks ? ps2full_ticks() : 0; }
#endif
int ps2_gbt_run(uint8_t *rdram, void *p) {
#ifndef __3DS__
    if (ps2_gbt_stats_on > 0) { uint64_t t0 = gbt_now(); int r = gbt_run(rdram, p); ps2_gbt_run_ns += gbt_now() - t0; return r; }
#endif
    return gbt_run(rdram, p);
}
static int gbt_run(uint8_t *rdram, recomp_context *ctx) {
#ifndef __3DS__
    static int off = -1;   /* PS2FULL_GBT_NONATIVE: sin bucle en C */
    if (off < 0) off = getenv("PS2FULL_GBT_NONATIVE") != NULL;
    if (off) return 0;
#endif
    if (ps2_gbt_depth) { ps2_gbt_nested++; return 0; }
    for (;;) {
        int32_t t7 = (int32_t)U32(ctx->r15);
        if (t7 >= 0) { ps2_gbt_exit_kind[1]++; return 0; }
        uint32_t hook = U32(ctx->r24);
        if (hook != gbt_hook.value) gbt_hook_decode(hook);
        if (!gbt_hook.kind || (gbt_hook.kind == 2 && t7 + gbt_hook.k >= 0)) { ps2_gbt_exits++; ps2_gbt_exit_kind[gbt_hook.kind]++; return 0; }
        uint32_t gp = U32(ctx->r28), s6 = U32(ctx->r22);
        uint32_t v0 = rd(gp + 0x5538 + ((s6 >> 10) & 0x3Cu)) + s6, op = rb(v0), at = gp + op * 8;
        uint32_t ra = rd(at + 0x4B94), cycles = rb(at + 0x4B90), len = rb(at + 0x4B91);
        if (gbt_hook.kind == 2) ctx->r8 = (gpr)(t7 + gbt_hook.k);   /* lo pisa la tabla, como en el MIPS */
        t7 += (int32_t)cycles;
        ctx->r2 = (gpr)(int32_t)v0; ctx->r14 = (gpr)op; ctx->r1 = (gpr)(int32_t)at; ctx->r31 = (gpr)(int32_t)ra;
        ctx->r8 = (gpr)cycles; ctx->r9 = (gpr)len; ctx->r15 = (gpr)t7;
        ctx->r3 = (gpr)(int32_t)0x8150A854u; ctx->r22 = (gpr)(int32_t)(s6 + len);
#ifndef __3DS__
        PS2_GBT_STAT(ctx);
#endif
        ps2_gbt_native++;
        uint32_t prev = ctx->host_return_target, pc0 = s6 + len;
#ifndef __3DS__
        uint64_t th = ps2_gbt_stats_on > 0 ? gbt_now() : 0;
#endif
        ctx->host_return_target = 0x8150A854u; ps2_gbt_depth++;
        LOOKUP_FUNC(ra)(rdram, ctx);
        /* Muchos manejadores acaban saltando en cola a rutinas comunes (push,
         * escritura por página, E/S, subtabla CB): se ejecutan aquí igual que
         * lo haría el despachador. A854 y A81C son la vuelta al bucle. */
        while (ctx->tailcall_pending) {
            uint32_t target = ctx->tailcall_target, rel = target - 0x81500000u;
            recomp_func_t *fn = ctx->tailcall_func;
            if (rel >= 0x2E950u) rel = target - ps2full_section_base(GBT_SECTION);
            if (rel == 0xA854u || (rel == 0xA81Cu && (int32_t)U32(ctx->r15) < 0)) { ctx->tailcall_pending = 0; ctx->tailcall_target = 0; ctx->tailcall_func = NULL; break; }
            if (!fn && !target) break;
            /* Fuera del módulo (p. ej. `jr $ra` al llamante del emulador al
             * acabar la porción): sigue pendiente y lo resuelven los marcos
             * de fuera, como desde el sitio de llamada MIPS. */
            if (!fn && rel >= 0x2E950u) { ps2_gbt_tail_return = target; break; }
            ctx->tailcall_pending = 0; ctx->tailcall_target = 0; ctx->tailcall_func = NULL;
            (fn ? fn : LOOKUP_FUNC(target))(rdram, ctx);
        }
        ps2_gbt_depth--; ctx->host_return_target = prev;
#ifndef __3DS__
        if (th) ps2_gbt_op_ns[op] += gbt_now() - th;
#endif
        if (ctx->tailcall_pending) return 1;
        if (U32(ctx->r22) < pc0 || op == 0x76u) ps2_gbt_loop(ctx, op, pc0);
    }
}

#ifndef __3DS__
/* PS2FULL_GBT_HASH=archivo (PC): un hash del estado del emulador GB (estructura,
 * VRAM y WRAM) por cada tarea RSP del GB Tower, es decir por cuadro GB, para
 * comparar reproducciones (tools/gbt_compare.py). */
static void gbtower_hash_frame(void) {
    static FILE *f; static int on = -1; static unsigned frame;
    if (on < 0) { const char *path = getenv("PS2FULL_GBT_HASH"); on = path && (f = fopen(path, "w")) != NULL; }
    uint32_t base = ps2full_section_base(GBT_SECTION), st = base ? rd(base + GBT_STATE_PTR) : 0;
    if (!on || st - 0x80000000u >= PS2_RDRAM_BYTES - 0x6000u) return;
    uint32_t h = 2166136261u, hs = 2166136261u;
    for (uint32_t i = 0; i < 0x5E00u; i += 4) hs = (hs ^ rd(st + i)) * 16777619u;
    h = hs;
    for (uint32_t pg = 8; pg < 16; pg++) {
        uint32_t b = rd(st + 0x5538 + pg * 4) + pg * 0x1000u;
        if (b - 0x80000000u < PS2_RDRAM_BYTES - 0x1000u)
            for (uint32_t i = 0; i < 0x1000u; i += 4) h = (h ^ rd(b + i)) * 16777619u;
    }
    extern uint32_t ps2_gbt_dma_hash;   /* salidas del microcódigo hasta ahora (audio_rsp.cpp) */
    fprintf(f, "%u %08X %08X %08X\n", frame++, h, hs, ps2_gbt_dma_hash);
    fflush(f);
}
#endif

void *ps2_mem_io(uint32_t o, unsigned width) {
    uint32_t a = width == 1 ? o ^ 3u : width == 2 ? o ^ 2u : o;
    uint32_t value = 0;
    if (width == 4 && (a & ~0x1fu) == 0x04500000u) {
        ai_flush();
        ai_regs[3] = 0;                                  /* AI_STATUS: libre */
        return &ai_regs[(a >> 2) & 7];
    }
    /* Marca para el perfil: el emulador del GB Tower espera SIG3 leyendo
     * SP_STATUS en un bucle (0x8150B728). */
    if (width == 4 && a == 0x04040010u) { sp_sync(); PS2_PROF_FN(0xA4040010u); return &sp_word; }
    if (a >= 0x10000000u && a < 0x10000000u + PS2_ROM_SIZE) {
        uint8_t b[4] = {0};
        if (!ps2_rom_read(rom, a - 0x10000000u, b, width)) ps2full_fail("Lectura de cartucho", a);
        value = width == 1 ? b[0] : width == 2 ? (uint32_t)(b[0] << 8 | b[1]) :
            (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
    } else if (a == 0x04040010u) value = sp_status;  /* SP_STATUS (acceso parcial) */
    else if (a == 0x04400010u) value = (uint32_t)(now / 1500u) % 525u; /* VI_CURRENT */
    else if (a == 0x04600010u) value = 0;            /* PI_STATUS: libre */
    else if (a == 0x04800018u) value = 0;            /* SI_STATUS: libre */
    io_scratch[0] = value;
    if (width == 2) *(uint16_t *)io_scratch = (uint16_t)value;
    if (width == 1) *(uint8_t *)io_scratch = (uint8_t)value;
    return io_scratch;
}

/* ---------- fallos ---------- */
/* Últimos saltos de cola despachados, para el informe de fallo. */
static struct TailLog { uint32_t target, ra, sp, host; } tail_log[16];
static unsigned tail_pos;
void ps2full_fail(const char *stage, uint32_t detail) {
    if (!failed) {
        failed = true;
        status.stage = stage;
        status.detail = detail;
        fprintf(stderr, "[ps2full] FALLO: %s (0x%08X)\n", stage, detail);
        if (current) {
            recomp_context *c = &current->cpu;
            uint32_t sp = U32(c->r29);
            fprintf(stderr, "[ps2full]   hilo %08X ra %08X sp %08X retorno-host %08X colas %u\n[ps2full]   pila:",
                    current->addr, U32(c->r31), sp, c->host_return_target, c->tailcall_dispatching);
            /* Palabras de la pila que parecen direcciones de código: retornos guardados. */
            for (uint32_t o = 0; o < 0x400 && ((sp + o) & 0x7fffffu) < PS2_RDRAM_BYTES; o += 4) {
                uint32_t w = *(uint32_t *)(ram + ((sp + o) & 0x7fffffu));
                if (w >= 0x80000400u && w < 0x800a7e80u)
                    fprintf(stderr, " +%X:%08X", o, w);
            }
            fprintf(stderr, "\n");
            for (unsigned i = 0; i < 16; i++) {
                unsigned k = (tail_pos + i) % 16;
                if (tail_log[k].target)
                    fprintf(stderr, "[ps2full]   cola %08X ra %08X sp %08X retorno-host %08X\n",
                            tail_log[k].target, tail_log[k].ra, tail_log[k].sp, tail_log[k].host);
            }
        }
    }
    if (current) {
        GThread *self = current;
        self->state = T_DEAD;
        ps2_fiber_swap(&self->fiber, &controller);
    }
    if (in_run) longjmp(run_jmp, 1);
    abort(); /* fallo fuera de un hilo y sin controlador: no hay recuperación */
}

/* ---------- planificador ---------- */
static void write_running(uint32_t addr) { wr(PS2_SYM___osRunningThread, addr); }
static GThread *find_thread(uint32_t addr) {
    for (unsigned i = 0; i < MAX_THREADS; i++)
        if (threads[i].state != T_FREE && !threads[i].boot && threads[i].addr == addr) return &threads[i];
    return NULL;
}
static GThread *best_ready(void) {
    GThread *best = NULL;
    for (unsigned i = 0; i < MAX_THREADS; i++) {
        GThread *t = &threads[i];
        if (t->state != T_READY) continue;
        if (!best || t->pri > best->pri || (t->pri == best->pri && t->wait_seq < best->wait_seq)) best = t;
    }
    return best;
}
static void wait_account(const GThread *t);
static void make_ready(GThread *t) {
    if (t->state == T_WAITING && t->wait_mq) wait_account(t);
    t->state = T_READY;
    t->wait_seq = ++wait_counter;
    t->wait_mq = 0;
    if (t->addr) wh(t->addr + 16, 2);
}
static void yield_to_controller(void) {
    GThread *self = current;
    if (!self) ps2full_fail("Cambio sin hilo actual", 0);
    if (self->addr) {
        wr(self->addr + 0xf0, (uint32_t)(self->cpu.r29 >> 32));
        wr(self->addr + 0xf4, U32(self->cpu.r29));
    }
    self->fpcsr = get_cop1_cs();
    ps2_fiber_swap(&self->fiber, &controller);
    set_cop1_cs(self->fpcsr);
}
/* Cede si hay un hilo listo de mayor prioridad (como __osEnqueueAndYield). */
static void maybe_preempt(void) {
    if (!current) return;
    GThread *best = best_ready();
    if ((best && best->pri > current->pri) || stop_requested || failed) {
        make_ready(current);
        yield_to_controller();
    }
}
static void thread_main(void) {
    GThread *self = current;
    set_cop1_cs(self->fpcsr);
    if (self->boot) {
        recomp_entrypoint(ram, &self->cpu);
        if (!self->cpu.tailcall_pending || self->cpu.tailcall_target != PS2_SYM_Main) ps2full_fail("Salto inicial", self->cpu.tailcall_target);
        self->cpu.tailcall_pending = 0;
        Main(ram, &self->cpu);
        ps2full_fail("Main volvio", 0);
    }
    recomp_func_t *fn = get_function((int32_t)self->entry);
    fn(ram, &self->cpu);
    recomp_handle_tailcalls(ram, &self->cpu);
    /* Retorno de la entrada: __osCleanupThread destruye el hilo. */
    self->state = T_DEAD;
    if (self->addr) wh(self->addr + 16, 0);
    ps2_fiber_swap(&self->fiber, &controller);
    abort();
}
static bool fiber_init(GThread *t) {
    t->stack = malloc(STACK_BYTES);
    if (!t->stack) return false;
#ifdef __arm__
    t->fiber.sp = t->stack + STACK_BYTES - 112;
    memset(t->fiber.sp, 0, 112);
    /* FPSCR inicial (ps2_fiber_swap lo restaura): FZ y DN, como el hilo
     * principal de la 3DS. Con 0, un subdesbordamiento (p. ej. vcvt.f32.f64
     * de un double diminuto) pide al VFP11 código de soporte que no existe y
     * Luma lo muestra como instrucción indefinida. */
    ((uint32_t *)t->fiber.sp)[0] = 0x03000000u;
    ((uint32_t *)t->fiber.sp)[27] = (uint32_t)(uintptr_t)thread_main;
#else
    if (getcontext(&t->fiber)) return false;
    t->fiber.uc_stack.ss_sp = t->stack;
    t->fiber.uc_stack.ss_size = STACK_BYTES;
    t->fiber.uc_link = NULL;
    makecontext(&t->fiber, thread_main, 0);
#endif
    return true;
}
static GThread *alloc_thread(void) {
    for (unsigned i = 0; i < MAX_THREADS; i++) {
        GThread *t = &threads[i];
        if (t->state == T_DEAD && t != current) { free(t->stack); memset(t, 0, sizeof(*t)); }
        if (t->state == T_FREE) return t;
    }
    ps2full_fail("Demasiados hilos", MAX_THREADS);
    return NULL;
}
static void block_current(uint32_t mq, bool sending) {
    if (!current || current->boot) ps2full_fail("Espera fuera de un hilo", mq);
    current->state = T_WAITING;
    current->wait_mq = mq;
    current->wait_send = sending;
    current->wait_seq = ++wait_counter;
    current->wait_t0 = ps2full_ticks ? ps2full_ticks() : 0;
    current->wait_v0 = now;
    if (current->addr) wh(current->addr + 16, 8);
    yield_to_controller();
}
enum { WAIT_SLOTS = 48 };
static Ps2WaitStat wait_stats[WAIT_SLOTS];
static void wait_account(const GThread *t) {
    const uint64_t ticks = ps2full_ticks && t->wait_t0 ? ps2full_ticks() - t->wait_t0 : 0;
    const uint64_t v = now - t->wait_v0;
    unsigned slot = WAIT_SLOTS;
    for (unsigned i = 0; i < WAIT_SLOTS; i++) {
        if (wait_stats[i].n && wait_stats[i].entry == t->entry && wait_stats[i].mq == t->wait_mq && wait_stats[i].sending == (t->wait_send != 0)) { slot = i; break; }
        if (!wait_stats[i].n && slot == WAIT_SLOTS) slot = i;
    }
    if (slot == WAIT_SLOTS) slot = WAIT_SLOTS - 1;   /* lleno: la última junta el resto */
    Ps2WaitStat *s = &wait_stats[slot];
    if (!s->n) { s->entry = t->entry; s->mq = t->wait_mq; s->pri = t->pri; s->sending = t->wait_send != 0; }
    s->n++; s->ticks += ticks; s->vcount += v; s->waker = t->woke_by;
}
unsigned ps2full_wait_take(Ps2WaitStat *out, unsigned max) {
    unsigned n = 0;
    for (unsigned i = 0; i < WAIT_SLOTS && n < max; i++) if (wait_stats[i].n) { out[n] = wait_stats[i]; out[n].waiting = false; n++; }
    memset(wait_stats, 0, sizeof wait_stats);
    const uint64_t t = ps2full_ticks ? ps2full_ticks() : 0;
    for (unsigned i = 0; i < MAX_THREADS && n < max; i++) {
        const GThread *g = &threads[i];
        if (g->state != T_WAITING || !g->wait_mq) continue;
        out[n] = (Ps2WaitStat){g->entry, g->wait_mq, g->pri, 1, t && g->wait_t0 ? t - g->wait_t0 : 0, now - g->wait_v0, true, g->wait_send != 0, 0};
        n++;
    }
    return n;
}
unsigned ps2full_threads(Ps2ThreadState *out, unsigned max, uint32_t *running) {
    unsigned n = 0;
    const GThread *cur = current;
    *running = cur ? cur->entry : 0;
    for (unsigned i = 0; i < MAX_THREADS && n < max; i++) {
        const GThread *g = &threads[i];
        if (g->state < T_STOPPED || g->state > T_WAITING || g->boot) continue;
        out[n++] = (Ps2ThreadState){g->entry, g->state == T_WAITING ? g->wait_mq : 0, g->pri, (uint8_t)g->state};
    }
    return n;
}
const char *ps2full_queue_name(uint32_t mq) {
    if (!mq) return NULL;
    if (mq == vi_mq) return "VI";
    if (mq == events[OS_EVENT_SP][0]) return "SP";
    if (mq == events[OS_EVENT_DP][0]) return "DP";
    if (mq == events[OS_EVENT_SI][0]) return "SI";
    return NULL;
}
/* Quién envía el mensaje que se está entregando (PS2_WAKE_* o la entrada del hilo). */
static uint32_t post_source;
/* Para el hash: sin el tipo de tarea en los bits bajos de PS2_WAKE_EVENT (depende
 * de si el anfitrión la hace en paralelo). Las entradas de hilo (0x8xxxxxxx) se
 * conservan aunque tengan el bit 0x100. */
static uint32_t sync_source(void) { return (post_source & ~0xffu) == PS2_WAKE_EVENT ? PS2_WAKE_EVENT : post_source; }
static void wake_waiter(uint32_t mq, bool sending) {
    GThread *best = NULL;
    for (unsigned i = 0; i < MAX_THREADS; i++) {
        GThread *t = &threads[i];
        if (t->state != T_WAITING || t->wait_mq != mq || t->wait_send != sending) continue;
        if (!best || t->pri > best->pri || (t->pri == best->pri && t->wait_seq < best->wait_seq)) best = t;
    }
    if (best) { best->woke_by = post_source; make_ready(best); }
}

/* ---------- colas (formato OSMesgQueue) ---------- */
static void queue_fields(uint32_t mq, uint32_t *valid, uint32_t *first, uint32_t *cap, uint32_t *buf) {
    *valid = rd(mq + 8); *first = rd(mq + 12); *cap = rd(mq + 16); *buf = rd(mq + 20);
    /* Una cola a ceros (aún sin crear) se comporta como vacía y llena, igual que en libultra. */
    if (*cap > 4096 || *valid > *cap || (*cap && *first >= *cap)) {
        TRACE("cola corrupta %08X valid %u first %u cap %u", mq, *valid, *first, *cap);
        ps2full_fail("Cola corrupta", mq);
    }
}
/* Envío desde fuera de un hilo (eventos): nunca bloquea. */
static bool post(uint32_t mq, uint32_t msg, bool jam) {
    if (!mq) return false;
    uint32_t valid, first, cap, buf;
    queue_fields(mq, &valid, &first, &cap, &buf);
    if (valid >= cap) return false;
    if (!cap) return false;
    if (jam) { first = (first + cap - 1) % cap; wr(buf + 4 * first, msg); wr(mq + 12, first); }
    else wr(buf + 4 * ((first + valid) % cap), msg);
    wr(mq + 8, valid + 1);
    sync_mix(mq); sync_mix(msg); sync_mix(sync_source()); sync_mix((uint32_t)now); sync_mix((uint32_t)(now >> 32));
    SYNC_NOTE('P', mq, msg, sync_source());
    wake_waiter(mq, false);
    return true;
}
static int32_t send_mesg(uint32_t mq, uint32_t msg, bool block, bool jam) {
    for (;;) {
        uint32_t valid, first, cap, buf;
        queue_fields(mq, &valid, &first, &cap, &buf);
        if (valid < cap) break;
        if (!block) return -1;
        block_current(mq, true);
    }
    post_source = current ? current->entry : 0;
    post(mq, msg, jam);
    maybe_preempt();
    return 0;
}
static int32_t recv_mesg(uint32_t mq, uint32_t out, bool block) {
    uint32_t valid, first, cap, buf;
    for (;;) {
        queue_fields(mq, &valid, &first, &cap, &buf);
        if (valid) break;
        if (!block) return -1;
        block_current(mq, false);
    }
    if (out) wr(out, rd(buf + 4 * first));
    wr(mq + 12, (first + 1) % cap);
    wr(mq + 8, valid - 1);
    wake_waiter(mq, true);
    maybe_preempt();
    return 0;
}

/* ---------- tiempo y eventos ---------- */
static void schedule_post_kind(uint64_t when, uint32_t mq, uint32_t msg, int kind) {
    if (!mq) return;
    if (pending_count == MAX_PENDING) ps2full_fail("Demasiados eventos pendientes", mq);
    pending[pending_count++] = (Pending){when, mq, msg, kind};
    SYNC_NOTE('S', mq, msg, (uint32_t)when);
}
static void schedule_post(uint64_t when, uint32_t mq, uint32_t msg) { schedule_post_kind(when, mq, msg, 0); }
/* El anfitrión sigue con la tarea: su fin no se entrega todavía. */
static bool held(const Pending *p) { return !lockstep && p->kind && hooks.task_busy && hooks.task_busy(hooks.user, p->kind); }
/* Lockstep: el fin de una tarea del anfitrión llega en su tiempo virtual; si
 * el anfitrión aún no ha terminado, se le espera aquí. */
static void lockstep_task_wait(int kind) {
    if (!kind || !hooks.task_busy || !hooks.task_busy(hooks.user, kind)) return;
    if (hooks.task_wait) { hooks.task_wait(hooks.user, kind); return; }
    if (kind == PS2_BUSY_GFX && hooks.gfx_wait) { hooks.gfx_wait(hooks.user); return; }
    while (hooks.idle_wait && hooks.task_busy(hooks.user, kind)) hooks.idle_wait(hooks.user);
}
static void post_event(unsigned e, uint64_t delay) {
    if (events[e][0]) schedule_post(now + delay, events[e][0], events[e][1]);
}
unsigned ps2full_loop_take(Ps2LoopStat *out, unsigned max);
static void retrace(void) {
    if (ps2full_sync_note) {   /* traza de desincronía: vueltas de cada bucle en este retrace */
        static uint32_t last_checkpoints;
        SYNC_NOTE('K', status.checkpoints - last_checkpoints, 0, 0);
        last_checkpoints = status.checkpoints;
        Ps2LoopStat ls[32];
        const unsigned n = ps2full_loop_take(ls, 32);
        for (unsigned i = 0; i < n; i++) SYNC_NOTE('L', ls[i].pc, ls[i].entry, ls[i].batches);
    }
    status.retraces++;
    ai_flush();
    if (vi_next_fb) { vi_cur_fb = vi_next_fb; status.framebuffer = vi_cur_fb; }
    post_source = PS2_WAKE_RETRACE;
    if (vi_mq && vi_every && status.retraces % vi_every == 0) post(vi_mq, vi_msg, false);
    if (hooks.on_frame) hooks.on_frame(ram, vi_cur_fb, status.retraces, hooks.user);
    if (retrace_goal && status.retraces >= retrace_goal) stop_requested = true;
    if (hooks.host_yield && !(status.retraces & 7)) hooks.host_yield();
}
static uint64_t next_event_time(bool with_held) {
    uint64_t t = next_retrace;
    for (unsigned i = 0; i < pending_count; i++)
        if (pending[i].when < t && (with_held || !held(&pending[i]))) t = pending[i].when;
    for (unsigned i = 0; i < MAX_TIMERS; i++) if (timers[i].used && timers[i].when < t) t = timers[i].when;
    return t;
}
/* Entrega todo lo vencido hasta `now`. */
static void deliver_due(void) {
    while (next_retrace <= now) { next_retrace += COUNT_PER_RETRACE; retrace(); }
    for (unsigned i = 0; i < pending_count;) {
        if (pending[i].when <= now) {
            /* El anfitrión puede dibujar (o mezclar el audio) en otro núcleo: el
             * juego no recibe el fin de la tarea (y no reutiliza sus datos) hasta
             * que terminó. Con task_busy se retiene sin parar al juego; sin él,
             * se espera. */
            if (held(&pending[i])) { i++; continue; }
            Pending p = pending[i];
            pending[i] = pending[--pending_count];
            if (p.kind == PS2_BUSY_GFX && !hooks.task_busy && hooks.gfx_wait) hooks.gfx_wait(hooks.user);
            if (lockstep) lockstep_task_wait(p.kind);
            post_source = PS2_WAKE_EVENT | (uint32_t)p.kind;
            post(p.mq, p.msg, false);
        } else i++;
    }
    for (unsigned i = 0; i < MAX_TIMERS; i++) {
        Timer *t = &timers[i];
        if (!t->used || t->when > now) continue;
        post_source = PS2_WAKE_TIMER;
        post(t->mq, t->msg, false);
        if (t->interval) t->when += t->interval; else t->used = false;
    }
}
static void advance_to_next_event(void) {
    /* Si lo próximo es el fin retenido de una tarea del anfitrión, el tiempo
     * llega hasta él y el anfitrión espera a su trabajo hasta su plazo real.
     * Pasado el plazo, el reloj sigue hasta el siguiente evento libre (un
     * retrace, casi siempre): como un RDP que tarda más que un cuadro. */
    uint64_t t_held = next_event_time(true);
    if (hooks.idle_wait && t_held < next_event_time(false)) {
        if (t_held > now) { now = t_held; status.count = now; }
        if (hooks.idle_wait(hooks.user)) { deliver_due(); return; }
    }
    uint64_t t = next_event_time(false);
    if (t > now) now = t;
    status.count = now;
    deliver_due();
}

/* ---------- ganchos del recompilador ---------- */
void ultramodern_scheduler_tick(void) { ultramodern_scheduler_tick_vram(0); }
/* PS2FULL_CHECKPOINTS: histograma de los PC que más lotes de checkpoint
 * consumen (bucles de espera activa), para el informe del arnés. */
static struct { uint32_t pc, batches; } hot_pc[64];
void ps2full_hot_pcs(void (*cb)(uint32_t pc, uint32_t batches)) {
    for (unsigned i = 0; i < 64; i++) if (hot_pc[i].batches) cb(hot_pc[i].pc, hot_pc[i].batches);
}
#ifndef __3DS__
int ps2full_no_ticks;   /* banco de la reubicación (dispatch.cpp): sin reloj ni cambios de hilo */
#endif
/* Cuentas de reloj virtual por lote de CHECKPOINT_BATCH vueltas
 * (ps2full_set_count_per_batch): el tramo de un retrace se corta cuando el
 * reloj llega a él, aunque queden hilos listos. */
static uint32_t count_per_batch = COUNT_PER_BATCH;
uint32_t ps2full_set_count_per_batch(uint32_t counts) {
    if (!lockstep && counts >= 64u && counts <= 65536u) count_per_batch = counts;
    return count_per_batch;
}
void ps2full_set_lockstep(bool on) {
    lockstep = on;
    if (on) count_per_batch = COUNT_PER_BATCH;
}
/* Lotes de checkpoint por PC (el bucle que los consume) y hilo, desde la
 * anterior llamada a ps2full_loop_take: sin el decaimiento de hot_pc. */
enum { LOOP_SLOTS = 32 };
static Ps2LoopStat loop_stats[LOOP_SLOTS];
unsigned ps2full_loop_take(Ps2LoopStat *out, unsigned max) {
    unsigned n = 0;
    for (unsigned i = 0; i < LOOP_SLOTS && n < max; i++) if (loop_stats[i].batches) out[n++] = loop_stats[i];
    memset(loop_stats, 0, sizeof loop_stats);
    return n;
}
static void loop_note(uint32_t pc) {
    const uint32_t entry = current ? current->entry : 0;
    unsigned h = ((pc >> 2) ^ (entry >> 4)) & (LOOP_SLOTS - 1);
    for (unsigned probe = 0; probe < LOOP_SLOTS; probe++, h = (h + 1) & (LOOP_SLOTS - 1)) {
        Ps2LoopStat *s = &loop_stats[h];
        if (s->batches && s->pc == pc && s->entry == entry) { s->batches++; return; }
        if (!s->batches) { s->pc = pc; s->entry = entry; s->batches = 1; return; }
    }
}
void ultramodern_scheduler_tick_vram(uint32_t pc) {
#ifndef __3DS__
    if (ps2full_no_ticks) return;
#endif
    status.checkpoints++;
    if (ps2full_sync_note) {   /* traza de desincronía: checkpoints seguidos del mismo PC agrupados */
        static uint32_t run_pc, run_n;
        if (pc != run_pc) {
            if (run_n) SYNC_NOTE('c', run_pc, current ? current->entry : 0, run_n);
            run_pc = pc; run_n = 0;
        }
        run_n++;
    }
    if (++batch_counter < CHECKPOINT_BATCH) return;
    batch_counter = 0;
    {
        unsigned h = (pc >> 2) & 63;
        if (hot_pc[h].pc != pc) { if (hot_pc[h].batches > 4) hot_pc[h].batches -= 4; else { hot_pc[h].pc = pc; hot_pc[h].batches = 0; } }
        if (hot_pc[h].pc == pc) hot_pc[h].batches++;
    }
    status.pc = pc;
    loop_note(pc);
    now += count_per_batch;
    status.count = now;
    deliver_due();
    maybe_preempt();
}
/* GB Tower: al acabar cada cuadro, su emulador espera SIG3 del microcódigo
 * leyendo SP_STATUS en un bucle (0x8150B728). La tarea la lanza otro hilo
 * cuando llega su evento, así que girar solo hace avanzar el reloj virtual
 * a base de checkpoints: se trata como el bucle Idle y se salta al siguiente
 * evento (prepare_full.py lo pone en lugar del checkpoint de ese bucle). */
uint64_t ps2_gbt_spins;
static bool gbt_async_sig3;
void ps2_gbt_spin_idle(uint32_t pc) {
#ifndef __3DS__
    static int old = -1;   /* PS2FULL_GBT_SPIN: girar como antes */
    if (old < 0) old = getenv("PS2FULL_GBT_SPIN") != NULL;
    if (old) { ultramodern_scheduler_tick_vram(pc); return; }
#endif
    ps2_gbt_spins++;
    status.checkpoints++;
    if (sp_status & 0x400u) { gbt_async_sig3 = false; return; }   /* SIG3 ya está: la siguiente lectura lo ve */
    /* La tarea ya corre en el hilo del audio: SIG3 llega en cuanto copia sus
     * entradas (~0,1 ms). Se espera a SIG3 y no al fin de la tarea, para que
     * la CPU GB siga en paralelo con el microcódigo, como en la N64. */
    if (gbt_async_sig3) {
        for (unsigned i = 0; i < 4000000u && !(sp_status & 0x400u); i++) sp_sync();
        if (sp_status & 0x400u) { gbt_async_sig3 = false; return; }
    }
    advance_to_next_event();
    maybe_preempt();
}
void pause_self(uint8_t *rdram) {
    (void)rdram;
    /* Bucle vacío de Idle: nadie más puede ejecutarse; avanzar al siguiente evento. */
    advance_to_next_event();
    maybe_preempt();
}
void recomp_handle_tailcalls(uint8_t *rdram, recomp_context *ctx) {
    unsigned budget = 4096;
    ctx->tailcall_dispatching++;
    while (ctx->tailcall_pending) {
        /* El intérprete GB del GB Tower encadena un salto de cola por
         * instrucción sin volver nunca: cada 4096 se pasa por el checkpoint
         * cooperativo (tiempo y eventos), como en un bucle recompilado. */
        if (!budget--) { budget = 4096; ultramodern_scheduler_tick_vram(ctx->tailcall_target); }
        uint32_t target = ctx->tailcall_target;
        tail_log[tail_pos++ % 16] = (struct TailLog){target, U32(ctx->r31), U32(ctx->r29), ctx->host_return_target};
        /* Salto a la propia dirección de retorno: es un return (el bucle C del
         * GB Tower, ps2_gbt_run, deja así el `jr $ra` de fin de porción). */
        if (!ctx->tailcall_func && target == ctx->host_return_target && target == ps2_gbt_tail_return) {
            ctx->tailcall_pending = 0; ctx->tailcall_target = 0; ps2_gbt_tail_return = 0;
            break;
        }
        recomp_func_t *fn = ctx->tailcall_func ? ctx->tailcall_func : get_function((int32_t)target);
        ctx->tailcall_pending = 0;
        ctx->tailcall_target = 0;
        ctx->tailcall_func = NULL;
        fn(rdram, ctx);
    }
    ctx->tailcall_dispatching--;
}
void recomp_cf_note(const char *kind, uint32_t a, uint32_t b, uint32_t c, recomp_context *ctx) {
    (void)b; (void)c; (void)ctx;
    status.notes++;
    if (!strcmp(kind, "call-return-tailcall") || !strcmp(kind, "call-local-tailcall")) return;
    /* Más de 64 despachos anidados: la llamada sube hasta un despachador
     * exterior y el retorno se reanuda por su entrada jal-return (el GB
     * Tower lo hace en cada instrucción). Se cuenta, no es un fallo. */
    if (!strcmp(kind, "call-bubble-dispatch")) { status.bubbles++; return; }
    ps2full_fail(kind, a);
}
void switch_error(const char *fn, uint32_t vram, uint32_t jtbl) { (void)fn; (void)jtbl; ps2full_fail("Salto indirecto no valido", vram); }
void do_break(uint32_t vram) { ps2full_fail("BREAK del codigo original", vram); }
void recomp_unhandled_instruction(uint8_t *r, recomp_context *ctx, uint32_t vram, const char *op) {
    (void)r; (void)ctx; fprintf(stderr, "[ps2full] instruccion no traducida %s\n", op); ps2full_fail("Instruccion no traducida", vram);
}
void recomp_unhandled_branch(uint8_t *r, recomp_context *ctx, uint32_t vram, uint32_t target) { (void)r; (void)ctx; (void)target; ps2full_fail("Rama no traducida", vram); }
void recomp_unhandled_call(uint8_t *r, recomp_context *ctx, uint32_t vram, uint32_t target) { (void)r; (void)ctx; (void)vram; ps2full_fail("Llamada no traducida", target); }
void recomp_unhandled_jalr(uint8_t *r, recomp_context *ctx, uint32_t vram, uint64_t target, int rd_) { (void)r; (void)ctx; (void)target; (void)rd_; ps2full_fail("jalr no traducido", vram); }
uint64_t recomp_unhandled_cop0_read(uint8_t *r, recomp_context *ctx, uint32_t vram, int reg) { (void)r; (void)ctx; (void)reg; ps2full_fail("Lectura COP0", vram); return 0; }
void recomp_unhandled_cop0_write(uint8_t *r, recomp_context *ctx, uint32_t vram, int reg, uint64_t v) { (void)r; (void)ctx; (void)reg; (void)v; ps2full_fail("Escritura COP0", vram); }
void cop0_status_write(recomp_context *ctx, gpr value) { ctx->status_reg = (uint32_t)value; }
gpr cop0_status_read(recomp_context *ctx) { return (gpr)(int32_t)ctx->status_reg; }
void recomp_syscall_handler(uint8_t *r, recomp_context *ctx, int32_t vram) { (void)r; (void)ctx; ps2full_fail("SYSCALL", (uint32_t)vram); }

#define HLE(name) void name##_recomp(uint8_t *rdram, recomp_context *ctx)
#define RET(v) (ctx->r2 = (gpr)(int32_t)(v))

/* ---------- inicialización del sistema ---------- */
HLE(__osInitialize_common) {
    (void)rdram;
    ctx->status_reg |= 0x20000000u;
    wr(PS2_SYM_osTvType, 1); wr(PS2_SYM_osResetType, 0); wr(PS2_SYM_osMemSize, PS2_RDRAM_BYTES);
    wr(PS2_SYM_osRomBase, 0xb0000000u);
    memset(ram + 0x31cu, 0, 64);
    uint64_t clock = ((uint64_t)rd(PS2_SYM_osClockRate) << 32) | rd(PS2_SYM_osClockRate + 4);
    clock = clock * 3u / 4u;
    wr(PS2_SYM_osClockRate, (uint32_t)(clock >> 32)); wr(PS2_SYM_osClockRate + 4, (uint32_t)clock);
    wr(PS2_SYM_osViClock, 48681812u);
    wr(PS2_SYM___OSGlobalIntMask, 0x003fff01u);
    const uint32_t vectors[] = {0, 0x80, 0x100, 0x180};
    for (unsigned i = 0; i < 4; i++) memcpy(ram + vectors[i], ram + (PS2_SYM___osExceptionPreamble & 0x1fffffffu), 16);
    const uint32_t domains[] = {PS2_SYM___Dom1SpeedParam, PS2_SYM___Dom2SpeedParam};
    for (unsigned i = 0; i < 2; i++) { wb(domains[i] + 4, 7); wb(domains[i] + 5, 0x40); wb(domains[i] + 6, 7); wb(domains[i] + 7, 3); wb(domains[i] + 8, 0x12); }
}
HLE(__osInitialize_isv) { (void)rdram; (void)ctx; }
HLE(__osInitialize_kmc) { (void)rdram; (void)ctx; }
HLE(__osInitialize_msp) { (void)rdram; (void)ctx; }
HLE(__checkHardware_isv) { (void)rdram; RET(0); }
HLE(__checkHardware_kmc) { (void)rdram; RET(0); }
HLE(__checkHardware_msp) { (void)rdram; RET(0); }
HLE(__osRdbSend) { (void)rdram; RET(0); }
HLE(osGetMemSize) { (void)rdram; RET(PS2_RDRAM_BYTES); }
HLE(osCartRomInit) {
    (void)rdram;
    uint32_t h = PS2_SYM___CartRomHandle;
    uint8_t header[4];
    if (!ps2_rom_read(rom, 0, header, 4)) ps2full_fail("Cabecera de cartucho", 0);
    if (rd(h + 12) != 0xb0000000u) {
        memset(ram + off(h, 0x74), 0, 0x74);
        wb(h + 4, 0); wb(h + 5, header[3]); wb(h + 6, header[1] & 15); wb(h + 7, header[1] >> 4); wb(h + 8, header[2]);
        wr(h + 12, 0xb0000000u);
        wr(h, rd(PS2_SYM___osPiTable)); wr(PS2_SYM___osPiTable, h);
    }
    RET(h);
}

/* ---------- interrupciones y caché ---------- */
HLE(__osDisableInt) { (void)rdram; RET(ctx->status_reg & 1u); ctx->status_reg &= ~1u; }
HLE(__osRestoreInt) { (void)rdram; ctx->status_reg |= U32(ctx->r4) & 1u; }
HLE(osSetIntMask) {
    (void)rdram;
#ifndef __3DS__
    /* PS2FULL_GAME_MODE=de:a[,de:a...]: pruebas en PC. Game_Thread lee el modo
     * (D_8009DE94) con func_80064C20, que lo guarda en sp+0x18 antes de esta
     * llamada; la primera vez que vale «de» se cambia por «a» (p. ej. 3:1 entra
     * al menú de depuración en vez del menú principal). */
    if (U32(ctx->r31) == 0x80064C34u && getenv("PS2FULL_GAME_MODE")) {
        static unsigned used;
        uint32_t sp = U32(ctx->r29), mode = rd(sp + 0x18);
        printf("[modo] lee %u\n", mode);
        /* PS2FULL_GAME_DEBUG=modo:caso:arg: al leer ese modo, llama una vez a
         * func_80065220 (la rama «dbug» del bucle del título) con ese caso;
         * 10/12/15/16 abren fragment67 (ceremonias de copa ganada). */
        static int dbg_done;
        unsigned dm, dc, da;
        if (!dbg_done && getenv("PS2FULL_GAME_DEBUG") && sscanf(getenv("PS2FULL_GAME_DEBUG"), "%u:%u:%u", &dm, &dc, &da) == 3 && mode == dm) {
            dbg_done = 1;
            recomp_context saved = *ctx;
            printf("[modo] dbug caso %u arg %u\n", dc, da);
            /* PS2FULL_GAME_POKE16=desp:valor,...: medias palabras del bloque de
             * combate (*D_8009DF70) antes de la llamada (copa, rango...). */
            uint32_t blk = rd(0x8009DF70u);
            if (blk) {
                printf("[modo] D_8009DF70 = %08X:", blk);
                for (unsigned i = 0; i < 0x30; i += 4) printf(" %08X", rd(blk + i));
                printf("\n");
                const char *q = getenv("PS2FULL_GAME_POKE16");
                unsigned o, v; int n;
                while (q && sscanf(q, "%x:%x%n", &o, &v, &n) == 2) {
                    uint32_t a = blk + o, w = rd(a & ~3u);
                    w = (a & 2) ? (w & 0xFFFF0000u) | v : (w & 0xFFFFu) | v << 16;
                    wr(a & ~3u, w); q += n; if (*q == ',') q++;
                }
            }
            ctx->r4 = (gpr)dc; ctx->r5 = (gpr)da; ctx->r29 = (gpr)(int32_t)(sp - 0x40);
            ctx->host_return_target = U32(ctx->r31);
            /* PS2FULL_GAME_CUP=h0:h2[:h4]: en vez de la rama dbug, la ceremonia
             * de copa ganada (func_8006C714 + fragment67 tipo 1) con esas medias
             * palabras al principio del bloque que recibe. */
            unsigned c0, c2, c4 = 0x10000;
            if (getenv("PS2FULL_GAME_CUP") && sscanf(getenv("PS2FULL_GAME_CUP"), "%x:%x:%x", &c0, &c2, &c4) >= 2) {
                ctx->r4 = 0xA; ctx->r5 = 0; ctx->r6 = 0;
                func_800354B4(rdram, ctx);
                ctx->r29 = (gpr)(int32_t)(sp - 0x40);
                func_8006C714(rdram, ctx);
                uint32_t blk = U32(ctx->r2);
                wr(blk, c0 << 16 | c2);
                if (c4 <= 0xFFFF) wr(blk + 4, (rd(blk + 4) & 0xFFFFu) | c4 << 16);
                printf("[modo] ceremonia: bloque %08X:", blk);
                for (unsigned i = 0; i < 0x10; i += 4) printf(" %08X", rd(blk + i));
                printf("\n");
                ctx->r29 = (gpr)(int32_t)(sp - 0x40);
                wr(sp - 0x40 + 0x10, blk);
                ctx->r4 = 0x19; ctx->r5 = 0x33CB00; ctx->r6 = 0x357D20; ctx->r7 = 1;
                func_80064CE8(rdram, ctx);
            } else
            func_80065220(rdram, ctx);
            if (ctx->tailcall_pending) recomp_handle_tailcalls(rdram, ctx);
            printf("[modo] dbug terminado\n");
            *ctx = saved;
        }
        const char *p = getenv("PS2FULL_GAME_MODE");
        for (unsigned i = 0; p && *p && i < 16; i++) {
            unsigned from, to; int n = 0;
            if (sscanf(p, "%u:%u%n", &from, &to, &n) != 2) break;
            if (!(used & 1u << i) && mode == from) {
                used |= 1u << i; wr(sp + 0x18, to); wr(0x8009DE94u, to);
                printf("[modo] %u -> %u\n", from, to); break;
            }
            p += n; if (*p == ',') p++;
        }
    }
#endif
    uint32_t old = int_mask; int_mask = U32(ctx->r4); RET(old);
}
HLE(__osSetFpcCsr) {
    (void)rdram; RET(get_cop1_cs()); set_cop1_cs(U32(ctx->r4));
    if (current) current->fpcsr = U32(ctx->r4);
}
HLE(osInvalDCache) { (void)rdram; (void)ctx; }
HLE(osInvalICache) { (void)rdram; (void)ctx; }
HLE(osWritebackDCache) { (void)rdram; (void)ctx; }
HLE(osWritebackDCacheAll) { (void)rdram; (void)ctx; }
HLE(osVirtualToPhysical) { (void)rdram; RET(U32(ctx->r4) & 0x1fffffffu); }
/* Quién lee el reloj (osGetCount/osGetTime), por dirección de retorno y hilo:
 * un bucle que espera a que pase un tiempo lo lee miles de veces
 * (ps2full_clock_take, main_3ds.c en las caídas). */
enum { CLOCK_SLOTS = 16 };
static Ps2ClockStat clock_stats[CLOCK_SLOTS];
static void clock_note(uint32_t ra) {
    const uint32_t entry = current ? current->entry : 0;
    unsigned slot = CLOCK_SLOTS - 1;
    for (unsigned i = 0; i < CLOCK_SLOTS; i++) {
        if (clock_stats[i].n && clock_stats[i].ra == ra && clock_stats[i].entry == entry) { slot = i; break; }
        if (!clock_stats[i].n) { slot = i; clock_stats[i].ra = ra; clock_stats[i].entry = entry; break; }
    }
    clock_stats[slot].n++;
}
unsigned ps2full_clock_take(Ps2ClockStat *out, unsigned max) {
    unsigned n = 0;
    for (unsigned i = 0; i < CLOCK_SLOTS && n < max; i++) if (clock_stats[i].n) out[n++] = clock_stats[i];
    memset(clock_stats, 0, sizeof clock_stats);
    return n;
}
HLE(osGetCount) { (void)rdram; clock_note(U32(ctx->r31)); RET((uint32_t)now); }
HLE(osGetTime) { (void)rdram; clock_note(U32(ctx->r31)); ctx->r2 = (gpr)(int32_t)(uint32_t)(now >> 32); ctx->r3 = (gpr)(int32_t)(uint32_t)now; }

/* ---------- hilos ---------- */
HLE(osCreateThread) {
    (void)rdram;
    uint32_t t = U32(ctx->r4), id = U32(ctx->r5), entry = U32(ctx->r6), arg = U32(ctx->r7);
    uint32_t sp = arg_stack(ctx, 0); int32_t pri = (int32_t)arg_stack(ctx, 1);
    GThread *old = find_thread(t);
    if (old && old != current) { old->state = T_DEAD; }
    GThread *g = alloc_thread();
    *g = (GThread){.state = T_STOPPED, .addr = t, .entry = entry, .arg = arg, .sp = sp, .pri = pri};
    g->cpu.r4 = (gpr)(int32_t)arg; g->cpu.r29 = (gpr)(int32_t)(sp - 16);
    g->cpu.status_reg = 0x2000ff01u; g->cpu.f_odd = &g->cpu.f0.u32h;
    /* Sin memoria para la pila (256 KiB): quien arranca el juego puede ceder
     * algo (la caché de la ROM) y se prueba otra vez. En la consola, una
     * partida en red (soc:u) dejaba al GB Tower sin sitio para su hilo. */
    if (!fiber_init(g) && !(ps2full_low_memory && ps2full_low_memory(2 * STACK_BYTES) && fiber_init(g)))
        ps2full_fail("Pila de hilo", t);
    wr(t + 4, (uint32_t)pri); wh(t + 16, 1); wh(t + 18, 0); wr(t + 20, id); wr(t + 24, 0);
    wr(t + 0x11c, entry); wr(t + 0x3c, arg); wr(t + 0xf0, 0); wr(t + 0xf4, sp - 16);
    wr(t + 12, rd(PS2_SYM___osActiveQueue)); wr(PS2_SYM___osActiveQueue, t);
    status.threads_created++;
    TRACE("osCreateThread %08X id %u entry %08X pri %d sp %08X", t, id, entry, pri, sp);
}
HLE(osStartThread) {
    (void)rdram;
    TRACE("osStartThread %08X", U32(ctx->r4));
    GThread *g = find_thread(U32(ctx->r4));
    if (!g) ps2full_fail("Inicio de hilo desconocido", U32(ctx->r4));
    if (g->state == T_STOPPED) make_ready(g);
    if (current && current->boot) {
        /* Main entrega la CPU al primer hilo y no vuelve a ejecutarse. */
        current->state = T_DEAD;
        ps2_fiber_swap(&current->fiber, &controller);
        abort();
    }
    maybe_preempt();
}
static GThread *thread_arg(uint32_t t) { return t ? find_thread(t) : current; }
HLE(osStopThread) {
    (void)rdram;
    GThread *g = thread_arg(U32(ctx->r4));
    if (!g) return;
    if (g == current) { g->state = T_STOPPED; wh(g->addr + 16, 1); yield_to_controller(); return; }
    g->state = T_STOPPED; if (g->addr) wh(g->addr + 16, 1);
}
HLE(osDestroyThread) {
    (void)rdram;
    GThread *g = thread_arg(U32(ctx->r4));
    if (!g) return;
    g->state = T_DEAD; if (g->addr) wh(g->addr + 16, 0);
    if (g == current) { ps2_fiber_swap(&g->fiber, &controller); abort(); }
}
HLE(osSetThreadPri) {
    (void)rdram;
    GThread *g = thread_arg(U32(ctx->r4));
    if (!g) ps2full_fail("Prioridad de hilo desconocido", U32(ctx->r4));
    g->pri = (int32_t)U32(ctx->r5);
    if (g->addr) wr(g->addr + 4, (uint32_t)g->pri);
    maybe_preempt();
}

/* ---------- colas y eventos ---------- */
HLE(osCreateMesgQueue) {
    (void)rdram;
    uint32_t mq = U32(ctx->r4);
    wr(mq, PS2_SYM___osThreadTail); wr(mq + 4, PS2_SYM___osThreadTail);
    wr(mq + 8, 0); wr(mq + 12, 0); wr(mq + 16, U32(ctx->r6)); wr(mq + 20, U32(ctx->r5));
    TRACE("osCreateMesgQueue %08X cap %u ra %08X", mq, U32(ctx->r6), U32(ctx->r31));
}
HLE(osSendMesg) { (void)rdram; TRACE("osSendMesg %08X msg %08X block %u ra %08X", U32(ctx->r4), U32(ctx->r5), U32(ctx->r6), U32(ctx->r31)); RET(send_mesg(U32(ctx->r4), U32(ctx->r5), U32(ctx->r6) != 0, false)); }
HLE(osJamMesg) { (void)rdram; RET(send_mesg(U32(ctx->r4), U32(ctx->r5), U32(ctx->r6) != 0, true)); }
HLE(osRecvMesg) { (void)rdram; TRACE("osRecvMesg %08X block %u ra %08X", U32(ctx->r4), U32(ctx->r6), U32(ctx->r31)); RET(recv_mesg(U32(ctx->r4), U32(ctx->r5), U32(ctx->r6) != 0)); }
HLE(osSetEventMesg) {
    (void)rdram;
    uint32_t e = U32(ctx->r4);
    if (e >= OS_EVENTS) ps2full_fail("Evento invalido", e);
    events[e][0] = U32(ctx->r5); events[e][1] = U32(ctx->r6);
    TRACE("osSetEventMesg %u -> %08X msg %08X", e, events[e][0], events[e][1]);
    wr(PS2_SYM___osEventStateTab + 8 * e, events[e][0]); wr(PS2_SYM___osEventStateTab + 8 * e + 4, events[e][1]);
}
HLE(osSetTimer) {
    (void)rdram;
    uint32_t t = U32(ctx->r4);
    uint64_t countdown = ((uint64_t)U32(ctx->r6) << 32) | U32(ctx->r7);
    uint64_t interval = ((uint64_t)arg_stack(ctx, 0) << 32) | arg_stack(ctx, 1);
    uint32_t mq = arg_stack(ctx, 2), msg = arg_stack(ctx, 3);
    Timer *slot = NULL;
    for (unsigned i = 0; i < MAX_TIMERS; i++) if (timers[i].used && timers[i].addr == t) slot = &timers[i];
    for (unsigned i = 0; !slot && i < MAX_TIMERS; i++) if (!timers[i].used) slot = &timers[i];
    if (!slot) ps2full_fail("Demasiados temporizadores", t);
    *slot = (Timer){true, t, now + (countdown ? countdown : interval), interval, mq, msg};
    RET(0);
}

/* ---------- vídeo ---------- */
HLE(osCreateViManager) { (void)rdram; (void)ctx; }
HLE(osViSetEvent) { (void)rdram; vi_mq = U32(ctx->r4); vi_msg = U32(ctx->r5); vi_every = U32(ctx->r6) ? U32(ctx->r6) : 1; }
/* OSViMode: tipo (u8) y comRegs desde +4; comRegs.width en +8. */
/* Como libultra (__osViNext->state = VI_STATE_MODE_UPDATED): el modo nuevo
 * borra osViRepeatLine y osViBlack. El GB Tower cambia de modo tras una
 * transición con la línea repetida y nunca llama a osViRepeatLine(0). */
HLE(osViSetMode) {
    (void)rdram;
    status.vi_width = rd(U32(ctx->r4) + 8);
    status.vi_repeat_line = 0;
    status.vi_black = 0;
    TRACE("osViSetMode ancho %u", status.vi_width);
}
HLE(osViBlack) { (void)rdram; status.vi_black = U32(ctx->r4) != 0; TRACE("osViBlack %u", status.vi_black); }
HLE(osViSetSpecialFeatures) { (void)rdram; (void)ctx; }
HLE(osViSetYScale) { (void)rdram; (void)ctx; }
HLE(osViRepeatLine) { (void)rdram; status.vi_repeat_line = U32(ctx->r4) != 0; TRACE("osViRepeatLine %u", status.vi_repeat_line); }
HLE(osViSwapBuffer) { (void)rdram; vi_next_fb = U32(ctx->r4); status.swaps++; }
HLE(osViGetCurrentFramebuffer) { (void)rdram; RET(vi_cur_fb ? vi_cur_fb : vi_next_fb); }

/* ---------- RSP/RDP ---------- */
static uint32_t loaded_task;
HLE(osSpTaskLoad) { (void)rdram; loaded_task = U32(ctx->r4); }
HLE(osSpTaskStartGo) {
    (void)rdram;
    uint32_t a = U32(ctx->r4) ? U32(ctx->r4) : loaded_task;
    Ps2Task task = {.addr = a, .type = rd(a), .flags = rd(a + 4), .ucode = rd(a + 16),
                    .dl = rd(a + 48), .dl_size = rd(a + 52), .frame = status.retraces};
    if (task.type == 1) status.gfx_tasks++; else if (task.type == 2) status.audio_tasks++; else status.other_tasks++;
    TRACE("osSpTaskStartGo %08X tipo %u ucode %08X arranque %X planificador A14 %08X A18 %08X A1C %08X A20 %08X A24 %08X",
          a, task.type, task.ucode, rd(a + 12), rd(0x800CDA34u), rd(0x800CDA38u), rd(0x800CDA3Cu), rd(0x800CDA40u), rd(0x800CDA44u));
    if (trace && task.ucode == 0) {
        TRACE("  OSTask %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X",
              rd(a), rd(a+4), rd(a+8), rd(a+12), rd(a+16), rd(a+20), rd(a+24), rd(a+28), rd(a+32), rd(a+36), rd(a+40), rd(a+44), rd(a+48), rd(a+52), rd(a+56), rd(a+60));
        uint32_t b = rd(a + 8);
        TRACE("  arranque %08X: %08X %08X %08X %08X", b, rd(b), rd(b+4), rd(b+8), rd(b+12));
    }
    {   /* Cada microcódigo nuevo (tipo, ucode, tamaño de arranque) una vez en el
         * diagnóstico: el GB Tower lanza el suyo propio, que no es F3DEX2. */
        static uint32_t seen[16][3]; static unsigned nseen;
        uint32_t key[3] = {task.type, task.ucode, rd(a + 12)};
        bool known = false;
        for (unsigned i = 0; i < nseen; i++) known |= !memcmp(seen[i], key, sizeof key);
        if (!known && nseen < 16 && ps2full_diag_log) {
            memcpy(seen[nseen++], key, sizeof key);
            char line[200];
            snprintf(line, sizeof line, "tarea RSP nueva (retrace %u): tipo %u flags %X ucode %08X tam %X arranque %X datos ucode %08X/%X datos %08X/%X salida %08X",
                     (unsigned)status.retraces, (unsigned)task.type, (unsigned)task.flags, (unsigned)task.ucode, (unsigned)rd(a + 20),
                     (unsigned)key[2], (unsigned)rd(a + 24), (unsigned)rd(a + 28), (unsigned)task.dl, (unsigned)task.dl_size, (unsigned)rd(a + 40));
            ps2full_diag_log(line);
        }
    }
    /* Audio: la tarea escribe su PCM en RDRAM (audio_rsp.cpp / audio_hle.c). */
    bool async_audio = false;
    /* El GB Tower lanza su microcódigo como tarea de tipo 2, igual que el audio. */
    if (task.type == 2 && ps2_gbtower_is_task(ram, a)) {
        status.audio_tasks--; status.other_tasks++;
        status.gbtower_retrace = status.retraces ? status.retraces : 1;
        {   /* Intervalo entre cuadros GB en el hilo del juego (lo registra gbtower_rsp.cpp). */
            extern uint64_t ps2_gbt_frame_ticks, ps2_gbt_frames;
            static uint64_t last;
            uint64_t now = ps2full_ticks ? ps2full_ticks() : 0;
            if (last && now - last < (uint64_t)1 << 40) { ps2_gbt_frame_ticks += now - last; ps2_gbt_frames++; }
            last = now;
        }
#ifndef __3DS__
        gbtower_hash_frame();
#endif
        /* En paralelo como en la N64: el hilo del audio lo ejecuta y el fin de
         * SP queda retenido hasta que termina; el emulador espera SIG3, que el
         * microcódigo sube en cuanto ha copiado sus entradas. */
        if (hooks.audio_async) async_audio = hooks.audio_async(ram, a, hooks.user);
        if (!async_audio && !ps2_gbtower_task(ram, a)) status.audio_failed++;
        gbt_async_sig3 = async_audio;   /* SIG3 llegará del hilo del audio (ps2_gbt_spin_idle) */
    } else if (task.type == 2) {
        if (hooks.audio_async) async_audio = hooks.audio_async(ram, a, hooks.user);
        if (!async_audio) {
            uint64_t t0 = hooks.ticks ? hooks.ticks() : 0;
            if (!ps2_audio_task(ram, a)) status.audio_failed++;
            if (hooks.ticks) status.audio_ticks += hooks.ticks() - t0;
        }
    }
    if (hooks.on_task) hooks.on_task(ram, &task, hooks.user);
    if (async_audio) {
        if (events[OS_EVENT_SP][0]) schedule_post_kind(now + SP_TASK_COUNT, events[OS_EVENT_SP][0], events[OS_EVENT_SP][1], PS2_BUSY_AUDIO);
    } else post_event(OS_EVENT_SP, SP_TASK_COUNT);
    /* SP of a graphics task is not held for the host (only DP is): the
     * scheduler starts the next audio task on SP, and holding it while the
     * 3DS drew a slow frame left the console with 6294 audio tasks in 7890
     * retraces -- choppy sound in the minigame menus. It did not fix their
     * garbage display list either (the same 0x0027C1F0 again). */
    if (task.type == 1 && events[OS_EVENT_DP][0])
        schedule_post_kind(now + SP_TASK_COUNT + 1, events[OS_EVENT_DP][0], events[OS_EVENT_DP][1], PS2_BUSY_GFX);
}
HLE(osSpTaskYield) { (void)rdram; (void)ctx; }
HLE(osSpTaskYielded) { (void)rdram; RET(0); }
HLE(osDpSetStatus) { (void)rdram; (void)ctx; }
/* Contadores del RDP (reloj, comandos, pipeline, TMEM): solo los lee la Game Boy Tower. */
HLE(osDpGetCounters) { (void)rdram; for (unsigned i = 0; i < 4; i++) wr(U32(ctx->r4) + 4 * i, 0); }
HLE(__osSpSetPc) { (void)rdram; RET(0); }

/* ---------- cartucho (PI) ---------- */
HLE(osCreatePiManager) {
    (void)rdram;
    uint32_t mq = U32(ctx->r5);
    wr(mq, PS2_SYM___osThreadTail); wr(mq + 4, PS2_SYM___osThreadTail);
    wr(mq + 8, 0); wr(mq + 12, 0); wr(mq + 16, U32(ctx->r7)); wr(mq + 20, U32(ctx->r6));
}
uint64_t (*ps2full_ticks)(void);
uint64_t ps2full_dma_ticks, ps2full_dma_max_ticks;
void (*ps2full_dma_trace)(uint32_t rom, uint32_t dram, uint32_t size);
void (*ps2full_before_write)(uint32_t dram, uint32_t size, unsigned kind);
enum { WRITE_RING = 256 };
static struct { uint32_t dram, size, source, retrace; uint8_t kind; } write_ring[WRITE_RING];
static volatile uint32_t write_next;
void ps2full_note_write(uint32_t dram, uint32_t size, unsigned kind, uint32_t source) {
    sync_mix(dram); sync_mix(size); sync_mix(source);
    SYNC_NOTE(kind == PS2_WRITE_YAY0 ? 'Y' : 'D', dram, size, source);
    const uint32_t i = write_next % WRITE_RING;
    write_ring[i].dram = dram & 0x1fffffffu; write_ring[i].size = size; write_ring[i].source = source;
    write_ring[i].retrace = status.retraces; write_ring[i].kind = (uint8_t)kind;
    write_next++;
}
bool ps2full_find_write(uint32_t addr, uint32_t *dram, uint32_t *size, unsigned *kind, uint32_t *source, uint32_t *retrace, uint32_t *age) {
    addr &= 0x1fffffffu;
    const uint32_t n = write_next, count = n < WRITE_RING ? n : WRITE_RING;
    for (uint32_t k = 1; k <= count; k++) {
        const uint32_t i = (n - k) % WRITE_RING;
        if (addr - write_ring[i].dram < write_ring[i].size) {
            *dram = write_ring[i].dram; *size = write_ring[i].size; *kind = write_ring[i].kind;
            *source = write_ring[i].source; *retrace = write_ring[i].retrace; *age = k - 1;
            return true;
        }
    }
    return false;
}
HLE(osEPiStartDma) {
    (void)rdram;
    uint32_t handle = U32(ctx->r4), mb = U32(ctx->r5), dir = U32(ctx->r6);
    uint32_t dram = rd(mb + 8), dev = rd(mb + 12), size = rd(mb + 16), retq = rd(mb + 4);
    uint32_t physical = (rd(handle + 12) | dev) & 0x1fffffffu;
    if (dir != 0) ps2full_fail("Escritura PI no soportada", physical);
    if (physical < 0x10000000u || physical - 0x10000000u + (uint64_t)size > PS2_ROM_SIZE) ps2full_fail("DMA fuera del cartucho", physical);
    uint64_t dma_t0 = ps2full_ticks ? ps2full_ticks() : 0;
    audio_hle_before_write(dram, size);   /* voces que aún leen esa memoria (audio_hle.c) */
    if (!ps2_rom_dma(rom, physical - 0x10000000u, ram, PS2_RDRAM_BYTES, off(dram, size ? size : 1), size))
        ps2full_fail("Lectura de cartucho", physical);
    if (ps2full_ticks) {
        uint64_t t = ps2full_ticks() - dma_t0; ps2full_dma_ticks += t;
        if (t > ps2full_dma_max_ticks) ps2full_dma_max_ticks = t;
    }
    if (ps2full_dma_trace) ps2full_dma_trace(physical - 0x10000000u, dram, size);
    ps2full_note_write(dram, size, PS2_WRITE_DMA, physical - 0x10000000u);
    status.dma_requests++; status.dma_bytes += size;
    RET(0);
    post_source = PS2_WAKE_DMA;
    post(retq, mb, false);
    maybe_preempt();
}

/* ---------- audio ---------- */
HLE(osAiSetFrequency) {
    (void)rdram;
    uint32_t freq = U32(ctx->r4);
    if (!freq) { RET(0); return; }
    uint32_t dac = (uint32_t)(48681812.0 / freq + 0.5);
    if (dac) ai_regs[4] = dac - 1;   /* AI_DACRATE: la frecuencia real de los buffers (ai_flush) */
    RET(dac ? 48681812u / dac : 0);
}
HLE(osAiGetLength) {
    (void)rdram;
    uint32_t v = hooks.ai_length ? hooks.ai_length(hooks.user) : 0;
    if (lockstep) {   /* N64: lo que le queda al buffer que suena (FIFO de dos) */
        ai_flush();
        vdac_advance(now);
        const uint64_t q = vdac_queue > vdac_last ? vdac_queue - vdac_last : vdac_queue;
        v = (uint32_t)(q / 46875000u) * 4u;
    }
#ifndef __3DS__
    static int tr = -1; if (tr < 0) tr = getenv("PS2FULL_AI_TRACE") != NULL;
    if (tr) fprintf(stderr, "[ai] osAiGetLength ra %08X -> %u (retrace %u)\n", U32(ctx->r31), v, status.retraces);
#endif
    RET(v);
}

/* ---------- mandos, memoria y Transfer Pak ---------- */
void (*ps2full_saves_lock)(bool lock);
static void saves_lock(bool lock) { if (ps2full_saves_lock) ps2full_saves_lock(lock); }
/* Mandos 2-4 (ps2full.h): conectados según ps2full_pads_present; el 1 sigue
 * en ps2full_buttons/ps2full_stick_x/y. */
uint8_t ps2full_pads_present;
Ps2Pad ps2full_pads[4];
static uint8_t pads_mask(void) { return (uint8_t)(1u | ps2_tpak_pattern() | ps2full_pads_present); }
HLE(osContInit) {
    (void)rdram;
    uint8_t paks = ps2_tpak_pattern(), mask = pads_mask();
    wb(U32(ctx->r5), mask);
    for (unsigned i = 0; i < 4; i++) {
        uint32_t s = U32(ctx->r6) + 4 * i;
        wh(s, (mask & (1u << i)) ? 5 : 0);
        wb(s + 2, (paks >> i) & 1u); wb(s + 3, (mask & (1u << i)) ? 0 : 8);
    }
    RET(0);
}
HLE(osContStartReadData) { (void)rdram; post_event(OS_EVENT_SI, SI_COUNT); RET(0); }
HLE(osContGetReadData) {
    (void)rdram;
    uint32_t pad = U32(ctx->r4);
    uint8_t mask = pads_mask();
    ps2full_pads[0] = (Ps2Pad){ps2full_buttons, ps2full_stick_x, ps2full_stick_y};
    for (unsigned i = 0; i < 4; i++) {
        uint32_t p = pad + 6 * i;
        const Ps2Pad in = (mask & (1u << i)) ? ps2full_pads[i] : (Ps2Pad){0, 0, 0};
        wh(p, in.buttons); wb(p + 2, (uint8_t)in.x);
        wb(p + 3, (uint8_t)in.y); wb(p + 4, (mask & (1u << i)) ? 0 : 8);
    }
    sync_mix(0x50414400u ^ status.retraces); sync_mix(ps2full_buttons); sync_mix((uint8_t)ps2full_stick_x | (uint32_t)(uint8_t)ps2full_stick_y << 8);
    for (unsigned i = 1; i < 4; i++)
        if (ps2full_pads_present & (1u << i)) { sync_mix(ps2full_pads[i].buttons); sync_mix((uint8_t)ps2full_pads[i].x | (uint32_t)(uint8_t)ps2full_pads[i].y << 8); }
    SYNC_NOTE('C', status.retraces, ps2full_buttons, (uint8_t)ps2full_stick_x | (uint32_t)(uint8_t)ps2full_stick_y << 8);
    if (trace && (ps2full_buttons || status.retraces % 300 == 0))
        fprintf(stderr, "[pad] retrace %u buf %08X ra %08X botones %04X\n", status.retraces, pad, U32(ctx->r31), ps2full_buttons);
}
HLE(osPfsIsPlug) { (void)rdram; if (U32(ctx->r5)) wb(U32(ctx->r5), ps2_tpak_pattern()); RET(0); }
HLE(__osPfsGetStatus) { (void)rdram; RET(ps2_tpak_status((int32_t)U32(ctx->r5))); }
/* PS2FULL_TPAK_TRACE=1 (PC): por retrace, cuántos bloques del Pak se leen y
 * escriben y el primer/último bloque (para ver qué copia el GB Tower y cuándo). */
#ifndef __3DS__
static void tpak_trace(bool write, uint16_t blk) {
    static int on = -1; static uint32_t at, reads, writes; static uint16_t first, last;
    if (on < 0) on = getenv("PS2FULL_TPAK_TRACE") != NULL;
    if (!on) return;
    if (status.retraces != at && (reads || writes)) {
        fprintf(stderr, "[tpak] retrace %u: %u lecturas %u escrituras, bloques %04X-%04X\n", at, reads, writes, first, last);
        reads = writes = 0;
    }
    if (!reads && !writes) first = blk;
    at = status.retraces; last = blk; if (write) writes++; else reads++;
}
#else
#define tpak_trace(w, b) ((void)0)
#endif
HLE(__osContRamRead) {
    (void)rdram;
    uint8_t block[32];
    saves_lock(true);
    int32_t ret = ps2_tpak_read((int32_t)U32(ctx->r5), (uint16_t)U32(ctx->r6), block);
    saves_lock(false);
    tpak_trace(false, (uint16_t)U32(ctx->r6));
    if (!ret) for (unsigned i = 0; i < sizeof block; ++i) wb(U32(ctx->r7) + i, block[i]);
    RET(ret);
}
HLE(__osContRamWrite) {
    (void)rdram;
    if (ps2_tpak_status((int32_t)U32(ctx->r5))) { RET(1); return; }
    uint8_t block[32];
    for (unsigned i = 0; i < sizeof block; ++i) block[i] = rb(U32(ctx->r7) + i);
    saves_lock(true);
    int32_t ret = ps2_tpak_write((int32_t)U32(ctx->r5), (uint16_t)U32(ctx->r6), block);
    saves_lock(false);
    tpak_trace(true, (uint16_t)U32(ctx->r6));
    RET(ret);
}
HLE(osEepromProbe) { (void)rdram; RET(0); }
HLE(osEepromLongRead) { (void)rdram; RET(-1); }
HLE(osEepromLongWrite) { (void)rdram; RET(-1); }

/* ---------- FlashRAM ---------- */
HLE(osFlashInit) {
    (void)rdram;
    wr(PS2_SYM___osFlashID, 0x11118001u); wr(PS2_SYM___osFlashID + 4, 0x00c2001du);
    wr(PS2_SYM___osFlashVersion, 1);
    wr(PS2_SYM___osFlashHandler + 12, 0xa8000000u);
    RET(PS2_SYM___osFlashHandler);
}
HLE(osFlashReadArray) {
    (void)rdram;
    uint32_t mb = U32(ctx->r4), page = U32(ctx->r6), dram = U32(ctx->r7);
    uint32_t pages = arg_stack(ctx, 0), mq = arg_stack(ctx, 1);
    if (((uint64_t)page + pages) * 128 > FLASH_BYTES) ps2full_fail("Lectura Flash", page);
    const uint8_t *flash = ps2_flash_data();
    saves_lock(true);
    for (uint32_t i = 0; i < pages * 128; i++) wb(dram + i, flash[page * 128 + i]);
    saves_lock(false);
    RET(0);
    post_source = PS2_WAKE_FLASH;
    post(mq, mb, false);
    maybe_preempt();
}
HLE(osFlashWriteBuffer) {
    (void)rdram;
    uint32_t mb = U32(ctx->r4), dram = U32(ctx->r6), mq = U32(ctx->r7);
    for (uint32_t i = 0; i < 128; i++) flash_page[i] = rb(dram + i);
    RET(0);
    post_source = PS2_WAKE_FLASH;
    post(mq, mb, false);
    maybe_preempt();
}
HLE(osFlashWriteArray) {
    (void)rdram;
    uint32_t page = U32(ctx->r4);
    if (page >= FLASH_BYTES / 128) ps2full_fail("Pagina Flash", page);
    saves_lock(true);
    bool ok = ps2_flash_write_page(page, flash_page);
    saves_lock(false);
    if (!ok) ps2full_fail("Escritura Flash", page);
    RET(0);
}
HLE(osFlashSectorErase) {
    (void)rdram;
    uint32_t page = U32(ctx->r4) & ~127u;
    if (page >= FLASH_BYTES / 128) ps2full_fail("Sector Flash", page);
    saves_lock(true);
    bool ok = ps2_flash_erase_sector(page);
    saves_lock(false);
    if (!ok) ps2full_fail("Borrado Flash", page);
    RET(0);
}

/* ---------- aritmética de 64 bits de libgcc del N64 ---------- */
static uint64_t arg64(recomp_context *ctx, int first) {
    gpr hi = first ? ctx->r4 : ctx->r6, lo = first ? ctx->r5 : ctx->r7;
    return ((uint64_t)(uint32_t)hi << 32) | (uint32_t)lo;
}
static void ret64(recomp_context *ctx, uint64_t v) { ctx->r2 = (gpr)(int32_t)(uint32_t)(v >> 32); ctx->r3 = (gpr)(int32_t)(uint32_t)v; }
HLE(__ll_div) { (void)rdram; int64_t b = (int64_t)arg64(ctx, 0); if (!b) ps2full_fail("Division entre cero", 0); ret64(ctx, (uint64_t)((int64_t)arg64(ctx, 1) / b)); }
HLE(__ull_div) { (void)rdram; uint64_t b = arg64(ctx, 0); if (!b) ps2full_fail("Division entre cero", 0); ret64(ctx, arg64(ctx, 1) / b); }
HLE(__ull_rem) { (void)rdram; uint64_t b = arg64(ctx, 0); if (!b) ps2full_fail("Division entre cero", 0); ret64(ctx, arg64(ctx, 1) % b); }
HLE(__ll_mul) { (void)rdram; ret64(ctx, arg64(ctx, 1) * arg64(ctx, 0)); }
HLE(__ull_to_f) { (void)rdram; ctx->f0.fl = (float)arg64(ctx, 1); }


/* ---------- servicios que solo aparecen en tablas de funciones ---------- */
static uint32_t rom_word(uint32_t physical) {
    uint8_t b[4];
    if (physical < 0x10000000u || !ps2_rom_read(rom, physical - 0x10000000u, b, 4)) ps2full_fail("Lectura E/S de cartucho", physical);
    return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
}
HLE(osEPiReadIo) { (void)rdram; wr(U32(ctx->r6), rom_word((rd(U32(ctx->r4) + 12) | U32(ctx->r5)) & 0x1fffffffu)); RET(0); }
HLE(osPiReadIo) { (void)rdram; wr(U32(ctx->r5), rom_word(U32(ctx->r4) & 0x1fffffffu)); RET(0); }
HLE(__osSiRawStartDma) { (void)rdram; if (trace) fprintf(stderr, "[si] retrace %u dir %u ra %08X\n", status.retraces, U32(ctx->r4), U32(ctx->r31)); RET(0); }
HLE(osAiGetStatus) { (void)rdram; RET(0); }
HLE(osEepromRead) { (void)rdram; RET(-1); }
HLE(osEepromWrite) { (void)rdram; RET(-1); }
HLE(osFlashClearStatus) { (void)rdram; (void)ctx; }
HLE(osFlashReadStatus) { (void)rdram; wb(U32(ctx->r4), 0); }
HLE(osFlashReadId) { (void)rdram; wr(U32(ctx->r4), 0x11118001u); wr(U32(ctx->r5), 0x00c2001du); }
HLE(osGetThreadPri) { (void)rdram; GThread *g = thread_arg(U32(ctx->r4)); RET(g ? g->pri : 0); }
HLE(osViSetXScale) { (void)rdram; (void)ctx; }
HLE(__ull_to_d) { (void)rdram; ctx->f0.d = (double)arg64(ctx, 1); }


/* ---------- internos de libultra alcanzados desde funciones sin símbolo ---------- */
HLE(osPiWriteIo) { (void)rdram; RET(0); }
HLE(osEPiWriteIo) { (void)rdram; RET(0); }
HLE(__osGetCause) { (void)rdram; RET(0); }
HLE(__osPiGetAccess) { (void)rdram; (void)ctx; }
HLE(__osPiRelAccess) { (void)rdram; (void)ctx; }
HLE(__osTimerInterrupt) { (void)rdram; (void)ctx; }
HLE(__osViSwapContext) { (void)rdram; (void)ctx; }
HLE(__osViGetCurrentContext) { (void)rdram; ps2full_fail("__osViGetCurrentContext", U32(ctx->r31)); }
#define RMON(name) HLE(name) { (void)rdram; ps2full_fail(#name, U32(ctx->r31)); }
RMON(__rmonGetExceptionStatus) RMON(__rmonGetThreadStatus) RMON(__rmonRCPrunning) RMON(__rmonReadWordAt)
RMON(__rmonSendFault) RMON(__rmonSendReply) RMON(__rmonStepRCP) RMON(__rmonWriteWordTo)

/* ---------- arranque ---------- */
bool ps2full_start(Ps2Rom *r, uint8_t *memory, const Ps2Hooks *h) {
    if (started || !r || !memory) return false;
    memset(&status, 0, sizeof(status));
    memset(threads, 0, sizeof(threads));
    memset(events, 0, sizeof(events));
    memset(timers, 0, sizeof(timers));
    /* A persistent image is opened by the frontend; older harnesses use an
     * erased volatile chip. Never erase an image loaded from the SD. */
    if (!ps2_flash_active() && !ps2_flash_open(NULL, NULL)) return false;
    memset(flash_page, 0xff, sizeof flash_page);
    pending_count = 0; wait_counter = 0; now = 0; next_retrace = COUNT_PER_RETRACE;
    vi_mq = vi_msg = vi_next_fb = vi_cur_fb = 0; vi_every = 1; batch_counter = 0;
    failed = stop_requested = false; current = NULL;
    hooks = h ? *h : (Ps2Hooks){0};
    trace = getenv("PS2FULL_TRACE") != NULL;
    ram = memory; rom = r;
    memset(ram, 0, PS2_RDRAM_BYTES);
    if (!ps2_rom_prepare(rom, ram, PS2_RDRAM_BYTES)) return false;
    if (!ps2full_dispatch_init()) return false;
    GThread *boot = &threads[0];
    *boot = (GThread){.state = T_READY, .boot = true, .pri = -1};
    boot->cpu.r29 = (gpr)(int32_t)PS2_STACK; boot->cpu.status_reg = 0x2000ff01u; boot->cpu.f_odd = &boot->cpu.f0.u32h;
    if (!fiber_init(boot)) return false;
    started = true;
    return true;
}
bool ps2full_run(uint32_t count) {
    if (!started) return false;
    retrace_goal = status.retraces + count;
    stop_requested = false;
    if (setjmp(run_jmp)) { in_run = false; current = NULL; return false; }
    in_run = true;
    while (!failed && !stop_requested) {
        GThread *t = best_ready();
        if (!t) {
            bool waiting = false;
            for (unsigned i = 0; i < MAX_THREADS; i++) if (threads[i].state == T_WAITING) waiting = true;
            if (!waiting) { status.stage = "Ningun hilo vivo"; failed = true; break; }
            advance_to_next_event();
            continue;
        }
        current = t;
        t->state = T_RUNNING;
        if (t->addr) { write_running(t->addr); wh(t->addr + 16, 4); }
        status.thread_switches++;
        ps2_fiber_swap(&controller, &t->fiber);
        current = NULL;
        write_running(0);
    }
    in_run = false;
    return !failed;
}
const Ps2Status *ps2full_status(void) { return &status; }
uint8_t *ps2full_ram(void) { return ram; }
uint32_t ps2full_current_ra(void) { return current ? U32(current->cpu.r31) : 0; }
void ps2full_count_fragment(uint32_t base, uint32_t section) {
    status.fragments_linked++; status.last_fragment_base = base; status.last_fragment_section = section;
}
void ps2full_stop(void) {
    for (unsigned i = 0; i < MAX_THREADS; i++) { free(threads[i].stack); threads[i] = (GThread){0}; }
    started = false; ram = NULL; rom = NULL;
}
