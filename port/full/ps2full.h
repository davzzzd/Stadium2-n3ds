#ifndef PS2FULL_H
#define PS2FULL_H
/* Runtime general del juego completo: hilos cooperativos, colas, eventos y
 * servicios de libultra sobre el código recompilado de Stadium 2. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../include/ps2_rom.h"

typedef struct {
    uint32_t addr, dl, dl_size, ucode, type, flags, frame;
} Ps2Task;

typedef void (*Ps2TaskHook)(uint8_t *ram, const Ps2Task *task, void *user);
typedef void (*Ps2FrameHook)(uint8_t *ram, uint32_t framebuffer, uint32_t retrace, void *user);
/* Buffer del AI: `bytes` de PCM estéreo de 16 bits (L,R por palabra) en `address`. */
typedef void (*Ps2AudioHook)(uint8_t *ram, uint32_t address, uint32_t bytes, uint32_t frequency, void *user);

typedef struct {
    const char *stage;       /* NULL mientras no hay fallo */
    uint32_t detail, pc;
    uint64_t count;          /* reloj virtual de 46,875 MHz */
    uint32_t retraces, gfx_tasks, audio_tasks, other_tasks;
    uint32_t threads_created, thread_switches, dma_requests, dma_bytes;
    uint32_t fragments_linked, last_fragment_base, last_fragment_section;
    uint32_t framebuffer, swaps, checkpoints, notes, bubbles; /* bubbles: call-bubble-dispatch */
    uint32_t vi_width;       /* ancho del modo de osViSetMode (0 si no se fijó) */
    uint32_t vi_repeat_line; /* osViRepeatLine: el VI repite la primera fila (transiciones de color liso) */
    uint32_t vi_black;       /* osViBlack: el VI no muestra nada (pantalla negra) */
    uint32_t gbtower_retrace; /* último retrace con una tarea RSP del GB Tower (0: nunca) */
    uint32_t audio_buffers, audio_failed; /* buffers entregados al AI, tareas de audio fallidas */
    uint64_t audio_ticks;    /* tiempo total del microcódigo de audio (unidades de hooks.ticks) */
} Ps2Status;

typedef struct {
    Ps2TaskHook on_task;     /* tarea SP iniciada (gráficos o audio) */
    Ps2FrameHook on_frame;   /* cada retrace de VI */
    Ps2AudioHook on_audio;   /* cada buffer que el juego entrega al AI */
    uint64_t (*ticks)(void); /* opcional: reloj del anfitrión para medir el audio */
    void (*gfx_wait)(void *user); /* opcional: espera a que el dibujo asíncrono termine */
    void *user;
    void (*host_yield)(void);/* opcional: respiro para el sistema anfitrión */
    /* Opcionales, para dibujo y audio asíncronos sin bloquear al juego:
     * - task_busy: el anfitrión sigue con la tarea de ese tipo (PS2_BUSY_*); su
     *   fin (DP o SP) se retiene y el juego sigue ejecutándose.
     * - idle_wait: todos los hilos esperan y el siguiente evento está retenido;
     *   el anfitrión espera a su trabajo hasta su plazo real. Devuelve true si
     *   algo terminó; si no, el reloj virtual sigue (como un RDP lento).
     * - audio_async: recibe la tarea de audio; true si la ejecutará el anfitrión
     *   (entonces task_busy(PS2_BUSY_AUDIO) retiene su fin de SP). */
    bool (*task_busy)(void *user, int kind);
    bool (*idle_wait)(void *user);
    bool (*audio_async)(uint8_t *ram, uint32_t task_addr, void *user);
    /* Opcional: bytes que le quedan al DAC por reproducir (osAiGetLength). Sin él valen 0 y el juego genera siempre el máximo por
     * cuadro (un 3 % más de lo que se consume a 59,94 Hz). */
    uint32_t (*ai_length)(void *user);
    /* Opcional (modo lockstep): bloquea hasta que el anfitrión termina la tarea
     * de ese tipo (PS2_BUSY_*), para entregar su fin en su tiempo virtual. */
    void (*task_wait)(void *user, int kind);
} Ps2Hooks;
enum { PS2_BUSY_GFX = 1, PS2_BUSY_AUDIO = 2 };

bool ps2full_start(Ps2Rom *rom, uint8_t *ram, const Ps2Hooks *hooks);
/* Ejecuta hasta completar `retraces` retraces adicionales o hasta un fallo. */
bool ps2full_run(uint32_t retraces);
const Ps2Status *ps2full_status(void);
/* Las últimas escrituras grandes en RDRAM (DMA del cartucho, descompresión
 * Yay0), para saber quién pisó una lista de dibujo (psr_gfx_on_garbage).
 * Las anota el hilo del juego; se consultan desde el gráfico sin cerrojo
 * (diagnóstico: una entrada a medio escribir solo da un dato raro). */
enum { PS2_WRITE_DMA = 1, PS2_WRITE_YAY0 = 2 };
void ps2full_note_write(uint32_t dram, uint32_t size, unsigned kind, uint32_t source);
/* Antes de una descompresión Yay0: el anfitrión espera a las listas enviadas
 * que aún no ha dibujado y que leen [dram, dram+size) (main_3ds.c
 * gfx_write_wait). En la N64 el RSP ya las había leído al dar SP por
 * terminado; el port las lee después, en otro hilo. Solo Yay0: es la que pisa
 * listas (los menús de minijuegos) y es poco frecuente; las DMA, unas 4 por
 * retrace, recorrerían cada lista (~ms en la consola). */
extern void (*ps2full_before_write)(uint32_t dram, uint32_t size, unsigned kind);
/* Esperas de los hilos del juego en colas de mensajes (osRecvMesg/osSendMesg
 * bloqueantes), por hilo (su función de entrada) y cola: veces, tiempo real
 * (ps2full_ticks) y retraces virtuales. Para ver qué espera el juego cuando
 * genera menos cuadros sin estar ocupado (main_3ds.c, en las caídas de
 * ritmo). ps2full_wait_take copia lo acumulado desde la anterior y lo pone a
 * cero; waiting: las que siguen abiertas (con lo que llevan). Sin cerrojo:
 * diagnóstico, una entrada a medias solo da un dato raro. */
/* waker: quién despertó la última: la función de entrada del hilo que envió
 * (0x8xxxxxxx), o PS2_WAKE_* (con el tipo de evento retenido en los bits bajos). */
enum { PS2_WAKE_RETRACE = 1, PS2_WAKE_TIMER = 2, PS2_WAKE_DMA = 3, PS2_WAKE_FLASH = 4, PS2_WAKE_EVENT = 0x100 };
typedef struct { uint32_t entry, mq; int32_t pri; uint32_t n; uint64_t ticks; uint64_t vcount; bool waiting, sending; uint32_t waker; } Ps2WaitStat;
unsigned ps2full_wait_take(Ps2WaitStat *out, unsigned max);
/* Estado de cada hilo del juego ahora mismo (para muestrear desde otro hilo,
 * main_3ds.c): estado 1 parado, 2 listo, 3 corriendo, 4 esperando en mq.
 * Devuelve cuántos; *running: la entrada del que corre (0: ninguno). */
typedef struct { uint32_t entry, mq; int32_t pri; uint8_t state; } Ps2ThreadState;
unsigned ps2full_threads(Ps2ThreadState *out, unsigned max, uint32_t *running);
/* Lecturas del reloj (osGetCount/osGetTime) por dirección de retorno y hilo
 * desde la anterior llamada (las pone a cero). */
typedef struct { uint32_t ra, entry, n; } Ps2ClockStat;
/* Lotes de checkpoint (256 vueltas de bucle cada uno) por PC del bucle e hilo,
 * desde la anterior llamada (los pone a cero): dónde gasta el juego su tiempo
 * virtual. */
typedef struct { uint32_t pc, entry, batches; } Ps2LoopStat;
unsigned ps2full_loop_take(Ps2LoopStat *out, unsigned max);
unsigned ps2full_clock_take(Ps2ClockStat *out, unsigned max);
/* "VI", "SP", "DP", "SI" o NULL: la cola de un evento del sistema. */
const char *ps2full_queue_name(uint32_t mq);
/* Reloj virtual que avanza cada CHECKPOINT_BATCH (256) vueltas de bucle del
 * código recompilado (2048 por defecto); fuera de 64..65536 no cambia.
 * Devuelve el valor en uso. Menos cuentas: más trabajo del juego cabe en cada
 * retrace (los tramos se cortan al llegar el reloj al retrace). */
uint32_t ps2full_set_count_per_batch(uint32_t counts);
/* Modo lockstep (juego en red, reproducciones exactas): la ejecución depende
 * solo de las entradas, no del ritmo del anfitrión. Los fines de tarea GPU y
 * audio llegan siempre en su tiempo virtual (el anfitrión espera con
 * task_wait), osAiGetLength sale de un DAC virtual como el de la N64 y las
 * cuentas por lote son las de serie. Llamar antes de ps2full_start. */
void ps2full_set_lockstep(bool on);
bool ps2full_lockstep(void);
/* Hash de sincronía: resume los mensajes entregados (cola, mensaje, origen,
 * reloj virtual), las DMA y las lecturas de mando. Dos máquinas en lockstep
 * con el mismo estado inicial y las mismas entradas deben dar el mismo valor
 * en cada retrace; el primero que difiere localiza la desincronía. */
uint64_t ps2full_sync_hash(void);
/* Mandos. El 1 sale de ps2full_buttons/ps2full_stick_x/y (ps2full_pads[0] se
 * copia de ahí en cada lectura); los 2-4 de ps2full_pads[i], conectados si su
 * bit está en ps2full_pads_present (fijarlo antes de ps2full_start: el juego
 * mira qué mandos hay al arrancar). */
typedef struct { uint16_t buttons; int8_t x, y; } Ps2Pad;
extern uint8_t ps2full_pads_present;
extern Ps2Pad ps2full_pads[4];
extern uint16_t ps2full_buttons;
extern int8_t ps2full_stick_x, ps2full_stick_y;
/* Cuentas de reloj virtual por retrace (46 875 000 / 60). */
enum { PS2_COUNT_PER_RETRACE = 781250 };
/* La más reciente que cubre addr; false si ninguna de las anotadas. */
bool ps2full_find_write(uint32_t addr, uint32_t *dram, uint32_t *size, unsigned *kind, uint32_t *source, uint32_t *retrace, uint32_t *age);
/* Optional platform tick source; when set, the runtime times ROM DMA (stall
 * diagnosis on console). Ticks are the platform's own unit. */
extern uint64_t (*ps2full_ticks)(void);
extern uint64_t ps2full_dma_ticks, ps2full_dma_max_ticks;
/* Opcional (arnés de PC): cada DMA de cartucho, con desplazamiento en la ROM, destino y tamaño. */
extern void (*ps2full_dma_trace)(uint32_t rom, uint32_t dram, uint32_t size);
/* Opcional (3DS): cerrojo de las partidas mientras otro hilo las guarda; rodea
 * las lecturas y escrituras del Transfer Pak y de la FlashRAM. */
extern void (*ps2full_saves_lock)(bool lock);
void ps2full_stop(void);

/* Audio (audio_rsp.cpp): ejecuta la tarea de audio con el HLE (audio_hle.c), con
 * el microcódigo recompilado, o con los dos comparándolos (solo en PC). */
enum { PS2_AUDIO_HLE, PS2_AUDIO_RSP, PS2_AUDIO_CHECK };
extern int ps2_audio_mode;
bool ps2_audio_task(uint8_t *ram, uint32_t task_addr);

/* Despacho (dispatch.cpp) */
bool ps2full_dispatch_init(void);
void ps2full_fragment_loaded(uint8_t *ram, uint32_t base);
uint32_t ps2full_fragment_section(uint32_t address);
/* Base de carga de una sección de fragmento (0 si no está cargada). */
uint32_t ps2full_section_base(uint32_t section);
/* GB Tower: su RTC MBC3 emulado (S, M, H, DL, DH); false si no está cargado. */
bool ps2_gbtower_rtc_get(uint8_t rtc[5]);
bool ps2_gbtower_rtc_set(const uint8_t rtc[5]);
/* Copia al GB Tower el RTC del cartucho (hora real); segundos de ajuste. */
int32_t ps2_gbtower_rtc_sync(void);
uint32_t ps2_gbtower_state(void);
unsigned ps2_gbtower_menu(void);
unsigned ps2_gbtower_speed(void);   /* 0 normal, 1 Doduo, 2 Dodrio */
void ps2_gbtower_set_speed(unsigned v);
/* GB Tower: true = la torre sigue (marco, barra, reloj) sin correr su CPU GB,
 * como con su menú abierto (runtime.c; parche de prepare_full.py). */
extern bool ps2_gbt_cpu_paused;
/* GB Tower: true = la pantalla de elegir cartucho no muestra ni cambia el modo de
 * carga ("Switch: Load Max / Load Little"; parche de prepare_full.py). */
extern bool ps2_gbt_hide_load;

/* Interno */
uint8_t *ps2full_ram(void);
uint32_t ps2full_current_ra(void);
void ps2full_count_fragment(uint32_t base, uint32_t section);
/* Secciones de fragmento cargadas ahora (identifican la escena), hasta max. */
unsigned ps2full_loaded_sections(uint32_t *out, unsigned max);
/* Línea de diagnóstico del despacho (cargas de fragmentos, volcados); sin
 * gancho solo va a stderr. La línea no lleva salto final. */
extern void (*ps2full_diag_log)(const char *line);
/* Opcional: falta memoria (`need` bytes, p. ej. la pila de un hilo nuevo);
 * quien arranca el juego libera lo que pueda y devuelve true si liberó algo. */
extern bool (*ps2full_low_memory)(size_t need);
/* Copias cargadas con su base y la base que usan sus reubicaciones. */
void ps2full_log_loaded(void);
/* SP_STATUS del RSP (runtime.c): escritura con la codificación del hardware. */
void ps2_sp_status_write(uint32_t value);
/* GB Tower (gbtower_rsp.cpp): su tarea RSP propia y su microcódigo. */
bool ps2_gbtower_is_task(const uint8_t *rdram, uint32_t task_addr);
bool ps2_gbtower_task(uint8_t *rdram, uint32_t task_addr);
void ps2full_fail(const char *stage, uint32_t detail);
#endif
