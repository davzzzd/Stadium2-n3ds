/* Game Boy cartridge and N64 Transfer Pak model. Portable C with no 3DS
 * dependencies, so tests/gbpak_host.c can drive it through libultra's own
 * osGbpak* code. */
#ifndef PSR_GBCART_H
#define PSR_GBCART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PSR_GB_HEADER_SIZE 0x150u
#define PSR_TPAK_BLOCK 32u

typedef enum {
    PSR_GB_UNKNOWN = 0,
    PSR_GB_RED,
    PSR_GB_BLUE,
    PSR_GB_YELLOW,
    PSR_GB_GREEN,
    PSR_GB_GOLD,
    PSR_GB_SILVER,
    PSR_GB_CRYSTAL,
} PsrGbGame;

enum { PSR_MBC_NONE = 0, PSR_MBC1 = 1, PSR_MBC2 = 2, PSR_MBC3 = 3, PSR_MBC5 = 5, PSR_MBC_UNSUPPORTED = 0xFF };

typedef struct {
    char title[17];            /* 0x134, printable ASCII, NUL-terminated */
    uint8_t cart_type;         /* 0x147 */
    uint8_t rom_size_code;     /* 0x148 */
    uint8_t ram_size_code;     /* 0x149 */
    uint8_t destination;       /* 0x14A: 0 Japan, 1 elsewhere */
    uint8_t version;           /* 0x14C */
    uint16_t global_checksum;  /* 0x14E, big-endian */
    uint32_t rom_size;         /* bytes the header declares */
    uint32_t ram_size;         /* battery RAM bytes (MBC2: 512 nibbles) */
    uint8_t mbc;
    bool battery;
    bool rtc;
    bool logo_ok;
    bool header_checksum_ok;
    PsrGbGame game;
    /* Rojo/Azul con el título inglés ("POKEMON RED"/"BLUE"), que también
     * llevan las ediciones española e italiana: el idioma visto en el texto de
     * la ROM (psr_gb_detect_language): 0 sin mirar, si no 1 + idioma (0
     * inglés, 3 español, 4 italiano; el orden de ps2_vc.c). 0 también en una
     * estructura puesta a cero: así nunca se toma por inglesa sin mirarla. */
    uint8_t rby_language;
    /* Oro/Plata/Cristal: 1 + idioma por la letra final del código (Oro/Plata
     * "POKEMON_GLDAAU?", Cristal "BYT?" en 0x13F): E inglés, D alemán, F
     * francés, S español, I italiano. 0 si no es uno de ellos. */
    uint8_t gsc_language;
} PsrGbInfo;

/* Parses the first PSR_GB_HEADER_SIZE bytes. Returns false when the buffer is
 * short or the Nintendo logo is absent (not a Game Boy ROM). */
bool psr_gb_identify(const uint8_t* header, size_t size, PsrGbInfo* info);
const char* psr_gb_game_name(PsrGbGame game);
/* Rojo/Azul con título inglés: el idioma por el nombre de la Poción en la
 * ROM (los primeros 64 KiB bastan; tabla de objetos en el banco 1). */
enum { PSR_GB_LANGUAGE_BYTES = 0x10000u };
void psr_gb_detect_language(const uint8_t* rom, size_t size, PsrGbInfo* info);
/* Same cartridge release: title, destination, version and global checksum. */
bool psr_gb_same_cartridge(const PsrGbInfo* a, const PsrGbInfo* b);
/* Same game and save layout, possibly a different revision. */
bool psr_gb_same_game(const PsrGbInfo* a, const PsrGbInfo* b);
/* Rewrites a localized title in a loaded ROM's header to the English one the
 * USA Stadium accepts ("POKEMON YELAPSS" -> "POKEMON YELLOW"). Returns true
 * when it changed something. */
bool psr_gb_present_english_title(uint8_t* rom, size_t size, PsrGbGame game);

typedef struct {
    const uint8_t* rom;
    size_t rom_size;
    uint8_t* ram;
    size_t ram_size;
    uint8_t mbc;
    bool ram_enabled;
    uint16_t rom_bank;
    uint8_t ram_bank;
    uint8_t mbc1_mode;
    bool ram_dirty;            /* set by any RAM write that changes a byte */
    /* MBC3 battery clock. Caller advances with Unix seconds before bus access;
     * ticking does not dirty SRAM or continuously postpone the save debounce. */
    bool rtc_present, rtc_dirty;
    uint8_t rtc_live[5], rtc_latched[5], rtc_latch;
    uint64_t rtc_time;
    /* How the cartridge RAM is being reached, for the log: reads per RAM
     * bank, and reads or writes that found the RAM disabled. The GB Tower's
     * Yellow calls a save "corrupted" that the SD copy, the VC save and
     * Stadium's own cache all hold intact. */
    uint32_t stat_reads[16];
    uint32_t stat_reads_disabled, stat_writes, stat_writes_disabled, stat_enables;
    /* ROM bytes read (bank 0 and the switchable bank) and the highest bank
     * reached: whether the GB Tower copies the whole cartridge. */
    uint32_t stat_rom_reads, stat_rom_max_bank;
} PsrGbCart;

void psr_gbcart_init(PsrGbCart* cart, const uint8_t* rom, size_t rom_size,
                     uint8_t* ram, size_t ram_size, uint8_t mbc);
uint8_t psr_gbcart_read(PsrGbCart* cart, uint16_t address);
void psr_gbcart_write(PsrGbCart* cart, uint16_t address, uint8_t value);
void psr_gbcart_rtc_advance(PsrGbCart* cart, uint64_t unix_seconds);
/* VBA/BGB battery trailers: five LE32 live registers, five latched registers,
 * followed by a LE32/LE64 Unix timestamp. Invalid input leaves cart unchanged. */
bool psr_gbcart_rtc_load(PsrGbCart* cart, const uint8_t* data, size_t size, uint64_t now);
void psr_gbcart_rtc_save(const PsrGbCart* cart, uint8_t data[48]);

/* The accessory as libultra sees it through __osContRamRead/Write: 32-byte
 * blocks at 0x8000 (power 0x84/0xFE), 0xA000 (bank), 0xB000 (status) and
 * 0xC000-0xFFFF (cartridge window, bank * 0x4000 + offset). */
typedef struct {
    PsrGbCart* cart;           /* NULL: accessory with no cartridge */
    bool enabled;
    uint8_t bank;
    uint8_t access_mode;
    uint8_t reset_flag;
} PsrTpak;

void psr_tpak_reset(PsrTpak* pak, PsrGbCart* cart);
void psr_tpak_read_block(PsrTpak* pak, uint16_t block, uint8_t* out);
void psr_tpak_write_block(PsrTpak* pak, uint16_t block, const uint8_t* in);

#endif
