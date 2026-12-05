/* Arnés de PC del juego completo: arranca el ROM, dibuja las listas con el
 * intérprete F3DEX2 y un rasterizador por software (gfx_soft.c) y guarda
 * capturas PPM del framebuffer que muestra el VI. */
#include "ps2full.h"
#include "ps2_transferpak.h"
#include "ps2_saves.h"
#include "rdp_soft.h"
#include "gfx_soft.h"
#include "audio_hle.h"
#include "ps2_gbnative.h"
#include "ps2_net.h"
#include "ps2_netstate.h"
#include "ps2_flash.h"
#ifdef PS2_NATIVE_BATTLE
#include "native_battle.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
/* PS2FULL_SAMPLE=archivo y PS2FULL_SAMPLE_RANGE=desde-hasta: muestreo del
 * contador de programa del hilo del juego en ese tramo de retraces (Windows),
 * una dirección por línea, para addr2line. */
#if defined(_WIN32) || defined(__CYGWIN__)
#include <windows.h>
static HANDLE sample_thread_handle;
static volatile int sample_on, sample_alive;
static FILE *sample_out;
static DWORD WINAPI sampler(LPVOID arg) {
    (void)arg;
    while (sample_alive) {
        Sleep(0);
        if (!sample_on) { Sleep(1); continue; }
        if (SuspendThread(sample_thread_handle) == (DWORD)-1) continue;
        CONTEXT c; c.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(sample_thread_handle, &c)) fprintf(sample_out, "%llx\n", (unsigned long long)c.Rip);
        ResumeThread(sample_thread_handle);
        for (volatile int i = 0; i < 20000; i++) {}
    }
    return 0;
}
static int sample_from = -1, sample_to = -1;
static void sample_start(void) {
    const char *path = getenv("PS2FULL_SAMPLE");
    if (!path || !(sample_out = fopen(path, "w"))) return;
    if (getenv("PS2FULL_SAMPLE_RANGE")) sscanf(getenv("PS2FULL_SAMPLE_RANGE"), "%d-%d", &sample_from, &sample_to);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &sample_thread_handle, 0, FALSE, DUPLICATE_SAME_ACCESS);
    /* Primera línea: la base real del ejecutable (ASLR), para restarla. */
    fprintf(sample_out, "base %llx\n", (unsigned long long)(uintptr_t)GetModuleHandle(NULL));
    sample_alive = 1;
    CreateThread(NULL, 0, sampler, NULL, 0, NULL);
}
static void sample_frame(uint32_t frame) { if (sample_out) sample_on = sample_from < 0 || ((int)frame >= sample_from && (int)frame <= sample_to); }
static void sample_stop(void) { if (sample_out) { sample_alive = 0; Sleep(20); fclose(sample_out); } }
#else
static void sample_start(void) {}
static void sample_frame(uint32_t frame) { (void)frame; }
static void sample_stop(void) {}
#endif

#ifdef PS2_NATIVE_BATTLE
/* The software renderer completes every read synchronously on this thread. */
static bool native_resources_quiesce(void *user){(void)user;return true;}
#endif
static uint32_t first_gfx_frame = UINT32_MAX, shots;
static bool use_rdp_soft; /* PS2FULL_GFX=rdp: el RDP mínimo anterior en vez del intérprete F3DEX2 */
static const char *shot_dir = "port/build/full";

static uint32_t rd(uint8_t *ram, uint32_t a) { return *(uint32_t *)(ram + (a & 0x7ffffcu)); }
static uint16_t px(uint8_t *ram, uint32_t a) { return *(uint16_t *)(ram + ((a & 0x7ffffeu) ^ 2u)); }

static bool late_busy[3];   /* PS2FULL_LATE (ver on_frame) */
static void on_task(uint8_t *ram, const Ps2Task *t, void *user) {
    (void)user;
    if (t->type == 1) late_busy[PS2_BUSY_GFX] = true;
    if (t->type != 1) {
        if (t->type == 2) return;
        static unsigned logged;
        bool ok = !use_rdp_soft && gfx_soft_jpeg(ram, t->addr);
        if (logged++ < 4) printf("[tarea %u] retrace %u ucode 0x%08X datos 0x%08X: %s\n", t->type, t->frame, t->ucode, t->dl, ok ? "JPEG" : "sin tratar");
        return;
    }
    /* PS2FULL_DUMP_AT=retrace: el mismo volcado que ZR en la 3DS (prueba del formato). */
    static long dump_at = -2;
    if (dump_at == -2) dump_at = getenv("PS2FULL_DUMP_AT") ? strtol(getenv("PS2FULL_DUMP_AT"), NULL, 0) : -1;
    /* PS2FULL_DUMP_RANGE=desde-hasta: vuelca todas las tareas gráficas del tramo
     * (para pasarlas seguidas por gpubench). */
    static int range_from = -2, range_to = -1;
    if (range_from == -2) { range_from = -1; if (getenv("PS2FULL_DUMP_RANGE")) sscanf(getenv("PS2FULL_DUMP_RANGE"), "%d-%d", &range_from, &range_to); }
    if (range_from >= 0 && (int)t->frame >= range_from && (int)t->frame <= range_to) dump_at = t->frame;
    if (dump_at >= 0 && t->frame >= (uint32_t)dump_at) {
        char name[256];
        snprintf(name, sizeof name, "%s/dump-%u.bin", shot_dir, t->frame);
        FILE *f = fopen(name, "wb");
        uint32_t head[20] = {0x44325350u, 1, t->frame, t->addr};
        for (unsigned i = 0; i < 16; i++) head[4 + i] = rd(ram, t->addr + 4 * i);
        if (f) { fwrite(head, 4, 20, f); fwrite(ram, 1, 0x800000, f); fclose(f); }
        dump_at = -1;
    }
    if (first_gfx_frame == UINT32_MAX) first_gfx_frame = t->frame;
    if (use_rdp_soft) rdp_soft_task(ram, t->dl);
    else gfx_soft_task(ram, t->addr);
    const Ps2Status *s = ps2full_status();
    if (s->gfx_tasks <= 3 || s->gfx_tasks % 120 == 0)
        printf("[gfx %u] retrace %u lista 0x%08X ucode 0x%08X primera palabra %08X\n",
               s->gfx_tasks, t->frame, t->dl, t->ucode, rd(ram, t->dl));
}

static void save_ppm(uint8_t *ram, uint32_t fb, uint32_t frame) {
    uint32_t w = use_rdp_soft ? rdp_soft_width(fb) : gfx_soft_width(fb), h = w == 640 ? 480 : 240;
    char name[256];
    snprintf(name, sizeof(name), "%s/frame-%05u.ppm", shot_dir, frame);
    FILE *f = fopen(name, "wb");
    if (!f) return;
    fprintf(f, "P6\n%u %u\n255\n", w, h);
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            /* osViRepeatLine: el VI repite la primera fila (transiciones de color liso). */
            uint16_t p = ps2full_status()->vi_black ? 0 : px(ram, fb + 2 * ((ps2full_status()->vi_repeat_line ? 0 : y) * w + x));
            uint8_t rgb[3] = {(uint8_t)((p >> 11 & 31) * 255 / 31), (uint8_t)((p >> 6 & 31) * 255 / 31), (uint8_t)((p >> 1 & 31) * 255 / 31)};
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
    shots++;
}

/* Entrada guionizada: PS2FULL_INPUT="1600:START:6,1800:A+Z:6" pulsa esos botones
 * del mando 1 desde el retrace indicado durante los retraces dados. */
extern uint16_t ps2full_buttons;
typedef struct { uint32_t at, len; uint16_t buttons; } Press;
static Press presses[256];
static unsigned num_presses;
/* PS2FULL_PAD2="retrace:BOTONES:duración,...": mando 2 conectado y guionizado (sin red). */
static Press presses2[256];
static unsigned num_presses2;
static uint16_t button_bits(const char *name, size_t n) {
    static const struct { const char *name; uint16_t bit; } map[] = {
        {"A", 0x8000}, {"B", 0x4000}, {"Z", 0x2000}, {"START", 0x1000}, {"DU", 0x0800}, {"DD", 0x0400},
        {"DL", 0x0200}, {"DR", 0x0100}, {"L", 0x0020}, {"R", 0x0010}, {"CU", 0x0008}, {"CD", 0x0004},
        {"CL", 0x0002}, {"CR", 0x0001}};
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
        if (strlen(map[i].name) == n && !strncmp(map[i].name, name, n)) return map[i].bit;
    fprintf(stderr, "Boton desconocido: %.*s\n", (int)n, name);
    exit(2);
}
static void parse_input(const char *spec) {
    while (spec && *spec && num_presses < 256) {
        Press *p = &presses[num_presses];
        char *end;
        p->at = (uint32_t)strtoul(spec, &end, 0);
        if (*end != ':') break;
        const char *b = end + 1;
        p->buttons = 0;
        for (;;) {
            size_t n = strcspn(b, "+:");
            p->buttons |= button_bits(b, n);
            b += n;
            if (*b != '+') break;
            b++;
        }
        p->len = *b == ':' ? (uint32_t)strtoul(b + 1, &end, 0) : 4;
        if (*b != ':') end = (char *)b;
        printf("entrada: retrace %u botones %04X durante %u\n", p->at, p->buttons, p->len);
        num_presses++;
        spec = *end == ',' ? end + 1 : NULL;
    }
}

/* PS2FULL_WAV=archivo: guarda el PCM que el juego entrega al AI (estéreo,
 * 16 bits). La cabecera se completa al terminar. */
static FILE *wav;
static uint32_t wav_bytes, wav_rate, audio_peak;
/* PS2FULL_AI_SIM=1: simula el DAC de la 3DS (consume frecuencia/59,94 muestras
 * por retrace) y responde osAiGetLength como main_3ds.c, para comprobar que el
 * juego ajusta lo que genera. */
static double sim_queue, sim_min = 1e9, sim_max;
static uint32_t sim_rate, sim_last;
/* PS2FULL_AI_SIM=3: además, el DAC avanza con el reloj virtual, no a saltos de un retrace. */
static uint64_t sim_t;
static int sim_continuous(void) { static int c = -1; if (c < 0) c = getenv("PS2FULL_AI_SIM") && atoi(getenv("PS2FULL_AI_SIM")) == 3; return c; }
static void sim_advance(void) {
    const uint64_t now = ps2full_status()->count;
    if (sim_rate && now > sim_t) { sim_queue -= sim_rate * (double)(now - sim_t) / 46875000.0; if (sim_queue < 0) sim_queue = 0; }
    sim_t = now;
}
static uint32_t sim_ai_length(void *user) {
    (void)user;
    /* PS2FULL_AI_SIM=2: el AI de la N64, FIFO de dos buffers; AI_LEN es lo
     * que queda del que suena (lo encolado menos el último, si hay dos). */
    static int real = -1; if (real < 0) real = getenv("PS2FULL_AI_SIM") ? atoi(getenv("PS2FULL_AI_SIM")) : 0;
    if (real == 3) sim_advance();
    if (real == 4) {   /* el de la 3DS (cola sobre el colchón), suavizado */
        static double smooth;
        uint32_t cushion = sim_rate * 3 / 60;
        double raw = sim_rate && sim_queue > cushion ? sim_queue - cushion : 0;
        if (raw > sim_last) raw = sim_last;
        smooth += (raw - smooth) / 32.0;
        return (uint32_t)smooth * 4;
    }
    if (real >= 2) { uint32_t q = (uint32_t)sim_queue; return (q > sim_last ? q - sim_last : q) * 4; }
    uint32_t cushion = sim_rate * 3 / 60;
    if (!sim_rate || sim_queue <= cushion) return 0;
    uint32_t left = (uint32_t)(sim_queue - cushion);
    if (left > sim_last) left = sim_last;
    return left * 4;
}
static void late_audio_run(void);
static void on_audio(uint8_t *ram, uint32_t address, uint32_t bytes, uint32_t frequency, void *user) {
    late_audio_run();   /* el PCM puede ser de la tarea pendiente (main_3ds.c: audio_wait) */
    if (sim_continuous()) sim_advance();
    sim_queue += bytes / 4; sim_last = bytes / 4; sim_rate = frequency;
    (void)user;
    if (!wav_rate) wav_rate = frequency;
    static uint32_t last_freq;
    if (frequency != last_freq && getenv("PS2FULL_AUDIO_RATES")) { printf("[AI] frecuencia %u Hz en el byte %u\n", frequency, wav_bytes); last_freq = frequency; }
    {   /* PS2FULL_AI_LOG=archivo: un buffer del AI por línea (retrace, bytes, dirección, Hz) */
        static FILE *ai_log; static int on = -1;
        if (on < 0) { const char *p = getenv("PS2FULL_AI_LOG"); on = p && (ai_log = fopen(p, "w")) != NULL; }
        if (on) fprintf(ai_log, "%u %u %08X %u\n", ps2full_status()->retraces, bytes, address, frequency);
    }
    for (uint32_t o = 0; o < bytes; o += 4) {
        uint32_t w = rd(ram, address + o);
        int16_t lr[2] = {(int16_t)(w >> 16), (int16_t)w};
        for (unsigned c = 0; c < 2; c++) {
            uint32_t m = (uint32_t)(lr[c] < 0 ? -lr[c] : lr[c]);
            if (m > audio_peak) audio_peak = m;
        }
        if (wav) fwrite(lr, 2, 2, wav);
    }
    wav_bytes += bytes;
}
void ps2full_hot_pcs(void (*cb)(uint32_t pc, uint32_t batches));
static void print_hot(uint32_t pc, uint32_t batches) { if (batches > 1000) printf("  pc %08X: %u lotes\n", pc, batches); }
static uint64_t host_ticks(void) {   /* nanosegundos */
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
static void wav_finish(void) {
    if (!wav) return;
    uint32_t rate = wav_rate ? wav_rate : 32000, h[11] = {0x46464952u, 36 + wav_bytes, 0x45564157u, 0x20746d66u, 16,
        0x00020001u, rate, rate * 4, 0x00100004u, 0x61746164u, wav_bytes};
    fseek(wav, 0, SEEK_SET);
    fwrite(h, 4, 11, wav);
    fclose(wav);
}

/* PS2FULL_INPUT_FILE: input.log grabado en la consola ("retrace botones x y"). */
extern int8_t ps2full_stick_x, ps2full_stick_y;
static FILE *replay;
static uint32_t replay_at = UINT32_MAX;
static unsigned replay_b; static int replay_x, replay_y;
/* El mando local del guion, aparte de ps2full_buttons (en red, ese es el mando 1). */
static Ps2Pad replay_cur;
static void replay_step(uint32_t frame) {
    while (replay && frame >= replay_at) {
        replay_cur = (Ps2Pad){(uint16_t)replay_b, (int8_t)replay_x, (int8_t)replay_y};
        if (fscanf(replay, "%u %x %d %d", &replay_at, &replay_b, &replay_x, &replay_y) != 4) { fclose(replay); replay = NULL; }
    }
}
/* PS2FULL_LATE=1: prueba del dibujo y el audio asíncronos de la 3DS en el
 * peor caso. El fin de cada tarea gráfica (DP) y de audio (SP) se retiene
 * hasta el retrace siguiente, como si el hilo del anfitrión tardara más que
 * un cuadro; idle_wait nunca llega a tiempo. */
static unsigned late_held;
static bool late_task_busy(void *user, int kind) { (void)user; return kind > 0 && kind < 3 && late_busy[kind]; }
static bool late_idle_wait(void *user) { (void)user; late_held++; return false; }
/* Modo lockstep: el runtime espera a la tarea; aquí ya está hecha. */
static void late_audio_run(void);
static void late_task_wait(void *user, int kind) { (void)user; if (kind == PS2_BUSY_AUDIO) late_audio_run(); if (kind > 0 && kind < 3) late_busy[kind] = false; }
/* PS2FULL_LATE=2: cada tarea sigue "ocupada" un número aleatorio de retraces
 * (PS2FULL_LATE_SEED), como un anfitrión de ritmo irregular. */
static int late_mode;
static uint32_t late_rng = 1;
static bool late_coin(void) { late_rng = late_rng * 1103515245u + 12345u; return (late_rng >> 16) % 3 == 0; }
/* PS2FULL_SYNC_LOG=archivo: "retrace hash" por retrace (ps2full_sync_hash). */
static FILE *sync_log;
/* PS2FULL_NET=host:puerto[:retardo] o join:dirección:puerto: juego en red
 * (ps2_net.c). El anfitrión es el mando 1; la entrada local sale de
 * PS2FULL_INPUT_FILE / PS2FULL_INPUT como siempre. 1 conectado, 2 perdido. */
static int net_on;
static void net_log(void *user, const char *line) { (void)user; printf("%s\n", line); fflush(stdout); }
/* PS2FULL_SYNC_TRACE=desde-hasta: además, cada evento del hash en ese tramo
 * ("T retrace tipo a b c reloj"), para localizar una desincronía. */
extern void (*ps2full_sync_note)(char kind, uint32_t a, uint32_t b, uint32_t c, uint64_t when);
static int trace_from = -1, trace_to = -1;
static void sync_note(char kind, uint32_t a, uint32_t b, uint32_t c, uint64_t when) {
    const uint32_t r = ps2full_status()->retraces;
    if (sync_log && (int)r >= trace_from && (int)r <= trace_to)
        fprintf(sync_log, "T %u %c %08X %08X %08X %llu\n", r, kind, a, b, c, (unsigned long long)when);
}
/* PS2FULL_LATE=3: como la 3DS, la tarea de audio se ejecuta de verdad tarde
 * (al pedir el PCM, en el retrace siguiente o antes de la próxima tarea),
 * mientras el juego sigue y puede escribir la RDRAM que la tarea lee. */
static uint32_t late_audio_task;
static uint8_t *late_audio_ram;
static void late_audio_run(void) {
    if (late_audio_task) { const uint32_t t = late_audio_task; late_audio_task = 0; ps2_audio_task(late_audio_ram, t); }
}
static bool late_audio(uint8_t *ram, uint32_t task_addr, void *user) {
    (void)user;
    if (late_mode == 3) {
        late_audio_run();
        late_audio_task = task_addr; late_audio_ram = ram;
        late_busy[PS2_BUSY_AUDIO] = true;
        return true;
    }
    ps2_audio_task(ram, task_addr);
    late_busy[PS2_BUSY_AUDIO] = true;
    return true;
}
static void tpak_log(const char *message);
static void on_frame(uint8_t *ram, uint32_t fb, uint32_t frame, void *user) {
    (void)user;
    late_audio_run();
    for (int k = PS2_BUSY_GFX; k <= PS2_BUSY_AUDIO; k++) if (late_mode != 2 || late_coin()) late_busy[k] = false;
    if (sync_log) fprintf(sync_log, "%u %016llx\n", frame, (unsigned long long)ps2full_sync_hash());
    sample_frame(frame);
    if (sim_rate) {
        if (!sim_continuous()) sim_queue -= sim_rate / 59.94; if (sim_queue < 0) sim_queue = 0;
        if (frame > 600) { if (sim_queue < sim_min) sim_min = sim_queue; if (sim_queue > sim_max) sim_max = sim_queue; }
    }
    if (frame % 60 == 0 && !getenv("PS2FULL_FIXED_TIME")) {   /* como main_3ds.c: el RTC del GB Tower sigue al del cartucho */
        int32_t d = ps2_gbtower_rtc_sync();
        if (d && getenv("PS2FULL_GBT_TRACE")) printf("[gbt rtc] retrace %u ajuste %+d s\n", frame, (int)d);
    }
    if (replay || replay_at != UINT32_MAX) {
        replay_step(frame);
        ps2full_buttons = replay_cur.buttons; ps2full_stick_x = replay_cur.x; ps2full_stick_y = replay_cur.y;
        goto shot;
    }
    uint16_t b = 0;
    for (unsigned i = 0; i < num_presses; i++)
        if (frame - presses[i].at < presses[i].len) b |= presses[i].buttons;
    ps2full_buttons = b;
shot:;
    /* Juego en red: lo de arriba es el mando local; el juego recibe los dos. */
    if (net_on == 1) {
        /* PS2FULL_NET_CHAT="retrace:texto;retrace:texto": mensajes de chat;
         * PS2FULL_NET_LEAVE=retrace: se despide ahí (LEAVE). Lo que llega se
         * escribe como "Chat <nombre>: texto". */
        const char *chat = getenv("PS2FULL_NET_CHAT");
        for (const char *c = chat; c && *c;) {
            unsigned at = 0; char text[64] = "";
            if (sscanf(c, "%u:%63[^;]", &at, text) == 2 && at == frame) ps2_net_chat_send(text);
            c = strchr(c, ';'); if (c) c++;
        }
        char got[64];
        while (ps2_net_chat_receive(got, sizeof got)) printf("Chat %s: %s (retrace %u)\n", ps2_net_peer_name(), got, frame);
        if (getenv("PS2FULL_NET_LEAVE") && (uint32_t)atoi(getenv("PS2FULL_NET_LEAVE")) == frame) {
            printf("Red: LEAVE en el retrace %u\n", frame); ps2_net_close();
        }
    }
    if (net_on) {
        Ps2Pad pads[2], local = {ps2full_buttons, ps2full_stick_x, ps2full_stick_y};
        if (!ps2_net_frame(frame, local, ps2full_sync_hash(), pads) && net_on == 1) {
            net_on = 2; printf("Red: partida sin conexión desde el retrace %u\n", frame);
            const Ps2NetStats *ns = ps2_net_stats();
            ps2_netstate_end(ns->peer_left || ns->state == PS2_NET_OFF, tpak_log);
        }
        ps2full_buttons = pads[0].buttons; ps2full_stick_x = pads[0].x; ps2full_stick_y = pads[0].y;
        ps2full_pads[1] = pads[1];
    } else if (num_presses2) {
        uint16_t b2 = 0;
        for (unsigned i = 0; i < num_presses2; i++)
            if (frame - presses2[i].at < presses2[i].len) b2 |= presses2[i].buttons;
        ps2full_pads[1] = (Ps2Pad){b2, 0, 0};
    }
    /* PS2FULL_SHOTS=desde-hasta: una captura por retrace en ese tramo (además de una cada 30). */
    static int shot_from = -2, shot_to = -1;
    if (shot_from == -2) { shot_from = -1; if (getenv("PS2FULL_SHOTS")) sscanf(getenv("PS2FULL_SHOTS"), "%d-%d", &shot_from, &shot_to); }
    if (getenv("PS2FULL_VI_TRACE") && (int)frame >= shot_from && (int)frame <= shot_to)
        printf("[vi] %u fb %08X ancho %u negro %u repetir %u\n", frame, fb, ps2full_status()->vi_width, ps2full_status()->vi_black, ps2full_status()->vi_repeat_line);
    if (fb && (frame % 30 == 0 || ((int)frame >= shot_from && (int)frame <= shot_to))) save_ppm(ram, fb, frame);
    /* PS2FULL_RDRAM_AT=r1,r2,...: la RDRAM entera en rdram-<retrace>.bin de la carpeta de capturas. */
    if (getenv("PS2FULL_RDRAM_AT")) {
        char key[16]; snprintf(key, sizeof key, ",%u,", frame);
        char list[512]; snprintf(list, sizeof list, ",%s,", getenv("PS2FULL_RDRAM_AT"));
        if (strstr(list, key)) {
            char path[600]; snprintf(path, sizeof path, "%s/rdram-%u.bin", shot_dir, frame);
            FILE *f = fopen(path, "wb"); if (f) { fwrite(ram, 1, 0x800000, f); fclose(f); }
        }
    }
}

/* PS2FULL_DUMP_FILE=dump.bin[,dump2.bin...]: dibuja las tareas volcadas en la
 * 3DS con ZR (cabecera "PS2D" + RDRAM) y guarda su imagen en <volcado>.ppm.
 * PS2FULL_GFX_DUMP=0 lista además los primitivos de la primera. */
uint32_t psr_gfx_task_screen_image(uint8_t *ram, const uint32_t task[16]);
static int replay_dumps(char *list) {
    uint8_t *ram = malloc(0x800000);
    int bad = 0;
    for (char *name = strtok(list, ","); name && ram; name = strtok(NULL, ",")) {
        FILE *f = fopen(name, "rb");
        uint32_t head[20];
        if (!f || fread(head, 4, 20, f) != 20 || head[0] != 0x44325350u || fread(ram, 1, 0x800000, f) != 0x800000) {
            fprintf(stderr, "Volcado no valido: %s\n", name); bad = 1; if (f) fclose(f); continue;
        }
        fclose(f);
        uint32_t fb = psr_gfx_task_screen_image(ram, head + 4) & 0x7fffffu;
        bool ok = gfx_soft_task(ram, head[3]);
        if (!fb) fb = gfx_soft_last_target();
        const GfxSoftStats *g = gfx_soft_stats();
        printf("%s: retrace %u tarea %08X imagen %08X %s, tri %u rect %u desconocidos %u\n", name, head[2], head[3], fb,
               ok ? "OK" : "FALLIDA", g->triangles, g->rects, g->unknown);
        if (!fb) continue;
        char out[512];
        snprintf(out, sizeof out, "%s.ppm", name);
        uint32_t w = gfx_soft_width(fb), h = w == 640 ? 480 : 240;
        FILE *p = fopen(out, "wb");
        if (!p) continue;
        fprintf(p, "P6\n%u %u\n255\n", w, h);
        for (uint32_t i = 0; i < w * h; i++) {
            uint16_t v = px(ram, fb + 2 * i);
            uint8_t rgb[3] = {(uint8_t)((v >> 11 & 31) * 255 / 31), (uint8_t)((v >> 6 & 31) * 255 / 31), (uint8_t)((v >> 1 & 31) * 255 / 31)};
            fwrite(rgb, 1, 3, p);
        }
        fclose(p);
        static uint8_t view[400 * 240 * 3];
        if (gfx_soft_view(fb, view)) {   /* PS2FULL_VIEW3DS */
            snprintf(out, sizeof out, "%s.3ds.ppm", name);
            if ((p = fopen(out, "wb"))) { fprintf(p, "P6\n400 240\n255\n"); fwrite(view, 1, sizeof view, p); fclose(p); }
        }
    }
    free(ram);
    return bad;
}

static void tpak_log(const char *message) { fprintf(stderr, "%s\n", message); }
/* PS2FULL_DMA_TRACE=bytes: anota cada DMA de cartucho de al menos ese tamaño. */
static uint32_t dma_trace_min;
static void dma_trace(uint32_t rom, uint32_t dram, uint32_t size) {
    if (size >= dma_trace_min) printf("[dma] retrace %u rom %08X ram %08X %u bytes\n", ps2full_status()->retraces, rom, dram, size);
}
/* PS2FULL_GBNATIVE=cuadros: al empezar el emulador del GB Tower, el cartucho se
 * juega con Gambatte (ps2_gbnative.cpp) esos cuadros, con los botones de
 * PS2FULL_GBNATIVE_INPUT ("cuadro:A|B|START|SELECT|UP|DOWN|LEFT|RIGHT:cuadros,..."),
 * y luego la partida vuelve al Transfer Pak y al GB Tower. Guarda gbnative.ppm
 * (último cuadro) y gbnative.wav en la carpeta de capturas. */
static void gbnative_log(const char *line) { printf("[gbnative] %s\n", line); }
static void gbnative_ppm(const uint8_t *ram, uint32_t framebuffer, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n320 240\n255\n");
    for (uint32_t i = 0; i < 320 * 240; i++) {
        uint32_t a = (framebuffer & 0x7fffffu) + i * 2;
        uint16_t p = *(const uint16_t *)(ram + ((a & 0x7ffffeu) ^ 2u));
        uint8_t c[3] = {(uint8_t)((p >> 11 & 31) << 3), (uint8_t)((p >> 6 & 31) << 3), (uint8_t)((p >> 1 & 31) << 3)};
        fwrite(c, 1, 3, f);
    }
    fclose(f);
}
static void gbnative_host(uint8_t *ram, const char *dir) {
    static int frames = -1; static bool done;
    if (frames < 0) {
        frames = getenv("PS2FULL_GBNATIVE") ? atoi(getenv("PS2FULL_GBNATIVE")) : 0;
        ps2_gbt_hide_load = getenv("PS2FULL_GBNATIVE") != NULL;
        /* PS2FULL_GBNATIVE_BIOS=archivo: la BIOS de la GBC (2304 bytes). */
        FILE *bf = getenv("PS2FULL_GBNATIVE_BIOS") ? fopen(getenv("PS2FULL_GBNATIVE_BIOS"), "rb") : NULL;
        if (bf) {
            uint8_t data[0x901]; const size_t n = fread(data, 1, sizeof data, bf); fclose(bf);
            printf("[gbnative] BIOS de GBC: %s\n", ps2_gbn_set_bios(data, (uint32_t)n) ? "cargada" : "no vale");
        }
    }
    const Ps2Status *s = ps2full_status();
    if (!frames || done || !s->gbtower_retrace || s->retraces - s->gbtower_retrace >= 30 || s->retraces - s->gbtower_retrace < 1) return;
    static uint32_t first;
    if (!first) first = s->retraces;
    bool clean;
    if (getenv("PS2FULL_GBNATIVE_DIRECT")) {
        /* Arranque directo, como en la consola: Gambatte en cuanto la torre ha
         * leído el cartucho; la torre sigue retrace a retrace sin su CPU GB
         * hasta quitar su barra (aquí Gambatte aún no corre: solo se comprueba
         * el lado de la torre) y luego la N64 se para. */
        if (!ps2_gbn_start(ram, gbnative_log)) return;
        const uint32_t from = s->retraces;
        ps2_gbn_hold_border(true);
        ps2_gbn_frame_reset();
        const bool was_loading = ps2_gbn_tower_hold(ram, false);
        const uint32_t watch_fb = s->framebuffer;   /* la torre alterna dos: se mira siempre el mismo */
        ps2_gbn_frame_watch(ram, watch_fb);
        printf("[gbnative] arranque directo en el retrace %u (%u tras la primera tarea de la torre)\n", from, from - first);
        bool loading = true;
        clean = false;
        while (s->retraces - from < 300 && ps2full_run(1)) {
            loading = ps2_gbn_tower_hold(ram, ps2_gbn_frame_stable() >= 8);
            if (s->framebuffer != watch_fb) continue;
            clean = ps2_gbn_frame_watch(ram, watch_fb);
            if ((!loading && clean) || (!was_loading && !loading && ps2_gbn_frame_stable() >= 8)) break;
        }
        printf("[gbnative] barra quitada en %u retraces (carga %s, marco %s)\n", s->retraces - from, loading ? "sin acabar" : "acabada", clean ? "limpio" : "con barra");
        ps2_gbn_tower_release(ram);
        ps2_gbn_hold_border(false);
        ps2_gbn_frame_dirty();
    } else {
        if (s->retraces - first < 120) return;
        /* Como en la consola: se entra cuando la barra "a Menú" sustituye a
         * "Cargando..." (el marco queda limpio) o pasados 600 retraces. */
        clean = ps2_gbn_frame_watch(ram, s->framebuffer);
        if ((!clean && s->retraces - first < 600) || !ps2_gbn_start(ram, gbnative_log)) return;
    }
    done = true;
    printf("[gbnative] retrace %u, marco %s\n", s->retraces, clean ? "sin barras" : "con la barra");
    if (clean) ps2_gbn_frame_clean(ram, s->framebuffer);
    if (getenv("PS2FULL_GBNATIVE_RDRAM")) {   /* la RDRAM al tomar el control (análisis) */
        FILE *f = fopen(getenv("PS2FULL_GBNATIVE_RDRAM"), "wb");
        if (f) { fwrite(ram, 1, 0x800000, f); fclose(f); }
        printf("[gbnative] framebuffer %08X\n", s->framebuffer);
    }
    struct { unsigned at, mask, len; } presses[64]; unsigned np = 0;
    for (const char *p = getenv("PS2FULL_GBNATIVE_INPUT"); p && *p && np < 64;) {
        char name[16] = {0}; int n = 0;
        if (sscanf(p, "%u:%15[A-Z]:%u%n", &presses[np].at, name, &presses[np].len, &n) != 3) break;
        static const char *names[] = {"A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN"};
        presses[np].mask = 0;
        for (unsigned i = 0; i < 8; i++) if (!strcmp(name, names[i])) presses[np].mask = 1u << i;
        np++; p += n; if (*p == ',') p++;
    }
    char path[512]; snprintf(path, sizeof path, "%s/gbnative.wav", dir);
    FILE *w = fopen(path, "wb"); if (w) fseek(w, 44, SEEK_SET);
    uint32_t bytes = 0; int16_t pcm[2048 * 2];
    /* PS2FULL_GBT_SPEED=1|2: la velocidad de la torre (Doduo, Dodrio) escrita
     * en su byte, como si estuviera desbloqueada y elegida. */
    if (getenv("PS2FULL_GBT_SPEED")) {
        const uint32_t base = ps2full_section_base(276);
        if (base) ram[((base + 0x2F9A8u /* JP (USA 0x2FC5A) */) & 0x7fffffu) ^ 3u] = (uint8_t)atoi(getenv("PS2FULL_GBT_SPEED"));
    }
    ps2_gbn_set_speed(ps2_gbtower_speed());
    printf("[gbnative] velocidad de la torre: %u\n", ps2_gbtower_speed());
    unsigned gb_frames = 0;
    for (int f = 0; f < frames; f++) {
        unsigned b = 0;
        for (unsigned i = 0; i < np; i++) if ((unsigned)f >= presses[i].at && (unsigned)f < presses[i].at + presses[i].len) b |= presses[i].mask;
        for (unsigned k = ps2_gbn_speed_frames(); k; k--) { ps2_gbn_frame(b); gb_frames++; }
        unsigned n = ps2_gbn_audio(pcm, 2048);
        if (w) { fwrite(pcm, 4, n, w); bytes += n * 4; }
        /* Una imagen por cuadro, como en la consola (fundidos del borde);
         * PS2FULL_GBNATIVE_SHOTS=c1,c2,... guarda gbnative-<cuadro>.ppm. */
        ps2_gbn_draw(ram, s->framebuffer);
        char key[16]; snprintf(key, sizeof key, ",%d,", f + 1);
        char list[512]; snprintf(list, sizeof list, ",%s,", getenv("PS2FULL_GBNATIVE_SHOTS") ? getenv("PS2FULL_GBNATIVE_SHOTS") : "");
        if (strstr(list, key)) { snprintf(path, sizeof path, "%s/gbnative-%d.ppm", dir, f + 1); gbnative_ppm(ram, s->framebuffer, path); }
    }
    printf("[gbnative] %d vueltas, %u cuadros de Game Boy\n", frames, gb_frames);
    snprintf(path, sizeof path, "%s/gbnative.ppm", dir);
    gbnative_ppm(ram, s->framebuffer, path);
    if (w) {
        uint32_t h[11] = {0x46464952u, 36 + bytes, 0x45564157u, 0x20746d66u, 16, 0x00020001u, GBN_AUDIO_RATE, GBN_AUDIO_RATE * 4, 0x00100004u, 0x61746164u, bytes};
        fseek(w, 0, SEEK_SET); fwrite(h, 4, 11, w); fclose(w);
    }
    printf("[gbnative] %d cuadros; vuelta al GB Tower: %s\n", frames, ps2_gbn_finish(ram) ? "partida devuelta" : "FALLO");
}
int main(int argc, char **argv) {
#ifdef PS2_NATIVE_BATTLE
    ps2_native_battle_init("port/build/native-viewer");
    ps2_native_residency_enable(NULL,native_resources_quiesce,NULL);
#endif
    if (getenv("PS2FULL_DUMP_FILE")) {
        int result=replay_dumps(getenv("PS2FULL_DUMP_FILE"));
#ifdef PS2_NATIVE_BATTLE
        ps2_native_battle_free();
#endif
        return result;
    }
    const char *path = argc > 1 ? argv[1] : "Pocket Monsters Stadium GS (J).z64";
    uint32_t frames = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 0) : 300;
    if (argc > 3) shot_dir = argv[3];
    parse_input(getenv("PS2FULL_INPUT"));
    if (getenv("PS2FULL_PAD2")) {   /* el mismo análisis, en la segunda lista */
        Press saved[256]; unsigned n = num_presses;
        memcpy(saved, presses, sizeof saved); num_presses = 0;
        parse_input(getenv("PS2FULL_PAD2"));
        memcpy(presses2, presses, sizeof presses2); num_presses2 = num_presses ? num_presses : 0;
        memcpy(presses, saved, sizeof saved); num_presses = n;
        ps2full_pads_present = 0x2;
        printf("Mando 2 conectado (%u pulsaciones)\n", num_presses2);
    }
    if (getenv("PS2FULL_INPUT_FILE") && (replay = fopen(getenv("PS2FULL_INPUT_FILE"), "r")) &&
        fscanf(replay, "%u %x %d %d", &replay_at, &replay_b, &replay_x, &replay_y) != 4) { fclose(replay); replay = NULL; }
    /* PS2FULL_AUDIO=hle (por defecto), rsp (microcódigo recompilado) o check. */
    const char *am = getenv("PS2FULL_AUDIO");
    if (am) ps2_audio_mode = !strcmp(am, "rsp") ? PS2_AUDIO_RSP : !strcmp(am, "check") ? PS2_AUDIO_CHECK : PS2_AUDIO_HLE;
    use_rdp_soft = getenv("PS2FULL_GFX") && !strcmp(getenv("PS2FULL_GFX"), "rdp");
    Ps2Rom rom;
    if (!ps2_rom_init(&rom) || !ps2_rom_add(&rom, path, 0, 0x04000000u)) { fprintf(stderr, "No se pudo abrir %s\n", path); return 2; }
    /* PS2FULL_ROM_3DS=n: la caché de la 3DS (44 MiB, precarga del final, 8
     * lectores) con lectura anticipada de n bloques, para probar ps2_rom.c. */
    if (getenv("PS2FULL_ROM_3DS")) {
        ps2_rom_cache(&rom, (size_t)44 << 20);
        ps2_rom_handles(&rom, path, 8);
        ps2_rom_readahead(&rom, (unsigned)strtoul(getenv("PS2FULL_ROM_3DS"), NULL, 0));
        rom.pin_max = 64;   /* algunos bloques fijos, como en la 3DS */
        ps2_rom_pin(&rom, 0x17F0000u); ps2_rom_pin(&rom, 0x17F8000u); ps2_rom_pin(&rom, 0x0670000u);
        ps2_rom_preload(&rom, 0x02800000u, 0x04000000u);
        rom.hits = rom.misses = rom.reads = 0;
    } else ps2_rom_cache(&rom, 0x04000000u);
    uint8_t *ram = malloc(0x800000);
    if (getenv("PS2FULL_WAV") && (wav = fopen(getenv("PS2FULL_WAV"), "wb"))) fseek(wav, 44, SEEK_SET);
    Ps2Hooks hooks = {.on_task = on_task, .on_frame = on_frame, .on_audio = on_audio, .ticks = host_ticks};
    ps2full_ticks = host_ticks;   /* tiempos del GB Tower (gbtower_rsp.cpp) */
    if (getenv("PS2FULL_AI_SIM")) hooks.ai_length = sim_ai_length;
    if (getenv("PS2FULL_LATE")) {
        hooks.task_busy = late_task_busy; hooks.idle_wait = late_idle_wait; hooks.audio_async = late_audio; hooks.task_wait = late_task_wait;
        late_mode = atoi(getenv("PS2FULL_LATE"));
        if (getenv("PS2FULL_LATE_SEED")) late_rng = (uint32_t)strtoul(getenv("PS2FULL_LATE_SEED"), NULL, 0);
    }
    if (getenv("PS2FULL_LOCKSTEP")) { ps2full_set_lockstep(true); printf("Modo lockstep\n"); }
    if (getenv("PS2FULL_SYNC_LOG")) sync_log = fopen(getenv("PS2FULL_SYNC_LOG"), "w");
    if (getenv("PS2FULL_SYNC_TRACE") && sscanf(getenv("PS2FULL_SYNC_TRACE"), "%d-%d", &trace_from, &trace_to) == 2) ps2full_sync_note = sync_note;
    const char *flash_path = getenv("PS2FULL_FLASH");
    if (!flash_path) flash_path = "port/build/full/stadium2.fla";
    if (!ps2_saves_open(flash_path, tpak_log)) { fprintf(stderr, "No se pudo cargar la partida de Stadium 2\n"); return 2; }
    if (!ram || !ps2full_start(&rom, ram, &hooks)) { fprintf(stderr, "Arranque rechazado\n"); return 2; }
    const char *tpak_dir = getenv("PS2FULL_TPAK_DIR");
    if (!tpak_dir) tpak_dir = "port/build/full";
    if (!ps2_tpak_init(tpak_dir, tpak_log)) fprintf(stderr, "TPAK: revisar transferpak.cfg y partidas\n");
#ifdef PS2_NATIVE_BATTLE
    /* PS2FULL_NATIVE_OFF=1: adaptadores C apagados, como la consola sin native-off.txt. */
    /* En lockstep, como la consola sin native-off.txt: los adaptadores cambian
     * los checkpoints (el reloj virtual) y los dos lados deben coincidir. */
    char adapters[512] = "";
    if (getenv("PS2FULL_NATIVE_OFF") || ps2full_lockstep() || getenv("PS2FULL_NET")) { extern void ps2_native_switches(const char *, char *, size_t); ps2_native_switches(NULL, adapters, sizeof adapters); }
#else
    const char *adapters = NULL;
#endif
    if (getenv("PS2FULL_NET")) {
        char mode[8] = "", addr[64] = "127.0.0.1"; unsigned port = 0, delay = 3;
        const char *spec = getenv("PS2FULL_NET");
        /* room-host:servidor:puerto:sala[:contraseña[:retardo]] o
         * room-join:servidor:puerto:sala[:contraseña]: por el servidor de salas. */
        char room[32] = "", pass[24] = "";
        int room_mode = 0;
        if (!strncmp(spec, "room-host:", 10) || !strncmp(spec, "room-join:", 10)) {
            room_mode = spec[5] == 'h' ? 1 : 2;
            const int n = sscanf(spec + 10, "%63[^:]:%u:%31[^:]:%23[^:]:%u", addr, &port, room, pass, &delay);
            if (n < 3) { fprintf(stderr, "PS2FULL_NET: room-host:servidor:puerto:sala[:contraseña[:retardo]]\n"); return 2; }
            if (!strcmp(pass, "-")) pass[0] = 0;
        }
        bool host = room_mode ? room_mode == 1 : sscanf(spec, "host:%u:%u", &port, &delay) >= 1;
        if (!room_mode && !host && sscanf(spec, "join:%63[^:]:%u", addr, &port) != 2) { fprintf(stderr, "PS2FULL_NET: host:puerto[:retardo], join:direccion:puerto o room-host/room-join\n"); return 2; }
        (void)mode;
        ps2full_set_lockstep(true);
        ps2full_pads_present = 0x2;   /* mando 2: el otro jugador */
        Ps2NetIo nio; Ps2NetIdent id;
        ps2_net_ident(&id, &rom, adapters);
        printf("Red: identidad build %08X ROM %08X partida %08X paks %08X\n", id.build, id.rom, id.flash, id.tpak);
        ps2_net_set_name(getenv("PS2FULL_NET_NAME") ? getenv("PS2FULL_NET_NAME") : host ? "PC 1" : "PC 2");
        const bool opened = room_mode ? ps2_net_room_open(&nio, addr, port, host, room, pass, false, host ? "PC 1" : "PC 2",
                                                     getenv("PS2FULL_NET_LANGUAGE") ? atoi(getenv("PS2FULL_NET_LANGUAGE")) : 0, ps2_net_ident_hash(&id), net_log)
                                      : ps2_net_udp_open(&nio, host, addr, port, net_log);
        const unsigned timeout = getenv("PS2FULL_NET_TIMEOUT") ? (unsigned)atoi(getenv("PS2FULL_NET_TIMEOUT")) * 1000u : 60000u;
        if (!opened) { fprintf(stderr, "Red: no se pudo conectar\n"); return 2; }
        /* La sala previa: listo enseguida; la partida empieza cuando el otro
         * también. Si el invitado se va antes, el anfitrión vuelve a esperar. */
        for (;;) {
            if (!ps2_net_connect(&nio, host ? 0 : 1, delay, &id, timeout)) { fprintf(stderr, "Red: no se pudo conectar\n"); return 2; }
            /* Primero el estado inicial (la partida del anfitrión y el cartucho
             * de cada uno); listo cuando ha llegado todo. */
            ps2_netstate_begin(host ? 0 : 1);
            printf("Red: en la sala previa con %s, intercambiando el estado inicial\n", ps2_net_peer_name());
            bool gone = false, ready = false;
            const uint64_t t0 = host_ticks();
            while (!ready || !ps2_net_peer_ready()) {
                if (!ps2_net_service()) { gone = true; break; }
                if (!ready && ps2_netstate_progress() == 100) {
                    ready = true; ps2_net_ready(true);
                    printf("Red: estado inicial intercambiado en %llu ms\n", (unsigned long long)((host_ticks() - t0) / 1000000u));
                }
                nio.wait(nio.user, 10);
            }
            if (!gone) break;
            if (!host) { fprintf(stderr, "Red: el anfitrión se fue de la sala previa\n"); return 2; }
            printf("Red: el invitado se fue de la sala previa; esperando a otro\n");
            ps2_net_udp_forget_peer();
        }
        printf("Red: los dos listos\n");
        if (!ps2_netstate_apply(tpak_log)) { fprintf(stderr, "Red: el estado inicial no vale\n"); return 2; }
        net_on = 1;
    }
    /* PS2FULL_AUDIO_PROF=1: tiempo del HLE de audio por comando, al final. */
    if (getenv("PS2FULL_AUDIO_PROF")) audio_hle_ticks = host_ticks;
    if (getenv("PS2FULL_DMA_TRACE")) { dma_trace_min = (uint32_t)strtoul(getenv("PS2FULL_DMA_TRACE"), NULL, 0); ps2full_dma_trace = dma_trace; }
    sample_start();
    bool ok = true;
    for (uint32_t done = 0; ok && done < frames; done += 30) {
        ok = ps2full_run(30);
        if (ok) ps2_saves_flush(host_ticks() / 1000000u, false);
        if (ok) gbnative_host(ram, shot_dir);
        /* PS2FULL_GBT_DUMPMOD=carpeta: la sección 276 (+0x32000) y la estructura del
         * emulador (+0x6000) cada 30 retraces con el GB Tower activo (análisis). */
        if (ok && getenv("PS2FULL_GBT_DUMPMOD") && ps2full_status()->gbtower_retrace) {
            const uint32_t base = ps2full_section_base(276), st = ps2_gbtower_state();
            char p[512]; snprintf(p, sizeof p, "%s/mod-%05u.bin", getenv("PS2FULL_GBT_DUMPMOD"), ps2full_status()->retraces);
            FILE *f = base ? fopen(p, "wb") : NULL;
            if (f) { fwrite(ram + (base & 0x7fffffu), 1, 0x32000, f); if (st) fwrite(ram + (st & 0x7fffffu), 1, 0x6000, f); fclose(f); }
        }
        const Ps2Status *s = ps2full_status();
        const RdpStats *r = rdp_soft_stats();
        const GfxSoftStats *g = gfx_soft_stats();
        printf("retrace %u: hilos %u, cambios %u, DMA %u (%u bytes), fragmentos %u, gfx %u, audio %u, fb 0x%08X, swaps %u, ",
               s->retraces, s->threads_created, s->thread_switches, s->dma_requests, s->dma_bytes,
               s->fragments_linked, s->gfx_tasks, s->audio_tasks, s->framebuffer, s->swaps);
        if (use_rdp_soft) printf("rect %u/%u\n", r->fills, r->tex_rects);
        else printf("tri %u, rect %u, JPEG %u, desconocidos %u, fallidas %u, ", g->triangles, g->rects, g->jpeg, g->unknown, g->failed);
        printf("AI %u (%u bytes, pico %u, audio fallido %u)\n", s->audio_buffers, wav_bytes, audio_peak, s->audio_failed);
        fflush(stdout);
    }
    const Ps2Status *s = ps2full_status();
    if (!ok) printf("FALLO: %s detalle 0x%08X pc 0x%08X\n", s->stage ? s->stage : "?", s->detail, s->pc);
    else printf("OK: %u retraces, primera tarea grafica en retrace %u, %u capturas\n", s->retraces, first_gfx_frame, shots);
    if (sim_rate) printf("DAC simulado: cola entre %.0f y %.0f muestras (desde el retrace 600)\n", sim_min, sim_max);
    if (s->audio_tasks) printf("audio: %u tareas, %.1f us por tarea\n", s->audio_tasks, s->audio_ticks / 1000.0 / s->audio_tasks);
    printf("checkpoints: %llu (%.0f por retrace); PC con mas lotes:\n", (unsigned long long)s->checkpoints, (double)s->checkpoints / s->retraces);
    ps2full_hot_pcs(print_hot);
    printf("ROM: %u aciertos, %u fallos de cache, %u lecturas\n", rom.hits, rom.misses, rom.reads);
    printf("Audio: %u voces atascadas pisadas por una carga (%u lecturas con lo de antes)\n", audio_hle_kept_reads, audio_hle_kept_tasks);
    if (audio_hle_ticks) {
        uint64_t total = 0;
        for (unsigned i = 0; i < 32; i++) total += audio_hle_op_ticks[i];
        for (unsigned i = 0; i < 32; i++)
            if (audio_hle_op_count[i])
                printf("audio HLE %02X: %u veces, %.1f ms (%.1f %%)\n", i, audio_hle_op_count[i],
                       audio_hle_op_ticks[i] / 1e6, total ? 100.0 * audio_hle_op_ticks[i] / total : 0.0);
    }
    Ps2TpakStats ts = ps2_tpak_stats();
    printf("TPAK: paks %u, lecturas %u, escrituras %u, bytes SRAM escritos %u\n",
           ps2_tpak_pattern(), ts.reads, ts.writes, ts.ram_writes);
    if (ok) {
        if (!ps2_saves_close()) { fprintf(stderr, "Cambios sin guardar; copia anterior conservada\n"); ok = false; }
    } else fprintf(stderr, "Fallo del juego: no se fuerzan los cambios pendientes al disco\n");
    ps2full_stop();
    ps2_rom_close(&rom);
    free(ram);
    sample_stop();
    if (sync_log) fclose(sync_log);
    if (net_on) {
        const Ps2NetStats *ns = ps2_net_stats();
        printf("Red: %s, retardo %u, ida y vuelta %u ms, esperas %u (%u ms), paquetes %u enviados (%u reenvíos) %u recibidos, desincronía %s\n",
               ns->state == PS2_NET_DESYNC ? "DESINCRONIZADO" : ns->state == PS2_NET_LOST ? "perdida" : "bien",
               ns->delay, ns->rtt_ms, ns->waits, ns->wait_ms, ns->sent, ns->resent, ns->received,
               ns->desync_frame ? "SI" : "no");
        ps2_net_close(); ps2_net_udp_close();
    }
#ifdef PS2_NATIVE_BATTLE
    ps2_native_battle_free();
#endif
    return ok ? 0 : 1;
}
