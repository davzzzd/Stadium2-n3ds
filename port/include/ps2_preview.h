#ifndef PS2_PREVIEW_H
#define PS2_PREVIEW_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
/* Fixed verified resource preview on the 320x240 bottom BGR framebuffer. */
bool ps2_preview_draw(const uint8_t *,size_t,uint32_t,uint8_t *,size_t);
/* Centered 256x224 preview on the 400x240 top BGR framebuffer. */
bool ps2_preview_draw_top(const uint8_t *,size_t,uint32_t,uint8_t *,size_t);
#endif
