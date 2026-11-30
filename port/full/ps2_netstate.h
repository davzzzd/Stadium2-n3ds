/* Estado inicial de una partida en red (port/NETPLAY.md, «Estado inicial»).
 *
 * El lockstep exige que las dos máquinas empiecen igual. En vez de pedir que
 * coincidan la partida y los Transfer Paks, se envían en la sala previa:
 *   - el anfitrión manda su stadium2.fla; el invitado juega esa sesión con
 *     ella en memoria (la suya no se toca);
 *   - cada jugador manda el cartucho de su Pak 1 (ROM, SRAM y reloj): el del
 *     anfitrión va al mando 1 y el del invitado al mando 2 en las dos
 *     máquinas. El propio se sigue guardando como siempre; el del otro es
 *     volátil;
 *   - los relojes MBC3 usan una base común (la hora del anfitrión) más el
 *     reloj virtual del juego.
 * Mismo hilo que ps2_net (el menú o el arnés). */
#ifndef PS2_NETSTATE_H
#define PS2_NETSTATE_H
#include <stdbool.h>
#include <stdint.h>

/* Ya conectados (ps2_net_connect*): arma el bloque y empieza a enviarlo.
 * player 0 anfitrión, 1 invitado. */
void ps2_netstate_begin(unsigned player);
/* 0..100: lo que falta de los dos envíos (100: listo para READY). */
unsigned ps2_netstate_progress(void);
/* Con los dos listos, antes de que el juego arranque: pone la partida del
 * anfitrión, los dos cartuchos y el reloj común. false si el bloque del otro
 * no vale (el motivo, en el log). */
bool ps2_netstate_apply(void (*log)(const char *line));
/* La sesión terminó (en el hilo del juego, donde se leen los Paks). Se
 * retira el cartucho del otro y el invitado vuelve a tener el suyo en el
 * Pak 1. clean: LEAVE o el otro se despidió. Si la conexión se perdió de
 * golpe, el cartucho propio se recarga desde su último guardado: un
 * intercambio a medias no se guarda en ninguna de las dos (sin duplicar
 * ni perder Pokémon). La partida prestada del invitado sigue en memoria y
 * no se guarda. */
void ps2_netstate_end(bool clean, void (*log)(const char *line));
bool ps2_netstate_guest(void);
/* Segundos del reloj común durante la partida (para ps2_tpak_clock_hook). */
uint64_t ps2_netstate_clock(void);
#endif
