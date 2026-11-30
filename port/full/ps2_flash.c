/* Raw N64 FlashRAM image: bytes in the same order as osFlashReadArray sees.
 * The game owns its internal save format; this layer persists the chip. */
#include "ps2_flash.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

enum { PATH_BYTES = 512, SECTOR_BYTES = 128 * 128 };
static uint8_t image[PS2_FLASH_BYTES];
static char filename[PATH_BYTES];
static bool active, dirty, warned;
static uint64_t generation;
static Ps2FlashLog logger;

static void message(const char *fmt, ...) {
    char line[768]; va_list ap;
    va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    if (logger) logger(line);
}
/* 0 = absent, 1 = exact image, -1 = existing invalid/unreadable file.
 * Validate length before touching image. Partial I/O is never accepted. */
static int load(const char *path) {
    struct stat st;
    if (stat(path, &st)) return errno == ENOENT ? 0 : -1;
    if (!S_ISREG(st.st_mode) || st.st_size != PS2_FLASH_BYTES) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    bool ok = fread(image, 1, sizeof image, f) == sizeof image;
    if (fgetc(f) != EOF || ferror(f)) ok = false;
    if (fclose(f)) ok = false;
    return ok ? 1 : -1;
}
bool ps2_flash_open(const char *path, Ps2FlashLog log) {
    if (active || (path && (!path[0] || strlen(path) >= sizeof filename))) return false;
    logger = log; filename[0] = 0; dirty = warned = false; generation = 0;
    memset(image, 0xff, sizeof image);
    if (path) {
        char backup[PATH_BYTES+8], tmp[PATH_BYTES+8];
        snprintf(backup, sizeof backup, "%s.bak", path);
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        int result = load(path);
        if (result == 0) {
            const char *recovered = backup;
            result = load(backup);
            if (result == 0) { recovered = tmp; result = load(tmp); }
            if (result > 0) {
                dirty = true; generation = 1;
                message("FlashRAM: recuperada %s; se restaurara el archivo principal", recovered);
            } else if (result == 0) message("FlashRAM: partida nueva (%s)", path);
        } else if (result > 0) message("FlashRAM: cargados 131072 bytes de %s", path);
        if (result < 0) {
            message("FlashRAM: archivo no valido o ilegible (%s); se conserva y no se inicia el juego", path);
            return false;
        }
        strcpy(filename, path);
    }
    active = true;
    return true;
}
bool ps2_flash_active(void) { return active; }
const uint8_t *ps2_flash_data(void) { return image; }
static void changed(void) { dirty = true; warned = false; ++generation; }
bool ps2_flash_write_page(uint32_t page, const uint8_t data[128]) {
    if (!active || !data || page >= PS2_FLASH_BYTES / PS2_FLASH_PAGE_BYTES) return false;
    uint8_t *dest = image + page * PS2_FLASH_PAGE_BYTES;
    if (memcmp(dest, data, PS2_FLASH_PAGE_BYTES)) {
        memcpy(dest, data, PS2_FLASH_PAGE_BYTES); changed();
    }
    return true;
}
bool ps2_flash_erase_sector(uint32_t page) {
    page &= ~127u;
    if (!active || page >= PS2_FLASH_BYTES / PS2_FLASH_PAGE_BYTES) return false;
    uint8_t *dest = image + page * PS2_FLASH_PAGE_BYTES;
    for (unsigned i = 0; i < SECTOR_BYTES; ++i) if (dest[i] != 0xff) {
        memset(dest, 0xff, SECTOR_BYTES); changed(); break;
    }
    return true;
}
uint64_t ps2_flash_generation(void) { return generation; }
bool ps2_flash_dirty(void) { return dirty; }
void (*ps2_flash_lock_hook)(bool lock);
static void guard(bool lock) { if (ps2_flash_lock_hook) ps2_flash_lock_hook(lock); }
bool ps2_flash_flush(void) {
    static uint8_t copy[PS2_FLASH_BYTES];
    guard(true);
    bool need = active && dirty, unnamed = need && !filename[0];
    uint64_t gen = generation;
    if (need && !unnamed) memcpy(copy, image, sizeof copy);
    if (unnamed) dirty = false;
    guard(false);
    if (!need || unnamed) return true;
    char tmp[PATH_BYTES+8], backup[PATH_BYTES+8];
    snprintf(tmp, sizeof tmp, "%s.tmp", filename);
    snprintf(backup, sizeof backup, "%s.bak", filename);
    FILE *f = fopen(tmp, "wb");
    bool ok = f != NULL;
    if (f) {
        ok = fwrite(copy, 1, sizeof copy, f) == sizeof copy;
        if (fflush(f)) ok = false;
        if (fclose(f)) ok = false;
    }
    struct stat st;
    if (ok && stat(filename, &st) == 0) {
        /* Refuse a file replaced by an invalid image during this session. */
        ok = S_ISREG(st.st_mode) && st.st_size == PS2_FLASH_BYTES;
        if (ok && remove(backup) && errno != ENOENT) ok = false;
        if (ok && rename(filename, backup)) ok = false;
    } else if (ok && errno != ENOENT) ok = false;
    if (ok && rename(tmp, filename)) ok = false;
    if (!ok) {
        if (!warned) message("FlashRAM: error al guardar %s; cambios pendientes y copia anterior conservada", filename);
        warned = true; return false;
    }
    guard(true);
    if (generation == gen) dirty = false;   /* cambios durante la escritura: otra vuelta */
    guard(false);
    warned = false;
    message("FlashRAM: guardados 131072 bytes en %s", filename);
    return true;
}
bool ps2_flash_borrow(const uint8_t data[PS2_FLASH_BYTES]) {
    if (!active || !data || !ps2_flash_flush()) return false;
    guard(true);
    memcpy(image, data, sizeof image);
    filename[0] = 0; dirty = false; ++generation;
    guard(false);
    message("FlashRAM: partida del anfitrion (volatil; la propia queda sin tocar)");
    return true;
}
bool ps2_flash_close(void) {
    if (!ps2_flash_flush()) return false;
    active = false; filename[0] = 0; return true;
}
