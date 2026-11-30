#ifndef PS2_FLASH_H
#define PS2_FLASH_H
#include <stdbool.h>
#include <stdint.h>
#define PS2_FLASH_BYTES (128u * 1024u)
/* Optional (another thread flushes): held while the image is copied. */
extern void (*ps2_flash_lock_hook)(bool lock);
#define PS2_FLASH_PAGE_BYTES 128u

typedef void (*Ps2FlashLog)(const char *message);
/* A NULL path selects volatile storage for runtime tests. A bad existing
 * image refuses startup; it is never silently replaced with erased memory. */
bool ps2_flash_open(const char *path, Ps2FlashLog log);
bool ps2_flash_active(void);
const uint8_t *ps2_flash_data(void);
bool ps2_flash_write_page(uint32_t page, const uint8_t data[128]);
bool ps2_flash_erase_sector(uint32_t page);
uint64_t ps2_flash_generation(void);
bool ps2_flash_dirty(void);
/* Called between guest runs; main thread only. Failure retains dirty data. */
bool ps2_flash_flush(void);
bool ps2_flash_close(void);
/* Partida en red (ps2_netstate.c): el invitado juega con la imagen del
 * anfitrión. Guarda antes la suya y, desde ahí, la imagen es volátil: nada se
 * escribe en su archivo, que queda como estaba. */
bool ps2_flash_borrow(const uint8_t data[PS2_FLASH_BYTES]);
#endif
