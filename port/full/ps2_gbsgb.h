/* Super Game Boy para el GB Tower nativo (ps2_gbnative.cpp): lo que el GB Tower
 * hace con los juegos que lo admiten (Amarillo, Oro, Plata...), que mandan su
 * borde al arrancar. Gambatte no emula el Super Game Boy; aquí se reciben sus
 * paquetes por el registro del mando, se responde a MLT_REQ, se guarda el borde
 * que llega con CHR_TRN y PCT_TRN y se colorea la pantalla con sus paletas y
 * atributos, como la torre (que corre estos juegos como Game Boy + Super Game
 * Boy, no en modo GBC). Sin sonidos ni animación de arranque del Super Game Boy.
 *
 * Adaptado de SameBoy (Core/sgb.c, https://github.com/LIJI32/SameBoy):
 * Copyright (c) 2015-2026 Lior Halphon, licencia Expat (MIT):
 *   Permission is hereby granted, free of charge, to any person obtaining a copy
 *   of this software and associated documentation files (the "Software"), to deal
 *   in the Software without restriction, including without limitation the rights
 *   to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 *   copies of the Software, and to permit persons to whom the Software is
 *   furnished to do so, subject to the following conditions:
 *   The above copyright notice and this permission notice shall be included in
 *   all copies or substantial portions of the Software.
 *   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 *   IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 *   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 *   AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 *   LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 *   OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 *   SOFTWARE. */
#ifndef PS2_GBSGB_H
#define PS2_GBSGB_H
#include <stdint.h>

/* Sin borde, la paleta inicial, sin atributos. */
void ps2_sgb_clear(void);
/* Al arrancar un núcleo: paquetes a cero, un solo mando; el borde y las
 * paletas se conservan. Con enable instala los ganchos de FF00 (sin él,
 * Gambatte no ve ningún Super Game Boy). */
void ps2_sgb_reset(bool enable);
bool ps2_sgb_enabled(void);
/* Al terminar cada cuadro de la Game Boy: las transferencias por la pantalla
 * (CHR_TRN, PCT_TRN, PAL_TRN, ATTR_TRN) leen la VRAM tres cuadros después de
 * pedirse. vram: la de Gambatte (modo DMG). */
void ps2_sgb_frame(const uint8_t *vram);
/* Cuántos bordes completos han llegado (0: ninguno todavía). */
unsigned ps2_sgb_border_version(void);
/* MASK_EN: la pantalla congelada, en negro o del color 0. */
enum { PS2_SGB_MASK_OFF, PS2_SGB_MASK_FREEZE, PS2_SGB_MASK_BLACK, PS2_SGB_MASK_COLOR0 };
unsigned ps2_sgb_mask(void);
/* El color RGBA5551 de un punto de la pantalla (x < 160, y < 144) con el tono
 * shade (0-3) de la Game Boy: paletas y mapa de atributos del Super Game Boy. */
uint16_t ps2_sgb_color(unsigned x, unsigned y, unsigned shade);
/* El borde de 256x224 en RGBA5551 (sin la zona de la pantalla de la Game Boy,
 * que no se toca): put(x, y, color) para cada punto. */
void ps2_sgb_draw_border(void (*put)(void *user, unsigned x, unsigned y, uint16_t color), void *user);

#endif
