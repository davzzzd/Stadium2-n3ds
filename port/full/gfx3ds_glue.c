/* Unión entre la capa gráfica de Stadium 1 (gfx/psr_gfx.c, psr_gpu.c, psr_jpeg.c)
 * y el runtime del juego completo en 3DS. Da lo que esos archivos esperan del
 * resto de la plataforma de Stadium 1; los fondos HD y la interpolación a
 * 60 fps quedan desactivados. */
#include <3ds.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include "ps2full.h"

#define DIR "sdmc:/3ds/PokemonStadium2JP/"   /* versión japonesa: carpeta propia */
volatile bool g_psr_running = true;

uint8_t *psr_rdram(void) { return ps2full_ram(); }
/* Volcados y capturas: cada X (o volcado automático) en una carpeta nueva
 * dump/DDMMAAAAHHMM, con la fecha y la hora de la consola (171120261414: 17 de
 * noviembre de 2026, 14:14). Sin barra final: psr_gpu añade "/screenshot-…",
 * y "sdmc:/…//…" no se abría. Antes del primer volcado, la carpeta del juego. */
static char dump_dir[64];
const char *psr_dump_directory(void) { return dump_dir[0] ? dump_dir : "sdmc:/3ds/PokemonStadium2"; }
const char *ps2_dump_folder_new(void) {
    const time_t now = time(NULL);
    const struct tm *tm = gmtime(&now);   /* time() ya es la hora local de la consola */
    mkdir(DIR "dump", 0777);
    char path[64];
    if (tm) snprintf(path, sizeof path, DIR "dump/%02d%02d%04d%02d%02d", tm->tm_mday, tm->tm_mon + 1, tm->tm_year + 1900, tm->tm_hour, tm->tm_min);
    else snprintf(path, sizeof path, DIR "dump/sin-fecha");
    mkdir(path, 0777);
    snprintf(dump_dir, sizeof dump_dir, "%s", path);
    return dump_dir;
}
uint32_t psr_guest_word(uint8_t *rdram, uint32_t address) { return *(uint32_t *)(rdram + (address & 0x7ffffcu)); }

/* Sin fondos HD precalculados. */
uint32_t psr_hdbg_tag(const uint8_t *ram, uint32_t source) { (void)ram; (void)source; return 0; }
bool psr_hdbg_copy(uint32_t tag, uint8_t *rgba32) { (void)tag; (void)rgba32; return false; }
bool psr_hdbg_copy_baked(unsigned id, unsigned block, uint8_t *rgba32) { (void)id; (void)block; (void)rgba32; return false; }

/* Sin cuadros intermedios. */
bool psr_interp_enabled(void) { return false; }
bool psr_intro_interp_scene(void) { return false; }

/* Registro de la capa gráfica: gfx.log en la carpeta del juego, con límite.
 * Va a un búfer de memoria que el hilo de registros vuelca (main_3ds.c). */
void ps2_gfx_log_put(const char *text, size_t n);
bool ps2_gfx_log_on(void);   /* DEBUG LOG en los ajustes del port */
void psr_log(const char *format, ...) {
    static unsigned lines, kept;
    /* "!" delante: una línea que debe salir aunque ya se llegara al límite
     * (las sesiones largas lo agotan mucho antes del final), con el suyo propio. */
    const bool keep = format[0] == '!';
    if (keep) ++format;
    if ((keep ? kept >= 1000 : lines >= 4000) || !ps2_gfx_log_on()) return;
    if (keep) { ++kept; --lines; }   /* el ++lines de abajo no la cuenta */
    char line[1024];
    va_list ap;
    va_start(ap, format);
    int n = vsnprintf(line, sizeof(line) - 1, format, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n > sizeof(line) - 2) n = (int)sizeof(line) - 2;
    line[n++] = '\n';
    ps2_gfx_log_put(line, (size_t)n);
    ++lines;
}

/* Línea de tiempo de diagnóstico del RSP de Stadium 1: sin uso aquí. */
void psr_rsp_timeline(char type, uint32_t a, uint32_t b) { (void)type; (void)a; (void)b; }
