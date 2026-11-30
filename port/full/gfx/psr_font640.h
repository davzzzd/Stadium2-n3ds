/* Versión pública vacía: la fuente de 640 redibujada (glifos derivados de las
 * fuentes del juego) no se distribuye. Sin ella el texto de los menús de
 * 640x480 se dibuja con la textura original del juego. */
#ifndef PSR_FONT640_INCLUDED
#define PSR_FONT640_INCLUDED
#include <stdint.h>
#include "psr_gfx.h"
static inline const uint8_t* psr_font640_find(const PsrDrawState* d,unsigned tile,unsigned* w,unsigned* h) {
    (void)d; (void)tile; (void)w; (void)h;
    return 0;
}
#endif
