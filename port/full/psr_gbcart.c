#include "psr_gbcart.h"

#include <string.h>

/* The logo libultra's osGbpakReadId compares against (GB 0x104-0x133). */
static const uint8_t nintendo_logo[48] = {
    0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B, 0x03, 0x73, 0x00, 0x83,
    0x00, 0x0C, 0x00, 0x0D, 0x00, 0x08, 0x11, 0x1F, 0x88, 0x89, 0x00, 0x0E,
    0xDC, 0xCC, 0x6E, 0xE6, 0xDD, 0xDD, 0xD9, 0x99, 0xBB, 0xBB, 0x67, 0x63,
    0x6E, 0x0E, 0xEC, 0xCC, 0xDD, 0xDC, 0x99, 0x9F, 0xBB, 0xB9, 0x33, 0x3E,
};

static uint8_t mbc_of(uint8_t type) {
    switch (type) {
    case 0x00: case 0x08: case 0x09: return PSR_MBC_NONE;
    case 0x01: case 0x02: case 0x03: return PSR_MBC1;
    case 0x05: case 0x06: return PSR_MBC2;
    case 0x0F: case 0x10: case 0x11: case 0x12: case 0x13: return PSR_MBC3;
    case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: return PSR_MBC5;
    default: return PSR_MBC_UNSUPPORTED;
    }
}

static bool battery_of(uint8_t type) {
    switch (type) {
    case 0x03: case 0x06: case 0x09: case 0x0F: case 0x10: case 0x13: case 0x1B: case 0x1E: return true;
    default: return false;
    }
}

/* English titles plus the European localizations of Red/Blue/Yellow. */
static const struct { const char* title; PsrGbGame game; } known_titles[] = {
    { "POKEMON RED", PSR_GB_RED },       { "POKEMON ROUGE", PSR_GB_RED },
    { "POKEMON ROT", PSR_GB_RED },       { "POKEMON ROJO", PSR_GB_RED },
    { "POKEMON ROSSO", PSR_GB_RED },     { "POKEMON BLUE", PSR_GB_BLUE },
    { "POKEMON BLEUE", PSR_GB_BLUE },    { "POKEMON BLAU", PSR_GB_BLUE },
    { "POKEMON AZUL", PSR_GB_BLUE },     { "POKEMON BLU", PSR_GB_BLUE },
    { "POKEMON YELLOW", PSR_GB_YELLOW }, { "POKEMON GREEN", PSR_GB_GREEN },
    { "POKEMON_GLDAAUE", PSR_GB_GOLD }, { "POKEMON_SLVAAXE", PSR_GB_SILVER },
    { "PM_CRYSTAL", PSR_GB_CRYSTAL },
};

bool psr_gb_identify(const uint8_t* h, size_t size, PsrGbInfo* info) {
    memset(info, 0, sizeof(*info));
    if (size < PSR_GB_HEADER_SIZE) return false;
    info->logo_ok = memcmp(h + 0x104, nintendo_logo, sizeof(nintendo_logo)) == 0;
    size_t n = 0;
    for (; n < 16; ++n) {
        const uint8_t c = h[0x134 + n];
        if (c < 0x20 || c >= 0x7F) break;
        info->title[n] = (char)c;
    }
    while (n > 0 && info->title[n - 1] == ' ') info->title[--n] = 0;
    info->cart_type = h[0x147];
    info->rom_size_code = h[0x148];
    info->ram_size_code = h[0x149];
    info->destination = h[0x14A];
    info->version = h[0x14C];
    info->global_checksum = (uint16_t)((h[0x14E] << 8) | h[0x14F]);
    info->rom_size = info->rom_size_code <= 8 ? 0x8000u << info->rom_size_code : 0;
    static const uint32_t ram_sizes[6] = { 0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000 };
    info->mbc = mbc_of(info->cart_type);
    info->battery = battery_of(info->cart_type);
    info->rtc = info->cart_type == 0x0F || info->cart_type == 0x10;
    info->ram_size = info->mbc == PSR_MBC2 ? 0x200u
                   : info->ram_size_code < 6 ? ram_sizes[info->ram_size_code] : 0;
    uint8_t x = 0;
    for (unsigned i = 0x134; i <= 0x14C; ++i) x = (uint8_t)(x - h[i] - 1);
    info->header_checksum_ok = x == h[0x14D];
    for (size_t i = 0; i < sizeof(known_titles) / sizeof(known_titles[0]); ++i)
        if (strcmp(info->title, known_titles[i].title) == 0) info->game = known_titles[i].game;
    /* European Yellow is a CGB-era header: an 11-character title followed by
     * the manufacturer code APS + language, read here as "POKEMON YELAPSS"
     * (Spanish), ...F, ...D, ...I. */
    if (info->game == PSR_GB_UNKNOWN && strncmp(info->title, "POKEMON YELAPS", 14) == 0)
        info->game = PSR_GB_YELLOW;
    /* Oro/Plata/Cristal europeos: el mismo título salvo la letra del idioma
     * (la de España, "POKEMON_GLDAAUS"; Cristal la lleva en "BYTS"). La partida
     * tiene la misma estructura que la inglesa (la "internacional"). */
    static const char languages[] = "EDFSI";
    if (info->game == PSR_GB_UNKNOWN && strncmp(info->title, "POKEMON_GLDAAU", 14) == 0) info->game = PSR_GB_GOLD;
    if (info->game == PSR_GB_UNKNOWN && strncmp(info->title, "POKEMON_SLVAAX", 14) == 0) info->game = PSR_GB_SILVER;
    if (info->game == PSR_GB_GOLD || info->game == PSR_GB_SILVER) {
        const char *p = info->title[14] ? strchr(languages, info->title[14]) : NULL;
        if (p && strlen(info->title) == 15) info->gsc_language = (uint8_t)(1 + (p - languages));
    } else if (info->game == PSR_GB_CRYSTAL && memcmp(h + 0x13F, "BYT", 3) == 0) {
        const char *p = h[0x142] ? strchr(languages, h[0x142]) : NULL;
        if (p) info->gsc_language = (uint8_t)(1 + (p - languages));
    }
    return info->logo_ok;
}

/* The USA Stadium (func_80023324) and its GB Tower accept a cartridge only by
 * the exact titles POKEMON RED/GREEN/BLUE/YELLOW: European Yellow
 * ("POKEMON YELAPSS") and the French/German/Italian Red and Blue were "not
 * usable", as on a real N64. Their saves share the English layout, so the
 * guest is shown the English title; the CGB flag at 0x143 is kept and the
 * header checksum follows. The file on the SD card is never changed. */
bool psr_gb_present_english_title(uint8_t* rom, size_t size, PsrGbGame game) {
    if (rom == NULL || size < PSR_GB_HEADER_SIZE) return false;
    /* Oro/Plata/Cristal europeos, igual: la letra del idioma pasa a E. */
    if (game == PSR_GB_GOLD || game == PSR_GB_SILVER || game == PSR_GB_CRYSTAL) {
        const unsigned at = 0x142u;   /* Oro/Plata: la letra 15 del título; Cristal: la de "BYT?" */
        if (rom[at] == 'E') return false;
        rom[at] = 'E';
        uint8_t x = 0;
        for (unsigned i = 0x134; i <= 0x14C; ++i) x = (uint8_t)(x - rom[i] - 1);
        rom[0x14D] = x;
        return true;
    }
    if (game < PSR_GB_RED || game > PSR_GB_GREEN) return false;
    char title[16] = "POKEMON ";
    strcat(title, psr_gb_game_name(game));
    uint8_t want[15] = { 0 };
    memcpy(want, title, strlen(title));
    if (memcmp(rom + 0x134, want, sizeof(want)) == 0) return false;
    memcpy(rom + 0x134, want, sizeof(want));
    uint8_t x = 0;
    for (unsigned i = 0x134; i <= 0x14C; ++i) x = (uint8_t)(x - rom[i] - 1);
    rom[0x14D] = x;
    return true;
}

/* La edición española de Rojo (cabecera "POKEMON RED", MBC5, suma 0x384A)
 * tenía el título inglés y se tomaba por la inglesa: su partida de la VC
 * española no se encontraba. El texto lo distingue: "POTION", "POCIÓN" o
 * "POZIONE" en el juego de caracteres de la Game Boy (A = 0x80, fin 0x50). */
void psr_gb_detect_language(const uint8_t* rom, size_t size, PsrGbInfo* info) {
    if (!rom || !info || (info->game != PSR_GB_RED && info->game != PSR_GB_BLUE)) return;
    if (strcmp(info->title, "POKEMON RED") != 0 && strcmp(info->title, "POKEMON BLUE") != 0) return;
    static const uint8_t potion[] = {0x8F, 0x8E, 0x93, 0x88, 0x8E, 0x8D, 0x50};       /* POTION@ */
    static const uint8_t pozione[] = {0x8F, 0x8E, 0x99, 0x88, 0x8E, 0x8D, 0x84, 0x50}; /* POZIONE@ */
    static const uint8_t pocion[] = {0x8F, 0x8E, 0x82, 0x88};                        /* POCI(ÓN) */
    const size_t n = size < PSR_GB_LANGUAGE_BYTES ? size : PSR_GB_LANGUAGE_BYTES;
    uint8_t found = 0;
    for (size_t i = 0; i + sizeof(pozione) <= n && !found; ++i) {
        if (!memcmp(rom + i, potion, sizeof(potion))) found = 1 + 0;
        else if (!memcmp(rom + i, pozione, sizeof(pozione))) found = 1 + 4;
        else if (!memcmp(rom + i, pocion, sizeof(pocion))) found = 1 + 3;
    }
    info->rby_language = found;
}

const char* psr_gb_game_name(PsrGbGame game) {
    switch (game) {
    case PSR_GB_RED: return "RED";
    case PSR_GB_BLUE: return "BLUE";
    case PSR_GB_YELLOW: return "YELLOW";
    case PSR_GB_GREEN: return "GREEN";
    case PSR_GB_GOLD: return "GOLD";
    case PSR_GB_SILVER: return "SILVER";
    case PSR_GB_CRYSTAL: return "CRYSTAL";
    default: return "?";
    }
}

bool psr_gb_same_cartridge(const PsrGbInfo* a, const PsrGbInfo* b) {
    return strcmp(a->title, b->title) == 0 && a->destination == b->destination &&
           a->version == b->version && a->global_checksum == b->global_checksum;
}

bool psr_gb_same_game(const PsrGbInfo* a, const PsrGbInfo* b) {
    return strcmp(a->title, b->title) == 0 && a->destination == b->destination &&
           a->ram_size == b->ram_size;
}

void psr_gbcart_init(PsrGbCart* cart, const uint8_t* rom, size_t rom_size,
                     uint8_t* ram, size_t ram_size, uint8_t mbc) {
    memset(cart, 0, sizeof(*cart));
    cart->rom = rom;
    cart->rom_size = rom_size;
    cart->ram = ram;
    cart->ram_size = ram_size;
    cart->mbc = mbc;
    cart->rom_bank = 1;
    cart->rtc_present = mbc == PSR_MBC3 && rom && rom_size >= PSR_GB_HEADER_SIZE &&
                        (rom[0x147] == 0x0F || rom[0x147] == 0x10);
    cart->rtc_latch = 0xFF;
}

void psr_gbcart_rtc_advance(PsrGbCart* c, uint64_t now) {
    if (!c->rtc_present) return;
    /* Clock corrections backwards do not subtract game time or underflow.
     * Retain the previous anchor until wall time catches up. */
    if (now <= c->rtc_time) return;
    uint64_t elapsed = now - c->rtc_time;
    c->rtc_time = now;
    if (c->rtc_live[4] & 0x40) return;
    unsigned day = c->rtc_live[3] | ((c->rtc_live[4] & 1u) << 8);
    uint64_t total = c->rtc_live[0] + 60u * c->rtc_live[1] + 3600u * c->rtc_live[2] +
                     86400u * day;
    /* Reduce before addition, including arbitrarily large host-time jumps. */
    const uint64_t cycle = 512u * 86400u;
    if (elapsed >= cycle || total + elapsed % cycle >= cycle) c->rtc_live[4] |= 0x80;
    total = (total + elapsed % cycle) % cycle;
    c->rtc_live[0] = (uint8_t)(total % 60); total /= 60;
    c->rtc_live[1] = (uint8_t)(total % 60); total /= 60;
    c->rtc_live[2] = (uint8_t)(total % 24); total /= 24;
    c->rtc_live[3] = (uint8_t)total;
    c->rtc_live[4] = (uint8_t)((c->rtc_live[4] & 0xC0) | (total >> 8));
}

bool psr_gbcart_rtc_load(PsrGbCart* c, const uint8_t* data, size_t size, uint64_t now) {
    if (!c->rtc_present || !data || (size != 44 && size != 48)) return false;
    uint8_t regs[10];
    for (unsigned i = 0; i < 10; ++i) {
        if (data[i*4+1] || data[i*4+2] || data[i*4+3]) return false;
        regs[i] = data[i*4];
        unsigned r = i % 5;
        if ((r < 2 && regs[i] >= 60) || (r == 2 && regs[i] >= 24) ||
            (r == 4 && (regs[i] & ~0xC1u))) return false;
    }
    uint64_t stamp = 0;
    for (size_t i = 40; i < size; ++i) stamp |= (uint64_t)data[i] << (8*(i-40));
    /* Reject absent/corrupt timestamps instead of silently inventing a clock. */
    if (!stamp || !now || stamp > INT64_MAX) return false;
    memcpy(c->rtc_live, regs, 5); memcpy(c->rtc_latched, regs+5, 5);
    c->rtc_time = stamp; c->rtc_latch = 0xFF; c->rtc_dirty = false;
    psr_gbcart_rtc_advance(c, now);
    return true;
}

void psr_gbcart_rtc_save(const PsrGbCart* c, uint8_t data[48]) {
    memset(data, 0, 48);
    for (unsigned i = 0; i < 5; ++i) {
        data[i*4] = c->rtc_live[i]; data[20+i*4] = c->rtc_latched[i];
    }
    for (unsigned i = 0; i < 8; ++i) data[40+i] = (uint8_t)(c->rtc_time >> (8*i));
}

static size_t rom_bank(const PsrGbCart* c) {
    size_t bank;
    switch (c->mbc) {
    case PSR_MBC1:
        bank = c->rom_bank & 0x1F;
        if (bank == 0) bank = 1;
        if (c->mbc1_mode == 0) bank |= (size_t)(c->ram_bank & 3) << 5;
        return bank;
    case PSR_MBC2: bank = c->rom_bank & 0x0F; return bank ? bank : 1;
    case PSR_MBC3: bank = c->rom_bank & 0x7F; return bank ? bank : 1;
    case PSR_MBC5: return c->rom_bank & 0x1FF;
    default: return 1;
    }
}

/* RAM offset, or -1 when the window has no RAM behind it (disabled, absent,
 * or an MBC3 clock register). */
static long ram_offset(const PsrGbCart* c, uint16_t address) {
    if (!c->ram_enabled || c->ram_size == 0) return -1;
    size_t bank = 0;
    switch (c->mbc) {
    case PSR_MBC1: bank = c->mbc1_mode ? (c->ram_bank & 3) : 0; break;
    case PSR_MBC2: return (long)((address - 0xA000u) & 0x1FFu);
    case PSR_MBC3: if (c->ram_bank >= 4) return -1; bank = c->ram_bank; break;
    case PSR_MBC5: bank = c->ram_bank & 0x0F; break;
    default: break;
    }
    return (long)((bank * 0x2000u + (address - 0xA000u)) % c->ram_size);
}

uint8_t psr_gbcart_read(PsrGbCart* c, uint16_t address) {
    if (c->rom_size == 0) return 0xFF;
    /* Past the end of the ROM a cartridge reads open bus, 0xFF. GB Tower
     * depends on it: the PC port's Red/Blue stopped booting while unused
     * banks read back as something else. */
    if (address < 0x4000) { ++c->stat_rom_reads; return address < c->rom_size ? c->rom[address] : 0xFF; }
    if (address < 0x8000) {
        ++c->stat_rom_reads;
        if (rom_bank(c) > c->stat_rom_max_bank) c->stat_rom_max_bank = rom_bank(c);
        const size_t offset = rom_bank(c) * 0x4000u + (address - 0x4000u);
        return offset < c->rom_size ? c->rom[offset] : 0xFF;
    }
    if (address >= 0xA000 && address < 0xC000) {
        if (c->rtc_present && c->ram_enabled && c->ram_bank >= 8 && c->ram_bank <= 12)
            return c->rtc_latched[c->ram_bank - 8];
        const long o = ram_offset(c, address);
        if (o < 0) { ++c->stat_reads_disabled; return 0xFF; }
        ++c->stat_reads[c->ram_bank & 0x0F];
        return c->mbc == PSR_MBC2 ? (uint8_t)(c->ram[o] | 0xF0) : c->ram[o];
    }
    return 0xFF;
}

void psr_gbcart_write(PsrGbCart* c, uint16_t address, uint8_t value) {
    if (c->mbc == PSR_MBC2 && address < 0x4000) {
        if (address & 0x100) c->rom_bank = value & 0x0F;
        else c->ram_enabled = (value & 0x0F) == 0x0A;
        return;
    }
    if (address < 0x2000) {
        c->ram_enabled = (value & 0x0F) == 0x0A;
        if (c->ram_enabled) ++c->stat_enables;
    } else if (address < 0x4000) {
        switch (c->mbc) {
        case PSR_MBC1: c->rom_bank = value & 0x1F; break;
        case PSR_MBC3: c->rom_bank = value & 0x7F; break;
        case PSR_MBC5:
            if (address < 0x3000) c->rom_bank = (uint16_t)((c->rom_bank & 0x100) | value);
            else c->rom_bank = (uint16_t)((c->rom_bank & 0xFF) | ((value & 1u) << 8));
            break;
        default: break;
        }
    } else if (address < 0x6000) {
        switch (c->mbc) {
        case PSR_MBC1: c->ram_bank = value & 3; break;
        case PSR_MBC3: c->ram_bank = value; break;
        case PSR_MBC5: c->ram_bank = value & 0x0F; break;
        default: break;
        }
    } else if (address < 0x8000) {
        if (c->mbc == PSR_MBC1) c->mbc1_mode = value & 1;
        if (c->rtc_present) {
            if (c->rtc_latch == 0 && value == 1) memcpy(c->rtc_latched, c->rtc_live, 5);
            c->rtc_latch = value;
        }
    } else if (address >= 0xA000 && address < 0xC000) {
        if (c->rtc_present && c->ram_enabled && c->ram_bank >= 8 && c->ram_bank <= 12) {
            unsigned r = c->ram_bank - 8;
            /* Only documented ranges are used by GSC. Mask unused bits and
             * normalize out-of-range counters for a deterministic HLE model. */
            uint8_t v = r < 2 ? (value & 0x3F) % 60 : r == 2 ? (value & 0x1F) % 24 :
                        r == 4 ? value & 0xC1 : value;
            ++c->stat_writes;
            if (c->rtc_live[r] != v) { c->rtc_live[r] = v; c->rtc_dirty = true; }
            return;
        }
        const long o = ram_offset(c, address);
        if (o < 0) { ++c->stat_writes_disabled; return; }
        ++c->stat_writes;
        const uint8_t v = c->mbc == PSR_MBC2 ? (uint8_t)(value & 0x0F) : value;
        if (c->ram[o] != v) {
            c->ram[o] = v;
            c->ram_dirty = true;
        }
    }
}

/* Status byte at 0xB000, as the accessory reports it: 0x40 no cartridge,
 * 0x80 cartridge present and unpowered, 0x89 present, powered, out of reset. */
#define ACCESS_NO_CART 0x40
#define ACCESS_MODE0   0x80
#define ACCESS_MODE1   0x89
#define RESET_DETECTED 0x04

void psr_tpak_reset(PsrTpak* pak, PsrGbCart* cart) {
    memset(pak, 0, sizeof(*pak));
    pak->cart = cart;
    pak->access_mode = cart ? ACCESS_MODE0 : ACCESS_NO_CART;
}

void psr_tpak_read_block(PsrTpak* pak, uint16_t block, uint8_t* out) {
    const uint16_t address = (uint16_t)(block << 5);
    switch (address >> 12) {
    case 0x8: case 0x9:
        memset(out, pak->enabled ? 0x84 : 0x00, PSR_TPAK_BLOCK);
        break;
    case 0xA:
        memset(out, pak->enabled ? pak->bank : 0x00, PSR_TPAK_BLOCK);
        break;
    case 0xB:
        if (!pak->enabled) { memset(out, 0, PSR_TPAK_BLOCK); break; }
        memset(out, pak->access_mode, PSR_TPAK_BLOCK);
        if (pak->cart) out[3] |= pak->reset_flag;
        pak->reset_flag = 0;
        break;
    case 0xC: case 0xD: case 0xE: case 0xF:
        if (!pak->enabled || pak->cart == NULL) { memset(out, 0, PSR_TPAK_BLOCK); break; }
        for (unsigned i = 0; i < PSR_TPAK_BLOCK; ++i)
            out[i] = psr_gbcart_read(pak->cart,
                                     (uint16_t)(pak->bank * 0x4000u + (address & 0x3FFFu) + i));
        break;
    default:
        memset(out, 0, PSR_TPAK_BLOCK);
        break;
    }
}

void psr_tpak_write_block(PsrTpak* pak, uint16_t block, const uint8_t* in) {
    const uint16_t address = (uint16_t)(block << 5);
    switch (address >> 12) {
    case 0x8: case 0x9:
        if (in[PSR_TPAK_BLOCK - 1] == 0x84) pak->enabled = true;
        else if (in[PSR_TPAK_BLOCK - 1] == 0xFE) pak->enabled = false;
        break;
    case 0xA:
        if (pak->enabled) pak->bank = in[0];
        break;
    case 0xB:
        if (pak->enabled && pak->cart) {
            pak->access_mode = (in[0] & 1) ? ACCESS_MODE1 : ACCESS_MODE0;
            pak->reset_flag = RESET_DETECTED;
        }
        break;
    case 0xC: case 0xD: case 0xE: case 0xF:
        if (!pak->enabled || pak->cart == NULL) break;
        for (unsigned i = 0; i < PSR_TPAK_BLOCK; ++i)
            psr_gbcart_write(pak->cart, (uint16_t)(pak->bank * 0x4000u + (address & 0x3FFFu) + i), in[i]);
        break;
    default:
        break;
    }
}
