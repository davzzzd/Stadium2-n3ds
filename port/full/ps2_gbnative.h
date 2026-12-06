/* GB Tower con un núcleo nativo (Gambatte, vendor-src/gambatte-libretro).
 *
 * El emulador de Game Boy del propio Stadium 2 (CPU GB recompilada y su
 * microcódigo RSP) no llega a 60 cuadros por segundo en la 3DS y el audio se
 * corta. Cuando el GB Tower empieza a emular, el bucle principal deja la N64 en
 * pausa y el cartucho del Transfer Pak se juega aquí: misma ROM, misma SRAM y
 * mismo reloj. Al salir (botón del menú del port) la partida se escribe en el
 * Transfer Pak y en la copia que el GB Tower tiene en la RDRAM, de modo que,
 * al salir de la torre, el juego guarda lo que se jugó aquí.
 *
 * Hilo principal (el mismo que la N64), salvo lo indicado. */
#ifndef PS2_GBNATIVE_H
#define PS2_GBNATIVE_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Botones de la Game Boy, como los lee Gambatte. */
enum { GBN_A = 1, GBN_B = 2, GBN_SELECT = 4, GBN_START = 8, GBN_RIGHT = 16, GBN_LEFT = 32, GBN_UP = 64, GBN_DOWN = 128 };
/* Audio de salida: estéreo de 16 bits a esta frecuencia (2 MiHz / 64). */
enum { GBN_AUDIO_RATE = 32768 };

/* Con la N64 parada entre dos retraces: si el GB Tower está emulando un
 * cartucho del Transfer Pak y su SRAM está en la RDRAM, arranca el núcleo con
 * él. log recibe una línea (sin salto final). */
bool ps2_gbn_start(uint8_t *rdram, void (*log)(const char *line));
bool ps2_gbn_active(void);
/* Un cuadro de la Game Boy (70224 ciclos) con estos botones. */
void ps2_gbn_frame(unsigned buttons);
/* La velocidad de la torre (ps2_gbtower_speed: 0 normal, 1 Doduo, 2 Dodrio)
 * y cuántos cuadros de Game Boy tocan en esta vuelta (1; 1/2 alternos; 1/2/4),
 * como la torre. El sonido sale acelerado en la misma proporción. */
void ps2_gbn_set_speed(unsigned mode);
unsigned ps2_gbn_speed_frames(void);
/* El último cuadro en la imagen de N64 de 320x240 (RGBA5551) del GB Tower en
 * la RDRAM en `framebuffer`: la pantalla de 160x144 en (62,48), como la pone
 * el GB Tower, sin tocar su marco, para que la muestre el camino de siempre
 * (arriba, o abajo con Y: marco o pantalla, escalados por área). */
void ps2_gbn_draw(uint8_t *rdram, uint32_t framebuffer);
/* El marco del GB Tower sin sus barras ("Cargando..." y luego "a Menú", que
 * el núcleo nativo no usa). Con la N64 parada entre retraces, en cada intento de
 * entrar: watch mira la imagen visible y da true cuando la segunda barra ha
 * sustituido a la primera; clean repinta entonces la zona de la segunda con lo
 * que había debajo. reset al salir del GB Tower.
 * Si watch ha visto bajar "Cargando..." (arranque directo), da true con esa
 * barra ya abajo y clean la deja pintada ahí: sigue en el marco hasta el
 * fundido al borde del Super Game Boy o, sin borde, hasta que acaba la ROM de
 * arranque de Gambatte (ps2_gbn_draw la quita entonces). */
void ps2_gbn_frame_reset(void);
bool ps2_gbn_frame_watch(const uint8_t *rdram, uint32_t framebuffer);
void ps2_gbn_frame_clean(uint8_t *rdram, uint32_t framebuffer);
/* Llamadas seguidas a watch con la parte de arriba del marco igual: al abrirse
 * la torre su marco se funde desde negro; la barra solo debe quitarse después
 * (si no, la franja guardada sería la del marco a oscuras). */
unsigned ps2_gbn_frame_stable(void);
/* El marco de los framebuffers se ha repuesto (tras el menú del GB Tower): el
 * borde del Super Game Boy, si lo hay, se vuelve a pintar. */
void ps2_gbn_frame_dirty(void);
/* Con el menú del GB Tower abierto (C arriba) la torre dibuja su marco de
 * Game Boy: se repinta encima el borde del Super Game Boy que se está viendo,
 * sin tocar la pantalla (donde va el menú), con el mismo oscurecimiento que la
 * torre aplica a su marco respecto de tower_frame (su imagen al entrar
 * Gambatte, copia de la RDRAM). Nada si no hay borde (Cristal). Hilo gráfico,
 * con la tarea de la torre terminada. */
void ps2_gbn_paint_border(uint8_t *rdram, uint32_t framebuffer, const uint8_t *tower_frame);
/* Saca hasta max muestras estéreo (pares de int16) del audio pendiente. */
unsigned ps2_gbn_audio(int16_t *out, unsigned max);
unsigned ps2_gbn_audio_pending(void);
/* Devuelve la partida y el reloj al Transfer Pak y al GB Tower y para el núcleo. */
bool ps2_gbn_finish(uint8_t *rdram);
/* Lo mismo sin parar el núcleo (al abrir el menú del GB Tower con C arriba:
 * si se elige Salir, la torre guarda lo jugado aquí). */
bool ps2_gbn_sync(uint8_t *rdram);
/* Llamada una vez por vuelta mientras juega: si el juego ha guardado (bancos 1-3
 * de la SRAM cambiados y quietos un segundo), la partida va al Pak como
 * ps2_gbn_sync. true cuando la pasa. */
bool ps2_gbn_autosave(uint8_t *rdram);
/* Para el núcleo sin escribir nada (la torre ya cerró y su RDRAM no es suya). */
void ps2_gbn_drop(void);

/* Arranque directo: Gambatte empieza en cuanto la torre ha leído el cartucho,
 * sin que se vea su emulador. La torre sigue corriendo (marco, barra, reloj)
 * pero sin su CPU GB (ps2_gbt_cpu_paused, como con su menú abierto), y su barra
 * "Loading..." (que dura lo que la ROM de arranque de la Game Boy, hasta que su
 * CPU llega a 0x0100) se da por terminada anotando PC = 0x0100 en su estado.
 * hold, en cada retrace de esa fase entre dos retraces: true mientras la torre
 * sigue en su estado de carga; con finish_loading anota PC = 0x0100 (cuando su
 * marco ya no cambia: ps2_gbn_frame_stable). release devuelve su PC y su CPU (al pasar a la
 * N64 parada). Mientras tanto el borde del Super Game Boy no se pinta (la
 * torre aún dibuja su marco). */
/* La ROM de arranque de la Game Boy Color (0x900 bytes; la pone el usuario en la
 * SD): con ella los cartuchos que Gambatte corre como GBC empiezan con su logo y
 * su sonido, como en la consola. Se copia; false si el tamaño no vale. */
bool ps2_gbn_set_bios(const uint8_t *data, uint32_t size);
/* El siguiente filtro de color de la pantalla de la Game Boy (Original, Verde,
 * GB Color, GB Pocket, y vuelta); devuelve su nombre, el que se muestra. */
const char *ps2_gbn_next_filter(void);
bool ps2_gbn_tower_hold(uint8_t *rdram, bool finish_loading);
void ps2_gbn_tower_release(uint8_t *rdram);
void ps2_gbn_hold_border(bool hold);

#ifdef __cplusplus
}
#endif
#endif
