#ifndef PS2_VC_H
#define PS2_VC_H
#include "psr_gbcart.h"
#define PS2_VC_BYTES 0x8000u
#define PS2_VC_GSC_BYTES 0x8010u
enum { PS2_VC_UNAVAILABLE = -1, PS2_VC_BAD_SIZE = -2,
       PS2_VC_CONFLICT = -3, PS2_VC_SHORT_IO = -4, PS2_VC_CLOCK_CHANGE = -5 };
/* Western RBY and English GSC title IDs and ROM language must agree. */
bool ps2_vc_matches_rom(uint64_t title, const PsrGbInfo *rom);
/* One of the official title IDs above. Other titles (injected VC) are told
 * apart by the ROM inside their RomFS (ps2_vc_rom_info). */
bool ps2_vc_official(uint64_t title);
/* Versión japonesa: el juego de una VC japonesa (PSR_GB_UNKNOWN si no lo es). */
PsrGbGame ps2_vc_jp_game(uint64_t title);
/* An English RBY/GSC ROM: the only kind accepted from an injected title. */
bool ps2_vc_rom_english(const PsrGbInfo *rom);
/* The game of an injected title, once its RomFS ROM was checked, so the GSC
 * writer protects the right metadata blocks (Crystal's differ). */
void ps2_vc_set_game(uint64_t title, PsrGbGame game);
/* Read-only RTC import: five packed MBC3 registers, three reserved bytes,
 * then a LE64 civil date (Y:12 M:4 D:5 h:5 m:6 s:6). now uses the same
 * console-local Unix epoch as time(NULL), without a timezone conversion.
 * Invalid/unknown layouts leave the cartridge unchanged. */
bool ps2_vc_gsc_clock_load(PsrGbCart *cart, const uint8_t footer[16], uint64_t now);
int32_t ps2_vc_rom_info(uint64_t title, PsrGbInfo *rom);
int32_t ps2_vc_read(uint64_t title, uint8_t data[PS2_VC_BYTES]);
/* Read-only inspection of the complete sav.dat, including unknown metadata.
 * No conversion, write or archive commit. size reports its actual byte count
 * even on BAD_SIZE; data is usable only on success. */
int32_t ps2_vc_snapshot(uint64_t title, uint8_t *data, size_t capacity, uint64_t *size);
/* Compare-and-write. Identical data is success (retry after uncertain commit).
 * A different current save is never overwritten. Verifies committed bytes. */
int32_t ps2_vc_write(uint64_t title, const uint8_t expected[PS2_VC_BYTES],
                     const uint8_t data[PS2_VC_BYTES]);
/* GSC writes: compare the entire VC image + SecureValue, write only SRAM,
 * commit and verify all bytes and the untouched SecureValue. metadata_equal:
 * the clock-related bytes match (VC clock footer, RTC status, and for G/S the
 * game's start time); play time, names, etc. may differ. */
bool ps2_vc_gsc_metadata_equal(uint64_t title, const uint8_t *a, const uint8_t *b);
int32_t ps2_vc_read_secure(uint64_t title, uint8_t secure[8]);
int32_t ps2_vc_write_gsc(uint64_t title, const uint8_t expected[PS2_VC_GSC_BYTES],
                       const uint8_t data[PS2_VC_GSC_BYTES], const uint8_t secure[8]);
#endif
