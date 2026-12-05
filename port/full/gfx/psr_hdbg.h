#ifndef PSR_HDBG_H
#define PSR_HDBG_H
/* Built-in HD backgrounds (psr_hdbg.c). Stadium decodes each 320x240
 * background JPEG (ROM archive "backgrounds") into a buffer of 300 RGBA16
 * 16x16 blocks, 20 per row, and draws it one block at a time. With the option
 * on, a block uploaded from such a buffer is replaced by the matching 32x32
 * region of the selected baked RGB565 image (640x480, rows top-down).
 * Unselected backgrounds keep the game's original artwork. */
#include <stdbool.h>
#include <stdint.h>

/* func_8000482C(archive, file_number) returned `result` (guest thread). */
void psr_hdbg_asset_loaded(uint8_t* rdram, uint32_t archive, uint32_t file_number, uint32_t result);

/* Render thread. Nonzero tag when `source` (physical address a texture was
 * loaded from) is block k of a live background with its HD image loaded. */
uint32_t psr_hdbg_tag(const uint8_t* ram, uint32_t source);
/* The 32x32 RGBA8 region for a tag from psr_hdbg_tag; false if it went away. */
bool psr_hdbg_copy(uint32_t tag, uint8_t* rgba32);
/* Renderer only: immutable baked block, independent of guest registration. */
bool psr_hdbg_copy_baked(unsigned id,unsigned block,uint8_t* rgba32);
#endif
