/* Juego completo en 3DS: arranque desde la entrada original y gráficos con la
 * capa de Stadium 1 (intérprete F3DEX2 psr_gfx.c, Citro3D psr_gpu.c y tareas
 * JPEG psr_jpeg.c). Si Citro3D no arranca, vuelve al RDP por software. */
#include <3ds.h>
#include <stdarg.h>
#include <stdio.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include "ps2full.h"
#include "ps2_transferpak.h"
#include "ps2_saves.h"
#include "rdp_soft.h"
#include "gfx/psr_gfx.h"
#include "gfx/psr_video.h"
#include "menu/ps2_tpak_menu.h"
#include "ps2_gbnative.h"
#include "ps2_net.h"
#include "ps2_netstate.h"
#include "ps2_rom_check.h"
#include "ps2_loading.h"
/* gfx3ds_glue.c: carpeta dump/DDMMAAAAHHMM nueva, y la actual (psr_gpu). */
const char *ps2_dump_folder_new(void);
const char *psr_dump_directory(void);
#ifdef PS2_NATIVE_BATTLE
#include "native_benchmark.h"
#include "native_battle.h"
#endif

#define DIR "sdmc:/3ds/PokemonStadium2/"
/* Los registros (full-diagnostic, gfx, input, sync y sus .prev) van a dump/,
 * junto a las carpetas de capturas, para no llenar la carpeta del juego. */
#define LOGDIR DIR "dump/"
/* Lo que el port aprende o precarga (rom-aprendidos*, rom-precarga, rom-fijos,
 * vc-cache): borrarlo solo trae tirones hasta que se rehace. */
#define CACHEDIR DIR "cache/"
#include <sys/stat.h>
extern uint16_t ps2full_buttons;
extern int8_t ps2full_stick_x, ps2full_stick_y;

static int gfx_core;   /* definido más abajo */
static uint32_t first_logo_frame;
static bool gpu;                 /* capa Citro3D activa */
static bool drew_this_retrace;   /* hubo tarea gráfica desde el último VI */
static PsrGfxStats gpu_stats;
static uint32_t jpeg_tasks, failed_tasks;
/* Lists cut short (psr_gfx_execute false): the graphics thread fills the
 * ring, the main thread logs it with each window. */
static struct { PsrGfxCut c; uint32_t retrace, task; } cut_ring[16];
static volatile uint32_t cut_head;
static uint64_t gfx_ticks;       /* tiempo en el intérprete F3DEX2 + PICA (hilo gráfico) */
static uint64_t jpeg_ticks;      /* tiempo en las tareas JPEG (hilo principal) */
static uint64_t wait_ticks;      /* hilo principal esperando al hilo gráfico */
static uint64_t idle_ticks;      /* juego ocioso esperando un fin de tarea retenido (idle_wait) */
static uint64_t run_ticks;       /* hilo principal dentro de ps2full_run (juego + esperas) */
static uint64_t audio_ticks;     /* tareas de audio en el hilo de audio */

static void logline(const char *fmt, ...);
static void tpak_log(const char *message) { logline("%s\n", message); }
static void diag_log_verbose(const char *message);
static void audio_wait(void);
static bool audio_busy(void);

/* ---------- sonido: los buffers del AI van al canal 0 de NDSP ----------
 * Cada buffer del juego (PCM estéreo de 16 bits, L y R en una palabra de RDRAM)
 * se copia a un wavebuf libre en memoria lineal. Sin wavebuf libre se descarta. */
enum { AUDIO_BUFS = 24, AUDIO_BUF_BYTES = 8192, AUDIO_CUSHION_FRAMES = 12 };
static ndspWaveBuf wavebufs[AUDIO_BUFS];
static int16_t *wave_mem;
static bool audio_ok;
static uint32_t audio_rate, audio_dropped, audio_queued, last_ai_samples;
static void audio_init(void) {
    if (R_FAILED(ndspInit())) { logline("NDSP no disponible (falta /3ds/dspfirm.cdc): sin sonido\n"); return; }
    wave_mem = linearAlloc(AUDIO_BUFS * AUDIO_BUF_BYTES);
    if (!wave_mem) { ndspExit(); return; }
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    float mix[12] = {1.0f, 1.0f};
    ndspChnSetMix(0, mix);
    memset(wavebufs, 0, sizeof(wavebufs));
    for (unsigned i = 0; i < AUDIO_BUFS; i++) {
        wavebufs[i].data_vaddr = (uint8_t *)wave_mem + i * AUDIO_BUF_BYTES;
        wavebufs[i].status = NDSP_WBUF_DONE;
    }
    audio_ok = true;
    logline("Sonido: NDSP listo\n");
}
static uint32_t ndsp_queued(void);

/* GB Tower nativo (ps2_gbnative): su audio va al canal 1 de NDSP, en buffers
 * de 1024 muestras estéreo a 32768 Hz; se generan cuadros de Game Boy mientras
 * haya menos de GBN_QUEUE buffers en cola (el ritmo lo marca el audio). */
enum { GBN_BUFS = 8, GBN_BUF_SAMPLES = 1024, GBN_QUEUE = 4 };
static ndspWaveBuf gbn_bufs[GBN_BUFS];
static int16_t *gbn_mem;
static bool gbn_audio_init(void) {
    if (!audio_ok) return false;
    if (!gbn_mem) gbn_mem = linearAlloc(GBN_BUFS * GBN_BUF_SAMPLES * 4);
    if (!gbn_mem) return false;
    ndspChnReset(1);
    ndspChnSetInterp(1, NDSP_INTERP_LINEAR);
    ndspChnSetFormat(1, NDSP_FORMAT_STEREO_PCM16);
    ndspChnSetRate(1, (float)GBN_AUDIO_RATE);
    float mix[12] = {1.0f, 1.0f};
    ndspChnSetMix(1, mix);
    memset(gbn_bufs, 0, sizeof(gbn_bufs));
    for (unsigned i = 0; i < GBN_BUFS; i++) {
        gbn_bufs[i].data_vaddr = (uint8_t *)gbn_mem + i * GBN_BUF_SAMPLES * 4;
        gbn_bufs[i].status = NDSP_WBUF_DONE;
    }
    return true;
}
static unsigned gbn_queued(void) {
    unsigned n = 0;
    for (unsigned i = 0; i < GBN_BUFS; i++)
        if (gbn_bufs[i].status == NDSP_WBUF_QUEUED || gbn_bufs[i].status == NDSP_WBUF_PLAYING) n++;
    return n;
}
/* Buffers de silencio hasta tener `upto` en cola (tras una pausa). */
static bool gbn_resync;
static void gbn_audio_silence(unsigned upto) {
    for (unsigned i = 0; i < GBN_BUFS && gbn_queued() < upto; i++) {
        ndspWaveBuf *wb = &gbn_bufs[i];
        if (wb->status != NDSP_WBUF_DONE && wb->status != NDSP_WBUF_FREE) continue;
        memset((void *)wb->data_vaddr, 0, GBN_BUF_SAMPLES * 4);
        wb->nsamples = GBN_BUF_SAMPLES;
        DSP_FlushDataCache(wb->data_vaddr, GBN_BUF_SAMPLES * 4);
        ndspChnWaveBufAdd(1, wb);
    }
}
/* Pasa a NDSP los buffers completos que haya en el audio del núcleo. */
static void gbn_audio_push(void) {
    while (ps2_gbn_audio_pending() >= GBN_BUF_SAMPLES) {
        ndspWaveBuf *wb = NULL;
        for (unsigned i = 0; i < GBN_BUFS && !wb; i++)
            if (gbn_bufs[i].status == NDSP_WBUF_DONE || gbn_bufs[i].status == NDSP_WBUF_FREE) wb = &gbn_bufs[i];
        if (!wb) return;
        int16_t *out = (int16_t *)wb->data_vaddr;
        wb->nsamples = ps2_gbn_audio(out, GBN_BUF_SAMPLES);
        DSP_FlushDataCache(out, wb->nsamples * 4);
        ndspChnWaveBufAdd(1, wb);
    }
}
/* Control de velocidad de NDSP (desactivado: al cambiar el ritmo buffer a
 * buffer la música sonaba distorsionada en las transiciones; queda el colchón
 * de 12 cuadros). Si la cola bajaba del 75 % del colchón, reproducía hasta un 8 %
 * más lento. */
static float audio_speed = 1.0f;
static uint32_t audio_slow_buffers;   /* buffers entregados a menos de 1 (registro) */
static __attribute__((unused)) void audio_pace(void) {
    /* Por debajo del 75 % del colchón: en juego normal la cola ronda el colchón
     * (ai_length) y el tono no cambia. */
    const uint32_t target = audio_rate * AUDIO_CUSHION_FRAMES / 60 * 3 / 4, q = ndsp_queued();
    float speed = 1.0f;
    if (target && q < target) speed = 1.0f - 0.08f * (float)(target - q) / (float)target;
    if (speed < 0.92f) speed = 0.92f;
    if (speed < 1.0f) audio_slow_buffers++;
    if (speed != audio_speed && (speed == 1.0f || speed - audio_speed > 0.005f || audio_speed - speed > 0.005f)) {
        audio_speed = speed;
        ndspChnSetRate(0, (float)audio_rate * speed);
    }
}
static uint64_t tk_audio_wait;   /* el hilo del juego esperando a la tarea de audio en curso (on_audio) */
static void on_audio(uint8_t *ram, uint32_t address, uint32_t bytes, uint32_t frequency, void *user) {
    (void)user;
    if (!audio_ok) return;
    const uint64_t aw0 = svcGetSystemTick();
    audio_wait();   /* el PCM puede ser de la tarea de audio en curso */
    tk_audio_wait += svcGetSystemTick() - aw0;
    if (frequency != audio_rate) { audio_rate = frequency; audio_speed = 1.0f; ndspChnSetRate(0, (float)frequency); }
    if (bytes > AUDIO_BUF_BYTES) bytes = AUDIO_BUF_BYTES;
    ndspWaveBuf *wb = NULL;
    for (unsigned i = 0; i < AUDIO_BUFS && !wb; i++)
        if (wavebufs[i].status == NDSP_WBUF_DONE || wavebufs[i].status == NDSP_WBUF_FREE) wb = &wavebufs[i];
    if (!wb) { audio_dropped++; return; }
    int16_t *out = (int16_t *)wb->data_vaddr;
    for (uint32_t o = 0; o < bytes; o += 4) {
        uint32_t w = *(uint32_t *)(ram + ((address + o) & 0x7ffffcu));
        out[o / 2] = (int16_t)(w >> 16);
        out[o / 2 + 1] = (int16_t)w;
    }
    wb->nsamples = bytes / 4;
    last_ai_samples = wb->nsamples;
    DSP_FlushDataCache(out, bytes);
    ndspChnWaveBufAdd(0, wb);
    audio_queued++;
}
/* osAiGetLength: lo que NDSP aún no ha reproducido, menos un colchón de unos 12
 * cuadros contra los tirones del ritmo, y como mucho un buffer (como el AI_LEN
 * del N64). Con 0 fijo el juego generaba 496 muestras por retrace en vez de
 * 480,6 y la cola de NDSP se llenaba: un buffer descartado (un chasquido) cada
 * medio segundo. Así el juego genera lo que la 3DS consume. */
static uint32_t ndsp_queued(void) {   /* muestras en NDSP aún sin reproducir */
    if (!audio_ok) return 0;
    uint32_t queued = 0;
    for (unsigned i = 0; i < AUDIO_BUFS; i++)
        if (wavebufs[i].status == NDSP_WBUF_QUEUED || wavebufs[i].status == NDSP_WBUF_PLAYING) queued += wavebufs[i].nsamples;
    const uint32_t pos = ndspChnIsPlaying(0) ? ndspChnGetSamplePos(0) : 0;
    return queued > pos ? queued - pos : 0;
}
static uint32_t ai_length(void *user) {
    (void)user;
    if (!audio_ok || !audio_rate) return 0;
    const uint32_t queued = ndsp_queued();
    const uint32_t cushion = audio_rate * AUDIO_CUSHION_FRAMES / 60;   /* ~200 ms: una transición (300 JPEG, módulos) se retrasa unos 150 ms */
    if (queued <= cushion) return 0;
    uint32_t left = queued - cushion;
    if (left > last_ai_samples) left = last_ai_samples;
    return left * 4;
}
static uint64_t ticks(void) { return svcGetSystemTick(); }

/* Escrituras de registros en la SD desde el hilo del juego (diagnóstico). */
static uint64_t log_ticks, log_max_ticks;
static void log_account(uint64_t t0) {
    uint64_t t = svcGetSystemTick() - t0; log_ticks += t; if (t > log_max_ticks) log_max_ticks = t;
}
static uint64_t platform_ticks(void) { return svcGetSystemTick(); }
/* Registros sin esperas: el hilo del juego da formato en la pila y copia la
 * línea a un búfer de memoria bajo un cerrojo que solo cubre la copia. El hilo
 * de registros intercambia los búferes cada medio segundo y escribe fuera del
 * cerrojo, así una escritura lenta a la SD nunca retiene al juego (con FILE
 * compartido, vfprintf esperaba al fflush del otro hilo: 70-130 ms). */
typedef struct {
    FILE *f;
    LightLock lock;        /* cubre buf[fill] y len */
    LightLock io;          /* un solo escritor a la SD a la vez */
    char buf[2][65536];
    size_t len;
    int fill;
    unsigned dropped;      /* líneas perdidas con el búfer lleno */
} LogQueue;
static LogQueue log_q, input_q, gfx_q, sync_q;
static void log_queue_open(LogQueue *q, const char *path) {
    LightLock_Init(&q->lock); LightLock_Init(&q->io);
    q->f = fopen(path, "w");
}
/* DEBUG LOG (ajustes del port, debuglog= en transferpak.cfg): sin él,
 * full-diagnostic.log solo lleva el arranque, los avisos, los fallos y el
 * cierre; con él, además las estadísticas de cada medio segundo, gfx.log e
 * input.log. gfx.log e input.log se abren la primera vez que se activa. */
static volatile bool log_verbose;
#define logv(...) do { if (log_verbose) logline(__VA_ARGS__); } while (0)
static void log_verbose_set(bool on) {
    if (on && !gfx_q.f) log_queue_open(&gfx_q, LOGDIR "gfx.log");
    if (on && !input_q.f) log_queue_open(&input_q, LOGDIR "input.log");
    __sync_synchronize();
    log_verbose = on;
}
bool ps2_gfx_log_on(void) { return log_verbose; }
/* Antes de abrir los registros: el ajuste guardado (el menú lo lee después). */
static bool cfg_debug_log(void) {
    FILE *f = fopen(DIR "transferpak.cfg", "r");
    if (!f) return false;
    char line[160]; int v = 0; bool on = false;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "debuglog=%d", &v) == 1) on = v != 0;
    fclose(f);
    return on;
}
static void log_queue_put(LogQueue *q, const char *text, size_t n) {
    if (!q->f) return;
    LightLock_Lock(&q->lock);
    if (q->len + n <= sizeof(q->buf[0])) { memcpy(q->buf[q->fill] + q->len, text, n); q->len += n; }
    else q->dropped++;
    LightLock_Unlock(&q->lock);
}
static void log_queue_drain(LogQueue *q) {
    if (!q->f) return;
    LightLock_Lock(&q->io);
    LightLock_Lock(&q->lock);
    int take = q->fill; size_t n = q->len; unsigned dropped = q->dropped;
    q->fill ^= 1; q->len = 0; q->dropped = 0;
    LightLock_Unlock(&q->lock);
    if (n) fwrite(q->buf[take], 1, n, q->f);
    if (dropped) fprintf(q->f, "(registros: %u lineas perdidas con el bufer lleno)\n", dropped);
    if (n || dropped) fflush(q->f);
    LightLock_Unlock(&q->io);
}
static void log_queue_close(LogQueue *q) {
    log_queue_drain(q);
    if (q->f) { fclose(q->f); q->f = NULL; }
}
static void logline(const char *fmt, ...) {
    if (!log_q.f) return;
    uint64_t t0 = svcGetSystemTick();
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n > 0) log_queue_put(&log_q, line, (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1);
    log_account(t0);
}
static Thread log_thread;
static volatile bool log_quit;
/* Lecturas lentas de la ROM (130-155 ms en vez de 5): ¿coinciden con una
 * escritura a la SD de otro hilo del port? Cada escritor anota cuándo empezó
 * y acabó la última; una lectura de más de 30 ms se anota siempre (son
 * pocas), con cuánto se solapó con cada uno. */
typedef struct { volatile uint64_t start, end; } SdWriter;
static SdWriter sd_log_w, sd_saves_w;
static void sd_begin(SdWriter *w) { w->start = svcGetSystemTick(); }
static void sd_end(SdWriter *w) { w->end = svcGetSystemTick(); }
static double sd_overlap_ms(const SdWriter *w, uint64_t a, uint64_t b) {
    const uint64_t s = w->start; uint64_t e = w->end;
    if (!s) return 0;
    if (e < s) e = b;   /* aún escribiendo */
    if (s >= b || e <= a) return 0;
    return (double)((e < b ? e : b) - (s > a ? s : a)) / (SYSCLOCK_ARM11 / 1000.0);
}
/* La última vez que el juego tuvo que leer la ROM de la SD (un bloque que no
 * estaba en la caché): el hilo de las partidas aplaza su guardado mientras
 * tanto, para no competir por la SD (saves_worker). */
static volatile uint64_t rom_miss_ms;
static void rom_on_miss(uint32_t offset, uint64_t ticks, unsigned handle) {
    rom_miss_ms = osGetTime();
    const double ms = (double)ticks / (SYSCLOCK_ARM11 / 1000.0);
    if (ms < 30.0) return;
    const uint64_t b = svcGetSystemTick(), a = b - ticks;
    logline("ROM: lectura lenta de %.0f ms en %07lX (lector %d) | a la vez: registros %.0f ms, partidas %.0f ms\n", ms,
            (unsigned long)offset, handle == UINT32_MAX ? -1 : (int)handle, sd_overlap_ms(&sd_log_w, a, b), sd_overlap_ms(&sd_saves_w, a, b));
}
/* Vaciado inmediato (bloqueos y cierre): escribe en la SD desde quien llama. */
static void log_flush_now(void) { log_queue_drain(&log_q); log_queue_drain(&input_q); log_queue_drain(&gfx_q); log_queue_drain(&sync_q); }
/* gfx.log (psr_log, hilo gráfico): antes un fflush por línea; cada escritura
 * ocupaba la SD y la lectura de ROM del juego esperaba hasta ~150 ms. */
void ps2_gfx_log_put(const char *text, size_t n) { if (log_verbose) log_queue_put(&gfx_q, text, n); }
/* Cargas de fragmentos y tareas del RSP (ps2full_diag_log): solo con DEBUG LOG. */
static void diag_log_verbose(const char *message) { if (log_verbose) logline("%s\n", message); }
/* Y aun cada medio segundo, una escritura a la SD mientras el juego lee la ROM
 * se cruzaba con sus lecturas: al lanzar una Poké Ball, con decenas de lecturas
 * y de líneas de registro seguidas, algunas tardaban 110-180 ms en vez de 5, en
 * bloques distintos cada partida. Se escribe cuando la ROM lleva 400 ms sin
 * fallos de caché (o cada 4 s, o con un búfer a medias). */
static const volatile uint32_t *log_rom_reads;
static void rom_learn_drain(void);
static void log_worker(void *unused) {
    (void)unused;
    uint32_t reads = 0;
    uint64_t last_read = 0, last_flush = osGetTime();
    while (!log_quit) {
        svcSleepThread(100000000ll);
        const uint64_t now = osGetTime();
        const uint32_t r = log_rom_reads ? *log_rom_reads : 0;
        if (r != reads) { reads = r; last_read = now; }
        const bool full = log_q.len > sizeof log_q.buf[0] / 2 || gfx_q.len > sizeof gfx_q.buf[0] / 2 ||
                          input_q.len > sizeof input_q.buf[0] / 2;
        if ((now - last_flush >= 500 && now - last_read >= 400) || now - last_flush >= 4000 || full) {
            sd_begin(&sd_log_w);
            log_flush_now();
#ifdef PS2_NATIVE_BATTLE
            { extern void ps2_native_battle_trace_flush(void); ps2_native_battle_trace_flush(); }
#endif
            rom_learn_drain();
            sd_end(&sd_log_w);
            last_flush = now;
        }
    }
}
static void log_start(void) {
    int core = gfx_core >= 0 ? gfx_core : 0;
    log_thread = threadCreate(log_worker, NULL, 16 * 1024, 0x3F, core, false);
}
/* Lectura anticipada de ROM en segundo plano. Al entrar y salir de los
 * minijuegos el juego leía de la SD bloques que nunca había pedido (ninguno
 * repetido: la caché de 44 MiB no expulsa nada en una partida), ~5,4 ms cada
 * uno y 10-35 seguidos: 50-230 ms parado en cada pantalla. Estos son los 258
 * que faltaron entrando en todos los minijuegos hasta las instrucciones
 * (registro del 30/10), y los 86 de un combate en FREE MODE. Un hilo de
 * prioridad mínima los lee con su propio
 * FILE mientras el juego está ocioso y los mete en la caché sin expulsar
 * nada; rom-precarga.txt añade más (desplazamientos en hexadecimal).
 * Y aprende: los bloques que el juego aún lee por primera vez (combates con
 * otros Pokémon, modos no probados) se anotan en rom-aprendidos.txt desde el
 * hilo de registros, y la partida siguiente también los lee por adelantado. */
typedef struct { uint32_t offset, blocks; } RomRange;
static const RomRange rom_ahead[] = {
    {0x00B0000,1}, {0x00D0000,3}, {0x0110000,3}, {0x0158000,2}, {0x0240000,16}, {0x02C8000,18}, {0x0448000,1}, {0x04E0000,1},
    {0x04F8000,1}, {0x0508000,2}, {0x0738000,1}, {0x0750000,2}, {0x0768000,1}, {0x0FA8000,2}, {0x0FF0000,2}, {0x1050000,5}, {0x1080000,1},
    {0x1228000,2}, {0x1260000,2}, {0x1278000,2}, {0x1298000,2}, {0x12D0000,4}, {0x12F8000,2}, {0x1310000,2}, {0x1328000,2},
    {0x1340000,3}, {0x13B0000,1}, {0x13E0000,1}, {0x13F8000,2}, {0x1418000,1}, {0x1428000,4}, {0x1460000,1}, {0x1470000,2},
    {0x1510000,1}, {0x1530000,1}, {0x1638000,1}, {0x18A0000,2}, {0x18C8000,1}, {0x18F0000,4}, {0x1918000,2}, {0x1930000,1},
    {0x1980000,1}, {0x19D8000,2}, {0x1A68000,2}, {0x1A80000,1}, {0x1AA8000,20}, {0x1B90000,1}, {0x1BB0000,1}, {0x1BC0000,2},
    {0x1BD8000,18}, {0x1C70000,2}, {0x1C88000,6}, {0x1CC0000,13}, {0x1D30000,1}, {0x1D88000,3}, {0x1E40000,1}, {0x1E50000,11},
    {0x1EC0000,1}, {0x1F00000,2}, {0x1F18000,3}, {0x1F60000,4}, {0x1FE0000,2}, {0x2000000,1}, {0x2068000,5}, {0x20B0000,13},
    {0x2120000,21}, {0x21D0000,6}, {0x2208000,2}, {0x2588000,1}, {0x2668000,3}, {0x27E8000,1},
    /* Un combate en FREE MODE (registro del 30/10): 86 bloques más. */
    {0x0128000,3}, {0x0418000,1}, {0x0518000,2}, {0x0538000,2}, {0x0558000,3}, {0x0580000,2}, {0x05D8000,6}, {0x0610000,1},
    {0x0620000,3}, {0x0660000,1}, {0x0680000,1}, {0x0718000,1}, {0x07E8000,1}, {0x0918000,1}, {0x0B68000,2}, {0x0BC0000,1},
    {0x0C28000,1}, {0x0C38000,2}, {0x0CE0000,3}, {0x0E50000,1}, {0x0FB8000,2}, {0x0FD0000,2}, {0x1030000,2}, {0x1290000,1},
    {0x12C8000,1}, {0x12F0000,1}, {0x1378000,4}, {0x1448000,1}, {0x1508000,1}, {0x1550000,1}, {0x1580000,1}, {0x16E8000,2},
    {0x1708000,1}, {0x17E8000,1}, {0x18D0000,1}, {0x19C0000,3}, {0x1B80000,1}, {0x1D80000,1}, {0x1DC8000,1}, {0x1FF0000,1},
    {0x2268000,1}, {0x22C8000,2}, {0x2398000,1}, {0x2590000,1}, {0x25A0000,3}, {0x25D8000,1}, {0x2600000,2}, {0x2630000,1},
    {0x2648000,1}, {0x26C8000,1}, {0x2728000,1}, {0x2760000,2}, {0x2790000,2},
};
static Ps2Rom *ahead_rom;
static Thread ahead_thread;
/* La ROM del idioma elegido en el menú (Game language) y sus bloques
 * aprendidos: el español, el francés, el alemán y el italiano son híbridas de port/tools/make_hybrid.py, con
 * algunos recursos en otro sitio. */
static const char *rom_file = DIR "baserom.z64", *rom_learned_file = CACHEDIR "rom-aprendidos.txt";
static int rom_language;
static void rom_choose(int language) {
    static const char *const files[PS2_LANG_COUNT] = {
        DIR "baserom.z64", DIR "baserom-es.z64", DIR "baserom-fr.z64", DIR "baserom-de.z64",
        DIR "baserom-it.z64" };
    static const char *const learned[PS2_LANG_COUNT] = {
        CACHEDIR "rom-aprendidos.txt", CACHEDIR "rom-aprendidos-es.txt", CACHEDIR "rom-aprendidos-fr.txt",
        CACHEDIR "rom-aprendidos-de.txt", CACHEDIR "rom-aprendidos-it.txt" };
    if (language < 0 || language >= PS2_LANG_COUNT) language = PS2_LANG_EN;
    rom_language = language;
    rom_file = files[language];
    rom_learned_file = learned[language];
}
/* Los bloques fijos, rom_ahead y rom-precarga.txt / rom-fijos.txt son
 * posiciones de la ROM USA. En las híbridas varios archivos de recursos están
 * en otro sitio (el 0 a -0xC000, el 1 a -0x19000...): su posición en la ROM
 * elegida sale de su tabla de 19 archivos (0x437620, la que copia
 * make_hybrid.py) y cada bloque USA dentro de un archivo pasa a su sitio. */
static const struct { uint32_t start, size; } rom_us_archives[19] = {
    {0x1718000, 0x1728D0}, {0x1898000, 0x4CB410}, {0x1D70000, 0xBDE80}, {0x1E40000, 0x29160},
    {0x258D000, 0xDB100}, {0x267D000, 0x16CE20}, {0x27ED000, 0x58AC80}, {0x2D7D000, 0x1254B30},
    {0x1E70000, 0x18BEE0}, {0x23A5000, 0}, {0x3FED000, 0}, {0x1708000, 0xFE90},
    {0x2000000, 0x222590}, {0x2230000, 0x2A820}, {0x3FD5000, 0x17850}, {0x2268000, 0x13CE20},
    {0x1638000, 0xC3090}, {0x266B000, 0x8670}, {0x2675000, 0x7120},
};
static uint32_t rom_archive_at[19];
static bool rom_archives_moved;
static void rom_archives_read(void) {
    uint8_t t[19 * 4];
    FILE *f = fopen(rom_file, "rb");
    bool ok = f && !fseek(f, 0x437620, SEEK_SET) && fread(t, 1, sizeof t, f) == sizeof t;
    if (f) fclose(f);
    rom_archives_moved = false;
    for (unsigned i = 0; i < 19; i++) {
        const uint32_t at = (uint32_t)t[4 * i] << 24 | (uint32_t)t[4 * i + 1] << 16 | (uint32_t)t[4 * i + 2] << 8 | t[4 * i + 3];
        rom_archive_at[i] = ok && at < 0x04000000u ? at : rom_us_archives[i].start;
        if (rom_archive_at[i] != rom_us_archives[i].start) rom_archives_moved = true;
    }
    if (rom_archives_moved) logline("ROM: archivos de recursos desplazados; bloques USA trasladados\n");
}
/* El bloque USA `off` en la ROM elegida: uno o dos bloques (si el
 * desplazamiento no es múltiplo de 32 KiB, sus datos ocupan dos). */
static unsigned rom_map(uint32_t off, uint32_t out[2]) {
    off &= ~32767u;
    if (rom_archives_moved)
        for (unsigned i = 0; i < 19; i++) {
            const uint32_t rel = off - rom_us_archives[i].start;
            if (rel >= rom_us_archives[i].size || rom_archive_at[i] == rom_us_archives[i].start) continue;
            const uint32_t to = rom_archive_at[i] + rel;
            out[0] = to & ~32767u;
            if (!(to & 32767u)) return 1;
            out[1] = out[0] + 32768u;
            return 2;
        }
    out[0] = off;
    return 1;
}
/* Bloques de 32 KiB ya en alguna lista (la de arriba y los dos archivos):
 * los aprendidos no los repiten. rom_planned_ready: la marca está completa. */
static uint8_t rom_planned[0x04000000u / 32768u / 8u];
static volatile bool rom_planned_ready;
static unsigned rom_learned_total;
enum { ROM_LEARNED_MAX = 512 };   /* ~16 MiB: lo que cabe sin expulsar nada */
static bool rom_plan(uint32_t off) {
    const uint32_t b = off / 32768u;
    if (b >= sizeof rom_planned * 8u || (rom_planned[b >> 3] >> (b & 7u) & 1u)) return false;
    rom_planned[b >> 3] |= (uint8_t)(1u << (b & 7u));
    return true;
}
/* map: posiciones USA (rom-precarga.txt); los aprendidos ya son de esta ROM. */
static unsigned rom_plan_file(const char *path, bool map) {
    FILE *pf = fopen(path, "r");
    unsigned n = 0; unsigned long off;
    if (!pf) return 0;
    while (fscanf(pf, "%lx", &off) == 1) {
        uint32_t to[2]; const unsigned k = map ? rom_map((uint32_t)off, to) : (to[0] = (uint32_t)off, 1u);
        for (unsigned j = 0; j < k; j++) rom_plan(to[j]);
        n++;
    }
    fclose(pf);
    return n;
}
/* Hilo de registros: los bloques nuevos de esta partida a rom-aprendidos.txt. */
static void rom_learn_drain(void) {
    if (!ahead_rom || !rom_planned_ready) return;
    uint16_t got[256];
    const unsigned n = ps2_rom_take_learned(ahead_rom, got, 256);
    FILE *f = NULL; unsigned added = 0;
    for (unsigned i = 0; i < n && rom_learned_total < ROM_LEARNED_MAX; i++) {
        if (!rom_plan((uint32_t)got[i] * 32768u)) continue;
        if (!f && !(f = fopen(rom_learned_file, "a"))) return;
        fprintf(f, "%07lX\n", (unsigned long)got[i] * 32768ul);
        added++; rom_learned_total++;
    }
    if (f) fclose(f);
    if (added) logline("Lectura anticipada de ROM: %u bloques aprendidos (%u en rom-aprendidos.txt)\n", added, rom_learned_total);
}
static volatile bool ahead_quit;
static LightLock rom_cache_lock;
static void rom_lock_fn(void *p) { LightLock_Lock((LightLock *)p); }
static void rom_unlock_fn(void *p) { LightLock_Unlock((LightLock *)p); }
static bool ahead_block(FILE *f, uint8_t *buf, uint32_t off, unsigned *read, unsigned *had) {
    if (ps2_rom_cached(ahead_rom, off)) { ++*had; return true; }
    if (fseek(f, (long)off, SEEK_SET) || fread(buf, 1, 32768, f) != 32768) return false;
    if (!ps2_rom_insert(ahead_rom, off, buf, 32)) return ps2_rom_cached(ahead_rom, off);   /* llena: parar */
    ++*read;
    return true;
}
static void ahead_worker(void *unused) {
    (void)unused;
    FILE *f = fopen(rom_file, "rb");
    uint8_t *buf = malloc(32768);
    if (!f || !buf) { if (f) fclose(f); free(buf); logline("Lectura anticipada de ROM: sin memoria o sin archivo\n"); return; }
    setvbuf(f, NULL, _IONBF, 0);
    uint32_t to[2];
    for (unsigned i = 0; i < sizeof rom_ahead / sizeof rom_ahead[0]; i++)
        for (uint32_t b = 0; b < rom_ahead[i].blocks; b++)
            for (unsigned j = 0, k = rom_map(rom_ahead[i].offset + b * 32768u, to); j < k; j++) rom_plan(to[j]);
    rom_plan_file(CACHEDIR "rom-precarga.txt", true);
    rom_learned_total = rom_plan_file(rom_learned_file, false);
    rom_planned_ready = true;
    const uint64_t t0 = svcGetSystemTick();
    unsigned read = 0, had = 0;
    bool ok = true;
    for (unsigned i = 0; ok && !ahead_quit && i < sizeof rom_ahead / sizeof rom_ahead[0]; i++)
        for (uint32_t b = 0; ok && !ahead_quit && b < rom_ahead[i].blocks; b++)
            for (unsigned j = 0, k = rom_map(rom_ahead[i].offset + b * 32768u, to); ok && j < k; j++)
                ok = ahead_block(f, buf, to[j], &read, &had);
    const char *const lists[] = { CACHEDIR "rom-precarga.txt", rom_learned_file };
    for (unsigned l = 0; ok && l < 2; l++) {
        FILE *pf = fopen(lists[l], "r");
        if (!pf) continue;
        unsigned long off;
        while (ok && !ahead_quit && fscanf(pf, "%lx", &off) == 1) {
            const unsigned k = l == 0 ? rom_map((uint32_t)off, to) : (to[0] = (uint32_t)off & ~32767u, 1u);
            for (unsigned j = 0; ok && j < k; j++) ok = ahead_block(f, buf, to[j], &read, &had);
        }
        fclose(pf);
    }
    logline("Lectura anticipada de ROM: %u bloques leidos, %u ya estaban, en %.0f ms%s\n", read, had,
            (svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000.0), ok ? "" : " (cache llena o error de lectura)");
    fclose(f); free(buf);
}
/* Partidas (FlashRAM y Transfer Pak) guardadas en otro hilo: una escritura de la
 * partida de VC (copias en la SD, .bak, archivo del título y verificación)
 * retenía el juego ~1 s, p. ej. con el primer Pokémon de la intro. El cerrojo
 * solo cubre copiar el estado; las escrituras van sobre la copia. */
static LightLock saves_mutex;
static Thread saves_thread;
static volatile bool saves_quit;
static void saves_lock(bool lock) { if (lock) LightLock_Lock(&saves_mutex); else LightLock_Unlock(&saves_mutex); }
/* El menú del Transfer Pak conecta y retira cartuchos con el juego en pausa:
 * mientras, ningún guardado a medias de este hilo (saves_hold). */
static LightLock saves_io;
static void saves_hold(bool hold) { if (hold) LightLock_Lock(&saves_io); else LightLock_Unlock(&saves_io); }
/* Un guardado hace ~8 operaciones en la SD (copia y .bak, .pending, la VC y
 * su verificación) y, si el juego lee la ROM a la vez, esa lectura espera
 * hasta ~200 ms (un tirón al cargar). Con una lectura de la ROM en el último
 * medio segundo, el guardado espera, como mucho SAVE_DEFER_MAX_MS. */
enum { SAVE_QUIET_MS = 500, SAVE_DEFER_MAX_MS = 5000 };
static void saves_worker(void *unused) {
    (void)unused;
    uint64_t deferred_since = 0;
    while (!saves_quit) {
        svcSleepThread(200000000ll);
        const uint64_t now = osGetTime();
        if (now - rom_miss_ms < SAVE_QUIET_MS && (!deferred_since || now - deferred_since < SAVE_DEFER_MAX_MS)) {
            if (!deferred_since) deferred_since = now;
            continue;
        }
        deferred_since = 0;
        /* El cerrojo solo cubre la copia del estado (ps2_flash/tpak_lock_hook). */
        LightLock_Lock(&saves_io);
        if (!saves_quit && !ps2full_status()->stage) { sd_begin(&sd_saves_w); ps2_saves_flush(osGetTime(), false); sd_end(&sd_saves_w); }
        LightLock_Unlock(&saves_io);
    }
}
static void saves_start(void) {
    LightLock_Init(&saves_mutex);
    LightLock_Init(&saves_io);
    int core = gfx_core >= 0 ? gfx_core : 0;
    saves_thread = threadCreate(saves_worker, NULL, 32 * 1024, 0x3E, core, false);
    if (saves_thread) { ps2full_saves_lock = saves_lock; ps2_flash_lock_hook = saves_lock; ps2_tpak_lock_hook = saves_lock; ps2_menu_saves_hold = saves_hold; ps2_saves_writing = ps2_menu_saving; }
}
static void saves_stop(void) {
    if (!saves_thread) return;
    saves_quit = true; threadJoin(saves_thread, U64_MAX); threadFree(saves_thread); saves_thread = NULL;
 ps2_menu_saves_hold = NULL;
}
static uint32_t skipped_tasks;   /* tareas gráficas saltadas para recuperar el ritmo (skip_task) */
#ifdef PS2_GAME_PROF
/* Muestreo del hilo del juego: PS2_PROF_FN (recomp.h) deja en ps2_prof_pc la
 * función recompilada en curso; este hilo, en el núcleo 1, la lee cada ~100 us
 * y cada ~10 s anota las 25 más vistas (un 1 % ~ 1 % del hilo del juego). */
volatile uint32_t ps2_prof_pc;
static Thread prof_thread;
static volatile bool prof_quit;
enum { PROF_SLOTS = 4096 };
typedef struct { uint32_t pc, n; } ProfSlot;
static ProfSlot prof_table[PROF_SLOTS];
static int prof_cmp(const void *x, const void *y) {
    const uint32_t a = ((const uint32_t *)x)[1], b = ((const uint32_t *)y)[1];
    return a < b ? 1 : a > b ? -1 : 0;
}
/* Además, cada medio segundo: si el bucle fue más lento que el tiempo real
 * (menos de 25 retraces), las funciones de ese medio segundo ("perfil lento"):
 * los fundidos a negro al entrar y salir de los minijuegos, que en el perfil
 * de 10 s se diluyen. */
static ProfSlot prof_short[PROF_SLOTS];
static void prof_count(ProfSlot *t, uint32_t pc) {
    unsigned h = (pc * 2654435761u) >> 20;
    for (unsigned probe = 0; probe < PROF_SLOTS; probe++, h = (h + 1) & (PROF_SLOTS - 1)) {
        if (t[h].pc == pc && t[h].n) { t[h].n++; break; }
        if (!t[h].n) { t[h].pc = pc; t[h].n = 1; break; }
    }
}
static void prof_report_table(ProfSlot *t, const char *title, unsigned samples, uint64_t ms) {
    static uint32_t rows[PROF_SLOTS][2]; unsigned n = 0;
    for (unsigned i = 0; i < PROF_SLOTS; i++) if (t[i].n) { rows[n][0] = t[i].pc; rows[n][1] = t[i].n; n++; }
    qsort(rows, n, sizeof rows[0], prof_cmp);
    const unsigned ntop = n < 25 ? n : 25;
    char line[1000]; int len = snprintf(line, sizeof line, "%s (%u muestras, %.1f s, retrace %u):", title, samples, ms / 1000.0, ps2full_status()->retraces);
    for (unsigned k = 0; k < ntop && len > 0 && (size_t)len < sizeof line; k++)
    {
#ifdef PS2_NATIVE_BATTLE
        extern const char *ps2_native_profile_name(uint32_t pc);
        const char *name = ps2_native_profile_name(rows[k][0]);
#else
        const char *name = NULL;
#endif
        if (name) len += snprintf(line + len, sizeof line - len, " C:%s %.1f%%", name, 100.0 * rows[k][1] / samples);
        else len += snprintf(line + len, sizeof line - len, " %08lX %.1f%%", (unsigned long)rows[k][0], 100.0 * rows[k][1] / samples);
    }
    logline("%s\n", line);
    memset(t, 0, sizeof prof_table);
}
static void prof_report(unsigned samples, uint64_t ms) { prof_report_table(prof_table, "perfil juego", samples, ms); }
/* Con cada perfil de caída: en qué colas esperaron los hilos del juego en esa
 * media ventana (ps2full_wait_take), las 8 más largas en tiempo real. Si el
 * juego genera menos cuadros sin estar ocupado, aquí se ve qué evento le llega
 * tarde (VI, fin de tarea DP, SI, la cola de un hilo de carga...). */
static int wait_cmp(const void *x, const void *y) {
    const Ps2WaitStat *a = x, *b = y;
    return a->ticks < b->ticks ? 1 : a->ticks > b->ticks ? -1 : 0;
}
static void wait_report(Ps2WaitStat *w, unsigned n, uint32_t frames) {
    qsort(w, n, sizeof *w, wait_cmp);
    char line[1600];
    int len = snprintf(line, sizeof line, "  esperas del juego (%u tareas graficas):", (unsigned)frames);
    const double ms = SYSCLOCK_ARM11 / 1000.0;
    for (unsigned i = 0, shown = 0; i < n && shown < 10 && len > 0 && (size_t)len < sizeof line; i++) {
        /* Hilos dormidos para siempre (más de 5 s en la misma espera): no dicen nada. */
        if (w[i].waiting && w[i].vcount > 300ull * PS2_COUNT_PER_RETRACE) continue;
        shown++;
        const char *name = ps2full_queue_name(w[i].mq);
        char q[24];
        if (name) snprintf(q, sizeof q, "%s", name); else snprintf(q, sizeof q, "%08lX", (unsigned long)w[i].mq);
        char by[24];
        const uint32_t k = w[i].waker;
        if (w[i].waiting) by[0] = 0;
        else if (k >= 0x80000000u) snprintf(by, sizeof by, " por %08lX", (unsigned long)k);
        else if (k == PS2_WAKE_RETRACE) snprintf(by, sizeof by, " por retrace");
        else if (k == PS2_WAKE_TIMER) snprintf(by, sizeof by, " por temporizador");
        else if (k == PS2_WAKE_DMA) snprintf(by, sizeof by, " por DMA");
        else if (k == PS2_WAKE_FLASH) snprintf(by, sizeof by, " por Flash");
        else if (k == (PS2_WAKE_EVENT | PS2_BUSY_GFX)) snprintf(by, sizeof by, " por fin grafico");
        else if (k == (PS2_WAKE_EVENT | PS2_BUSY_AUDIO)) snprintf(by, sizeof by, " por fin audio");
        else if (k & PS2_WAKE_EVENT) snprintf(by, sizeof by, " por evento");
        else snprintf(by, sizeof by, " por ?");
        len += snprintf(line + len, sizeof line - len, " | hilo %08lX p%ld %s %s x%lu %.1f ms %.1f retr%s%s",
                        (unsigned long)w[i].entry, (long)w[i].pri, w[i].sending ? "envia a" : "recibe de", q, (unsigned long)w[i].n,
                        w[i].ticks / ms, (double)w[i].vcount / PS2_COUNT_PER_RETRACE, w[i].waiting ? " (sigue)" : "", by);
    }
    logline("%s\n", line);
}
/* Línea de estado por hilo en las caídas: cada muestra (0,1 ms) anota el estado
 * de cada hilo del juego (corriendo, listo, esperando y en qué cola, parado) y,
 * del que corre, la dirección que marca el perfil. Para ver qué hace un hilo
 * cuando otro le espera sin que la CPU esté ocupada. */
enum { TS_THREADS = 16, TS_MQS = 4, TS_PCS = 4 };
typedef struct {
    uint32_t entry; int32_t pri; uint32_t st[5];
    struct { uint32_t mq, n; } mq[TS_MQS];
    struct { uint32_t pc, n; } pc[TS_PCS];
} ThreadSample;
static ThreadSample tsamp[TS_THREADS];
static uint32_t tsamp_total, tsamp_none;
static void thread_sample(uint32_t prof_pc) {
    Ps2ThreadState st[32]; uint32_t running;
    const unsigned n = ps2full_threads(st, 32, &running);
    tsamp_total++;
    if (!running) tsamp_none++;
    for (unsigned i = 0; i < n; i++) {
        ThreadSample *t = NULL;
        for (unsigned k = 0; k < TS_THREADS && !t; k++) if (tsamp[k].entry == st[i].entry) t = &tsamp[k];
        for (unsigned k = 0; k < TS_THREADS && !t; k++) if (!tsamp[k].entry) { t = &tsamp[k]; t->entry = st[i].entry; t->pri = st[i].pri; }
        if (!t) continue;
        const unsigned s = st[i].state < 5 ? st[i].state : 0;
        t->st[s]++;
        if (s == 4) {
            unsigned k = 0, least = 0;
            for (; k < TS_MQS && t->mq[k].n && t->mq[k].mq != st[i].mq; k++) if (t->mq[k].n < t->mq[least].n) least = k;
            if (k == TS_MQS) { k = least; t->mq[k].mq = st[i].mq; t->mq[k].n = 0; }
            if (!t->mq[k].n) t->mq[k].mq = st[i].mq;
            t->mq[k].n++;
        }
        if (s == 3 && st[i].entry == running) {
            unsigned k = 0, least = 0;
            for (; k < TS_PCS && t->pc[k].n && t->pc[k].pc != prof_pc; k++) if (t->pc[k].n < t->pc[least].n) least = k;
            if (k == TS_PCS) { k = least; t->pc[k].pc = prof_pc; t->pc[k].n = 0; }
            if (!t->pc[k].n) t->pc[k].pc = prof_pc;
            t->pc[k].n++;
        }
    }
}
static void thread_report(void) {
    if (!tsamp_total) return;
    char line[1600];
    int len = snprintf(line, sizeof line, "  estado de hilos (%lu muestras, ninguno corriendo %.0f%%):", (unsigned long)tsamp_total, 100.0 * tsamp_none / tsamp_total);
    for (unsigned i = 0; i < TS_THREADS && tsamp[i].entry && len > 0 && (size_t)len < sizeof line; i++) {
        const ThreadSample *t = &tsamp[i];
        /* Solo los que hicieron algo: corren, están listos o parados en la ventana. */
        if (!t->st[1] && !t->st[2] && !t->st[3] && t->st[4] == tsamp_total && t->mq[0].n == tsamp_total) continue;
        const double k = 100.0 / tsamp_total;
        len += snprintf(line + len, sizeof line - len, " | %08lX p%ld: corre %.0f%% listo %.0f%% parado %.0f%% espera %.0f%%",
                        (unsigned long)t->entry, (long)t->pri, t->st[3] * k, t->st[2] * k, t->st[1] * k, t->st[4] * k);
        for (unsigned m = 0; m < TS_MQS && t->mq[m].n && len > 0 && (size_t)len < sizeof line; m++) {
            const char *name = ps2full_queue_name(t->mq[m].mq);
            if (name) len += snprintf(line + len, sizeof line - len, " %s:%.0f%%", name, t->mq[m].n * k);
            else len += snprintf(line + len, sizeof line - len, " %08lX:%.0f%%", (unsigned long)t->mq[m].mq, t->mq[m].n * k);
        }
        for (unsigned m = 0; m < TS_PCS && t->pc[m].n && len > 0 && (size_t)len < sizeof line; m++)
            len += snprintf(line + len, sizeof line - len, " pc %08lX:%.0f%%", (unsigned long)t->pc[m].pc, t->pc[m].n * k);
    }
    logline("%s\n", line);
}
static void thread_reset(void) { memset(tsamp, 0, sizeof tsamp); tsamp_total = tsamp_none = 0; }
/* Reinicio de audio del juego al cambiar de música (func_80011B78, llamado por
 * el gestor de audio func_80017B00 una vez por cuadro de audio): estado en el
 * byte 0x8011F2E4 (5..1, 0 sin reinicio), cuadros que quedan en 0x8011F2E8 y
 * actualizaciones por cuadro en 0x8011EA6C. Cada cambio se anota con el
 * retrace y las tareas de audio y gráficas: para saber si dura en el port lo
 * que el juego pide y cuándo empieza respecto a la transición. */
static void audio_reset_watch(void) {
    static uint8_t last_state = 0xFF; static uint32_t last_left = 0xFFFFFFFFu, logs;
    static uint32_t start_retrace, start_audio;
    const uint8_t *r = ps2full_ram();
    if (!r || logs >= 400) return;
    const uint8_t state = r[(0x0011F2E4u) ^ 3u];
    uint32_t left; memcpy(&left, r + 0x0011F2E8u, 4);
    const uint16_t upf = (uint16_t)(r[(0x0011EA6Cu) ^ 2u] | (r[(0x0011EA6Du) ^ 2u] << 8));
    if (state == last_state && (state == 0 || left == last_left)) return;
    const Ps2Status *st = ps2full_status();
    if (last_state == 0 || last_state == 0xFF) { start_retrace = st->retraces; start_audio = st->audio_tasks; }
    logline("reinicio de audio: estado %u cuadros %lu (act/cuadro %u) en el retrace %u (+%u), tareas de audio +%u, graficas %u\n",
            (unsigned)state, (unsigned long)left, (unsigned)upf, (unsigned)st->retraces, (unsigned)(st->retraces - start_retrace),
            (unsigned)(st->audio_tasks - start_audio), (unsigned)st->gfx_tasks);
    logs++;
    last_state = state; last_left = left;
}
/* Voces del sintetizador del juego por retrace (como las cuenta func_800193B8:
 * activadas, bit 31 de +0xD0, y con estado +0x60 distinto de cero; 0x8011BE90
 * +0x2C28 cuántas, +0x3468 dónde, 0x100 bytes cada una). El hilo de carga
 * espera a que lleguen a cero antes de seguir (bucle en 0x80035534): en cada
 * caída se vuelcan los últimos 40 retraces, para ver si se apagan en pocos
 * cuadros o alguna se queda colgada. */
enum { VOICE_RING = 64, VOICE_NOTES = 8 };
typedef struct { uint32_t retrace; uint8_t count, n; struct { uint8_t idx, state; uint32_t w68, w6c; } note[VOICE_NOTES]; } VoiceSample;
static VoiceSample voice_ring[VOICE_RING];
static uint32_t voice_last_retrace = 0xFFFFFFFFu;
static uint32_t ram_word(const uint8_t *r, uint32_t a) { uint32_t v; memcpy(&v, r + (a & 0x7ffffcu), 4); return v; }
static void voice_watch(void) {
    const uint8_t *r = ps2full_ram();
    if (!r) return;
    const uint32_t retrace = ps2full_status()->retraces;
    if (retrace == voice_last_retrace) return;
    voice_last_retrace = retrace;
    const uint32_t n = ram_word(r, 0x8011EAB8u), notes = ram_word(r, 0x8011F2F8u);
    VoiceSample *v = &voice_ring[retrace % VOICE_RING];
    v->retrace = retrace; v->count = 0; v->n = 0;
    if (n > 64u || (notes & 0x1fffffffu) >= 0x800000u - 64u * 0x100u) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t p = notes + i * 0x100u;
        const uint8_t state = r[((p + 0x60u) & 0x7fffffu) ^ 3u];
        if (!(ram_word(r, p + 0xD0u) >> 31) || !(state & 15u)) continue;
        v->count++;
        if (v->n < VOICE_NOTES) { v->note[v->n].idx = (uint8_t)i; v->note[v->n].state = state; v->note[v->n].w68 = ram_word(r, p + 0x68u); v->note[v->n].w6c = ram_word(r, p + 0x6Cu); v->n++; }
    }
}
static void voice_report(void) {
    const uint32_t now = voice_last_retrace;
    char line[1400];
    int len = snprintf(line, sizeof line, "  voces por retrace:");
    for (uint32_t k = 40; k > 0 && len > 0 && (size_t)len < sizeof line; k--) {
        const VoiceSample *v = &voice_ring[(now - k + 1) % VOICE_RING];
        if (v->retrace != now - k + 1) continue;
        len += snprintf(line + len, sizeof line - len, " %u", (unsigned)v->count);
    }
    logline("%s\n", line);
    /* Detalle de tres momentos: el más antiguo, el de en medio y el último. */
    static const uint32_t ago[3] = {39, 20, 0};
    for (unsigned j = 0; j < 3; j++) {
        const VoiceSample *v = &voice_ring[(now - ago[j]) % VOICE_RING];
        if (v->retrace != now - ago[j]) continue;
        len = snprintf(line, sizeof line, "  voces en el retrace %u (%u):", (unsigned)v->retrace, (unsigned)v->count);
        for (unsigned i = 0; i < v->n && len > 0 && (size_t)len < sizeof line; i++)
            len += snprintf(line + len, sizeof line - len, " | %u: %02X %08lX %08lX", (unsigned)v->note[i].idx, (unsigned)v->note[i].state,
                            (unsigned long)v->note[i].w68, (unsigned long)v->note[i].w6c);
        logline("%s\n", line);
    }
}
static void prof_worker(void *unused) {
    (void)unused;
    unsigned samples = 0; uint64_t start = osGetTime();
    unsigned short_samples = 0, slow_reports = 0; uint64_t short_start = start;
    uint32_t short_retraces = ps2full_status()->retraces;
    /* Also a drop in the game's own frame rate at full VI pace: a battle at 30
     * frames/s (>= 14 graphics tasks the half second before) falling under 14
     * (a Pokemon fainting into its ball, a shiny sending out: 2-3 frames lost
     * per half second). Menus that always run slower do not
     * count. */
    uint32_t short_tasks = ps2full_status()->gfx_tasks, prev_tasks = 0;
    while (!prof_quit) {
        svcSleepThread(100000);
        const uint32_t pc = ps2_prof_pc;
        prof_count(prof_table, pc);
        prof_count(prof_short, pc); ++short_samples;
        thread_sample(pc);
        audio_reset_watch();
        voice_watch();
        if (osGetTime() - short_start >= 500u) {
            const uint32_t retraces = ps2full_status()->retraces, tasks = ps2full_status()->gfx_tasks;
            const uint32_t frames = tasks - short_tasks;
            const bool vi_slow = retraces - short_retraces < 25u && retraces != short_retraces;
            /* O el port saltando cuadros: el juego entrega los suyos pero el
             * bucle va con retraso (salida de un shiny: 4-6 saltados). */
            static uint32_t short_skipped;
            const uint32_t skipped_now = skipped_tasks - short_skipped; short_skipped = skipped_tasks;
            const bool game_drop = (prev_tasks >= 14u && frames < 14u && frames > 0u) || skipped_now >= 2u;
            static Ps2WaitStat waits[64];
            const unsigned nwaits = ps2full_wait_take(waits, 64);
            static Ps2ClockStat clocks[16];
            const unsigned nclocks = ps2full_clock_take(clocks, 16);
            static Ps2LoopStat loops[32];
            const unsigned nloops = ps2full_loop_take(loops, 32);
            if ((vi_slow || game_drop) && slow_reports < 80u) {
                ++slow_reports;
                prof_report_table(prof_short, vi_slow ? "perfil lento" : "perfil caida", short_samples, osGetTime() - short_start);
                wait_report(waits, nwaits, frames);
                thread_report();
                voice_report();
                {   /* Lecturas del reloj: un bucle de espera por tiempo sale con miles. */
                    char line[600]; int len = snprintf(line, sizeof line, "  lecturas del reloj:");
                    for (unsigned i = 0; i < nclocks && len > 0 && (size_t)len < sizeof line; i++)
                        len += snprintf(line + len, sizeof line - len, " | ra %08lX hilo %08lX x%lu", (unsigned long)clocks[i].ra,
                                        (unsigned long)clocks[i].entry, (unsigned long)clocks[i].n);
                    logline("%s\n", line);
                }
                {   /* Bucles que gastan el tiempo virtual (lotes de 256 vueltas), los 8 mayores. */
                    for (unsigned i = 0; i < nloops; i++)
                        for (unsigned j = i + 1; j < nloops; j++)
                            if (loops[j].batches > loops[i].batches) { Ps2LoopStat t = loops[i]; loops[i] = loops[j]; loops[j] = t; }
                    char line[700]; int len = snprintf(line, sizeof line, "  bucles:");
                    for (unsigned i = 0; i < nloops && i < 8 && len > 0 && (size_t)len < sizeof line; i++)
                        len += snprintf(line + len, sizeof line - len, " | pc %08lX hilo %08lX x%lu", (unsigned long)loops[i].pc,
                                        (unsigned long)loops[i].entry, (unsigned long)loops[i].batches);
                    logline("%s\n", line);
                }
            } else memset(prof_short, 0, sizeof prof_short);
            thread_reset();
            short_samples = 0; short_start = osGetTime(); short_retraces = retraces;
            prev_tasks = frames; short_tasks = tasks;
        }
        if (++samples >= 50000u || osGetTime() - start >= 10000u) {
            prof_report(samples, osGetTime() - start);
            samples = 0; start = osGetTime();
        }
    }
}
static void prof_start(void) {
    APT_SetAppCpuTimeLimit(10);
    prof_thread = threadCreate(prof_worker, NULL, 16 * 1024, 0x20, 1, false);
    logline("Perfil del juego: %s\n", prof_thread ? "muestreo en el nucleo 1" : "no disponible");
}
static void prof_stop(void) {
    if (!prof_thread) return;
    prof_quit = true; threadJoin(prof_thread, U64_MAX); threadFree(prof_thread); prof_thread = NULL;
}
#endif
static void log_stop(void) {
    if (ahead_thread) { ahead_quit = true; threadJoin(ahead_thread, U64_MAX); threadFree(ahead_thread); ahead_thread = NULL; }
    if (log_thread) { log_quit = true; threadJoin(log_thread, U64_MAX); threadFree(log_thread); log_thread = NULL; }
    log_queue_close(&input_q);
    log_queue_close(&gfx_q);
    log_queue_close(&sync_q);
    log_queue_close(&log_q);
}

/* ---------- dibujo en otro núcleo ----------
 * Con Citro3D, un hilo en el núcleo 2 del New 3DS (o el 1) ejecuta en orden
 * las tareas gráficas y las órdenes de VI. El juego sigue en el núcleo 0; el
 * runtime espera (gfx_wait) a que la cola se vacíe antes de entregarle el fin
 * del RDP, así que nunca reutiliza una lista que aún se está dibujando. Sin
 * hilo, todo se hace en el principal como antes. */
enum { GFX_TASK = 1, GFX_VI = 2, GFX_QUIT = 3, GFX_NATIVE_DRAIN = 4, GFX_PAUSE = 5, GFXQ = 32 };
/* gbn_border: con el menú del GB Tower sobre Gambatte, el borde del Super Game
 * Boy encima del marco de la torre (ps2_gbn_paint_border) al convertir. */
typedef struct { uint8_t kind, guard; bool cpu_fb, repeat_line, black, gbtower, gbn_border; uint32_t frame, fb, width, guard_seq; uint32_t task[16]; } GfxCmd;
static bool gbn_overlay;     /* el VI siguiente lleva gbn_border */
static uint8_t *gbn_frame;   /* el marco de la torre al entrar Gambatte, para volver tras su menú */
/* Lo que cada tarea encontró en sus imágenes fuera de pantalla al enviarse
 * (psr_gfx_task_guard). Anillo mayor que la cola: ninguna en vuelo se pisa. */
static PsrTaskGuard task_guards[2 * GFXQ];
static const PsrTaskGuard *drawing_guard;   /* la de la tarea que dibuja el hilo gráfico (psr_gfx_on_garbage) */
static volatile unsigned task_guard_next, task_guard_current;
static LightLock task_guard_lock;
/* Hilo gráfico: una copia nuestra escribió RDRAM [lo, hi). Las huellas de la
 * tarea en curso y de las que esperan detrás se tomaron antes: se actualizan,
 * o la siguiente tomaría nuestra copia por una escritura de la CPU. */
void psr_gpu_rdram_written(const uint8_t *ram, uint32_t lo, uint32_t hi) {
    LightLock_Lock(&task_guard_lock);
    for (unsigned i = task_guard_current; i != task_guard_next; i++)
        psr_gfx_guard_refresh(ram, &task_guards[i % (2 * GFXQ)], lo, hi);
    LightLock_Unlock(&task_guard_lock);
}
static GfxCmd gq[GFXQ];
static unsigned gq_head, gq_tail;
static LightSemaphore gq_items, gq_slots;
static LightEvent gq_done, gq_ready;
static volatile uint32_t gfx_submitted, gfx_completed;
static bool jpeg_wait_all;   /* jpeg-espera.txt: cada tarea JPEG espera a todas las listas (jpeg_wait) */
static volatile uint32_t gfx_tasks_sent, gfx_tasks_done;   /* solo tareas (sin órdenes de VI) */
static Thread gfx_thread;
static int gfx_core = -1;
static uint8_t *gfx_ram;
/* Vigilancia: la orden que el hilo gráfico tiene entre manos y desde cuándo,
 * y la tarea de audio en curso. Si una tarda segundos, se anota en el
 * registro qué era y en qué fase de psr_gpu estaba (un bloqueo deja la cola
 * llena y el hilo principal parado sin escribir nada más). */
static volatile uint64_t gfx_cmd_start, audio_cmd_start;
static volatile uint8_t gfx_cmd_kind;
static volatile uint32_t gfx_cmd_frame;
static uint64_t stall_reported_gfx, stall_reported_audio;
static unsigned stall_logs;
static void watchdog(const char *where) {
    const uint64_t now = svcGetSystemTick(), limit = 2ull * SYSCLOCK_ARM11;
    const uint64_t g = gfx_cmd_start, a = audio_cmd_start;
    if ((g && g > now) || (a && a > now)) return;   /* empezó después de leer el reloj */
    if (g && now - g > limit && g != stall_reported_gfx && stall_logs < 32) {
        stall_reported_gfx = g; stall_logs++;
        logline("BLOQUEO (esperando %s): hilo grafico con %s del retrace %u desde hace %llu ms, fase psr_gpu %s, cola %u/%u, VRAM libre %lu KiB, lineal %lu KiB\n",
                where, gfx_cmd_kind == GFX_TASK ? "tarea" : gfx_cmd_kind == GFX_VI ? "VI" : "orden", gfx_cmd_frame,
                (unsigned long long)((now - g) / (SYSCLOCK_ARM11 / 1000)), psr_gpu_phase,
                (unsigned)(gfx_submitted - gfx_completed), GFXQ, (unsigned long)(vramSpaceFree() / 1024), (unsigned long)(linearSpaceFree() / 1024));
        log_flush_now();
    }
    if (a && now - a > limit && a != stall_reported_audio && stall_logs < 32) {
        stall_reported_audio = a; stall_logs++;
        logline("BLOQUEO (esperando %s): tarea de audio desde hace %llu ms\n", where, (unsigned long long)((now - a) / (SYSCLOCK_ARM11 / 1000)));
    }
}
/* Espera a la siguiente orden terminada, mirando cada 250 ms si algo se atasca. */
static void wait_done(const char *where) {
    if (LightEvent_WaitTimeout(&gq_done, 250000000ll)) watchdog(where);
}
static void gfx_run(const GfxCmd *c) {
    uint64_t t0 = svcGetSystemTick();
    /* Pikachu de la carga (ps2_loading.c): la pantalla negra del VI se
     * escribe con él retenido; cualquier otra orden es el juego dibujando. */
    bool loading_held = false;
    if (ps2_loading_active()) {
        if (c->kind == GFX_VI && c->black && !c->gbtower) { ps2_loading_hold(true); loading_held = true; }
        else ps2_loading_stop();
    }
    if (c->kind == GFX_TASK) {
        /* Estadísticas nuevas por tarea: psr_gfx_execute corta la lista
         * cuando stats->commands llega a 200000. */
        PsrGfxStats st = {0};
        psr_gpu_begin();
        psr_gpu_phase = "lista";
        task_guard_current = c->guard_seq;
        psr_gpu_set_task_guard(&task_guards[c->guard]);
        drawing_guard = &task_guards[c->guard];
        bool ok = psr_gfx_execute(gfx_ram, c->task, &st);
        psr_gpu_end();
        psr_gpu_set_task_guard(NULL);
        drawing_guard = NULL;
        psr_gpu_phase = "idle";
        gpu_stats.commands += st.commands;
        gpu_stats.triangles += st.triangles;
        gpu_stats.rects += st.rects;
        gpu_stats.unknown += st.unknown;
        if (!ok) {
            failed_tasks++;   /* el registro lo escribe solo el hilo principal */
            const uint32_t h = cut_head;
            psr_gfx_last_cut(&cut_ring[h % 16u].c);
            cut_ring[h % 16u].retrace = ps2full_status()->retraces;
            cut_ring[h % 16u].task = c->task[12];
            __sync_synchronize();
            cut_head = h + 1u;
        }
    } else if (c->kind == GFX_VI) {
        psr_gpu_vi(c->fb, c->black);   /* osViBlack: pantalla negra (p. ej. al cargar el título) */
        /* GB Tower: su microcódigo escribe la imagen directamente en el framebuffer. */
        psr_gpu_set_gbtower(c->gbtower);
        if (c->gbtower && !c->black) {
            /* El microcódigo del GB Tower escribe la imagen en el hilo del
             * audio, a la vez que la CPU GB: convertirla a medio escribir
             * dejaba franjas del cuadro anterior (rastros negros en los
             * fundidos). Se espera a que acabe la tarea en curso. */
            for (unsigned i = 0; i < 300 && audio_busy(); i++) svcSleepThread(100000);
            if (c->gbn_border) ps2_gbn_paint_border(gfx_ram, c->fb, gbn_frame);
            psr_gpu_gbtower_framebuffer(gfx_ram, c->fb, c->width);
        }
        else if (c->cpu_fb && !c->black) psr_gpu_cpu_framebuffer(gfx_ram, c->fb, c->width, c->repeat_line);
    }
    /* Menú del Transfer Pak abierto: lo pendiente en pantalla y sin superficies
     * enlazadas, para que el menú oscurezca la imagen que se ve. */
    else if (c->kind == GFX_PAUSE) psr_gpu_pause_present_finish();
#ifdef PS2_NATIVE_BATTLE
    else if(c->kind==GFX_NATIVE_DRAIN)psr_gpu_native_drain();
#endif
    if (loading_held) ps2_loading_hold(false);
    gfx_ticks += svcGetSystemTick() - t0;
}
static bool overscan_off;
static void gfx_worker(void *arg) {
    (void)arg;
    {   /* sin-overscan.txt: sin recortar los bordes ni en el minijuego de Golbat */
        FILE *of = fopen(DIR "sin-overscan.txt", "rb");
        if (of) { fclose(of); overscan_off = true; logline("Overscan: desactivado\n"); }
        /* jpeg-espera.txt: cada tarea JPEG espera a todo lo dibujado, como antes */
        FILE *jf = fopen(DIR "jpeg-espera.txt", "rb");
        if (jf) { fclose(jf); jpeg_wait_all = true; logline("JPEG: espera a todas las listas (prueba)\n"); }
        /* sin-atlas.txt: cada textura pequeña por separado, como antes del atlas */
        FILE *af = fopen(DIR "sin-atlas.txt", "rb");
        if (af) { fclose(af); psr_gpu_set_atlas(false); logline("Atlas de texturas: desactivado\n"); }
        /* texto-suave.txt: las letras sin el filtro nítido (texturas x2) */
        FILE *tf = fopen(DIR "texto-suave.txt", "rb");
        if (tf) { fclose(tf); psr_gpu_set_text_prescale(false); logline("Texto nitido: desactivado\n"); }
        /* Los menús de 640 van con la fuente original del juego; fuente-nitida.txt
         * pone la redibujada (psr_font640.h). */
        FILE *ff = fopen(DIR "fuente-nitida.txt", "rb");
        if (ff) { fclose(ff); psr_gpu_set_font640(true); logline("Fuente de 640 redibujada: activada\n"); }
        /* fundido-cpu.txt: las copias de pantalla de los fundidos, reducidas en la CPU */
        FILE *fc = fopen(DIR "fundido-cpu.txt", "rb");
        if (fc) { fclose(fc); psr_gpu_set_display_convert_cpu(true); logline("Fundidos: copia reducida en la CPU\n"); }
        /* fundido-off.txt (prueba): sin el cuadro anterior que los fundidos dibujan encima */
        FILE *fo = fopen(DIR "fundido-off.txt", "rb");
        if (fo) { fclose(fo); psr_gpu_set_fade_skip(true); logline("Fundidos: sin el cuadro anterior (prueba)\n"); }
        /* con-dma.txt (prueba): la copia de pantalla de los fundidos por DMA; se colgaba en "Checking Pokemon" */
        FILE *fd = fopen(DIR "con-dma.txt", "rb");
        if (fd) { fclose(fd); psr_gpu_set_frame_dma(true); logline("Fundidos: copia por DMA (prueba)\n"); }
        /* fundido-rdram.txt: la copia de los fundidos también a la RDRAM, como antes */
        FILE *fr = fopen(DIR "fundido-rdram.txt", "rb");
        if (fr) { fclose(fr); psr_gpu_set_fade_rdram(true); logline("Fundidos: copia tambien a la RDRAM\n"); }
        /* 3D estereoscópico con el slider (psr_gpu.c): nunca se había activado,
         * nadie llamaba a psr_gpu_set_stereo. sin-3d.txt lo deja apagado. */
        FILE *sf = fopen(DIR "sin-3d.txt", "rb");
        if (sf) { fclose(sf); logline("3D: desactivado\n"); }
        else psr_gpu_set_stereo(true);
        /* Pantallas de 640x480 en 16 bits (mitad de VRAM); pantallas-32bits.txt
         * vuelve a RGBA8. */
        FILE *pf = fopen(DIR "pantallas-32bits.txt", "rb");
        if (pf) { fclose(pf); psr_gpu_set_display_565(false); logline("Pantallas de 640x480: RGBA8\n"); }
    }
    gpu = psr_gpu_init();
    if (!gpu) psr_gpu_shutdown();
    LightEvent_Signal(&gq_ready);
    if (!gpu) return;
    for (;;) {
        LightSemaphore_Acquire(&gq_items, 1);
        GfxCmd *c = &gq[gq_tail % GFXQ];
        if (c->kind == GFX_QUIT) break;
        gfx_cmd_kind = c->kind; gfx_cmd_frame = c->frame; gfx_cmd_start = svcGetSystemTick();
        gfx_run(c);
        gfx_cmd_start = 0;
        gq_tail++;
        __sync_synchronize();
        if (c->kind == GFX_TASK) gfx_tasks_done++;
        gfx_completed++;
        LightSemaphore_Release(&gq_slots, 1);
        LightEvent_Signal(&gq_done);
    }
    psr_gpu_shutdown();
}
static void gfx_submit(const GfxCmd *c) {
    if (gfx_core < 0) { gfx_run(c); return; }
    if (LightSemaphore_TryAcquire(&gq_slots, 1)) {
        /* Cola llena: el hilo gráfico va muy atrasado (o se ha parado). */
        const uint64_t t0 = svcGetSystemTick();
        while (LightSemaphore_TryAcquire(&gq_slots, 1)) wait_done("cola llena");
        wait_ticks += svcGetSystemTick() - t0;
    }
    gq[gq_head % GFXQ] = *c;
    gq_head++;
    if (c->kind == GFX_TASK) gfx_tasks_sent++;
    gfx_submitted++;
    __sync_synchronize();
    LightSemaphore_Release(&gq_items, 1);
}
/* Hook del runtime: espera a que el hilo gráfico termine lo encolado. */
static void gfx_wait(void *user) {
    (void)user;
    if (gfx_core < 0 || gfx_completed == gfx_submitted) return;
    uint64_t t0 = svcGetSystemTick();
    while (gfx_completed != gfx_submitted) wait_done("dibujo");
    wait_ticks += svcGetSystemTick() - t0;
}
#ifdef PS2_NATIVE_BATTLE
/* Lector de recursos nativos: lee y valida PACT/PAB desde la SD fuera del hilo
 * del juego. La residencia lanza como mucho un trabajo a la vez. */
static Thread res_thread;
static LightSemaphore res_items;
static void (*volatile res_job)(void*);
static void *volatile res_arg;
static void res_worker(void *unused) {
    (void)unused;
    for (;;) {
        LightSemaphore_Acquire(&res_items, 1);
        void (*job)(void*) = res_job;
        if (!job) break;
        job(res_arg);
    }
}
static void native_resources_async(void (*job)(void*), void *arg) {
    res_arg = arg; res_job = job; __sync_synchronize();
    LightSemaphore_Release(&res_items, 1);
}
/* Entre tramos de 32 KiB: deja pasar las lecturas de ROM del juego en la SD. */
static void native_resources_yield(void) { svcSleepThread(500000); }
static void native_resources_reader_start(void) {
    if (res_thread) return;
    LightSemaphore_Init(&res_items, 0, 1);
    /* Por debajo del dibujo (0x2F) y del audio (0x2E) en su núcleo. */
    int core = gfx_core >= 0 ? gfx_core : 0;
    res_thread = threadCreate(res_worker, NULL, 64 * 1024, core == 0 ? 0x3F : 0x30, core, false);
    if (res_thread) ps2_native_residency_async(native_resources_async, native_resources_yield);
}
static void native_resources_reader_stop(void) {
    if (!res_thread) return;
    res_job = NULL; __sync_synchronize(); LightSemaphore_Release(&res_items, 1);
    threadJoin(res_thread, U64_MAX); threadFree(res_thread); res_thread = NULL;
}
static bool native_resources_quiesce(void *user) {
    (void)user;if(!gpu)return false;
    gfx_wait(NULL);
    GfxCmd c={.kind=GFX_NATIVE_DRAIN};gfx_submit(&c);gfx_wait(NULL);
    __sync_synchronize(); /* Acquire the worker's completed-reader/fence writes. */
    return true;
}
#endif
/* ---------- audio en otro hilo ----------
 * La tarea de audio (2-4 ms en el ARM11) se ejecuta en un hilo con más
 * prioridad que el juego y el dibujo. El runtime retiene su fin de SP
 * (task_busy) hasta que termina; el juego sigue mientras tanto. Con el dibujo
 * en el núcleo 2 hay un hilo en el núcleo 0 y otro en el 2, y cada tarea va al
 * núcleo con sitio (audio_pick). Solo hay una tarea en curso a la vez. */
static Thread audio_thread, audio_thread2;
static LightSemaphore aq_items, aq_items2;
static volatile uint32_t audio_sent, audio_done, audio_failed_tasks;
static volatile uint32_t audio_task_addr;
static volatile bool audio_quit;
static uint64_t audio_core_ticks[2];   /* [0] audio_thread, [1] audio_thread2 */
static uint32_t audio_core_tasks[2];
static void audio_worker(void *arg) {
    const int k = arg != NULL;
    LightSemaphore *items = k ? &aq_items2 : &aq_items;
    for (;;) {
        LightSemaphore_Acquire(items, 1);
        if (audio_quit) break;
        uint64_t t0 = svcGetSystemTick();
        audio_cmd_start = t0;
        /* También las tareas del microcódigo del GB Tower (runtime.c). */
        bool ok = ps2_gbtower_is_task(gfx_ram, audio_task_addr) ? ps2_gbtower_task(gfx_ram, audio_task_addr)
                                                                : ps2_audio_task(gfx_ram, audio_task_addr);
        if (!ok) audio_failed_tasks++;
        audio_cmd_start = 0;
        const uint64_t dt = svcGetSystemTick() - t0;
        audio_ticks += dt;
        audio_core_ticks[k] += dt;
        audio_core_tasks[k]++;
        __sync_synchronize();
        audio_done++;
        LightEvent_Signal(&gq_done);
    }
}
static bool audio_busy(void) { return audio_done != audio_sent; }
static void audio_wait(void) {
    if (audio_done == audio_sent) return;
    uint64_t t0 = svcGetSystemTick();
    while (audio_done != audio_sent) wait_done("audio");
    wait_ticks += svcGetSystemTick() - t0;
}
/* Which audio thread takes the next task: 0 (core 0, with the game) or 1
 * (core 2, with drawing). Per call (one per retrace) it smooths over ~8 calls
 * the free time of each core:
 * - core 0: the retrace minus what the game ran (run_ticks less its idle and
 *   its waits) plus the part of the audio there that did not preempt it;
 * - core 2: the retrace minus the drawing (gfx_ticks: interpreter + PICA
 *   waits, so it overstates the CPU) plus the part of the audio there that did
 *   not already preempt the drawing (counted once, as if independent).
 * The audio moves when the less free core would get more room with the move
 * than without, by 1 ms: it goes ahead of a core filling up instead of waiting
 * for it to be full. It stays at least 30 calls after a move, and 300 after
 * coming back from core 2 in under 60 (heavy scenes where core 2 only looked
 * free: 24 fps for 10-20 s, swapped every 0.5 s) unless the game core is full. In rain the drawing core
 * fills up (audio on core 0); when a Pokemon faints and the ball comes back
 * the game core is the tight one (audio on core 2). */
static int audio_side;                  /* the last pick, for the FPS counter */
static int audio_pick(void) {
    static int side;                    /* 0: core 0, 1: core 2 */
    static uint64_t last_t, last_gfx, last_run, last_idle, last_wait, last_a0, last_a2, last_aud;
    static uint32_t last_n;
    static int64_t ema_free0, ema_free2, ema_aud;
    static unsigned since, calls, hold;
    if (!audio_thread2) return 0;
    if (!audio_thread) return 1;
    const uint64_t t = svcGetSystemTick(), g = gfx_ticks, run = run_ticks, idle = idle_ticks, wait = wait_ticks;
    const uint64_t a0 = audio_core_ticks[0], a2 = audio_core_ticks[1], a = a0 + a2;
    const uint32_t n = audio_core_tasks[0] + audio_core_tasks[1];
    if (last_t && t - last_t < (uint64_t)SYSCLOCK_ARM11 / 10u) {
        const double d_t = (double)(t - last_t), d_g = (double)(g - last_gfx), d_a2 = (double)(a2 - last_a2);
        /* The audio preempting the game is already in run_ticks: only the
         * part that does not overlap is added (as if independent), the same
         * as for core 2. Counted whole, core 0 looked 4-8 ms busier with the
         * audio than without and the audio went back and forth. */
        double game = (double)(run - last_run) - (double)(idle - last_idle) - (double)(wait - last_wait);
        if (game < 0) game = 0;
        const double busy0 = game + (double)(a0 - last_a0) * (game < d_t ? 1.0 - game / d_t : 0.0);
        const double busy2 = d_g + d_a2 * (d_g < d_t ? 1.0 - d_g / d_t : 0.0);
        ema_free0 += ((int64_t)(d_t - busy0) - ema_free0) / 8;
        ema_free2 += ((int64_t)(d_t - busy2) - ema_free2) / 8;
        if (n != last_n) ema_aud += ((int64_t)((a - last_aud) / (n - last_n)) - ema_aud) / 8;
        ++since;
    }
    last_t = t; last_gfx = g; last_run = run; last_idle = idle; last_wait = wait;
    last_a0 = a0; last_a2 = a2; last_aud = a; last_n = n;
    const int64_t ms = (int64_t)SYSCLOCK_ARM11 / 1000;
    if (since >= 30u) {
        /* Core 0 counts 1 ms less free: a late game frame costs a whole
         * frame, and with the audio on core 2 the battles had the fewest
         * dips (29.76 fps, under 27 2.7 % against 3.2 % favouring core 0). */
        const int64_t free0 = ema_free0 - ms;
        const int64_t now_min = free0 < ema_free2 ? free0 : ema_free2;
        /* Free time of each core with the audio on the other one. */
        const int64_t f0 = side ? free0 - ema_aud : free0 + ema_aud;
        const int64_t f2 = side ? ema_free2 + ema_aud : ema_free2 - ema_aud;
        const int64_t moved_min = f0 < f2 ? f0 : f2;
        const int was = side;
        /* The hold after a failed try gives way when the game core is full
         * and core 2 has room: rain seen from above, 14-15 fps with core 0 at
         * 100 % and core 2 at 46 %, the audio kept on core 0 by the hold. */
        const bool game_full = ema_free0 < ms / 2 && ema_free2 > ema_aud + ms;
        if (moved_min > now_min + ms && (side || since >= hold || game_full)) side = !side;
        if (side != was) {
            hold = (!side && since < 60u) ? 300u : 0u;
            since = 0;
            logv("Audio: al nucleo %d (retrace %lu, libre nucleo 0 %.1f ms, nucleo 2 %.1f ms, audio %.1f ms)\n",
                    side ? 2 : 0, (unsigned long)ps2full_status()->retraces, (double)ema_free0 / ms,
                    (double)ema_free2 / ms, (double)ema_aud / ms);
        }
    }
    if (++calls % 1800u == 0u)
        logv("Audio: nucleo 0 %lu tareas, nucleo 2 %lu (ahora %d)\n",
                (unsigned long)audio_core_tasks[0], (unsigned long)audio_core_tasks[1], side ? 2 : 0);
    audio_side = side;
    return side;
}
static bool audio_async(uint8_t *ram, uint32_t task_addr, void *user) {
    (void)ram; (void)user;
    if (!audio_thread && !audio_thread2) return false;
    audio_wait();   /* una sola en curso: el juego espera el SP de la anterior */
    const int k = audio_pick();
    audio_task_addr = task_addr;
    __sync_synchronize();
    audio_sent++;
    LightSemaphore_Release(k ? &aq_items2 : &aq_items, 1);
    return true;
}
static bool task_busy(void *user, int kind) {
    (void)user;
    if (kind == PS2_BUSY_GFX) return gfx_tasks_done != gfx_tasks_sent;
    if (kind == PS2_BUSY_AUDIO) return audio_done != audio_sent;
    return false;
}
/* El juego está ocioso esperando un fin de tarea retenido: se espera a que
 * termine algo, como mucho hasta el final real del retrace en curso. */
static uint64_t run_deadline;
#ifdef PS2_GAME_PROF
#define PROF_MARK(v) (ps2_prof_pc = (v))   /* 1 ocioso, 2 fuera del juego, 3 espera del ritmo */
#else
#define PROF_MARK(v) ((void)0)
#endif
static bool idle_wait(void *user) {
    PROF_MARK(1);
    (void)user;
    const uint32_t g = gfx_tasks_done, a = audio_done;
    const uint64_t t0 = svcGetSystemTick();
    bool changed = false;
    for (;;) {
        if (gfx_tasks_done != g || audio_done != a ||
            (gfx_tasks_done == gfx_tasks_sent && audio_done == audio_sent)) { changed = true; break; }
        /* El audio (unos 4 ms, con prioridad en su núcleo) se espera siempre: si
         * su SP llegara tras el retrace, el juego mezclaría un cuadro de cada dos. */
        if (audio_done != audio_sent) { wait_done("audio (ocioso)"); continue; }
        const uint64_t t = svcGetSystemTick();
        if ((int64_t)(run_deadline - t) <= 0) break;
        LightEvent_WaitTimeout(&gq_done, (s64)((run_deadline - t) * 1000000000ull / SYSCLOCK_ARM11));
    }
    idle_ticks += svcGetSystemTick() - t0;
    return changed;
}
/* With drawing on core 2 (New 3DS) the audio has a thread on core 0, with the
 * game, and one on core 2, and audio_pick sends each task to the core with
 * room. Audio only on core 0 cut the rain dips (core 2: drawing + 3.4 ms of
 * audio per task; windows under 25 fps from 5 to 1) but made the game core
 * the limit when a Pokemon faints and its ball comes back (26-27 fps, 19
 * windows in a session against 0). Priority above the game thread (0x30) and
 * drawing (0x2F). audio-core0.txt or audio-core2.txt in the game folder fix it
 * to one core; audio-core1.txt tries core 1 (40 % app time limit: 7-12 ms per
 * task instead of 1-5, worse). */
static int audio_core = -1;
static void audio_start(void) {
    if (gfx_core < 0) return;
    audio_quit = false;
    LightSemaphore_Init(&aq_items, 0, 4);
    LightSemaphore_Init(&aq_items2, 0, 4);
    FILE *try1 = fopen(DIR "audio-core1.txt", "rb");
    if (try1) fclose(try1);
    FILE *only0 = fopen(DIR "audio-core0.txt", "rb");
    if (only0) fclose(only0);
    FILE *only2 = fopen(DIR "audio-core2.txt", "rb");
    if (only2) fclose(only2);
    if (gfx_core == 2 && !only2 && !try1) {
        audio_thread = threadCreate(audio_worker, NULL, 64 * 1024, 0x2E, 0, false);
        if (audio_thread) audio_core = 0;
        if (audio_thread && !only0)
            audio_thread2 = threadCreate(audio_worker, (void *)1, 64 * 1024, 0x2E, 2, false);
    }
    if (!audio_thread && gfx_core == 2 && try1 && R_SUCCEEDED(APT_SetAppCpuTimeLimit(40))) {
        audio_thread = threadCreate(audio_worker, NULL, 64 * 1024, 0x2E, 1, false);
        if (audio_thread) audio_core = 1;
    }
    if (!audio_thread) {
        audio_thread = threadCreate(audio_worker, NULL, 64 * 1024, 0x2E, gfx_core, false);
        if (audio_thread) audio_core = gfx_core;
    }
    if (audio_thread && audio_thread2) logline("Audio: hilos en los nucleos 0 y 2 (reparto)\n");
    else logline("Audio: hilo en el nucleo %d\n", audio_core);
}
static void audio_stop(void) {
    if (!audio_thread && !audio_thread2) return;
    audio_wait();
    audio_quit = true;
    if (audio_thread) {
        LightSemaphore_Release(&aq_items, 1);
        threadJoin(audio_thread, U64_MAX);
        threadFree(audio_thread);
        audio_thread = NULL;
    }
    if (audio_thread2) {
        LightSemaphore_Release(&aq_items2, 1);
        threadJoin(audio_thread2, U64_MAX);
        threadFree(audio_thread2);
        audio_thread2 = NULL;
    }
}

static bool gfx_start(uint8_t *ram) {
    gfx_ram = ram;
    LightLock_Init(&task_guard_lock);
    LightSemaphore_Init(&gq_items, 0, GFXQ);
    LightSemaphore_Init(&gq_slots, GFXQ, GFXQ);
    LightEvent_Init(&gq_done, RESET_ONESHOT);
    LightEvent_Init(&gq_ready, RESET_STICKY);
    static const int cores[] = {2, 1};
    FILE *sync = fopen(DIR "gfx-sync.on", "rb");   /* prueba: dibujo en el hilo principal */
    for (unsigned i = 0; i < 2 && !sync; i++) {
        if (cores[i] == 1) APT_SetAppCpuTimeLimit(80);
        gfx_thread = threadCreate(gfx_worker, NULL, 256 * 1024, 0x2F, cores[i], false);
        if (!gfx_thread) continue;
        LightEvent_Wait(&gq_ready);
        if (!gpu) { threadJoin(gfx_thread, U64_MAX); threadFree(gfx_thread); gfx_thread = NULL; return false; }
        gfx_core = cores[i];
#ifdef PS2_NATIVE_BATTLE
        if(ps2_native_residency_enable(NULL,native_resources_quiesce,NULL))native_resources_reader_start();
#endif
        return true;
    }
    if (sync) fclose(sync);
    gpu = psr_gpu_init();         /* sin otro núcleo: en el hilo principal */
    if (!gpu) psr_gpu_shutdown();
#ifdef PS2_NATIVE_BATTLE
    if(gpu&&ps2_native_residency_enable(NULL,native_resources_quiesce,NULL))native_resources_reader_start();
#endif
    return gpu;
}
static void gfx_stop(void) {
    if (gfx_core >= 0) {
        GfxCmd q = {.kind = GFX_QUIT};
        LightSemaphore_Acquire(&gq_slots, 1);
        gq[gq_head % GFXQ] = q;
        gq_head++;
        LightSemaphore_Release(&gq_items, 1);
        threadJoin(gfx_thread, U64_MAX);
        threadFree(gfx_thread);
    } else if (gpu) psr_gpu_shutdown();
}

/* ---------- salto de cuadros ----------
 * Si el bucle va atrasado más de un retrace respecto al reloj real, la tarea
 * gráfica siguiente no se dibuja: el juego recibe el fin del RDP enseguida y el
 * VI sigue mostrando la última imagen dibujada (no se presenta la imagen que
 * esa tarea habría dibujado). Nunca dos seguidas, ni una tarea que dibuje fuera
 * de pantalla (imágenes que el juego vuelve a usar). La lógica y el audio
 * siguen a velocidad completa. */
static int64_t lag_ticks;             /* lo que el bucle va por detrás del ritmo real */
static uint64_t retrace_ticks_cfg;
static bool last_skipped;
static uint32_t skipped_fb;           /* imagen no dibujada: el VI no la presenta */
/* Solo se salta si el dibujo va atrasado (una tarea anterior sin acabar): con
 * el hilo gráfico libre, el retraso es del núcleo del juego (al sacar un
 * shiny: juego + audio en el núcleo 0 a 17,2 ms por retrace, dibujo sobrado)
 * y saltar no lo recupera, solo quita cuadros (4-6 en medio segundo). El
 * juego va entonces un poco más lento un momento. salto-siempre.txt en la
 * carpeta del juego vuelve a saltar solo por el retraso. */
static bool skip_any_lag;
static uint32_t skips_avoided;        /* atrasado, pero con el dibujo al día */
static bool skip_task(uint8_t *ram, const uint32_t task[16]) {
    if (last_skipped || lag_ticks <= (int64_t)retrace_ticks_cfg) { last_skipped = false; return false; }
    if (!skip_any_lag && gfx_tasks_done == gfx_tasks_sent) { skips_avoided++; last_skipped = false; return false; }
    gfx_wait(NULL);                   /* el hilo gráfico no toca la tabla de imágenes mientras se escanea */
    if (psr_gfx_draws_offscreen(ram, task)) { last_skipped = false; return false; }
    uint32_t fb = psr_gfx_task_screen_image(ram, task) & 0x7fffffu;
    if (!fb) { last_skipped = false; return false; }
    skipped_fb = fb;
    last_skipped = true;
    skipped_tasks++;
    return true;
}

/* Una lista de dibujo con datos que no son GBI (memoria pisada): las 8 primeras
 * veces se anota, con lo que había allí cuando el juego envió la tarea (la guarda
 * la recorre al enviarla, psr_gfx_task_guard): la misma orden (el juego ya llamaba
 * a memoria con otra cosa) u otra (se escribió entre el envío y el dibujo). La
 * primera vez, solo con volcar-basura.txt en la SD, se vuelca la RDRAM y la tarea
 * a dump-basura-<retrace>.bin para estudiarla en el PC. Hilo gráfico: escribir
 * 8 MB lo para un segundo, por eso no se hace por defecto. */
void psr_gfx_on_garbage(const uint8_t *ram, const uint32_t task[16], uint32_t pc, uint32_t w0, uint32_t w1) {
    static unsigned logs;
    if (logs >= 8) return;
    const uint32_t frame = ps2full_status()->retraces;
    uint32_t then0 = 0, then1 = 0;
    const int seen = psr_gfx_guard_seen(drawing_guard, pc, w0, w1, &then0, &then1);
    char then[80];
    /* then0/then1 a cero: la respuesta sale de los filtros de llamadas (probable). */
    const bool exact = then0 || then1;
    if (seen == 2) snprintf(then, sizeof then, "ya estaba al enviarse%s", exact ? "" : " (probable)");
    else if (seen == 1 && exact) snprintf(then, sizeof then, "al enviarse habia %08lX %08lX: escrito despues", (unsigned long)then0, (unsigned long)then1);
    else if (seen == 1) snprintf(then, sizeof then, "al enviarse habia otra orden: escrito despues (probable)");
    else snprintf(then, sizeof then, "sin dato del envio");
    logline("Lista de dibujo con datos ajenos en %08lX: %08lX %08lX, %s (tarea con lista %08lX enviada en el retrace %u, interpretada en el %u)%s\n",
            (unsigned long)pc, (unsigned long)w0, (unsigned long)w1, then, (unsigned long)task[12], (unsigned)gfx_cmd_frame, frame,
            logs ? "" : "; con volcar-basura.txt se vuelca");
    {   /* Quién escribió allí: la última DMA o descompresión Yay0 que lo cubre. */
        uint32_t wd, ws, src, wr, age; unsigned kind;
        if (ps2full_find_write(pc, &wd, &ws, &kind, &src, &wr, &age))
            logline("  escrito por %s %08lX+%lX desde %s %08lX en el retrace %u (hace %u escrituras grandes)\n",
                    kind == PS2_WRITE_YAY0 ? "Yay0" : "DMA", (unsigned long)wd, (unsigned long)ws,
                    kind == PS2_WRITE_YAY0 ? "RDRAM" : "ROM", (unsigned long)src, (unsigned)wr, (unsigned)age);
        else logline("  ninguna DMA ni Yay0 de las 256 ultimas lo cubre: lo escribio la CPU del juego\n");
    }
    if (logs++) return;
    FILE *opt = fopen(DIR "volcar-basura.txt", "rb");
    if (!opt) return;
    fclose(opt);
    char name[128];
    snprintf(name, sizeof name, "%s/dump-basura-%u.bin", ps2_dump_folder_new(), frame);
    FILE *f = fopen(name, "wb");
    if (!f) return;
    uint32_t head[20] = {0x44325350u /* "PS2D" */, 1, frame, 0};
    memcpy(head + 4, task, 64);
    fwrite(head, 4, 20, f);
    fwrite(ram, 1, 0x800000, f);
    fclose(f);
}

/* X: guarda la RDRAM y el OSTask de las siguientes tareas gráficas en
 * dump-<retrace>-<n>.bin, que el arnés de PC dibuja con PS2FULL_DUMP_FILE
 * para ver exactamente la lista que la consola recibió. */
static unsigned dump_left, dump_index;
/* vigilar.txt (psr_gfx.c watch_rect): la fila bajo el marco de MY ROOM pide
 * volcar las dos tareas siguientes, seis veces como mucho. */
static volatile bool watch_row_hit;
static unsigned watch_row_dumps, watch_panel_dumps;
void psr_gfx_watch_hit(bool row) { if (row) watch_row_hit = true; }
static void dump_task(uint8_t *ram, const Ps2Task *t, const uint32_t task[16]) {
    char name[128];
    snprintf(name, sizeof name, "%s/dump-%u-%u.bin", psr_dump_directory(), t->frame, dump_index++);
    FILE *f = fopen(name, "wb");
    if (!f) return;
    uint32_t head[20] = {0x44325350u /* "PS2D" */, 1, t->frame, t->addr};
    memcpy(head + 4, task, 64);
    fwrite(head, 4, 20, f);
    fwrite(ram, 1, 0x800000, f);
    fclose(f);
    logline("Volcado %s (tarea en %08X, retrace %u)\n", name, t->addr, t->frame);
}

/* Antes de una tarea JPEG: las listas ya enviadas que el hilo gráfico aún no
 * ha dibujado y que tocan la memoria de la tarea (sus bloques, que reescribe,
 * o sus tablas) deben terminar antes, como en la N64, donde el RSP las
 * ejecutaba en orden. Esperar a todas paraba el juego mientras la 3DS dibujaba
 * el cuadro entero, unas 10 veces por cuadro en las transiciones de los menús
 * de minijuegos (300 bloques por fondo). Los rangos de cada lista se calculan
 * una vez (psr_gfx_task_ranges); jpeg-espera.txt vuelve a esperar a todas. */
static PsrTaskRanges jpeg_list_ranges[GFXQ];
static uint32_t jpeg_list_seq[GFXQ];        /* número de orden + 1 de la lista de cada hueco */
/* Desglose del tiempo de on_task en el hilo del juego, por fondo (cada 300
 * tareas JPEG): para ver qué para al juego en las transiciones. */
static uint32_t jpeg_calls_idle, jpeg_waits, jpeg_waits_avoided, jpeg_waits_all, jpeg_hits_logged, jpeg_breakdowns;
static uint64_t tk_jpeg_wait, tk_skip, tk_guard, tk_submit, tk_gfx_total, tk_jpeg_total;
static uint64_t tk_guard_screen, tk_guard_lock, tk_guard_scan, tk_guard_max;
static uint32_t guard_tasks;
static void jpeg_wait(uint8_t *ram, const uint32_t task[16]) {
    if (gfx_core < 0 || gfx_completed == gfx_submitted) { jpeg_calls_idle++; return; }
    const uint64_t t0 = svcGetSystemTick();
    uint32_t lo[4], hi[4];
    const unsigned n = jpeg_wait_all ? 0 : psr_jpeg_task_ranges(ram, task, lo, hi);
    if (!n) { jpeg_waits_all++; gfx_wait(NULL); tk_jpeg_wait += svcGetSystemTick() - t0; return; }
    const uint32_t first = gfx_completed, end = gfx_submitted;
    uint32_t need = first;
    for (uint32_t i = first; i != end; i++) {
        const GfxCmd *q = &gq[i % GFXQ];
        bool hit = true;
        unsigned which = 0, range = 0;
        if (q->kind == GFX_TASK) {
            PsrTaskRanges *r = &jpeg_list_ranges[i % GFXQ];
            if (jpeg_list_seq[i % GFXQ] != i + 1) { psr_gfx_task_ranges(ram, q->task, r); jpeg_list_seq[i % GFXQ] = i + 1; }
            hit = false;
            for (unsigned k = 0; k < n && !hit; k++) if (psr_task_ranges_overlap(r, lo[k], hi[k])) { hit = true; which = k; }
            if (hit && !r->all) for (unsigned m = 0; m < r->n; m++) if (lo[which] < r->hi[m] && r->lo[m] < hi[which]) { range = m; break; }
            if (hit && jpeg_hits_logged < 12) {
                jpeg_hits_logged++;
                logv("JPEG espera a la lista %08lX (retrace %u): toca %s %06lX-%06lX con %s %06lX-%06lX\n",
                        (unsigned long)q->task[12], (unsigned)q->frame, which == 1 ? "bloques" : which == 0 ? "tarea" : "tablas",
                        (unsigned long)lo[which], (unsigned long)hi[which], r->all ? "TODO" : "rango",
                        (unsigned long)(r->all ? 0 : r->lo[range]), (unsigned long)(r->all ? 0 : r->hi[range]));
            }
        } else if (q->kind == GFX_VI) {
            /* Un VI solo lee (o, en las copias de pantalla, escribe) su imagen:
             * mientras el juego decodifica no dibuja, y cada VI convierte la
             * imagen de la CPU; antes eso contaba como tocarlo todo. */
            const uint32_t fb = q->fb & 0x7fffffu, bytes = q->width * 2u * (q->width > 320u ? 480u : 240u);
            hit = false;
            for (unsigned k = 0; k < n && !hit; k++) hit = lo[k] < fb + bytes && fb < hi[k];
        }
        if (hit) need = i + 1;
    }
    if (need == first) jpeg_waits_avoided++;
    else {
        jpeg_waits++;
        const uint64_t w0 = svcGetSystemTick();
        while ((int32_t)(gfx_completed - need) < 0) wait_done("dibujo (JPEG)");
        wait_ticks += svcGetSystemTick() - w0;
    }
    tk_jpeg_wait += svcGetSystemTick() - t0;
}
/* Antes de una descompresión Yay0 (ps2full_before_write):
 * las listas enviadas que el hilo gráfico aún no ha dibujado y que leen la
 * memoria que se va a escribir, sus órdenes incluidas, terminan antes. En la
 * N64 el RSP ya había leído lista, modelos y vértices cuando el juego reutiliza
 * esa memoria; aquí se leen después. Al volver al menú de minijuegos el juego
 * descomprimía un icono sobre un modelo (002A0D60) que una lista ya enviada
 * llamaba: el hilo gráfico ejecutaba el icono como órdenes (y una vez el juego
 * se quedó esperando). Casi nunca coincide: sin espera en el caso normal. */
static PsrTaskRanges write_list_ranges[GFXQ];
static uint32_t write_list_seq[GFXQ];        /* número de orden + 1 de la lista de cada hueco */
static uint32_t write_waits, write_waits_logged;
static void gfx_write_wait(uint32_t dram, uint32_t size, unsigned kind) {
    if (gfx_core < 0 || gfx_completed == gfx_submitted) return;
    uint8_t *ram = gfx_ram;
    const uint32_t lo = dram & 0x7fffffu, hi = lo + size > 0x800000u ? 0x800000u : lo + size;
    const uint32_t first = gfx_completed, end = gfx_submitted;
    uint32_t need = first, hit_list = 0, hit_frame = 0;
    for (uint32_t i = first; i != end; i++) {
        const GfxCmd *q = &gq[i % GFXQ];
        if (q->kind != GFX_TASK) continue;
        PsrTaskRanges *r = &write_list_ranges[i % GFXQ];
        if (write_list_seq[i % GFXQ] != i + 1) { psr_gfx_task_ranges_code(ram, q->task, r); write_list_seq[i % GFXQ] = i + 1; }
        if (psr_task_ranges_overlap(r, lo, hi)) { need = i + 1; hit_list = q->task[12]; hit_frame = q->frame; }
    }
    if (need == first) return;
    write_waits++;
    if (write_waits_logged < 12) {
        write_waits_logged++;
        logv("%s %06lX-%06lX espera a la lista %08lX (retrace %u), que lee esa memoria\n",
                kind == PS2_WRITE_YAY0 ? "Yay0" : "DMA", (unsigned long)lo, (unsigned long)hi, (unsigned long)hit_list, (unsigned)hit_frame);
    }
    const uint64_t w0 = svcGetSystemTick();
    while ((int32_t)(gfx_completed - need) < 0) wait_done("dibujo (escritura)");
    wait_ticks += svcGetSystemTick() - w0;
}
static void jpeg_breakdown(void) {
    if (jpeg_tasks % 300u || jpeg_breakdowns >= 40) return;
    jpeg_breakdowns++;
    const double ms = SYSCLOCK_ARM11 / 1000.0;
    logv("Fondo JPEG (%lu tareas): cola vacia %lu, esperas %lu, evitadas %lu, sin rangos %lu | ms: jpeg total %.1f (espera %.1f), graficas total %.1f (salto %.1f, guarda %.1f, cola %.1f)\n",
            (unsigned long)jpeg_tasks, (unsigned long)jpeg_calls_idle, (unsigned long)jpeg_waits, (unsigned long)jpeg_waits_avoided, (unsigned long)jpeg_waits_all,
            tk_jpeg_total / ms, tk_jpeg_wait / ms, tk_gfx_total / ms, tk_skip / ms, tk_guard / ms, tk_submit / ms);
    logv("  guarda: %lu tareas, imagen de pantalla %.1f ms, cerrojo %.1f ms, recorrido %.1f ms (max %.2f ms)\n",
            (unsigned long)guard_tasks, tk_guard_screen / ms, tk_guard_lock / ms, tk_guard_scan / ms, tk_guard_max / ms);
    tk_guard_screen = tk_guard_lock = tk_guard_scan = tk_guard_max = 0; guard_tasks = 0;
    jpeg_calls_idle = jpeg_waits = jpeg_waits_avoided = jpeg_waits_all = 0;
    tk_jpeg_wait = tk_skip = tk_guard = tk_submit = tk_gfx_total = tk_jpeg_total = 0;
}

static void on_task(uint8_t *ram, const Ps2Task *t, void *user) {
    (void)user;
    if (gpu && t->type != 2) {
        GfxCmd c = {.kind = GFX_TASK, .frame = t->frame};
        for (unsigned i = 0; i < 16; i++) c.task[i] = *(uint32_t *)(ram + ((t->addr + 4 * i) & 0x7ffffcu));
        if (t->type == 1) {
            {
                extern bool psr_gfx_watch;
                if (psr_gfx_watch && !dump_left) {
                    if (watch_row_hit && watch_row_dumps < 6) { watch_row_dumps++; dump_left = 2; ps2_dump_folder_new(); }
                    else if (watch_panel_dumps < 6 && psr_gfx_task_has_color_width(ram, c.task, 80)) { watch_panel_dumps++; dump_left = 1; ps2_dump_folder_new(); }
                    watch_row_hit = false;
                }
            }
            if (dump_left) { dump_left--; dump_task(ram, t, c.task); }
            drew_this_retrace = true;
            const uint64_t g0 = svcGetSystemTick();
            const bool skip = skip_task(ram, c.task);
            const uint64_t g1 = svcGetSystemTick();
            tk_skip += g1 - g0;
            if (skip) { tk_gfx_total += g1 - g0; return; }
            if (skipped_fb && (psr_gfx_task_screen_image(ram, c.task) & 0x7fffffu) == skipped_fb) skipped_fb = 0;
            const uint64_t l0 = svcGetSystemTick();
            LightLock_Lock(&task_guard_lock);
            const uint64_t l1 = svcGetSystemTick();
            c.guard_seq = task_guard_next;
            c.guard = (uint8_t)(c.guard_seq % (2 * GFXQ));
            psr_gfx_task_guard(ram, c.task, &task_guards[c.guard]);
            task_guard_next = c.guard_seq + 1;
            LightLock_Unlock(&task_guard_lock);
            const uint64_t g2 = svcGetSystemTick();
            tk_guard += g2 - g1;
            tk_guard_screen += l0 - g1; tk_guard_lock += l1 - l0; tk_guard_scan += g2 - l1; guard_tasks++;
            if (g2 - l1 > tk_guard_max) tk_guard_max = g2 - l1;
            gfx_submit(&c);
            const uint64_t g3 = svcGetSystemTick();
            tk_submit += g3 - g2;
            tk_gfx_total += g3 - g0;
        } else {
            /* JPEG: en el hilo principal, antes de las tareas que usan el fondo.
             * Solo se espera a las listas enviadas que leen o escriben lo que
             * la tarea reescribe: el resto se sigue dibujando mientras tanto. */
            const uint64_t j0 = svcGetSystemTick();
            jpeg_wait(ram, c.task);
            uint64_t t0 = svcGetSystemTick();
            if (psr_jpeg_task(ram, c.task)) jpeg_tasks++;
            else if (failed_tasks++ < 8) logline("Tarea JPEG fallida en retrace %u\n", t->frame);
            const uint64_t t1 = svcGetSystemTick();
            jpeg_ticks += t1 - t0;
            tk_jpeg_total += t1 - j0;
            jpeg_breakdown();
        }
        return;
    }
    if (t->type != 1) return;
    rdp_soft_task(ram, t->dl);
    if (!first_logo_frame && rdp_soft_stats()->tex_rects) {
        first_logo_frame = t->frame;
        logline("Primer dibujo texturizado en retrace %u (lista 0x%08X)\n", t->frame, t->dl);
    }
}

static void present(uint8_t *ram) {
    const Ps2Status *s = ps2full_status();
    uint32_t fb = s->framebuffer & 0x7fffffu;
    if (!fb) return;
    if (gpu) {
        /* Como psr_rsp_poll de Stadium 1: el VI elige la imagen ya dibujada por
         * la PICA; sin tarea gráfica nueva, se muestra la imagen de la CPU. */
        GfxCmd c = {.kind = GFX_VI, .fb = s->framebuffer, .cpu_fb = !drew_this_retrace, .repeat_line = s->vi_repeat_line != 0, .black = s->vi_black != 0,
                    .width = s->vi_width == 320 ? 320 : 640,
                    .gbtower = s->gbtower_retrace && s->retraces - s->gbtower_retrace < 30, .gbn_border = gbn_overlay};
        if (!skipped_fb || fb != skipped_fb) gfx_submit(&c);
        drew_this_retrace = false;
        return;
    }
    uint32_t w = rdp_soft_width(fb), h = w == 640 ? 480 : 240, step = w == 640 ? 2 : 1;
    uint32_t out_w = w / step, x0 = out_w < 400 ? (400 - out_w) / 2 : 0;
    u8 *top = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    memset(top, 0, 400 * 240 * 3);
    for (uint32_t y = 0; y < h / step && y < 240; y++)
        for (uint32_t x = 0; x < out_w && x0 + x < 400; x++) {
            uint32_t a = fb + 2 * ((y * step) * w + x * step);
            uint16_t p = *(uint16_t *)(ram + ((a & 0x7ffffeu) ^ 2u));
            u8 *d = top + 3 * ((x0 + x) * 240 + (239 - y));
            d[0] = (u8)((p >> 1 & 31) << 3); d[1] = (u8)((p >> 6 & 31) << 3); d[2] = (u8)((p >> 11 & 31) << 3);
        }
}

/* input.log: cada cambio de mando como "retrace botones stick_x stick_y", que
 * el arnés de PC reproduce con PS2FULL_INPUT_FILE para repetir una partida. */
static uint16_t last_b = 0xFFFF;
static int8_t last_x = 127, last_y = 127;
static void record_input(uint32_t retrace) {
    if (!log_verbose || !input_q.f || (ps2full_buttons == last_b && ps2full_stick_x == last_x && ps2full_stick_y == last_y)) return;
    last_b = ps2full_buttons; last_x = ps2full_stick_x; last_y = ps2full_stick_y;
    uint64_t t0 = svcGetSystemTick();
    char line[48];
    int n = snprintf(line, sizeof(line), "%u %04X %d %d\n", retrace, last_b, last_x, last_y);
    if (n > 0) log_queue_put(&input_q, line, (size_t)n);   /* el hilo de registros lo vacía */
    log_account(t0);
}

/* lockstep-input.log en la carpeta del juego (mismo formato que input.log):
 * prueba de determinismo para el juego en red. El runtime va en modo lockstep,
 * las entradas salen del archivo (aplicadas en el retrace, como el arnés de PC
 * con PS2FULL_INPUT_FILE) y sync.log anota "retrace hash" en cada retrace,
 * comparable con PS2FULL_SYNC_LOG del PC (tools/sync_compare.py). */
static FILE *ls_replay;
static bool ls_on;
static uint32_t ls_at = UINT32_MAX;
static unsigned ls_b; static int ls_x, ls_y;
static void ls_next(void) {
    if (ls_replay && fscanf(ls_replay, "%lu %x %d %d", (unsigned long *)&ls_at, &ls_b, &ls_x, &ls_y) != 4) {
        fclose(ls_replay); ls_replay = NULL; ls_at = UINT32_MAX;
    }
}
/* Juego en red (red.cfg, ps2_net.c). net_local: el mando de este 3DS, que el
 * bucle principal lee entre retraces; net_game: lo que ve el juego (las
 * entradas del retrace en curso), que el bucle no debe pisar. */
static void ls_task_wait(void *user, int kind);
static int net_on;   /* 1 conectado, 2 conexión perdida */
static Ps2Pad net_local, net_game;
static void ls_frame(uint8_t *ram, uint32_t fb, uint32_t frame, void *user) {
    (void)ram; (void)fb; (void)user;
    const uint64_t hash = ps2full_sync_hash();
    if (ls_on) {
        /* El guion es el mando de este 3DS; se guarda aparte, porque en red
         * ps2full_buttons es el mando 1 (el del otro, si este es el 2). */
        static Ps2Pad cur;
        while (frame >= ls_at) {
            cur = (Ps2Pad){(uint16_t)ls_b, (int8_t)ls_x, (int8_t)ls_y};
            ls_next();
        }
        net_local = cur;
        if (!net_on) { ps2full_buttons = cur.buttons; ps2full_stick_x = cur.x; ps2full_stick_y = cur.y; }
    }
    /* El GB Tower no va en red (su emulador de Game Boy y Gambatte se salen
     * del lockstep; en la consola acababa en "Pila de hilo"). Las dos máquinas
     * lo ven en el mismo retrace: las dos cortan la sesión, como con LEAVE, y
     * se lo dicen al otro por si va por detrás. */
    if (net_on == 1) {
        const Ps2Status *gs = ps2full_status();
        if (gs->gbtower_retrace && gs->retraces - gs->gbtower_retrace < 30) {
            logline("Red: el juego entra en el GB Tower (retrace %lu); la sesion se corta\n", (unsigned long)frame);
            ps2_net_close_reason(PS2_NET_END_GBTOWER);
            net_on = 2;
            ps2_netstate_end(true, tpak_log);
        }
    }
    if (net_on) {
        Ps2Pad pads[2];
        if (!ps2_net_frame(frame, net_local, hash, pads) && net_on == 1) {
            net_on = 2;   /* el panel de la sesión (menú) lo dice */
            logline("Red: partida sin conexion desde el retrace %lu\n", (unsigned long)frame);
            const Ps2NetStats *ns = ps2_net_stats();
            ps2_netstate_end(ns->peer_left || ns->state == PS2_NET_OFF, tpak_log);
        }
        net_game = pads[0];
        ps2full_buttons = pads[0].buttons; ps2full_stick_x = pads[0].x; ps2full_stick_y = pads[0].y;
        ps2full_pads[1] = pads[1];
    }
    if (sync_q.f) {
        char line[40];
        int n = snprintf(line, sizeof line, "%lu %016llx\n", (unsigned long)frame, (unsigned long long)hash);
        if (n > 0) log_queue_put(&sync_q, line, (size_t)n);
    }
}
/* El registro de la red solo va al archivo: la pantalla inferior es del menú
 * y, durante la partida, del panel de la sesión. */
static void net_log(void *user, const char *line) { (void)user; logline("%s\n", line); }
/* red.cfg en la carpeta del juego, alternativa a la pestaña Multiplayer: el
 * menú se abre en ella con estos valores y conecta en el acto (B cancela).
 *   modo=host        (jugador 1, espera en el puerto)   o   modo=join (jugador 2)
 *   direccion=192.168.1.20   (solo join: la IP del anfitrión)
 *   puerto=7700
 *   retardo=4        (solo host: retraces de retardo de entrada)
 * Los dos deben tener la misma ROM, stadium2.fla, Transfer Paks y native-off.txt. */
static void net_config_file(void) {
    FILE *f = fopen(DIR "red.cfg", "r");
    if (!f) return;
    char line[128], mode[16] = "host", addr[64] = "";
    unsigned port = 7700, delay = 4;
    while (fgets(line, sizeof line, f)) {
        sscanf(line, "modo=%15s", mode); sscanf(line, "direccion=%63s", addr);
        sscanf(line, "puerto=%u", &port); sscanf(line, "retardo=%u", &delay);
    }
    fclose(f);
    logline("Red: red.cfg (%s %s:%u, retardo %u): conecta desde el menu\n", mode, addr, port, delay);
    ps2_menu_net_auto(strcmp(mode, "join") != 0, addr, port, delay);
}
/* Conectados (pestaña Multiplayer o red.cfg): el juego arranca en lockstep con
 * el mando 2 y la red marca las entradas de cada retrace (ls_frame). */
static void net_go(Ps2Hooks *hooks) {
    const Ps2NetStats *ns = ps2_net_stats();
    logline("Red: partida en red, jugador %u, retardo %u retraces\n", ns->player + 1, ns->delay);
    /* La partida del anfitrión, los dos cartuchos y el reloj común. */
    if (!ps2_netstate_apply(tpak_log)) logline("Red: el estado inicial no se pudo aplicar entero; puede desincronizarse\n");
    net_on = 1;
    ps2full_pads_present = 0x2;
    ps2_menu_online_begin();
    hooks->on_frame = ls_frame; hooks->task_wait = ls_task_wait;
    ps2full_set_lockstep(true);
}
static void ls_task_wait(void *user, int kind) {
    (void)user;
    if (kind == PS2_BUSY_GFX) { while (gfx_tasks_done != gfx_tasks_sent) wait_done("dibujo (lockstep)"); }
    else if (kind == PS2_BUSY_AUDIO) audio_wait();
}
/* sync-trace.txt ("desde hasta"): cada evento del hash en ese tramo de
 * retraces ("T retrace tipo a b c reloj"), como PS2FULL_SYNC_TRACE en el PC. */
extern void (*ps2full_sync_note)(char kind, uint32_t a, uint32_t b, uint32_t c, uint64_t when);
static unsigned long ls_trace_from = 1, ls_trace_to;
static void ls_note(char kind, uint32_t a, uint32_t b, uint32_t c, uint64_t when) {
    const unsigned long r = ps2full_status()->retraces;
    if (r < ls_trace_from || r > ls_trace_to) return;
    char line[80];
    int n = snprintf(line, sizeof line, "T %lu %c %08lX %08lX %08lX %llu\n", r, kind, (unsigned long)a,
                     (unsigned long)b, (unsigned long)c, (unsigned long long)when);
    if (n > 0) log_queue_put(&sync_q, line, (size_t)n);
}
static void ls_open(void) {
    ls_replay = fopen(DIR "lockstep-input.log", "r");
    if (!ls_replay) return;
    ls_on = true;
    ls_next();
    log_queue_open(&sync_q, LOGDIR "sync.log");
    FILE *t = fopen(DIR "sync-trace.txt", "r");
    if (t) { if (fscanf(t, "%lu %lu", &ls_trace_from, &ls_trace_to) == 2) ps2full_sync_note = ls_note; fclose(t); }
}

/* Cada arranque guarda los registros anteriores como *.prev.log, para que una
 * partida corta tras un cuelgue no borre la que importaba. */
static void keep_previous_logs(void) {
    static const char *const names[] = {"full-diagnostic", "input", "gfx"};
    char from[96], to[96];
    mkdir(LOGDIR, 0777);
    for (unsigned i = 0; i < 3; i++) {
        snprintf(from, sizeof from, LOGDIR "%s.log", names[i]);
        snprintf(to, sizeof to, LOGDIR "%s.prev.log", names[i]);
        remove(to);
        rename(from, to);
    }
    /* Las cachés, antes en la carpeta del juego: a cache/ la primera vez,
     * sin pisar las que ya estén allí (lo aprendido no se pierde). */
    static const char *const caches[] = {
        "rom-aprendidos.txt", "rom-aprendidos-es.txt", "rom-aprendidos-fr.txt", "rom-aprendidos-de.txt",
        "rom-aprendidos-it.txt", "rom-precarga.txt", "rom-fijos.txt", "vc-cache.txt" };
    mkdir(CACHEDIR, 0777);
    for (unsigned i = 0; i < sizeof caches / sizeof caches[0]; i++) {
        snprintf(from, sizeof from, DIR "%s", caches[i]);
        snprintf(to, sizeof to, CACHEDIR "%s", caches[i]);
        FILE *have = fopen(to, "r");
        if (have) fclose(have); else rename(from, to);
    }
}
/* Las teclas que siguen pulsadas al cerrar el menú del Transfer Pak no llegan
 * al juego hasta soltarlas (START de Resume no pausa la partida). */
static u32 menu_mask;
/* Una sección sigue en la lista de cargadas hasta que otro fragmento pisa su
 * memoria, aunque el juego ya la haya liberado: al salir del Mini-Game Park el
 * módulo del último minijuego (o la 200) se queda en la lista. La 197
 * (0x87F00000) se carga al entrar en el parque, al principio del montón de
 * fragmentos, y sigue viva en todos sus menús y minijuegos; el módulo de
 * cualquier otro modo (53, 38...) se carga en esa misma dirección y la pisa.
 * Sin ella, lo que quede de un minijuego es rancio: en una partida en red, la
 * 152 (Golbat) seguía listada en la selección de Pokémon del combate 2P y la
 * cruceta daba la del N64 en vez de los botones C. */
static bool minigame_park_loaded(const uint32_t *sec, unsigned ns) {
    for (unsigned i = 0; i < ns; i++) if (sec[i] == 197) return true;
    return false;
}
/* Código de un minijuego cargado: las secciones 146-188 son los doce módulos
 * enlazados en 0x86000000-0x86B00000 (146 Pichu, 152 Golbat...). */
static bool minigame_code_in(const uint32_t *sec, unsigned ns) {
    if (!minigame_park_loaded(sec, ns)) return false;
    for (unsigned i = 0; i < ns; i++) {
        switch (sec[i]) {
        case 146: case 152: case 155: case 158: case 161: case 164:
        case 167: case 170: case 173: case 182: case 185: case 188: return true;
        }
    }
    return false;
}
static bool minigame_code_loaded(void) {
    uint32_t sec[64]; unsigned ns = ps2full_loaded_sections(sec, 64);
    return minigame_code_in(sec, ns);
}
/* Mini-Game Park: its menus (sections 149, 194, 200) or a minigame's code.
 * 3D stays for battles only (psr_gpu_set_stereo_blocked): the slider turned
 * the minigame menus 3D, and with it on the Donphan minigame crashed. */
static bool minigame_area_loaded(void) {
    uint32_t sec[64]; unsigned ns = ps2full_loaded_sections(sec, 64);
    if (!minigame_park_loaded(sec, ns)) return false;
    for (unsigned i = 0; i < ns; i++)
        if (sec[i] == 149 || sec[i] == 194 || sec[i] == 200) return true;
    return minigame_code_in(sec, ns);
}
extern void psr_gpu_set_stereo_blocked(bool blocked);
/* Menu en la barra táctil de la Torre GB (ps2_menu_gb_tap_menu): como el
 * C-stick hacia arriba en el bucle principal (la N64 está parada mientras se
 * juega: no basta con pulsar C arriba en su mando). */
static bool gbn_tap_menu_req;
static void input(void) {
    menu_mask &= hidKeysHeld();
    u32 k = hidKeysHeld() & ~menu_mask;
    uint16_t b = 0;
    /* GB Tower: Y es del port y alterna, con un fundido y siempre arriba, la
     * imagen de la torre (marco) y la pantalla de la Game Boy sola, ampliada. */
    const Ps2Status *st = ps2full_status();
    const bool gbtower = st->gbtower_retrace && st->retraces - st->gbtower_retrace < 30;
    if (gbtower && (hidKeysDown() & KEY_Y)) psr_gpu_gbtower_next_view();
    if (k & KEY_A) b |= 0x8000;
    if (k & KEY_B) b |= 0x4000;
    if (k & KEY_ZL) b |= 0x2000;                       /* Z (X es la captura del port) */
    if (k & KEY_START) b |= 0x1000;
    if (k & KEY_L) b |= 0x0020;
    if (k & KEY_R) b |= 0x0010;
    if (gbtower) {
        /* En el emulador de Game Boy, como en Stadium 1 (map_gbtower): la
         * cruceta y el circle pad son la cruceta de la Game Boy (la del N64),
         * el C-stick los botones C (C arriba abre el menú del GB Tower, C
         * derecha es velocidad x2) y SELECT el botón que el emulador lee como
         * SELECT (L del N64, el de Stadium 1 por defecto). */
        if (k & KEY_SELECT) b |= 0x0020;
        if (k & KEY_DUP) b |= 0x0800;
        if (k & KEY_DDOWN) b |= 0x0400;
        if (k & KEY_DLEFT) b |= 0x0200;
        if (k & KEY_DRIGHT) b |= 0x0100;
        if (k & KEY_CSTICK_UP) b |= 0x0008;
        if (k & KEY_CSTICK_DOWN) b |= 0x0004;
        if (k & KEY_CSTICK_LEFT) b |= 0x0002;
        if (k & KEY_CSTICK_RIGHT) b |= 0x0001;
    } else if (minigame_code_loaded()) {
        /* En los minijuegos la cruceta del 3DS es la del N64: Pokéfútbol Furret,
         * la Central de Energía de Pichu y la Carrera Remolino se juegan con
         * ella (sus instrucciones la piden) y ninguno usa los botones C. */
        if (k & KEY_DUP) b |= 0x0800;
        if (k & KEY_DDOWN) b |= 0x0400;
        if (k & KEY_DLEFT) b |= 0x0200;
        if (k & KEY_DRIGHT) b |= 0x0100;
        if (k & KEY_Y) b |= 0x0004;
        if (k & KEY_CSTICK_UP) b |= 0x0800;
        if (k & KEY_CSTICK_DOWN) b |= 0x0400;
        if (k & KEY_CSTICK_LEFT) b |= 0x0200;
        if (k & KEY_CSTICK_RIGHT) b |= 0x0100;
    } else {
        /* Mismo mapeo que Stadium 1 (psr_input_map_3ds): la cruceta da los botones C
         * que usan los menús y los combates, y el C-stick del New 3DS la cruceta. */
        if (k & KEY_DUP) b |= 0x0008;                      /* C arriba */
        if (k & KEY_DDOWN) b |= 0x0004;                    /* C abajo */
        if (k & KEY_Y) b |= 0x0004;
        if (k & KEY_DLEFT) b |= 0x0002;                    /* C izquierda */
        if (k & KEY_DRIGHT) b |= 0x0001;                   /* C derecha */
        if (k & KEY_CSTICK_UP) b |= 0x0800;                /* cruceta del N64 */
        if (k & KEY_CSTICK_DOWN) b |= 0x0400;
        if (k & KEY_CSTICK_LEFT) b |= 0x0200;
        if (k & KEY_CSTICK_RIGHT) b |= 0x0100;
    }
    circlePosition c;
    hidCircleRead(&c);
    int x = c.dx * 80 / 156, y = c.dy * 80 / 156;
    if (x < -80) x = -80;
    if (x > 80) x = 80;
    if (y < -80) y = -80;
    if (y > 80) y = 80;
    ps2full_stick_x = (int8_t)x;
    ps2full_stick_y = (int8_t)y;
    /* Los menús de Stadium 2 solo leen la cruceta del N64: el circle pad la
     * pulsa también, como en Stadium 1, pasada la mitad del recorrido (38 de
     * 80) y suelta por debajo de 28, para no rebotar en el borde. Donde el
     * juego lee el stick analógico lo sigue recibiendo igual. */
    static bool up, down, left, right;
    up = y >= (up ? 28 : 38); down = y <= (down ? -28 : -38);
    right = x >= (right ? 28 : 38); left = x <= (left ? -28 : -38);
    if (up) b |= 0x0800;
    if (down) b |= 0x0400;
    if (left) b |= 0x0200;
    if (right) b |= 0x0100;
    ps2full_buttons = b;
}

/* La ROM se prepara (caché, bloques fijos, precarga del final) en este hilo
 * mientras el menú del Transfer Pak está en pantalla, como en Stadium 1: al
 * pulsar Start game el juego arranca tras el fundido sin otra espera. */
static Ps2Rom rom;
static volatile bool rom_ok, rom_done;
static const char *rom_problem;   /* por qué la ROM elegida no vale (ps2_rom_check) */
static void *rom_extra;
static void *rom_kept_cache;   /* la caché del idioma anterior, para el nuevo */
static size_t rom_kept_bytes;
static void rom_load_worker(void *arg) {
    const uint64_t t0 = svcGetSystemTick();
    logline("ROM: %s\n", rom_file);
    rom_archives_read();
    uint8_t *ram = arg;
    rom_problem = ps2_rom_check(rom_file, rom_language);
    if (rom_problem) logline("ROM: %s %s\n", rom_file + sizeof DIR - 1, rom_problem);
    bool ok = ram && !rom_problem && ps2_rom_init(&rom) && ps2_rom_add(&rom, rom_file, 0, 0x04000000u);
    /* 24 MiB de caché de la ROM: cada lectura de la SD cuesta milisegundos. */
    if (ok) {
        unsigned mib = 0;
        /* 12 MiB más en memoria lineal (las texturas dejan al menos ~18 MiB libres). */
        size_t extra_bytes = (size_t)12 << 20;
        void *extra = rom_extra = linearAlloc(extra_bytes);
        if (!extra) extra_bytes = 0;
        /* 32 MiB del montón si caben: con 24 la precarga de 24 MiB (final de la
         * ROM) dejaba ~12 MiB para los 40 de la zona baja, y cada minijuego
         * expulsaba al anterior: al entrar y salir, 10-35 lecturas de la SD de
         * ~5,5 ms seguidas. El montón libre mínimo medido era ~12,9 MiB. */
        /* Al cambiar de idioma, la memoria de la caché anterior (rom_reload). */
        if (rom_kept_cache) {
            if (ps2_rom_cache_buf(&rom, rom_kept_cache, rom_kept_bytes, extra, extra_bytes)) mib = (unsigned)(rom_kept_bytes >> 20);
            else free(rom_kept_cache);
            rom_kept_cache = NULL;
        }
        for (unsigned try_mib = 32; try_mib >= 8 && !mib; try_mib -= 8)
            if (ps2_rom_cache_ex(&rom, (size_t)try_mib << 20, extra, extra_bytes)) mib = try_mib;
        if (mib && extra) mib += 12; else if (extra) { linearFree(extra); rom_extra = NULL; }
        if (mib) logline("Cache de ROM: %u MiB\n", mib); else logline("Cache de ROM: no disponible\n");
        /* Varios FILE para los fallos: prueba contra las lecturas de ~150 ms al
         * cargar Pokémon (rom-handles.txt en la SD con un número cambia cuántos; 0 = uno). */
        unsigned want = 8;
        FILE *hf = fopen(DIR "rom-handles.txt", "r");
        if (hf) { if (fscanf(hf, "%u", &want) != 1) want = 8; fclose(hf); }
        rom.ticks = platform_ticks;
        rom.on_miss = rom_on_miss;
        log_rom_reads = &rom.reads;   /* el hilo de registros no escribe mientras se lee la ROM */
        logline("Lectores de ROM: %u\n", want ? ps2_rom_handles(&rom, rom_file, want) : 0u);
        /* Lectura anticipada de bloques seguidos (rom-avance.txt con un número;
         * 1 = sin ella, por defecto). La SD va a ~10 MB/s: 8 bloques de una vez
         * tardan ~25 ms frente a ~5 de uno, así que sólo ahorra si se usan todos,
         * y al lanzar una Poké Ball no compensó (692 ms frente a 664). */
        unsigned ahead = 1;
        FILE *af = fopen(DIR "rom-avance.txt", "r");
        if (af) { if (fscanf(af, "%u", &ahead) != 1) ahead = 1; fclose(af); }
        if (ahead > 1) logline("Lectura anticipada de ROM: %u bloques de 32 KiB\n", ps2_rom_readahead(&rom, ahead));
        /* Bloques fijos: algunas lecturas de la SD tardan 130-170 ms en vez de 5,
         * y casi siempre en los mismos bloques (al lanzar una Poké Ball,
         * 0x17F0000 y 0x17F8000, ~320 ms de los ~690 de espera). Se leen al
         * arrancar y no salen de la caché: los de esta lista (los lentos más de
         * una vez en los registros de port/hardware) y los de rom-fijos.txt. */
        if (mib) {
            static const uint32_t known[] = {
                0x00E8000, 0x0670000, 0x0678000, 0x0FC8000, 0x1288000, 0x1308000, 0x1408000,
                0x1718000, 0x1720000, 0x1728000, 0x1748000, 0x17E0000, 0x17F0000, 0x17F8000,
                0x1838000, 0x1858000, 0x1CB8000, 0x27C8000, 0x27F8000, 0x29D8000,
                /* Todo lo que el juego lee de la SD al lanzar una Poké Ball (replay de
                 * PC, port/tools/rom_cache_sim.py): las lentas caen cada vez en
                 * bloques distintos de este grupo (0x498000, 0x5D0000...). */
                0x0368000, 0x0370000, 0x0378000, 0x0380000, 0x0388000, 0x0390000, 0x0398000,
                0x03A0000, 0x03A8000, 0x03B0000, 0x03B8000, 0x03C0000, 0x03C8000, 0x03D0000,
                0x03D8000, 0x03E0000, 0x03E8000, 0x03F0000, 0x03F8000, 0x0400000, 0x0408000,
                0x0410000, 0x0498000, 0x04A0000, 0x04B8000, 0x04C8000, 0x05C8000, 0x05D0000,
                0x0608000, 0x0668000, 0x0878000, 0x14E0000, 0x16D8000, 0x2680000, 0x27A0000,
                0x27A8000,
                /* Lecturas de 130-155 ms en combate (registros del 17-11-2026): los
                 * mismos bloques en cada partida, con o sin escrituras a la SD a
                 * la vez (lo lento es dónde caen en el archivo, no el momento). */
                0x1808000, 0x1740000, 0x04D0000, 0x08E0000, 0x1760000, 0x1770000,
                0x17A8000, 0x17C8000, 0x17D8000, 0x14F8000, 0x08E8000, 0x1768000,
                /* Al sacar un shiny (8 sesiones del 17-11-2026): un fallo de ~5,5 ms
                 * en el hilo del juego justo en el tirón, siempre en uno de estos. */
                0x0C88000, 0x0C90000,
                /* Al entrar al laboratorio (secciones 107, 116 y 119; registro del
                 * 18-11-2026): 5 fallos de 57-188 ms, ~0,5 s parado, a la vez que se
                 * escribía una partida de la VC; y antes, al acercarse, 0x168000,
                 * 0x170000 y 0x1D8000. Mismas posiciones en la ROM USA y la española. */
                0x0168000, 0x0170000, 0x01B8000, 0x01C0000, 0x01C8000, 0x01D0000,
                0x01D8000, 0x1000000,
                /* Lenta 5 veces en registros antiguos de la USA (archivo 1). */
                0x1B20000,
                /* Al empezar un combate (sección 242; italiana y alemana, 20-11-2026):
                 * siempre 0x14E8000 (o luego 0x14F0000) lenta (~120 ms) junto a 0x1660000-0x1670000;
                 * y una vez 0x27C0000. Datos iguales en todas las ROMs. */
                0x14E8000, 0x14F0000, 0x1660000, 0x1668000, 0x1670000, 0x27C0000,
                /* Española: 149 ms en un menú (20-11-2026) y lenta en otro registro anterior. */
                0x1538000,
            };
            rom.pin_max = 160;
            const uint64_t p0 = svcGetSystemTick();
            uint32_t to[2];
            for (unsigned i = 0; i < sizeof known / sizeof known[0]; i++)
                for (unsigned j = 0, k = rom_map(known[i], to); j < k; j++) ps2_rom_pin(&rom, to[j]);
            /* El archivo 0 entero, en posiciones del archivo (sin trasladar): casi
             * todas las lecturas lentas de los registros de las cinco ROMs caen
             * ahí, y algunas en la misma posición en varias (0x1808000 en la USA,
             * la española y la italiana; 0x1820000 en la española y la alemana)
             * aunque en las híbridas los datos estén desplazados -0xC000. Cubre
             * el archivo en la USA (0x1718000) y en las híbridas (0x170C000). */
            for (uint32_t off = 0x1708000u; off < 0x1898000u; off += 0x8000u) ps2_rom_pin(&rom, off);
            unsigned learned = 0;
            FILE *pf = fopen(CACHEDIR "rom-fijos.txt", "r");
            if (pf) {
                unsigned long off;
                while (fscanf(pf, "%lx", &off) == 1)
                    for (unsigned j = 0, k = rom_map((uint32_t)off, to); j < k; j++) if (ps2_rom_pin(&rom, to[j])) learned++;
                fclose(pf);
            }
            /* Sin aprender bloques nuevos: los lentos cambian de una partida a otra
             * (la SD ocupada escribiendo los registros, ver log_worker), y anotar
             * cada uno era otra escritura a la SD en mitad de las lecturas. */
            logline("Bloques de ROM fijos: %u (%u de rom-fijos.txt) en %.0f ms\n", rom.pins, learned,
                    (svcGetSystemTick() - p0) / (SYSCLOCK_ARM11 / 1000.0));
        }
        /* Los Pokémon de la intro y de la selección están al final de la ROM; ahí una
         * lectura de 32 KiB tardaba ~150 ms en vez de 5. Se leen antes de arrancar. */
        if (mib >= 32) {
            uint64_t t0 = svcGetSystemTick();
            unsigned n = ps2_rom_preload(&rom, 0x02800000u, 0x04000000u);
            logline("Precarga de ROM: %u KiB en %.0f ms, lineal libre %lu KiB\n", n * 32u,
                    (svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000.0), (unsigned long)(linearSpaceFree() / 1024));
        }
        /* Lectura anticipada en segundo plano (sin-precarga.txt la quita). */
        FILE *nf = fopen(DIR "sin-precarga.txt", "rb");
        if (nf) fclose(nf);
        if (mib && !nf) {
            LightLock_Init(&rom_cache_lock);
            rom.lock = rom_lock_fn; rom.unlock = rom_unlock_fn; rom.lock_ctx = &rom_cache_lock;
            ahead_rom = &rom;
            rom.learn_on = true;
            ahead_thread = threadCreate(ahead_worker, NULL, 16 * 1024, 0x3F, 0, false);
            if (!ahead_thread) logline("Lectura anticipada de ROM: sin hilo\n");
        }
    }
    logline("ROM preparada en segundo plano: %s en %.0f ms\n", ok ? "OK" : "error",
            (svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000.0));
    rom_ok = ok;
    __sync_synchronize();
    rom_done = true;
}
/* Lista para empezar: la del idioma que el menú tiene elegido ahora. */
static bool rom_ready(void) { return rom_done && ps2_menu_language() == rom_language; }

/* Partida en red desde la pestaña Multiplayer (ps2_tpak_menu.h). El menú
 * llama a menu_net_poll en cada cuadro: primero espera a la ROM, abre
 * stadium2.fla (la identidad la incluye; luego no se vuelve a abrir), y
 * después conecta con ps2_net_connect_poll sin bloquear. */
static const char *net_adapters;   /* ps2_net_ident: adaptadores C desactivados */
static bool net_flash_open;
static Ps2MenuNetRequest net_rq;   /* copia, con sus textos */
static char net_addr[64], net_room[32], net_pass[24], net_player[24];
static uint32_t net_game_hash;
static int net_game_language = -1;
static int net_step;               /* 0 nada, 1 preparando, 2 conectando, 3 conectado */
static Ps2NetIo net_io;            /* el transporte abierto y la identidad, para volver a esperar */
static Ps2NetIdent net_id;
static Ps2MenuNetState net_fail(char *why, unsigned size, const char *text) {
    if (why && size) snprintf(why, size, "%s", text);
    net_step = 0;
    return PS2_MENU_NET_FAILED;
}
static bool menu_net_begin(const Ps2MenuNetRequest *rq, char *why, unsigned size) {
    (void)why; (void)size;
    net_rq = *rq;
    snprintf(net_addr, sizeof net_addr, "%s", rq->address ? rq->address : "");
    snprintf(net_room, sizeof net_room, "%s", rq->room ? rq->room : "");
    snprintf(net_pass, sizeof net_pass, "%s", rq->password ? rq->password : "");
    snprintf(net_player, sizeof net_player, "%s", rq->player ? rq->player : "");
    net_rq.address = net_addr; net_rq.room = net_room; net_rq.password = net_pass; net_rq.player = net_player;
    net_step = 1;
    return true;
}
/* La partida (stadium2.fla) abierta una vez, para la identidad. */
static bool net_open_flash(void) {
    if (!net_flash_open && ps2_saves_open(DIR "stadium2.fla", tpak_log)) net_flash_open = true;
    return net_flash_open;
}
/* La identidad en un número para la lista de salas; 0 hasta que la ROM esté. */
static uint32_t menu_net_game(void) {
    if (!rom_ready() || !rom_ok || !net_open_flash()) return 0;
    if (net_game_language != rom_language || !net_game_hash) {
        Ps2NetIdent id;
        ps2_net_ident(&id, &rom, net_adapters);
        net_game_hash = ps2_net_ident_hash(&id);
        net_game_language = rom_language;
    }
    return net_game_hash;
}
static Ps2MenuNetState menu_net_poll(char *why, unsigned size) {
    if (net_step == 1) {
        if (!rom_ready()) return PS2_MENU_NET_PREPARING;
        if (!rom_ok) return net_fail(why, size, "The ROM could not be loaded.");
        if (!net_open_flash()) return net_fail(why, size, "stadium2.fla could not be loaded.");
        Ps2NetIdent id;
        ps2_net_ident(&id, &rom, net_adapters);
        logline("Red: identidad build %08lX ROM %08lX partida %08lX paks %08lX\n", (unsigned long)id.build,
                (unsigned long)id.rom, (unsigned long)id.flash, (unsigned long)id.tpak);
        const bool host = net_rq.kind == PS2_MENU_NET_DIRECT_HOST || net_rq.kind == PS2_MENU_NET_ROOM_CREATE;
        const bool room = net_rq.kind == PS2_MENU_NET_ROOM_CREATE || net_rq.kind == PS2_MENU_NET_ROOM_JOIN;
        Ps2NetIo io;
        const bool opened = room ? ps2_net_room_open(&io, net_addr, net_rq.port, host, net_room, net_pass, net_rq.private_room,
                                                     net_player, ps2_menu_language(), ps2_net_ident_hash(&id), net_log)
                                 : ps2_net_udp_open(&io, host, net_addr, net_rq.port, net_log);
        if (!opened) {
            ps2_net_udp_close();
            char text[96];
            if (room) snprintf(text, sizeof text, "Could not reach the server %s. Is Wi-Fi on?", net_addr);
            else if (host) snprintf(text, sizeof text, "Could not open UDP port %u. Is Wi-Fi on?", net_rq.port);
            else snprintf(text, sizeof text, "Could not use the address %s. Is Wi-Fi on?", net_addr);
            return net_fail(why, size, text);
        }
        ps2_net_set_name(net_player);
        net_io = io; net_id = id;
        ps2_net_connect_begin(&io, host ? 0 : 1, net_rq.delay, &id);
        net_step = 2;
        return PS2_MENU_NET_WAITING;
    }
    if (net_step == 2) {
        const Ps2NetState st = ps2_net_connect_poll(0);   /* hasta que se cancele */
        if (st == PS2_NET_CONNECTING) return PS2_MENU_NET_WAITING;
        if (st == PS2_NET_PLAYING) { net_step = 3; return PS2_MENU_NET_CONNECTED; }
        /* La sala dice por qué no (contraseña, llena, otro juego...). */
        const int room_error = ps2_net_room_error();
        ps2_net_udp_close();
        if (room_error) {
            static const char *const rtext[] = {
                "", "There is already a room with that name.", "That room does not exist (any more).",
                "Wrong password.", "That room is full.", "That room uses another ROM or port version.",
                "The server runs another version.", "The server is full.", "That room name is not valid.",
            };
            return net_fail(why, size, room_error < (int)(sizeof rtext / sizeof *rtext) ? rtext[room_error] : "The server said no.");
        }
        static const char *const text[] = {
            [PS2_NET_FAIL_NONE] = "Could not connect.",
            [PS2_NET_FAIL_NO_REPLY] = "No answer from the other player.",
            [PS2_NET_FAIL_SOCKET] = "Network error. Check the Wi-Fi.",
            [PS2_NET_FAIL_SAME_PLAYER] = "Both chose the same mode: one must host and the other join.",
            [PS2_NET_FAIL_VERSION] = "The other player has another version of the port.",
            [PS2_NET_FAIL_BUILD] = "The other player has another build or native-off.txt.",
            [PS2_NET_FAIL_ROM] = "The ROM does not match (same language on both?).",
            [PS2_NET_FAIL_FLASH] = "The save (stadium2.fla) does not match.",
            [PS2_NET_FAIL_TPAK] = "The Transfer Paks do not match.",
            [PS2_NET_FAIL_CANCELLED] = "Cancelled.",
        };
        const unsigned fail = ps2_net_stats()->fail;
        return net_fail(why, size, fail < sizeof text / sizeof text[0] ? text[fail] : text[0]);
    }
    return net_step == 3 ? PS2_MENU_NET_CONNECTED : PS2_MENU_NET_IDLE;
}
/* El invitado se fue de la sala previa: la misma sala (o el mismo puerto)
 * vuelve a esperar a alguien. */
static bool menu_net_rewait(void) {
    const bool host = net_rq.kind == PS2_MENU_NET_DIRECT_HOST || net_rq.kind == PS2_MENU_NET_ROOM_CREATE;
    if (net_step != 3 || !host) return false;
    ps2_net_udp_forget_peer();
    ps2_net_connect_begin(&net_io, 0, net_rq.delay, &net_id);
    net_step = 2;
    logline("Red: el jugador 2 se fue de la sala previa; esperando a otro\n");
    return true;
}
static void menu_net_cancel(void) {
    if (net_step == 2) { ps2_net_connect_cancel(); ps2_net_udp_close(); }
    else if (net_step == 3) { ps2_net_close(); ps2_net_udp_close(); }   /* desde la sala previa */
    net_step = 0;
}
static bool menu_net_ip(char *out, unsigned size) { return ps2_net_udp_local_ip(out, size); }
/* Cierra la ROM preparada y prepara la del idioma elegido (unos segundos). */
static void rom_reload(uint8_t *ram) {
    if (ahead_thread) { ahead_quit = true; threadJoin(ahead_thread, U64_MAX); threadFree(ahead_thread); ahead_thread = NULL; }
    ahead_rom = NULL; ahead_quit = false;
    rom_planned_ready = false; rom_learned_total = 0;
    memset(rom_planned, 0, sizeof rom_planned);
    rom_kept_cache = ps2_rom_take_cache(&rom, &rom_kept_bytes);
    ps2_rom_close(&rom);
    if (rom_extra) { linearFree(rom_extra); rom_extra = NULL; }
    rom_ok = rom_done = false;
    rom_choose(ps2_menu_language());
    rom_load_worker(ram);
}
/* Hilo de la ROM mientras el menú está abierto: la prepara y, si el idioma
 * cambia en el menú, cierra la anterior y prepara la nueva en ese momento,
 * no al pulsar Start game (que espera con "Loading the game..."). */
static volatile bool rom_menu_open = true;
static void rom_menu_worker(void *arg) {
    rom_load_worker(arg);
    while (rom_menu_open) {
        if (ps2_menu_language() != rom_language) rom_reload(arg);
        else svcSleepThread(50000000ll);
    }
}
/* La preparación de la ROM (rom_menu_worker), una vez, con el idioma del menú:
 * desde ps2_menu_config_ready o, si el menú no llegó a llamarlo, tras su arranque. */
static uint8_t *rom_boot_ram;
static Thread rom_boot_thread;
static bool rom_boot_started;
static void rom_start(void) {
    if (rom_boot_started) return;
    rom_boot_started = true;
    rom_choose(ps2_menu_language());
    rom_boot_thread = threadCreate(rom_menu_worker, rom_boot_ram, 32 * 1024, 0x31, -2, false);
    if (!rom_boot_thread) rom_load_worker(rom_boot_ram);
}
static uint32_t gbn_fb[2];   /* los dos últimos framebuffers distintos del GB Tower */
static unsigned gbn_flip;
static bool gbn_sound;       /* canal 1 de NDSP preparado */
/* C arriba con Gambatte: la partida se pasa al GB Tower y la N64 sigue con su
 * menú (Continuar, Salir, Ayuda/Opciones). Al cerrarlo con la torre aún
 * emulando, Gambatte sigue donde estaba; si la torre se cierra, se descarta. */
static bool gbn_menu, gbn_menu_seen;
static uint32_t gbn_menu_since;
static unsigned gbn_cup;     /* retraces que el juego aún recibe C arriba */
/* Arranque directo (ps2_gbnative.h): Gambatte ya juega y la N64 sigue corriendo
 * la torre sin su CPU GB hasta que quita su barra; luego, la N64 parada. */
static bool gbn_shadow;
static uint32_t gbn_shadow_since, gbn_watch_fb;
/* La torre mostraba "Cargando..." al arrancar Gambatte. Con un cartucho de
 * Game Boy clásica (Rojo) ya muestra "a Menú": no habrá cambio de barra que
 * esperar, y la N64 se para en cuanto su marco deja de fundirse. */
static bool gbn_shadow_loading;
static bool gbn_playing(void) { return ps2_gbn_active() && !gbn_menu && !gbn_shadow; }
/* Cuándo acabó la barra de carga de la torre (arranque directo), para la barra
 * táctil de abajo (ps2_menu_gb_ready_ms): ms desde entonces, -1 si aún no. */
static uint64_t gbn_ready_at;
static int gbn_ready_ms(void) {
    if (!ps2_gbn_active() || gbn_shadow) return -1;
    if (!gbn_ready_at) return 100000;   /* sin arranque directo (gb-directo-off.txt): ya está */
    const uint64_t d = osGetTime() - gbn_ready_at;
    return d > 100000u ? 100000 : (int)d;
}
/* Botones de la N64 a los de la Game Boy. */
/* START y SELECT, como los tenga asignados la torre en Ajustes: dos máscaras de
 * botones del N64 en la sección 276 + 0x2FCAA (START) y + 0x2FCAC (SELECT),
 * que su emulador lee en 0x81507070 (el resto de botones va fijo). Antes se
 * usaban START y L siempre: con SELECT en R, R no hacía nada en Gambatte. */
static uint16_t gbn_tower_mask(uint32_t offset, uint16_t fallback) {
    const uint32_t base = ps2full_section_base(276);
    const uint8_t *m = ps2full_ram();
    if (!base || !m) return fallback;
    const uint32_t a = base + offset;
    uint16_t v; memcpy(&v, m + ((a & 0x7ffffeu) ^ 2u), 2);
    return v ? v : fallback;
}
static unsigned gbn_buttons(uint16_t n) {
    unsigned b = 0;
    if (n & 0x8000) b |= GBN_A;
    if (n & 0x4000) b |= GBN_B;
    /* START del 3DS (START del N64) siempre, y además el asignado (en la partida
     * del usuario, C izquierda: 0x0002). */
    if (n & (0x1000 | gbn_tower_mask(0x2FCAA, 0x1000))) b |= GBN_START;
    if (n & gbn_tower_mask(0x2FCAC, 0x0020)) b |= GBN_SELECT;
    if (n & 0x0800) b |= GBN_UP;
    if (n & 0x0400) b |= GBN_DOWN;
    if (n & 0x0200) b |= GBN_LEFT;
    if (n & 0x0100) b |= GBN_RIGHT;
    return b;
}
/* Los cuadros de Game Boy de esta vuelta: los que pida la cola de audio, como
 * mucho 2 (uno sin audio). Tras una pausa la cola se rellena con silencio:
 * recuperarla con cuadros de Game Boy se veía como un acelerón.
 * Arranque directo (shadow): la N64 de la torre sigue corriendo ~2 s (de la
 * BIOS de GBC a la pantalla de Game Freak) y una vuelta puede tardar más que
 * los ~36 ms de sonido de 2 cuadros: la cola se vaciaba y se oían cortes.
 * Ahí la cola es más larga (GBN_QUEUE_SHADOW, prellenada con silencio) y se
 * recupera con hasta 4 cuadros por vuelta. */
enum { GBN_QUEUE_SHADOW = 6 };
/* Diagnóstico del sonido en el arranque directo (se anota al parar la N64):
 * la cola más baja al empezar cada vuelta, cuántas veces estaba vacía, la
 * vuelta más larga y los cuadros de Game Boy generados. */
static unsigned gbn_st_minq = 99, gbn_st_empty, gbn_st_frames, gbn_st_calls, gbn_st_gap_ms;
static uint64_t gbn_st_last;
static unsigned gbn_st_play_frames[3];   /* vueltas de la partida con 0, 1 y 2 cuadros de Game Boy */
static void gbn_stats_reset(void) { gbn_st_minq = 99; gbn_st_empty = gbn_st_frames = gbn_st_calls = gbn_st_gap_ms = 0; gbn_st_last = 0; }
/* gb/gb-speed.txt con 1 (Doduo) o 2 (Dodrio): esa velocidad aunque la torre
 * no la tenga desbloqueada, para probarla. -1: aún sin mirar; 0: sin archivo. */
static int gbn_speed_force = -1;
static unsigned gbn_speed(void) {
    if (gbn_speed_force < 0) {
        FILE *f = fopen(DIR "gb/gb-speed.txt", "rb"); int v = 0;
        if (f) { if (fscanf(f, "%d", &v) != 1) v = 0; fclose(f); }
        gbn_speed_force = v >= 1 && v <= 2 ? v : 0;
        if (gbn_speed_force) logline("GB nativo: velocidad forzada %d (gb/gb-speed.txt)\n", gbn_speed_force);
    }
    return gbn_speed_force ? (unsigned)gbn_speed_force : ps2_gbtower_speed();
}
/* Las velocidades desbloqueadas para este juego: la torre arranca en la que
 * dice la partida (Torre Doduo o Dodrio, 0 si aún no; la del 100 % entra en 2),
 * así que es la que tiene al abrirse, antes de que la barra la cambie. Se mira
 * una vez por visita (gbn_top_known se borra al cerrar la torre). */
static bool gbn_top_known;
static unsigned gbn_top;
static unsigned gbn_speed_top(void) {
    if (!ps2_gbn_active()) return 0;
    if (!gbn_top_known) {
        const unsigned v = ps2_gbtower_speed();
        gbn_top = v <= 2 ? v : 0; gbn_top_known = true;
        logline("GB nativo: velocidades desbloqueadas hasta %u\n", gbn_top);
    }
    const unsigned f = gbn_speed_force > 0 ? (unsigned)gbn_speed_force : 0u;
    return f > gbn_top ? f : gbn_top;
}
/* La barra táctil de la pantalla inferior (menú del port): Menu y las velocidades. */
static void gbn_tap_menu(void) { gbn_tap_menu_req = true; }
static void gbn_set_speed(unsigned v) {
    gbn_speed_force = 0;   /* elegida a mano: gb-speed.txt ya no manda */
    ps2_gbtower_set_speed(v);
    logline("GB nativo: velocidad %u desde la barra\n", v);
}
static void gbn_run_frames(unsigned b, bool shadow) {
    const unsigned queue = shadow ? GBN_QUEUE_SHADOW : GBN_QUEUE, most = shadow ? 4u : 2u;
    if (gbn_resync) { gbn_resync = false; if (gbn_sound) gbn_audio_silence(queue - 1); }
    if (shadow && gbn_sound) {
        const uint64_t now = osGetTime();
        if (gbn_st_last && now - gbn_st_last > gbn_st_gap_ms) gbn_st_gap_ms = (unsigned)(now - gbn_st_last);
        gbn_st_last = now;
        const unsigned q = gbn_queued();
        if (gbn_st_calls && q < gbn_st_minq) gbn_st_minq = q;
        if (gbn_st_calls && !q) gbn_st_empty++;
        gbn_st_calls++;
    }
    if (!shadow && gbn_sound) {
        /* Partida: un cuadro de Game Boy por VBlank. La cola se mide en muestras
         * (no en buffers de 1024, ~1,9 cuadros): medida en buffers, casi la
         * mitad de las vueltas hacían 2 cuadros y la otra mitad 0 (~30 fps a
         * saltos). Solo se añade o quita un cuadro cuando la cola se aparta del
         * margen (la Game Boy va a 59,73 Hz y la pantalla a ~59,83 Hz). */
        const unsigned q = gbn_queued();
        const int level = (int)(q * GBN_BUF_SAMPLES) - (q ? (int)ndspChnGetSamplePos(1) : 0) + (int)ps2_gbn_audio_pending();
        const unsigned n = level > GBN_BUF_SAMPLES * 9 / 2 ? 0u : level < GBN_BUF_SAMPLES * 5 / 2 ? 2u : 1u;
        gbn_st_play_frames[n]++;
        /* Con Torre Doduo o Dodrio, cada uno de esos cuadros son varios de
         * Game Boy (ps2_gbn_speed_frames) con el sonido acelerado. */
        ps2_gbn_set_speed(gbn_speed());
        for (unsigned i = 0; i < n; i++) {
            for (unsigned k = ps2_gbn_speed_frames(); k; k--) ps2_gbn_frame(b);
            gbn_audio_push();
        }
        return;
    }
    for (unsigned i = 0; i < most && (!gbn_sound || gbn_queued() < queue); i++) {
        ps2_gbn_frame(b);
        if (shadow) gbn_st_frames++;
        if (gbn_sound) gbn_audio_push();
        if (!gbn_sound) break;   /* sin audio: un cuadro por VBlank */
    }
}
/* Cuántas vueltas de la partida hicieron 0, 1 y 2 cuadros (se anota al abrir el menú de la torre). */
static void gbn_play_log(void) {
    const unsigned *f = gbn_st_play_frames;
    if (f[0] + f[1] + f[2]) logline("GB nativo: cuadros por VBlank: 0 x%u, 1 x%u, 2 x%u\n", f[0], f[1], f[2]);
    gbn_st_play_frames[0] = gbn_st_play_frames[1] = gbn_st_play_frames[2] = 0;
}
static void gbn_log(const char *line) { logline("%s\n", line); }
static void gpu_pause_for_menu(void) {
    if (!gpu) return;
    GfxCmd c = {.kind = GFX_PAUSE};
    gfx_submit(&c);
    gfx_wait(NULL);
}

/* Volver al menú del port tras una partida en red: el proceso se cierra y se
 * lanza otra vez. Con el cargador de .3dsx de Luma (Rosalina), al salir una
 * aplicación casera el sistema recarga el título anfitrión y el cargador abre
 * el .3dsx que tenga apuntado (por defecto, el menú Homebrew): basta apuntarlo
 * a este mismo archivo (hb:ldr, SetTarget y SetArgv, como hace el menú
 * Homebrew al lanzar algo) y pedir el reinicio a APT. Sin ruta propia o sin
 * hb:ldr (emuladores), se queda en una salida normal. */
static char app_path[256];
static aptHookCookie apt_log_cookie;
static void apt_log(APT_HookType hook, void *param) {
    (void)param;
    /* Al ir al menú HOME (o al reposo) el sistema copia la pantalla superior
     * para su vista previa: antes, lo que el hilo gráfico tenga en la cola y
     * la presentación pendiente, terminados, y nada enlazado a la pantalla,
     * como al abrir el menú del port. Sin esto la copia salía con una franja
     * de basura a la izquierda. */
    if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP) gpu_pause_for_menu();
    static const char *const names[] = {"suspendido (HOME)", "reanudado", "reposo", "despierta", "cierre"};
    if ((unsigned)hook < sizeof names / sizeof names[0]) logline("APT: %s\n", names[hook]);
}
/* Pantalla inferior: sin rótulo de arranque. La consola se abre solo cuando
 * hay algo que el jugador tiene que leer (ROM o partida que faltan, fallo,
 * cambios sin guardar); todo va también a full-diagnostic.log. */
static bool console_on;
static void screen_msg(const char *fmt, ...) {
    char text[300];
    va_list ap; va_start(ap, fmt); vsnprintf(text, sizeof text, fmt, ap); va_end(ap);
    if (!console_on) { consoleInit(GFX_BOTTOM, NULL); console_on = true; }
    fputs(text, stdout);
    const char *plain = text[0] == '\x1b' ? strchr(text, 'H') + 1 : text;   /* sin la posición del cursor */
    logline("Pantalla: %s%s", plain, plain[0] && plain[strlen(plain) - 1] == '\n' ? "" : "\n");
}
/* El menú va a dibujar la pantalla superior: el Pikachu se funde a negro en
 * medio segundo y después el menú aparece. */
static uint64_t boot_ms;
/* La ROM se prepara desde que el menú leyó la configuración (rom_start); el
 * Pikachu sigue hasta que está lista, como mucho 20 s: con el menú ya a la
 * vista, Start game esperaba a la ROM unos segundos y parecía no responder. */
static void loading_claim(void) {
    if (!ps2_loading_active()) return;
    const uint64_t w0 = osGetTime();
    while (!rom_done && osGetTime() - w0 < 20000 && aptMainLoop()) svcSleepThread(20000000ll);
    logline("Carga hasta el menu: %lu ms, %lu esperando a la ROM (+0,5 s de fundido)\n",
            (unsigned long)(osGetTime() - boot_ms), (unsigned long)(osGetTime() - w0));
    ps2_loading_fade(500);
    ps2_loading_stop();
}
/* Montón libre de verdad, en KiB: los huecos de malloc más lo que aún no ha pedido al sistema. */
static unsigned long heap_free_kib(void) {
    extern u32 __ctru_heap_size;
    const struct mallinfo mi = mallinfo();
    return (unsigned long)((mi.fordblks + (__ctru_heap_size > (u32)mi.arena ? __ctru_heap_size - (u32)mi.arena : 0u)) >> 10);
}
/* Falta memoria en el juego (la pila de un hilo nuevo, Gambatte al arrancar
 * en el GB Tower): la caché de la ROM devuelve al montón lo pedido redondeado
 * a 1 MiB, como mucho LOW_MEMORY_MAX en total (de sus 32 MiB del montón; solo
 * cuesta alguna lectura más de la SD). Al empezar el juego quedan ~3,6 MiB
 * libres y Gambatte pide ~4-5 MiB por visita: con un tope de 4 MiB, la
 * segunda visita (otro cartucho) abortaba y la consola volvía al menú HOME. */
enum { LOW_MEMORY_MAX = 16 << 20 };
static LightLock low_memory_lock;   /* lo piden el juego, Gambatte y el hilo gráfico (psr_big_alloc) */
static bool low_memory(size_t need) {
    static size_t given;
    LightLock_Lock(&low_memory_lock);
    size_t ask = (need + (1u << 20) - 1) & ~(size_t)((1u << 20) - 1);
    if (given + ask > (size_t)LOW_MEMORY_MAX) ask = given < (size_t)LOW_MEMORY_MAX ? (size_t)LOW_MEMORY_MAX - given : 0;
    const size_t freed = ask ? ps2_rom_cache_shrink(&rom, ask) : 0;
    given += freed;
    const size_t total = given;
    LightLock_Unlock(&low_memory_lock);
    logline("Memoria: faltan %lu KiB en el juego; la cache de la ROM cede %lu KiB (en total %lu); montón libre %lu KiB\n",
            (unsigned long)(need >> 10), (unsigned long)(freed >> 10), (unsigned long)(total >> 10), heap_free_kib());
    return freed != 0;
}
/* malloc que, sin sitio, pide a la caché de la ROM que ceda (como el `new`
 * de Gambatte) antes de devolver NULL. */
static void *malloc_or_cede(size_t bytes) {
    for (unsigned i = 0;; i++) {
        void *p = malloc(bytes);
        if (p || i == 4 || !low_memory(bytes)) return p;
    }
}
static void app_relaunch(void) {
    if (app_path[0]) {
        Handle h;
        if (R_SUCCEEDED(svcConnectToPort(&h, "hb:ldr"))) {
            const char *path = app_path;
            if (!strncmp(path, "sdmc:/", 6)) path += 5;
            u32 *cmd = getThreadCommandBuffer();
            cmd[0] = IPC_MakeHeader(2, 0, 2);
            cmd[1] = IPC_Desc_StaticBuffer(strlen(path) + 1, 0);
            cmd[2] = (u32)path;
            Result rc = svcSendSyncRequest(h);
            if (R_SUCCEEDED(rc)) rc = (Result)cmd[1];
            if (R_SUCCEEDED(rc)) {
                /* Los argumentos: cuántos y, detrás, cada uno con su cero (solo la ruta). */
                static u32 args[0x200 / 4];
                memset(args, 0, sizeof args);
                args[0] = 1;
                snprintf((char *)&args[1], sizeof args - sizeof args[0], "%s", app_path);
                cmd = getThreadCommandBuffer();
                cmd[0] = IPC_MakeHeader(3, 0, 2);
                cmd[1] = IPC_Desc_StaticBuffer(sizeof args, 1);
                cmd[2] = (u32)args;
                svcSendSyncRequest(h);
            }
            svcCloseHandle(h);
        }
    }
    aptSetChainloaderToSelf();
}

int main(int argc, char **argv) {
    if (argc > 0 && argv && argv[0]) snprintf(app_path, sizeof app_path, "%s", argv[0]);
    gfxInitDefault();
    gfxSet3D(false);
    gfxSetDoubleBuffering(GFX_BOTTOM, false);
    /* RGB565 como con la consola, que ya no se abre al arrancar: la imagen del
     * GB Tower abajo (psr_gpu.c) cuenta con ese formato. */
    gfxSetScreenFormat(GFX_BOTTOM, GSP_RGB565_OES);
    {
        uint8_t *bottom = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
        memset(bottom, 0, 320u * 240u * 2u);
        GSPGPU_FlushDataCache(bottom, 320u * 240u * 2u);
        gfxScreenSwapBuffers(GFX_BOTTOM, false);
    }
    osSetSpeedupEnable(true);
    /* Pikachu de la carga hasta que el menú dibuje la pantalla superior. */
    boot_ms = osGetTime();
    ps2_loading_start();
    keep_previous_logs();
    log_queue_open(&log_q, LOGDIR "full-diagnostic.log");
#ifdef PS2_NATIVE_BATTLE
    logline("Build: native migration integration; explicit rounding, 128-bone core; full game migration incomplete\n");
#endif
    logline("Graphics fix: compact shade combiner preserves arena fog fade\n");
    log_verbose_set(cfg_debug_log());
    if (log_verbose) logline("DEBUG LOG: activado\n");
    aptHook(&apt_log_cookie, apt_log, NULL);
    ls_open();
    /* Gráficos primero (Citro3D no toca las pantallas hasta el primer cuadro):
     * su memoria lineal se reserva antes que la caché de la ROM, como siempre. */
    uint8_t *ram = malloc(0x800000);
    gfx_start(ram);
    log_start();
    ps2full_ticks = platform_ticks;
    /* Menú del Transfer Pak en las dos pantallas, como en Stadium 1: conecta
     * los cartuchos de transferpak.cfg y deja elegirlos mientras la ROM se
     * prepara en otro hilo; Start game espera a que termine. */
    /* Antes del menú: la identidad de la partida en red los incluye. */
    static char adapters_off[512] = "";
#ifdef PS2_NATIVE_BATTLE
    {   /* Prueba A/B en consola: grupos de adaptadores C desactivados desde la SD. */
        extern void ps2_native_switches(const char *path, char *applied, size_t cap);
        ps2_native_switches(DIR "native-viewer/native-off.txt", adapters_off, sizeof(adapters_off));
        logline("Adaptadores C desactivados: %s\n", adapters_off[0] ? adapters_off : "ninguno");
    }
    net_adapters = adapters_off;
#endif
    ps2_menu_net = (Ps2MenuNet){.begin = menu_net_begin, .poll = menu_net_poll, .cancel = menu_net_cancel, .local_ip = menu_net_ip,
                                .game = menu_net_game, .rewait = menu_net_rewait};
    ps2_menu_top_claim = loading_claim;   /* antes de ps2_menu_boot, que ya dibuja */
    rom_boot_ram = ram;
    ps2_menu_config_ready = rom_start;    /* la ROM, a la vez que el menú arranca */
    ps2_menu_debug_log_hook = log_verbose_set;
    const bool tpak_ok = ps2_menu_boot(DIR, tpak_log);
    rom_start();   /* nada si ya empezó dentro de ps2_menu_boot */
    Thread rom_thread = rom_boot_thread;
    ps2_menu_game_ready = rom_ready;
    ps2_menu_pause_hook = gpu_pause_for_menu;
    ps2_menu_gb_native = ps2_gbn_active;
    ps2_menu_gb_speed = gbn_speed;
    ps2_menu_gb_speed_top = gbn_speed_top;
    ps2_menu_gb_ready_ms = gbn_ready_ms;
    ps2_menu_gb_tap_menu = gbn_tap_menu;
    ps2_menu_gb_set_speed = gbn_set_speed;
    /* BIOS de la Game Boy Color, si el usuario la ha puesto (gb/gbc_bios.bin o
     * gbc_bios.bin en la carpeta del juego): el GB Tower nativo arranca los
     * cartuchos de GBC con su logo y su sonido. */
    {
        static const char *const paths[] = {DIR "gb/gbc_bios.bin", DIR "gbc_bios.bin"};
        for (unsigned i = 0; i < 2; i++) {
            FILE *f = fopen(paths[i], "rb");
            if (!f) continue;
            uint8_t data[0x901]; const size_t n = fread(data, 1, sizeof data, f); fclose(f);
            logline(ps2_gbn_set_bios(data, (uint32_t)n) ? "GB nativo: BIOS de GBC (%s)\n" : "GB nativo: %s no vale (se esperan 2304 bytes)\n", paths[i]);
            break;
        }
    }
    net_config_file();
    const bool start = ps2_menu_prelaunch();
    /* Sin partida en red: fuera la conexión a medias y soc:u (la IP del menú). */
    const bool net_connected = start && ps2_menu_net_connected();
    if (!net_connected) { menu_net_cancel(); ps2_net_udp_close(); }
    rom_menu_open = false;
    /* De Start game a la primera imagen del juego, sin Pikachu: solo sale al
     * abrir el port (también al relanzarlo tras una partida en red). */
    if (rom_thread) { threadJoin(rom_thread, U64_MAX); threadFree(rom_thread); }
    if (!start) {
        /* Cada paso escrito ya en la SD, como en el cierre normal: si el HOME
         * Menu falla al volver a abrir, se ve si este cierre terminó. */
        logline("Cierre desde el menu: %s\n", aptShouldClose() ? "HOME (cerrar programa)" : "L+R+SELECT"); log_flush_now();
        ps2_loading_stop();
        ps2_menu_shutdown();
        logline("Cierre: menu cerrado\n"); log_flush_now();
        ps2_tpak_shutdown();
        logline("Cierre: Transfer Pak cerrado\n"); log_flush_now();
        gfx_stop();
        logline("Cierre: graficos detenidos, fin\n");
        aptUnhook(&apt_log_cookie);
        log_stop();
        gfxExit();
        return 0;
    }
    /* Sin hilo de la ROM, o el idioma cambió al final: aquí, con el Pikachu. */
    if (ps2_menu_language() != rom_language) { logline("Preparando la ROM del nuevo idioma\n"); rom_reload(ram); }
    bool ok = rom_ok;
    /* Screen 4:3 en el menú: sin estirar ni 3D (FULL es lo de siempre). */
    if (gpu && !ps2_menu_screen_full()) { psr_gpu_set_stereo(false); psr_gpu_set_stretch(false); }
#ifdef PS2_GAME_PROF
    prof_start();
#endif
    logline("Graficos: %s, nucleo %d\n", gpu ? "Citro3D (F3DEX2)" : "RDP por software", gfx_core < 0 ? 0 : gfx_core);
    audio_init();
    audio_start();
    Ps2Hooks hooks = {.on_task = on_task, .on_audio = on_audio, .ticks = ticks, .gfx_wait = gfx_wait};
    hooks.ai_length = ai_length;
    if (gfx_core >= 0) { hooks.task_busy = task_busy; hooks.idle_wait = idle_wait; hooks.audio_async = audio_async; }
    if (ls_on) {
        hooks.on_frame = ls_frame; hooks.task_wait = ls_task_wait;
        ps2full_set_lockstep(true);
        logline("Lockstep: entradas de lockstep-input.log, hashes en sync.log\n");
    }
    /* cuentas-lote.txt (un número, p. ej. 1024): cuentas de reloj virtual por lote de
     * 256 vueltas de bucle (2048 por defecto). Para probar si el juego carga a
     * trozos más pequeños de lo que la CPU permite (el tirón de los Pichus). */
    { FILE *f = fopen(DIR "cuentas-lote.txt", "rb"); if (f) { unsigned v = 0; if (fscanf(f, "%u", &v) == 1) logline("Reloj virtual: %u cuentas por lote (cuentas-lote.txt)\n", (unsigned)ps2full_set_count_per_batch(v)); fclose(f); } }
    /* esperar-escritura-off.txt: sin la espera de Yay0 a las listas pendientes (para comparar). */
    { FILE *f = fopen(DIR "esperar-escritura-off.txt", "rb"); if (f) { fclose(f); logline("Espera de Yay0 a las listas pendientes desactivada\n"); } else ps2full_before_write = gfx_write_wait; }
    u64 t0 = osGetTime();
    ps2full_diag_log = diag_log_verbose; /* cargas de fragmentos y volcados del despacho */
    LightLock_Init(&low_memory_lock);
    ps2full_low_memory = low_memory;     /* sin sitio para la pila de un hilo: la caché de la ROM cede */
    if (!tpak_ok) {
        screen_msg("Transfer Pak: revisar configuracion/partida.\n");
        logline("TPAK: no se pudieron conectar todos los cartuchos\n");
    }
    /* La pestaña Multiplayer ya pudo abrir stadium2.fla (para la identidad). */
    bool flash_ready = net_flash_open || ps2_saves_open(DIR "stadium2.fla", tpak_log);
    if (net_connected) {
        if (ok && flash_ready) net_go(&hooks);
        else { ps2_net_close(); ps2_net_udp_close(); }
    }
    if (ok && flash_ready) ok = ps2full_start(&rom, ram, &hooks);
    if (ok) saves_start();
    else ok = false;
    if (!ok) ps2_loading_stop();   /* el juego no va a dibujar */
    if (!flash_ready) screen_msg("No se pudo cargar stadium2.fla.\nRevisa dump/full-diagnostic.log.\n");
    else if (!ok && rom_problem && strcmp(rom_problem, "not found."))
        screen_msg("%s %s\n", rom_file + sizeof DIR - 1, rom_problem);
    else if (!ok) screen_msg("No se pudo preparar el ROM.\nCopia %s a\n" DIR "\n", rom_file + sizeof DIR - 1);
    logline("Inicio: %s\n", ok ? "OK" : "Error de ROM o partida");
    logline("Memoria al empezar: %lu KiB libres en el montón, %lu KiB en el lineal\n", heap_free_kib(), (unsigned long)(linearSpaceFree() >> 10));
    bool running = ok;
    /* La pantalla inferior queda en negro mientras se juega: el estado va a
     * full-diagnostic.log. Solo los avisos (Transfer Pak, fallos, partida sin
     * guardar) se escriben en ella. */
    if (running && tpak_ok && console_on) consoleClear();
    uint32_t last_swaps = 0, still_since = 0;
    /* Con Citro3D nada espera al VBlank: se limita a la frecuencia del VI de
     * NTSC (60/1.001 retraces por segundo) para no correr más que el original. */
    const uint64_t retrace_ticks = (uint64_t)(SYSCLOCK_ARM11 * 1.001 / 60.0);
    retrace_ticks_cfg = retrace_ticks;
    {
        FILE *sf = fopen(DIR "salto-siempre.txt", "rb");
        if (sf) { fclose(sf); skip_any_lag = true; logline("Salto de cuadros: por el retraso aunque el dibujo vaya al dia (salto-siempre.txt)\n"); }
    }
    uint64_t pace = svcGetSystemTick();
    uint64_t gbt_sync_ms = 0;
    bool relaunch = false;   /* acabada una partida en red: cerrar y volver al menú del port */
    while (aptMainLoop()) {
        /* Una vez por segundo, entre retraces: el reloj del GB Tower sigue la
         * hora real del cartucho (y del menú HOME o la tapa cerrada). */
        if (running && !ps2full_lockstep() && osGetTime() - gbt_sync_ms >= 1000) {
            static bool told;
            gbt_sync_ms = osGetTime();
            int32_t d = ps2_gbtower_rtc_sync();
            if (d && (!told || d > 2 || d < -2)) logline("GB Tower: reloj sincronizado con el cartucho (%+ld s)\n", (long)d);
            if (d) told = true;
        }
        hidScanInput();
        /* Tocar la pantalla inferior abre el menú del Transfer Pak y pausa el
         * juego; SELECT, START o Resume lo cierran. */
        const bool menu_keys = running && ps2_menu_input(hidKeysDown(), hidKeysHeld());
        if (running) ps2_menu_update(osGetTime());
        /* El logo de Nintendo se ha ido a negro hacia el retrace 135 (desde el
         * arranque): el panel de la partida en red sale entonces del negro. */
        if (running && ps2full_status()->retraces >= 140) ps2_menu_online_logo_done();
        if (ps2_menu_restart_due()) { relaunch = true; break; }
        /* Después de ps2_menu_update: el menú se cierra al acabar su
         * transición de 200 ms, ahí y no al pulsar. Comparado solo antes y
         * después de la entrada, el cierre no se veía y el canal del juego en
         * NDSP se quedaba en pausa: sin sonido tras abrir el menú. */
        static bool menu_paused;
        if (ps2_menu_open() != menu_paused) {
            menu_paused = ps2_menu_open();
            if (audio_ok) ndspChnSetPaused(0, menu_paused || (ps2_gbn_active() && !gbn_menu));
            if (gbn_sound && !gbn_menu) ndspChnSetPaused(1, menu_paused);
            if (!menu_paused) gbn_resync = true;
            if (!menu_paused) menu_mask = hidKeysHeld();
            logline("Menu del Transfer Pak: %s\n", menu_paused ? "abierto, juego en pausa" : "cerrado");
        }
        if (running && ps2_menu_open()) {
            gspWaitForVBlank();
            pace = svcGetSystemTick();
            continue;
        }
        /* SELECT ya no cierra el port (HOME lo hace): es del juego, como en
         * Stadium 1 (el SELECT del GB Tower, cerrar el menú del port). */
        /* X solo, con Gambatte: el siguiente filtro de color de la pantalla de la
         * Game Boy. Los volcados pasan a L+X (X sola es del filtro; ZL es Z). */
        if (!menu_keys && (hidKeysDown() & KEY_X) && !(hidKeysHeld() & KEY_L) && ps2_gbn_active()) {
            const char *name = ps2_gbn_next_filter();
            if (gpu) psr_gpu_gbtower_label(name);   /* su nombre, 2 s en el margen izquierdo */
            logline("GB nativo: filtro de color %s\n", name);
        }
        if (!menu_keys && (hidKeysDown() & KEY_X) && (hidKeysHeld() & KEY_L)) {
            /* Una captura de la imagen tal como se presenta (screenshot-*.bmp en
             * la SD), también en el GB Tower, que no tiene tareas gráficas que
             * volcar y dejaba dump_left sin bajar. */
            /* Captura y volcados de esta pulsación, en su carpeta dump/<fecha y hora>. */
            const char *folder = ps2_dump_folder_new();
            if (gpu) psr_gpu_request_screenshot();
            /* En el GB Tower (con su emulador o con Gambatte) no hay tareas
             * gráficas: los 4 volcados esperaban a salir de la torre y se
             * escribían en la SD entonces, con tirones. Ahí solo la captura. */
            const Ps2Status *xs = ps2full_status();
            const bool in_tower = ps2_gbn_active() || (xs->gbtower_retrace && xs->retraces - xs->gbtower_retrace < 30);
            if (!in_tower && !dump_left) dump_left = 4;
            logline(in_tower ? "L+X: captura de pantalla en %s\n" : "L+X: volcando 4 tareas graficas y una captura en %s\n", folder);
        }
        watchdog("bucle");
        if (!ls_on) input();
        if (net_on && !ls_on) {   /* el mando local es para la red; el juego sigue viendo el del retrace */
            net_local = (Ps2Pad){ps2full_buttons, ps2full_stick_x, ps2full_stick_y};
            ps2full_buttons = net_game.buttons; ps2full_stick_x = net_game.x; ps2full_stick_y = net_game.y;
        }
        /* GB Tower nativo: la N64 queda parada y cada vuelta muestra un cuadro
         * de Game Boy en uno de los dos framebuffers del GB Tower. */
        if (!gbn_playing()) gbn_tap_menu_req = false;
        if (running && gbn_playing() && ((hidKeysDown() & KEY_CSTICK_UP) || gbn_tap_menu_req)) {
            gbn_tap_menu_req = false;
            const bool saved = ps2_gbn_sync(ram);
            if (gbn_sound) ndspChnSetPaused(1, true);
            if (audio_ok) ndspChnSetPaused(0, false);
            gbn_menu = true; gbn_menu_seen = false; gbn_cup = 6;
            gbn_menu_since = ps2full_status()->retraces;
            gbn_play_log();
            logline("GB nativo: menu del GB Tower (C arriba), partida %s\n", saved ? "pasada a la torre" : "SIN pasar");
        }
        if (gbn_cup) { ps2full_buttons |= 0x0008; gbn_cup--; }   /* C arriba: abre el menú de la torre */
        if (running && gbn_playing()) {
            gbn_run_frames(gbn_buttons(ps2full_buttons), false);
            if (ps2_gbn_autosave(ram)) logline("GB nativo: el juego guardo; partida pasada al Pak\n");
            /* Con un solo framebuffer conocido (en la consola el GB Tower muestra
             * siempre el mismo), se espera a que el hilo gráfico lo haya leído. */
            const uint32_t fb = gbn_fb[1] ? gbn_fb[gbn_flip] : gbn_fb[0];
            gbn_flip ^= 1;
            if (!gbn_fb[1]) gfx_wait(NULL);
            ps2_gbn_draw(ram, fb);
            GfxCmd c = {.kind = GFX_VI, .fb = fb, .gbtower = true, .width = 320};
            gfx_submit(&c);
            gspWaitForVBlank();
            pace = svcGetSystemTick();
            continue;
        }
        if (running) {
            record_input(ps2full_status()->retraces);
            if (gpu) psr_gpu_set_stereo_blocked(minigame_area_loaded());
            uint64_t r0 = svcGetSystemTick();
            run_deadline = pace + retrace_ticks;   /* final real de este retrace */
            /* Latencia máxima del hilo gráfico: las tareas enviadas antes del
             * retrace anterior ya interpretadas antes de seguir. El juego libera
             * y reutiliza los modelos de una lista unos cuadros después (en la
             * N64 el RSP la lee en el mismo cuadro): con el hilo gráfico más
             * retrasado, la 3DS leía otra cosa en su lugar (menús de minijuegos:
             * un icono donde estaba un modelo, lista basura y cuelgue).
             * gfx-latencia-libre.txt en la carpeta del juego lo desactiva. */
            static uint32_t sent_before_previous;
            static bool bg_checked;
            if (!bg_checked) {   /* fondo-rdram-off.txt: fondos JPEG de 320x240 como 300 bloques, como antes */
                extern bool psr_gfx_rdram_background_off;
                FILE *bf = fopen(DIR "fondo-rdram-off.txt", "rb");
                bg_checked = true; psr_gfx_rdram_background_off = bf != NULL;
                if (bf) { fclose(bf); logline("Fondos JPEG en una pieza: desactivados\n"); }
                /* vigilar.txt: diagnóstico de las celdas de la Academia y la fila
                 * bajo el marco de MY ROOM (gfx.log WATCH y volcados). */
                extern bool psr_gfx_watch;
                FILE *wf = fopen(DIR "vigilar.txt", "rb");
                psr_gfx_watch = wf != NULL;
                if (wf) { fclose(wf); logline("Vigilancia de paneles y fila de MY ROOM: activada\n"); }
            }
            static int latency_free = -1, latency_two;
            if (latency_free < 0) {
                FILE *lf = fopen(DIR "gfx-latencia-libre.txt", "rb"); latency_free = lf != NULL; if (lf) fclose(lf);
                /* gfx-latencia-2.txt: prueba con un retrace más de margen. Con lluvia y
                 * la cámara desde arriba una tarea tarda ~30 ms y el juego, que solo
                 * le deja ~22, la esperaba: juego y gráficos se turnaban (15-19
                 * cuadros/s con el núcleo gráfico ocupado la mitad del tiempo). */
                FILE *l2 = fopen(DIR "gfx-latencia-2.txt", "rb"); latency_two = l2 != NULL; if (l2) fclose(l2);
                if (latency_free) logline("Latencia grafica: libre\n");
                else if (latency_two) logline("Latencia grafica: dos retraces\n");
            }
            /* En combate (sección 242, el módulo de combate en 0x84100000), dos
             * retraces siempre: probado en la consola con lluvia y la cámara desde
             * arriba, de 14-18 a 30 cuadros/s sin listas basura.
             * gfx-latencia-1.txt vuelve a un retrace en todo el juego. */
            static int latency_one = -1;
            if (latency_one < 0) {
                FILE *l1 = fopen(DIR "gfx-latencia-1.txt", "rb"); latency_one = l1 != NULL; if (l1) fclose(l1);
                if (latency_one) logline("Latencia grafica: un retrace\n");
            }
            /* Fuera de combate también dos, salvo 30 retraces después de enlazar un
             * fragmento: en los cambios de pantalla es cuando el juego reutiliza
             * la memoria de los modelos (la previa de Topsy-Turvy y el minijuego
             * de Golbat iban a 17-22 cuadros/s esperando al hilo gráfico). Con 90
             * el arranque de cada minijuego iba a 13-16 cuadros/s esos 3 s. */
            bool wide = latency_two, battle = false, golbat = false;
            {
                uint32_t sec[64]; unsigned ns = ps2full_loaded_sections(sec, 64);
                for (unsigned i = 0; i < ns; i++) { if (sec[i] == 242) battle = true; if (sec[i] == 152) golbat = true; }
                golbat = golbat && minigame_park_loaded(sec, ns);   /* 152 rancia fuera del parque */
            }
            /* Overscan como en una tele solo en el minijuego de Golbat (sección
             * 152, en 0x86100000): su fondo deja vacías la columna 13 y las
             * 312-319, y la imagen se amplía para dejarlas fuera. */
            psr_gpu_set_overscan(golbat && !overscan_off);
            if (!latency_one && !latency_two) {
                if (battle) wide = true;
                static uint32_t fragments_seen, settled_at;
                const Ps2Status *st = ps2full_status();
                if (st->fragments_linked != fragments_seen) { fragments_seen = st->fragments_linked; settled_at = st->retraces + 30; }
                if ((int32_t)(st->retraces - settled_at) >= 0) wide = true;
            }
            static uint32_t sent_older;   /* gfx_tasks_sent dos retraces antes */
            const uint32_t limit = wide ? sent_older : sent_before_previous;
            if (gfx_core >= 0 && !latency_free && (int32_t)(gfx_tasks_done - limit) < 0) {
                const uint64_t t0 = svcGetSystemTick();
                while ((int32_t)(gfx_tasks_done - limit) < 0) wait_done("latencia grafica");
                wait_ticks += svcGetSystemTick() - t0;
            }
            sent_older = sent_before_previous;
            sent_before_previous = gfx_tasks_sent;
            /* Arranque directo: el mando es de la Game Boy; la torre no recibe nada
             * (A abriría su menú). */
            unsigned gbn_b = 0;
            if (gbn_shadow) { gbn_b = gbn_buttons(ps2full_buttons); ps2full_buttons = 0; ps2full_stick_x = ps2full_stick_y = 0; }
            running = ps2full_run(1);
            PROF_MARK(2);
#ifdef PS2_NATIVE_BATTLE
            ps2_native_residency_frame();
#endif
            if (running && !saves_thread) ps2_saves_flush(osGetTime(), false);
            run_ticks += svcGetSystemTick() - r0;
            const Ps2Status *s = ps2full_status();
            /* El menú de la torre sobre el borde del juego, no sobre el marco de
             * Game Boy que dibuja la torre: el hilo gráfico repinta el borde al
             * convertir cada imagen (ver GFX_VI). */
            gbn_overlay = gbn_menu;
            /* Arranque directo: la pantalla de Game Boy sobre la imagen de la torre
             * (su marco y su barra), en el framebuffer que se va a mostrar. */
            if (running && gbn_shadow && s->framebuffer) {
                gbn_run_frames(gbn_b, true);
                audio_wait();   /* la tarea del GB Tower en curso escribe en la RDRAM */
                ps2_gbn_draw(ram, s->framebuffer);
            }
            /* Pasando a su menú (C arriba) o volviendo de él, con el cursor en 0: la
             * torre pinta su propia pantalla de Game Boy, que con su CPU en pausa no
             * es la del juego (un destello). Se tapa con la última imagen de Gambatte. */
            if (running && gbn_menu && s->framebuffer && !ps2_gbtower_menu() && ps2_gbn_active()) {
                audio_wait();
                ps2_gbn_draw(ram, s->framebuffer);
                /* Su barra "C arriba: Menú" (quitada del marco al parar la N64)
                 * también vuelve unos cuadros al abrir el menú: se tapa igual. */
                ps2_gbn_frame_clean(ram, s->framebuffer);
            }
            present(ram);
            /* 120 retraces (2 s) después de empezar a emular en el GB Tower, el
             * cartucho pasa al núcleo nativo, una vez por visita a la torre.
             * gb-nativo-off.txt en la carpeta del juego deja el emulador original. */
            {
                static int gbn_off = -1;
                static uint32_t gbt_since;
                static bool gbt_used;
                if (gbn_off < 0) {
                    FILE *f = fopen(DIR "gb-nativo-off.txt", "rb"); gbn_off = f != NULL; if (f) fclose(f);
                    if (gbn_off) logline("GB nativo: desactivado (gb-nativo-off.txt)\n");
                    ps2_gbt_hide_load = !gbn_off;   /* el modo de carga solo cuenta en el emulador original */
                }
                /* En una partida en red (aunque ya cortada) Gambatte no arranca: el port se reinicia. */
                const bool gbt = !net_on && s->gbtower_retrace && s->retraces - s->gbtower_retrace < 30;
                if (gbn_menu) {
                    /* Menú de la torre: el cursor vuelve a 0 al cerrarlo; con Salir
                     * (Sí) pasa por 6, 16 y 17, la torre deja de emular y se descarga. */
                    const unsigned m = ps2_gbtower_menu();
                    if (m) gbn_menu_seen = true;
                    const bool emulating = s->gbtower_retrace && s->retraces - s->gbtower_retrace < 5;
                    if (!gbt || !ps2_gbtower_state()) {
                        ps2_gbn_drop();
                        if (gbn_sound) { ndspChnWaveBufClear(1); ndspChnReset(1); gbn_sound = false; }
                        gbn_menu = false;
                        logline("GB nativo: fin desde el menu del GB Tower (Salir)\n");
                    } else if (!m && emulating && (gbn_menu_seen || s->retraces - gbn_menu_since > 60)) {
                        /* El marco guardado lleva en la pantalla lo que mostraba Gambatte al
                         * pararse la N64 (con la BIOS de GBC, su logo): primero se espera
                         * al hilo gráfico (la imagen del retrace se convierte aparte) y, al
                         * reponer el marco, se pinta encima la imagen actual de Gambatte;
                         * si no, el logo se veía un instante al pulsar Continuar. */
                        gfx_wait(NULL);
                        ps2_gbn_frame_dirty();   /* el borde del Super Game Boy, si lo hay, otra vez */
                        if (gbn_frame) for (unsigned i = 0; i < 2; i++)
                            if (gbn_fb[i]) {
                                memcpy(ram + (gbn_fb[i] & 0x7ffffcu), gbn_frame, 320 * 240 * 2);
                                ps2_gbn_draw(ram, gbn_fb[i]);
                            }
                        if (audio_ok) ndspChnSetPaused(0, true);
                        if (gbn_sound) ndspChnSetPaused(1, false);
                        gbn_menu = false; gbn_resync = true;
                        logline("GB nativo: sigue tras el menu del GB Tower\n");
                    }
                }
                else if (!gbt) {
                    if (gbn_shadow) {   /* la torre se cerró durante el arranque directo */
                        ps2_gbn_drop();
                        if (gbn_sound) { ndspChnWaveBufClear(1); ndspChnReset(1); gbn_sound = false; }
                        gbn_shadow = false;
                        logline("GB nativo: la torre se cerro durante el arranque directo\n");
                    }
                    gbt_since = 0; gbt_used = false; gbn_fb[0] = gbn_fb[1] = 0; ps2_gbn_frame_reset(); gbn_ready_at = 0; gbn_top_known = false;
                    ps2_gbt_cpu_paused = false;   /* la torre ya no está: su CPU GB, libre para la próxima visita */
                    /* El marco guardado (150 KiB) vuelve al montón; el hilo gráfico
                     * lo lee al pintar el borde, así que antes acaba lo encolado. */
                    if (gbn_frame) { gfx_wait(NULL); free(gbn_frame); gbn_frame = NULL; }
                }
                else {
                    if (!gbt_since) gbt_since = s->retraces;
                    if (s->framebuffer && s->framebuffer != gbn_fb[0]) { gbn_fb[1] = gbn_fb[0]; gbn_fb[0] = s->framebuffer; }
                }
                /* Arranque directo (por defecto; gb-directo-off.txt vuelve al de
                 * antes): en cuanto la torre ha leído el cartucho, Gambatte juega y
                 * la torre sigue sin su CPU GB hasta quitar su barra. Si no arranca
                 * en 120 retraces, como antes: se mira cada 10 retraces y se entra
                 * cuando la barra "a Menú" ha sustituido a "Cargando..." (así el
                 * marco queda sin barras), o pasados 10 s en cualquier caso. Solo el
                 * último intento escribe el motivo de un fallo. */
                static int direct_off = -1;
                if (direct_off < 0) {
                    FILE *f = fopen(DIR "gb-directo-off.txt", "rb"); direct_off = f != NULL; if (f) fclose(f);
                    if (direct_off) logline("GB nativo: arranque directo desactivado (gb-directo-off.txt)\n");
                }
                const uint32_t since = s->retraces - gbt_since;
                static uint32_t next_try;
                if (gbn_shadow && running && gbt) {
                    /* Cuando su marco deja de fundirse desde negro (8 miradas iguales) se
                     * anota PC = 0x0100; la torre baja entonces su barra (~32 retraces) y
                     * muestra "a Menú": entonces se limpia el marco y la N64 se
                     * para. Con 300 retraces sin verlo, se para igual. */
                    audio_wait();   /* la tarea del GB Tower en curso escribe en la RDRAM */
                    const bool loading = ps2_gbn_tower_hold(ram, ps2_gbn_frame_stable() >= 8);
                    /* La torre alterna dos framebuffers: la franja se compara
                     * siempre en el mismo (el visible al arrancar). */
                    const bool clean = s->framebuffer == gbn_watch_fb && ps2_gbn_frame_watch(ram, gbn_watch_fb);
                    const uint32_t took = s->retraces - gbn_shadow_since;
                    const bool settled = !gbn_shadow_loading && !loading && ps2_gbn_frame_stable() >= 8;
                    if ((!loading && clean) || settled || took >= 300) {
                        if (clean) ps2_gbn_frame_clean(ram, gbn_watch_fb);
                        else if (!settled) logline("GB nativo: el marco conserva la barra del GB Tower (estado de carga %s)\n", loading ? "sin acabar" : "acabado");
                        ps2_gbn_tower_release(ram);
                        ps2_gbn_hold_border(false);
                        ps2_gbn_frame_dirty();
                        gbn_shadow = false;
                        gbn_ready_at = osGetTime();   /* la barra de carga acabó: la de abajo entra en 1 s */
                        gbn_flip = 0;
                        /* El marco limpio es el del framebuffer vigilado; el otro lo recibe. */
                        if (gbn_fb[1] == gbn_watch_fb) { gbn_fb[1] = gbn_fb[0]; gbn_fb[0] = gbn_watch_fb; }
                        if (gbn_fb[1]) memcpy(ram + (gbn_fb[1] & 0x7ffffcu), ram + (gbn_fb[0] & 0x7ffffcu), 320 * 240 * 2);
                        if (!gbn_frame) gbn_frame = malloc_or_cede(320 * 240 * 2);
                        if (gbn_frame) memcpy(gbn_frame, ram + (gbn_fb[0] & 0x7ffffcu), 320 * 240 * 2);
                        logline("GB nativo: barra de la torre quitada en %u retraces; N64 parada (framebuffers %08lX %08lX)\n", took,
                                (unsigned long)gbn_fb[0], (unsigned long)gbn_fb[1]);
                        logline("GB nativo: sonido en el arranque: %u vueltas, %u cuadros GB, cola minima %u de %u, vacia %u veces, vuelta mas larga %u ms\n",
                                gbn_st_calls, gbn_st_frames, gbn_st_minq == 99 ? 0 : gbn_st_minq, (unsigned)GBN_QUEUE_SHADOW, gbn_st_empty, gbn_st_gap_ms);
                        gbn_stats_reset();
                    }
                } else if (running && gbt && !gbt_used && !gbn_off && gpu && gbn_fb[0] && !direct_off && since < 120 && !ps2_gbn_active()) {
                    audio_wait();
                    {   /* Una vez por visita, ya en la SD: cuánta memoria hay al arrancar Gambatte. */
                        static uint32_t heap_told;
                        if (heap_told != gbt_since) {
                            heap_told = gbt_since;
                            logline("GB nativo: arranque con %lu KiB libres en el montón, %lu KiB en el lineal\n",
                                    heap_free_kib(), (unsigned long)(linearSpaceFree() >> 10));
                            log_flush_now();
                        }
                    }
                    const u64 start_ms = osGetTime();
                    if (ps2_gbn_start(ram, since == 119 ? gbn_log : NULL)) {
                        gbt_used = true;
                        gbn_shadow = true;
                        gbn_shadow_since = s->retraces;
                        ps2_gbn_hold_border(true);
                        ps2_gbn_frame_reset();
                        gbn_shadow_loading = ps2_gbn_tower_hold(ram, false);
                        gbn_watch_fb = gbn_fb[0];
                        ps2_gbn_frame_watch(ram, gbn_watch_fb);   /* guarda la franja con "Cargando..." */
                        gbn_sound = gbn_audio_init();
                        if (gbn_sound) ndspChnSetPaused(0, true);
                        gbn_resync = true;
                        logline("GB nativo: arranque directo en el retrace %u (%u tras abrir la torre), %lu ms\n", s->retraces, since,
                                (unsigned long)(osGetTime() - start_ms));
                    }
                } else {
                    if (since < 120) next_try = 120;
                    if (running && gbt && !gbt_used && !gbn_off && gpu && gbn_fb[0] && since >= next_try) {
                        next_try = since + 10;
                        const bool last = since >= 600;
                        if (last) gbt_used = true;
                        audio_wait();   /* la tarea del GB Tower en curso escribe en la RDRAM */
                        const bool clean = ps2_gbn_frame_watch(ram, gbn_fb[0]);
                        const u64 start_ms = osGetTime();
                        if ((clean || last) && ps2_gbn_start(ram, gbn_log)) {
                            gbt_used = true;
                            gbn_flip = 0;
                            if (clean) ps2_gbn_frame_clean(ram, gbn_fb[0]);
                            else logline("GB nativo: el marco conserva la barra del GB Tower\n");
                            /* Solo se redibuja la pantalla de la Game Boy: el otro
                             * framebuffer recibe el marco del que se ve ahora. */
                            if (gbn_fb[1]) memcpy(ram + (gbn_fb[1] & 0x7ffffcu), ram + (gbn_fb[0] & 0x7ffffcu), 320 * 240 * 2);
                            if (!gbn_frame) gbn_frame = malloc_or_cede(320 * 240 * 2);
                            if (gbn_frame) memcpy(gbn_frame, ram + (gbn_fb[0] & 0x7ffffcu), 320 * 240 * 2);
                            gbn_sound = gbn_audio_init();
                            if (gbn_sound) ndspChnSetPaused(0, true);
                            logline("GB nativo: activo en el retrace %u (framebuffers %08lX %08lX), arranque %lu ms\n", s->retraces,
                                    (unsigned long)gbn_fb[0], (unsigned long)gbn_fb[1], (unsigned long)(osGetTime() - start_ms));
                        }
                    }
                }
            }
            if (s->retraces % 30 == 0 || !running) {
                const RdpStats *r = rdp_soft_stats();
                uint32_t a = gpu ? gpu_stats.triangles : r->fills, b = gpu ? gpu_stats.rects : r->tex_rects;
                /* Ventana de los últimos 30 retraces (no la media desde el arranque). */
                static uint64_t w_ms, w_gfx, w_jpeg, w_aud, w_run, w_wait, w_idle;
                static uint32_t w_ret, w_tasks, w_skip, w_audtasks, w_avoided;
                const double tk = SYSCLOCK_ARM11 / 1000.0;
                const uint64_t ms = osGetTime() - t0, aud = audio_thread ? audio_ticks : s->audio_ticks;
                const uint32_t n = s->retraces - w_ret ? s->retraces - w_ret : 1;
                const uint32_t drawn = (s->gfx_tasks - w_tasks) - (skipped_tasks - w_skip);
                const uint32_t naud = s->audio_tasks - w_audtasks;
                logv("retrace %u t=%llu ms hilos %u dma %u frag %u gfx %u audio %u tri %u rect %u jpeg %u fallidas %u fb %08X"
                        " | AI %u en cola %u descartados %u audio fallido %u, NDSP %u ms, %u buffers ralentizados | ROM %u aciertos %u fallos"
                        " | ultimos %u: %.1f ms por retrace, %.1f cuadros/s, %.1f gfx (nucleo %d), %.1f jpeg, %.1f audio (%s, %.0f us por tarea),"
                        " %.1f juego+esperas, %.1f esperando gfx, %.1f ocioso esperando fin | saltados %u (total %u) evitados %u\n",
                        s->retraces, (unsigned long long)ms, s->threads_created, s->dma_requests,
                        s->fragments_linked, s->gfx_tasks, s->audio_tasks, a, b, jpeg_tasks, failed_tasks, s->framebuffer,
                        s->audio_buffers, audio_queued, audio_dropped, s->audio_failed + audio_failed_tasks,
                        audio_rate ? ndsp_queued() * 1000u / audio_rate : 0u, audio_slow_buffers,
                        rom.hits, rom.misses, n, (double)(ms - w_ms) / n,
                        ms > w_ms ? drawn * 1000.0 / (double)(ms - w_ms) : 0.0,
                        (gfx_ticks - w_gfx) / tk / n, gfx_core < 0 ? 0 : gfx_core,
                        (jpeg_ticks - w_jpeg) / tk / n, (aud - w_aud) / tk / n, audio_thread ? "hilo" : "principal",
                        naud ? (aud - w_aud) / tk * 1000.0 / naud : 0.0,
                        (run_ticks - w_run) / tk / n, (wait_ticks - w_wait) / tk / n, (idle_ticks - w_idle) / tk / n,
                        skipped_tasks - w_skip, skipped_tasks, skips_avoided - w_avoided);
                {   /* Listas de dibujo cortadas: las 48 primeras una a una, luego cuantas por ventana. */
                    static uint32_t cut_tail, cut_logged, cut_w_failed;
                    static const char *const why[] = { "?", "memoria fuera de RDRAM", "pila de matrices llena",
                                                       "vertices fuera de rango", "demasiadas listas anidadas",
                                                       "imagen de color demasiado ancha", "limite de comandos" };
                    const uint32_t head = cut_head;
                    __sync_synchronize();
                    if (head - cut_tail > 16u) cut_tail = head - 16u;
                    for (; cut_tail != head; ++cut_tail) {
                        if (cut_logged >= 48u) { cut_tail = head; break; }
                        const PsrGfxCut *k = &cut_ring[cut_tail % 16u].c;
                        ++cut_logged;
                        logv("Dibujo cortado %lu (retrace %lu, lista %08lX): %s en %08lX (%08lX %08lX), valor %08lX/%lX, listas %u, matrices %u\n",
                                (unsigned long)cut_logged, (unsigned long)cut_ring[cut_tail % 16u].retrace,
                                (unsigned long)cut_ring[cut_tail % 16u].task, why[k->reason < 7u ? k->reason : 0u],
                                (unsigned long)k->pc, (unsigned long)k->w0, (unsigned long)k->w1, (unsigned long)k->a,
                                (unsigned long)k->n, k->depth, k->sp);
                    }
                    if (failed_tasks != cut_w_failed && cut_logged >= 48u)
                        logv("Dibujo cortado: %lu listas en esta ventana (%lu en total)\n",
                                (unsigned long)(failed_tasks - cut_w_failed), (unsigned long)failed_tasks);
                    cut_w_failed = failed_tasks;
                }
                {   /* Esperas del hilo del juego en esta ventana: DMA de ROM y registros. */
                    static uint64_t w_dma, w_log; static uint32_t w_miss, w_reads;
                    if (log_verbose) {   /* La escena de la ventana: secciones cargadas y ancho del VI. */
                        uint32_t sec[16]; unsigned ns = ps2full_loaded_sections(sec, 16);
                        char line[160]; int len = snprintf(line, sizeof line, "escena %u: ancho %u secciones", s->retraces, s->vi_width);
                        for (unsigned i = 0; i < ns && len > 0 && (size_t)len < sizeof line; i++) len += snprintf(line + len, sizeof line - len, " %u", (unsigned)sec[i]);
                        logline("%s\n", line);
                    }
                    logv("esperas %u: dma %.1f ms (max %.1f ms, %u fallos de cache, %u lecturas), registros %.1f ms (max %.1f ms), fallo mas lento %.1f ms en %07lX (avance %lu KiB, lector %d)\n",
                            s->retraces, (ps2full_dma_ticks - w_dma) / tk, ps2full_dma_max_ticks / tk, rom.misses - w_miss, rom.reads - w_reads,
                            (log_ticks - w_log) / tk, log_max_ticks / tk, rom.miss_max / tk, (unsigned long)rom.miss_max_offset,
                            (unsigned long)(rom.miss_max_jump >> 10), (int)rom.miss_max_handle);
                    rom.miss_max = 0;
                    if (rom.miss_log_n && log_verbose) {   /* los bloques que faltaron: * = ya leido antes (salio de la cache) */
                        char line[640]; int len = snprintf(line, sizeof line, "fallos de ROM %u: nuevos %lu repetidos %lu, bloques", s->retraces,
                                                           (unsigned long)rom.miss_new, (unsigned long)rom.miss_again);
                        for (unsigned i = 0; i < rom.miss_log_n && len > 0 && (size_t)len < sizeof line - 12; i++)
                            len += snprintf(line + len, sizeof line - len, " %s%07lX", (rom.miss_log[i] & 0x8000u) ? "*" : "",
                                            (unsigned long)(rom.miss_log[i] & 0x7fffu) << 15);
                        logline("%s\n", line);
                    }
                    rom.miss_log_n = 0;
                    {   /* El hilo del juego atendiendo tareas (la función 80004C14 del
                         * perfil): salto de cuadros (espera al hilo gráfico), guarda,
                         * envío a la cola y espera a la tarea de audio anterior. */
                        static uint64_t w_skip_t, w_guard_t, w_submit_t, w_aw;
                        logv("tareas %u: salto %.2f ms, guarda %.2f ms, envio %.2f ms, espera audio %.2f ms por retrace\n", s->retraces,
                             (tk_skip - w_skip_t) / tk / n, (tk_guard - w_guard_t) / tk / n, (tk_submit - w_submit_t) / tk / n, (tk_audio_wait - w_aw) / tk / n);
                        w_skip_t = tk_skip; w_guard_t = tk_guard; w_submit_t = tk_submit; w_aw = tk_audio_wait;
                    }
                    w_dma = ps2full_dma_ticks; w_log = log_ticks; w_miss = rom.misses; w_reads = rom.reads;
                    ps2full_dma_max_ticks = 0; log_max_ticks = 0;
                }
                {   /* Contador de imágenes del menú (opción FPS counter): tareas
                     * gráficas dibujadas y cambios de imagen del VI por segundo. */
                    static uint32_t w_swaps;
                    /* Y el resto del contador: núcleo del juego (lo que corre el
                     * juego menos sus esperas, más el audio si va ahí), núcleo
                     * del dibujo (intérprete + esperas a la PICA + audio ahí),
                     * memoria de la aplicación y núcleo del audio. */
                    static uint64_t w_a0, w_a2;
                    const uint64_t a0 = audio_core == 0 ? audio_core_ticks[0] : 0;
                    const uint64_t a2 = (audio_core == 2 ? audio_core_ticks[0] : 0) + audio_core_ticks[1];
                    if (ms > w_ms && psr_gpu_fps_overlay()) {
                        const double wt = (double)(ms - w_ms) * tk;
                        const double busy0 = (double)(run_ticks - w_run) - (double)(idle_ticks - w_idle) -
                                             (double)(wait_ticks - w_wait) + (double)(a0 - w_a0);
                        /* El audio que interrumpe al dibujo ya está en gfx_ticks: se
                         * suma solo la parte que no lo solapa (como independientes). */
                        const double g2 = (double)(gfx_ticks - w_gfx);
                        const double busy2 = g2 + (double)(a2 - w_a2) * (g2 < wt ? 1.0 - g2 / wt : 0.0);
                        PsrPerfStats ps = {0};
                        ps.cpu_game = busy0 <= 0 ? 0u : busy0 >= wt ? 100u : (unsigned)(busy0 * 100.0 / wt + 0.5);
                        ps.cpu_draw = busy2 <= 0 ? 0u : busy2 >= wt ? 100u : (unsigned)(busy2 * 100.0 / wt + 0.5);
                        {   /* La región de la aplicación va entera al montón y al
                             * lineal al arrancar: lo usado es lo pedido a malloc
                             * más lo ocupado del montón lineal. */
                            extern u32 __ctru_heap_size, __ctru_linear_heap_size;
                            const struct mallinfo mi = mallinfo();
                            const u64 total = (u64)__ctru_heap_size + __ctru_linear_heap_size;
                            const u64 used = (u64)mi.uordblks + (__ctru_linear_heap_size - linearSpaceFree());
                            ps.ram = total ? (unsigned)(used * 100u / total) : 0u;
                        }
                        ps.audio_core = audio_thread2 ? (audio_side ? 2u : 0u) : (unsigned)(audio_core < 0 ? 0 : audio_core);
                        psr_gpu_set_perf(&ps);
                    }
                    w_a0 = a0; w_a2 = a2;
                    /* En la Torre GB la N64 está parada (sus FPS, a cero): no
                     * entra en la gráfica de Rendimiento. */
                    if (ms > w_ms && !ps2_gbn_active()) psr_gpu_set_fps((unsigned)(drawn * 10000ull / (ms - w_ms)),
                                                   (unsigned)((s->swaps - w_swaps) * 10000ull / (ms - w_ms)));
                    w_swaps = s->swaps;
                }
                w_ms = ms; w_gfx = gfx_ticks; w_jpeg = jpeg_ticks; w_aud = aud; w_run = run_ticks; w_wait = wait_ticks; w_idle = idle_ticks;
#ifdef PS2_NATIVE_BATTLE
                {   /* Perfil de los adaptadores C cada ~10 s (20 ventanas de 30 retraces). */
                    extern void ps2_native_profile_report(void (*out)(const char *fmt, ...), double seconds, double tick_hz);
                    static unsigned windows; static uint64_t p_ms;
                    if (++windows >= 20 && log_q.f && log_verbose) {
                        uint64_t pt0 = svcGetSystemTick();
                        ps2_native_profile_report(logline, (ms - p_ms) / 1000.0, (double)SYSCLOCK_ARM11);
                        log_account(pt0); windows = 0; p_ms = ms;
                    }
                }
#endif
                w_ret = s->retraces; w_tasks = s->gfx_tasks; w_skip = skipped_tasks; w_audtasks = s->audio_tasks; w_avoided = skips_avoided;
            }
            /* Sin swaps del VI durante 3 s: se anota el estado (pantalla congelada o en blanco). */
            if (s->swaps != last_swaps) { last_swaps = s->swaps; still_since = s->retraces; }
            else if (s->retraces - still_since == 180)
                logline("SIN IMAGEN desde el retrace %u: fb %08X swaps %u gfx %u fallidas %u saltadas %u frag %u (ultimo %08X seccion %u) hilos %u dma %u audio %u\n",
                        still_since, s->framebuffer, s->swaps, s->gfx_tasks, failed_tasks, skipped_tasks, s->fragments_linked,
                        s->last_fragment_base, s->last_fragment_section, s->threads_created, s->dma_requests, s->audio_tasks);
            if (!running) {
                ps2_loading_stop();
                screen_msg("\nFALLO: %s\n0x%08X pc 0x%08X\n", s->stage ? s->stage : "?", s->detail, s->pc);
            }
        }
        /* Con Citro3D, psr_gpu presenta la pantalla superior y marca el ritmo. */
        if (!gpu) {
            gfxFlushBuffers();
            gfxSwapBuffers();
            gspWaitForVBlank();
        } else if (running) {
            pace += retrace_ticks;
            uint64_t now = svcGetSystemTick();
            lag_ticks = (int64_t)(now - pace);
            PROF_MARK(3);
            if (now < pace) svcSleepThread((s64)((pace - now) * 1000000000ull / SYSCLOCK_ARM11));
            else if (now - pace > 4 * retrace_ticks) pace = now;   /* atrasado: no recuperar a ráfagas */
        }
    }
    /* Cada paso del cierre, escrito ya en la SD: si la consola se queda en
     * "cerrando programa", la última línea dice qué paso no terminó. */
#define CLOSE_STEP(text) do { logline("Cierre: %s\n", text); log_flush_now(); } while (0)
    CLOSE_STEP("bucle terminado");
    /* Cerrado con HOME jugando en Gambatte: su partida, al Pak (y a la VC) antes
     * de cerrar las partidas; antes se perdía lo guardado desde el último paso. */
    if (ps2_gbn_active()) logline("GB nativo: partida %s al cerrar\n", ps2_gbn_sync(ram) ? "pasada al Pak" : "SIN pasar");
#ifdef PS2_GAME_PROF
    prof_stop();
#endif
    saves_stop();   /* antes de decidir: sin guardados en segundo plano tras un fallo */
    CLOSE_STEP("guardado en segundo plano detenido");
    bool crashed = ok && ps2full_status()->stage != NULL;
    if (crashed) {
        /* Para diagnosticar fallos como "Funcion de fragmento desconocida": qué
         * secciones estaban cargadas y desde dónde se saltó. */
        uint32_t sec[16]; unsigned ns = ps2full_loaded_sections(sec, 16);
        char line[200]; int len = snprintf(line, sizeof line, "Fallo: ra %08lX, secciones", (unsigned long)ps2full_current_ra());
        for (unsigned i = 0; i < ns && len > 0 && (size_t)len < sizeof line; i++) len += snprintf(line + len, sizeof line - len, " %u", (unsigned)sec[i]);
        logline("%s\n", line);
        logline("Fallo: montón libre %lu KiB\n", heap_free_kib());
        logline("Fallo del juego: no se fuerzan los cambios pendientes al disco\n");
    }
    bool saved = !ok || crashed || ps2_saves_close();
    if (!saved) {
        ps2_loading_stop();
        screen_msg("\x1b[24;0HCambios sin guardar.\nA: reintentar  B: salir sin guardar\n");
        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown() & KEY_B) break;
            if ((hidKeysDown() & KEY_A) && ps2_saves_close()) break;
            gspWaitForVBlank();
        }
    }
    CLOSE_STEP("partidas cerradas");
    ps2_menu_shutdown();
    CLOSE_STEP("menu cerrado");
    audio_stop();
    if (audio_ok) { ndspChnWaveBufClear(0); ndspExit(); linearFree(wave_mem); }
    CLOSE_STEP("audio detenido");
#ifdef PS2_NATIVE_BATTLE
    native_resources_reader_stop();
#endif
    gfx_stop();
    CLOSE_STEP("graficos detenidos");
    ps2full_stop();
    CLOSE_STEP("juego detenido");
    /* La red, cerrada del todo (socket y soc:u) con el juego ya parado: tras
     * una partida en red se salía con soc:u abierto y su búfer aún prestado
     * al sistema, justo antes de relanzar el port. */
    ps2_net_close();
    ps2_net_udp_close();
    CLOSE_STEP("red cerrada");
    aptUnhook(&apt_log_cookie);
    if (relaunch) logline("Partida en red acabada: se relanza %s\n", app_path[0] ? app_path : "(sin ruta)");
    log_stop();
    if (relaunch) app_relaunch();
    gfxExit();
    return 0;
}
