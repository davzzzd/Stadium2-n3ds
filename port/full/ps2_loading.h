/* Pikachu animado en la esquina inferior derecha de la pantalla superior
 * mientras está en negro durante la carga inicial (antes del menú del
 * Transfer Pak y entre Start game y la primera imagen del juego). Lo dibuja
 * un hilo de baja prioridad con la CPU; los cuadros salen de
 * port/assets/3ds/loading_anim.bin (tools/make_loading_anim.ps1). */
#pragma once
#include <stdbool.h>

/* Empieza la animación (fondo negro); nada si ya está en marcha. */
void ps2_loading_start(void);
/* La para, deja la pantalla superior en negro y espera al hilo. Se puede
 * llamar siempre: sin animación no hace nada. */
void ps2_loading_stop(void);
/* Fundido a negro en `ms`; ps2_loading_stop espera a que termine. */
void ps2_loading_fade(unsigned ms);
bool ps2_loading_active(void);
/* Quien escriba la pantalla superior sin parar la animación (la pantalla
 * negra del VI) la retiene mientras tanto. */
void ps2_loading_hold(bool hold);
