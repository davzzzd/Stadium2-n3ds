/* Comprobación rápida de la ROM de cada idioma (unos 100 bytes, sin MD5):
 * que sea la USA (NP3E) en .z64 y, para los otros idiomas, la híbrida de
 * port/tools/make_hybrid.py de ese idioma. Las originales española, francesa,
 * alemana e italiana tienen otro código y no sirven con el del port. */
#ifndef PS2_ROM_CHECK_H
#define PS2_ROM_CHECK_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/* language: 0 inglés, 1 español, 2 francés, 3 alemán, 4 italiano (PS2_LANG_*).
 * Devuelve NULL si la ROM vale o el motivo (en inglés, como el menú). */
static inline const char *ps2_rom_check(const char *path, int language) {
    static const char *const names[] = {"English", "Spanish", "French", "German", "Italian"};
    static const char codes[] = "ESFDI";   /* NP3E, NP3S, NP3F, NP3D, NP3I */
    /* Tamaño del archivo de recursos 1 (palabra 2 de su cabecera), que la
     * híbrida copia de la ROM de su idioma. Medido en las cuatro híbridas. */
    static const uint32_t archive1_size[] = {0, 0x004D1E70u, 0x004CEA40u, 0x004CCE50u, 0x004D74A0u};
    static char why[120];
    if (language < 0 || language > 4) return "Unknown language.";
    FILE *f = fopen(path, "rb");
    if (!f) return "not found.";
    uint8_t h[0x40], t[8], a[12];
    const bool head = fread(h, 1, sizeof h, f) == sizeof h;
    const bool table = !fseek(f, 0x437620, SEEK_SET) && fread(t, 1, sizeof t, f) == sizeof t;
    const uint32_t at1 = (uint32_t)t[4] << 24 | (uint32_t)t[5] << 16 | (uint32_t)t[6] << 8 | t[7];
    const bool arch = table && at1 < 0x04000000u && !fseek(f, (long)at1, SEEK_SET) && fread(a, 1, sizeof a, f) == sizeof a;
    fclose(f);
    if (!head) return "is not a N64 ROM.";
    if (h[0] == 0x37 && h[1] == 0x80) return "is byte-swapped (.v64). Convert it to .z64.";
    if (h[0] == 0x40 && h[1] == 0x12) return "is in .n64 format. Convert it to .z64.";
    if (h[0] != 0x80 || h[1] != 0x37 || h[0x3B] != 'N' || h[0x3C] != 'P' || h[0x3D] != '3')
        return "is not Pokemon Stadium 2.";
    if (h[0x3E] == 'J') return "is the Japanese ROM. Use the USA ROM.";
    if (h[0x3E] == 'P') return "is the European ROM. Use the USA ROM.";
    for (int l = 1; l < 5; ++l)
        if (h[0x3E] == codes[l]) {
            snprintf(why, sizeof why, "is the original %s ROM. Build the hybrid with make_hybrid.py.", names[l]);
            return why;
        }
    if (h[0x3E] != 'E') return "is not Pokemon Stadium 2.";
    if (!table || !arch) return "is incomplete.";
    const uint32_t size1 = (uint32_t)a[8] << 24 | (uint32_t)a[9] << 16 | (uint32_t)a[10] << 8 | a[11];
    const bool usa = at1 == 0x01898000u;
    if (language == 0) return usa ? NULL : "is a hybrid, not the USA ROM.";
    if (usa) { snprintf(why, sizeof why, "is the USA ROM, not the %s hybrid.", names[language]); return why; }
    for (int l = 1; l < 5; ++l)
        if (size1 == archive1_size[l]) {
            if (l == language) return NULL;
            snprintf(why, sizeof why, "is the %s hybrid, not the %s one.", names[l], names[language]);
            return why;
        }
    return NULL;   /* una híbrida que no conocemos (otra versión del script): se deja pasar */
}
#endif
