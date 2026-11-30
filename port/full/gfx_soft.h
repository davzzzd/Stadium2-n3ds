#ifndef GFX_SOFT_H
#define GFX_SOFT_H
#include <stdbool.h>
#include <stdint.h>
typedef struct { uint32_t tasks, failed, commands, unknown, triangles, rects, targets, jpeg; } GfxSoftStats;
/* Ejecuta la tarea gráfica (OSTask en task_addr) y dibuja en la RDRAM del juego. */
bool gfx_soft_task(uint8_t *ram, uint32_t task_addr);
/* Tarea JPEG del RSP (fondos): decodifica en su sitio con psr_jpeg.c de Stadium 1. */
bool gfx_soft_jpeg(uint8_t *ram, uint32_t task_addr);
const GfxSoftStats *gfx_soft_stats(void);
/* Ancho de la última imagen de color dibujada en esa dirección (320 si no se conoce). */
uint32_t gfx_soft_width(uint32_t framebuffer);
/* Última imagen de color en la que se dibujó. */
uint32_t gfx_soft_last_target(void);
/* PS2FULL_VIEW3DS: la vista de 400x240 de una imagen de color, como la pinta la 3DS (RGB). */
bool gfx_soft_view(uint32_t framebuffer, uint8_t *rgb);
#endif
