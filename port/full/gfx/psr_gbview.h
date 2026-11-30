#ifndef PSR_GBVIEW_H
#define PSR_GBVIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The GB Tower's picture scaled (from Stadium 1): its 320x240 framebuffer
 * holds the 256x224 frame at (14,8) and the 160x144 Game Boy screen at
 * (62,48). FRAME and SCREEN fill the 320x240 bottom screen; SCREEN_TOP is the
 * Game Boy screen alone at 267x240 (its 10:9 shape, full height), for the top
 * screen in RGB565. Scaled by area (each output pixel averages the source
 * pixels it covers), so the pixels stay one size and only their edges blend. */
enum { PSR_GBVIEW_TOP, PSR_GBVIEW_FRAME, PSR_GBVIEW_SCREEN, PSR_GBVIEW_SCREEN_TOP, PSR_GBVIEW_COUNT };
enum { PSR_GBVIEW_SCREEN_TOP_W = 267 };

/* ram: the picture (32-bit words native-endian, so pixel x of a pair sits in
 * the high half); framebuffer: its offset, 320 pixels wide, RGBA5551.
 * dest: the first column to write in one of the two framebuffers of a
 * screen, RGB565 in 240-pixel columns, bottom row first (320 columns for
 * FRAME and SCREEN, PSR_GBVIEW_SCREEN_TOP_W for SCREEN_TOP).
 * Only what changed is scaled again and copied; false: dest already shows
 * this picture (no swap needed). */
bool psr_gbview_scale(const uint8_t* ram, uint32_t framebuffer, int view, uint16_t* dest);
/* Anything else may have drawn the bottom screen: scale and copy all of it
 * next time. */
void psr_gbview_invalidate(void);
/* The scaler's buffers (~490 KiB, psr_big_alloc); false: none, the screen
 * view cannot be drawn. release gives them back (the tower ended). */
bool psr_gbview_ready(void);
void psr_gbview_release(void);
/* A large buffer: the heap, asking the game to give heap back (the ROM
 * cache) when it is full, else the linear heap (*linear). psr_big_free
 * frees it either way. */
void* psr_big_alloc(size_t bytes, bool* linear);
void psr_big_free(void* p, bool linear);

#endif
