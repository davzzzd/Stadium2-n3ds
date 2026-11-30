/* Super Game Boy para el GB Tower nativo: ver ps2_gbsgb.h (adaptado de
 * SameBoy, Core/sgb.c, licencia Expat; aviso completo allí). */
#include "ps2_gbsgb.h"
#include <cstring>

/* Los ganchos de FF00 de gambatte-memory.cpp (parcheado por build_full.py).
 * io: el registro FF00 y los siguientes (io[0x40] LCDC, 0x42 SCY, 0x43 SCX,
 * 0x47 BGP, 0x4A WY, 0x4B WX), antes de guardar el valor escrito. */
extern void (*gambatte_sgb_write)(unsigned char const *io, unsigned data);
extern unsigned (*gambatte_sgb_idle)(void);

namespace {
enum { PAL01 = 0x00, PAL23 = 0x01, PAL03 = 0x02, PAL12 = 0x03, ATTR_BLK = 0x04, ATTR_LIN = 0x05, ATTR_DIV = 0x06,
       ATTR_CHR = 0x07, PAL_SET = 0x0A, PAL_TRN = 0x0B, MLT_REQ = 0x11, CHR_TRN = 0x13, PCT_TRN = 0x14,
       ATTR_TRN = 0x15, ATTR_SET = 0x16, MASK_EN = 0x17 };
enum { TRANSFER_LOW_TILES, TRANSFER_HIGH_TILES, TRANSFER_BORDER_DATA, TRANSFER_PALETTES, TRANSFER_ATTRIBUTES };
enum { PACKET = 16 };

struct Border {
    uint8_t tiles[0x100 * 8 * 4];   /* 256 tiles de 4 bits por punto (SNES) */
    uint8_t raw[0x440 * 2];         /* mapa de 32x32 y 4 paletas de 16, en 16 bits LE */
    uint16_t map(unsigned i) const { return (uint16_t)(raw[i * 2] | raw[i * 2 + 1] << 8); }
    uint16_t palette(unsigned i) const { return (uint16_t)(raw[0x800 + i * 2] | raw[0x800 + i * 2 + 1] << 8); }
};

bool enabled;
uint8_t command[PACKET * 7];
unsigned write_index;
bool ready_for_write, ready_for_stop;
unsigned player_count = 1, current_player;
unsigned countdown, dest;
Border border, pending;
unsigned version;
unsigned mask_mode;
uint16_t palettes[4 * 4];          /* las 4 paletas de la pantalla; palettes[0] es también el fondo */
uint8_t ram_palettes[4 * 512 * 2];
uint8_t attribute_map[20 * 18];
uint8_t attribute_files[0xFE0];
const unsigned char *io_regs;      /* FF00..: registros para las transferencias */

uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

void pal_command(unsigned first, unsigned second) {
    palettes[0] = palettes[4] = palettes[8] = palettes[12] = le16(&command[1]);
    for (unsigned i = 0; i < 3; i++) palettes[first * 4 + i + 1] = le16(&command[3 + i * 2]);
    for (unsigned i = 0; i < 3; i++) palettes[second * 4 + i + 1] = le16(&command[9 + i * 2]);
}

void load_attribute_file(unsigned file) {
    if (file > 0x2C) return;
    uint8_t *out = attribute_map;
    for (unsigned i = 0; i < 90; i++) {
        uint8_t byte = attribute_files[file * 90 + i];
        for (unsigned j = 4; j--;) { *out++ = byte >> 6; byte = (uint8_t)(byte << 2); }
    }
}

void command_ready() {
    if ((command[0] & 0xF1) == 0xF1) return;   /* cabecera para la BIOS de la SNES */
    if ((command[0] & 7) == 0) return;
    switch (command[0] >> 3) {
    case PAL01: pal_command(0, 1); break;
    case PAL23: pal_command(2, 3); break;
    case PAL03: pal_command(0, 3); break;
    case PAL12: pal_command(1, 2); break;
    case ATTR_BLK: {
        const unsigned count = command[1];
        if (count > 0x12) return;
        for (unsigned i = 0; i < count; i++) {
            const uint8_t *d = &command[2 + i * 6];
            bool inside = d[0] & 1, middle = d[0] & 2, outside = d[0] & 4;
            const unsigned in_pal = d[1] & 3, out_pal = (d[1] >> 4) & 3;
            unsigned mid_pal = (d[1] >> 2) & 3;
            if (inside && !middle && !outside) { middle = true; mid_pal = in_pal; }
            else if (outside && !middle && !inside) { middle = true; mid_pal = out_pal; }
            const unsigned left = d[2] & 0x1F, top = d[3] & 0x1F, right = d[4] & 0x1F, bottom = d[5] & 0x1F;
            for (unsigned y = 0; y < 18; y++)
                for (unsigned x = 0; x < 20; x++) {
                    if (x < left || x > right || y < top || y > bottom) { if (outside) attribute_map[x + 20 * y] = (uint8_t)out_pal; }
                    else if (x > left && x < right && y > top && y < bottom) { if (inside) attribute_map[x + 20 * y] = (uint8_t)in_pal; }
                    else if (middle) attribute_map[x + 20 * y] = (uint8_t)mid_pal;
                }
        }
        break;
    }
    case ATTR_CHR: {
        unsigned x = command[1], y = command[2], count = le16(&command[3]);
        const bool vertical = command[5];
        if (x >= 20 || y >= 18) break;
        for (unsigned i = 0; i < count && 6 + i / 4 < sizeof command; i++) {
            attribute_map[x + 20 * y] = (command[6 + i / 4] >> (((~i) & 3) << 1)) & 3;
            if (vertical) { if (++y == 18) { y = 0; if (++x == 20) break; } }
            else { if (++x == 20) { x = 0; if (++y == 18) break; } }
        }
        break;
    }
    case ATTR_LIN: {
        const unsigned count = command[1];
        if (count > sizeof command - 2) return;
        for (unsigned i = 0; i < count; i++) {
            const uint8_t d = command[2 + i];
            const unsigned pal = (d >> 5) & 3, line = d & 0x1F;
            if (d & 0x80) { if (line < 18) for (unsigned x = 0; x < 20; x++) attribute_map[x + 20 * line] = (uint8_t)pal; }
            else if (line < 20) for (unsigned y = 0; y < 18; y++) attribute_map[line + 20 * y] = (uint8_t)pal;
        }
        break;
    }
    case ATTR_DIV: {
        const unsigned high = command[1] & 3, low = (command[1] >> 2) & 3, mid = (command[1] >> 4) & 3, line = command[2] & 0x1F;
        const bool horizontal = command[1] & 0x40;
        for (unsigned y = 0; y < 18; y++)
            for (unsigned x = 0; x < 20; x++) {
                const unsigned v = horizontal ? y : x;
                attribute_map[x + 20 * y] = (uint8_t)(v < line ? low : v == line ? mid : high);
            }
        break;
    }
    case PAL_SET:
        for (unsigned p = 0; p < 4; p++) {
            const unsigned index = command[1 + p * 2] + (command[2 + p * 2] & 1) * 0x100;
            for (unsigned c = 0; c < 4; c++) palettes[p * 4 + c] = le16(&ram_palettes[(index * 4 + c) * 2]);
        }
        palettes[12] = palettes[8] = palettes[4] = palettes[0];
        if (command[9] & 0x80) load_attribute_file(command[9] & 0x3F);
        if (command[9] & 0x40) mask_mode = PS2_SGB_MASK_OFF;
        break;
    case PAL_TRN: countdown = 3; dest = TRANSFER_PALETTES; break;
    case MLT_REQ:
        player_count = (command[1] & 3) + 1;
        if (player_count == 3) current_player++;
        current_player &= player_count - 1;
        break;
    case CHR_TRN: countdown = 3; dest = (command[1] & 1) ? TRANSFER_HIGH_TILES : TRANSFER_LOW_TILES; break;
    case PCT_TRN: countdown = 3; dest = TRANSFER_BORDER_DATA; break;
    case ATTR_TRN: countdown = 3; dest = TRANSFER_ATTRIBUTES; break;
    case ATTR_SET:
        load_attribute_file(command[1] & 0x3F);
        if (command[1] & 0x40) mask_mode = PS2_SGB_MASK_OFF;
        break;
    case MASK_EN: mask_mode = command[1] & 3; break;
    default: break;   /* sonidos y DATA_SND (parches para la SNES): sin efecto */
    }
}

/* GB_sgb_write de SameBoy: los bits del paquete van en P14/P15 (01 = 1,
 * 10 = 0, 11 = fin de bit, 00 = reinicio). */
void on_write(unsigned char const *io, unsigned value) {
    io_regs = io;
    const unsigned old = (io[0] >> 4) & 3;   /* Gambatte aún no ha guardado el valor nuevo */
    unsigned command_size = (command[0] & 7 ? command[0] & 7 : 1) * PACKET * 8;
    if ((command[0] & 0xF1) == 0xF1) command_size = PACKET * 8;
    if ((value & 0x20) && !(old & 2) && !(player_count & 1)) {
        current_player++;
        current_player &= player_count - 1;
    }
    switch ((value >> 4) & 3) {
    case 3:
        if (old == 0) { ready_for_write = true; break; }
        if (old == 1 || old == 2) {
            if (!ready_for_write) break;
            if (ready_for_stop) {
                if (write_index == command_size) {
                    command_ready();
                    write_index = 0;
                    std::memset(command, 0, sizeof command);
                }
                ready_for_write = ready_for_stop = false;
            } else if (write_index < sizeof command * 8) {
                if (old == 1) command[write_index / 8] |= 1 << (write_index & 7);
                write_index++;
                if ((write_index & (PACKET * 8 - 1)) == 0) ready_for_stop = true;
            }
        }
        break;
    case 0:
        ready_for_write = false;
        if ((write_index & (PACKET * 8 - 1)) != 0 || write_index == 0 || ready_for_stop) {
            write_index = 0;
            std::memset(command, 0, sizeof command);
            ready_for_stop = false;
        }
        break;
    default: break;
    }
}
/* Con P14 y P15 altos el Super Game Boy da el número de mando (MLT_REQ). */
unsigned on_idle() { return player_count > 1 ? 0xF - current_player : 0xF; }

/* Los bytes que la pantalla muestra en la transferencia: SameBoy los saca de
 * la imagen (2 bits por punto); aquí del fondo y la ventana en la VRAM, que
 * es lo que se dibuja (20 tiles por fila), con la paleta BGP. */
void screen_bytes(const uint8_t *vram, unsigned tiles, uint8_t *out) {
    const unsigned lcdc = io_regs ? io_regs[0x40] : 0x91, scy = io_regs ? io_regs[0x42] : 0, scx = io_regs ? io_regs[0x43] : 0;
    const unsigned bgp = io_regs ? io_regs[0x47] : 0xE4;
    const unsigned wy = io_regs ? io_regs[0x4A] : 255, wx = io_regs ? io_regs[0x4B] : 255;
    const bool window = (lcdc & 0x20) && wy < 144 && wx < 167;
    for (unsigned t = 0; t < tiles; t++) {
        const unsigned sx = (t % 20) * 8, sy = (t / 20) * 8;
        for (unsigned y = 0; y < 8; y++) {
            uint8_t lo = 0, hi = 0;
            for (unsigned x = 0; x < 8; x++) {
                /* La ventana tapa el fondo desde (WX-7, WY). */
                const bool in_window = window && sy + y >= wy && sx + x + 7 >= wx;
                const unsigned px = in_window ? sx + x + 7 - wx : (sx + x + scx) & 255;
                const unsigned py = in_window ? sy + y - wy : (sy + y + scy) & 255;
                const unsigned map = in_window ? (lcdc & 0x40 ? 0x1C00 : 0x1800) : (lcdc & 0x08 ? 0x1C00 : 0x1800);
                const unsigned index = vram[map + (py / 8) * 32 + px / 8];
                const unsigned base = lcdc & 0x10 ? index * 16 : 0x1000 + (int8_t)index * 16;
                const unsigned row = py & 7, col = 7 - (px & 7);
                unsigned c = ((vram[base + row * 2] >> col) & 1) | ((vram[base + row * 2 + 1] >> col) & 1) << 1;
                c = (bgp >> (c * 2)) & 3;
                lo |= (uint8_t)((c & 1) << (7 - x));
                hi |= (uint8_t)((c >> 1) << (7 - x));
            }
            *out++ = lo; *out++ = hi;
        }
    }
}

uint16_t rgba(uint16_t c) { return (uint16_t)((c & 31) << 11 | ((c >> 5) & 31) << 6 | ((c >> 10) & 31) << 1 | 1); }
}

void ps2_sgb_reset(bool enable) {
    enabled = enable;
    std::memset(command, 0, sizeof command);
    write_index = 0; ready_for_write = ready_for_stop = false;
    player_count = 1; current_player = 0; countdown = 0; io_regs = nullptr;
    mask_mode = PS2_SGB_MASK_OFF;
    gambatte_sgb_write = enable ? on_write : nullptr;
    gambatte_sgb_idle = enable ? on_idle : nullptr;
}

void ps2_sgb_clear(void) {
    version = 0;
    std::memset(&border, 0, sizeof border); std::memset(&pending, 0, sizeof pending);
    std::memset(attribute_map, 0, sizeof attribute_map);
    std::memset(attribute_files, 0, sizeof attribute_files);
    std::memset(ram_palettes, 0, sizeof ram_palettes);
    /* La paleta con que arranca el Super Game Boy (built_in_palettes[0] de SameBoy). */
    static const uint16_t initial[4] = {0x67BF, 0x265B, 0x10B5, 0x2866};
    for (unsigned i = 0; i < 16; i++) palettes[i] = initial[i & 3];
}

bool ps2_sgb_enabled(void) { return enabled; }

void ps2_sgb_frame(const uint8_t *vram) {
    if (!enabled || !countdown || --countdown) return;
    switch (dest) {
    case TRANSFER_LOW_TILES: screen_bytes(vram, 0x100, pending.tiles); break;
    case TRANSFER_HIGH_TILES: screen_bytes(vram, 0x100, pending.tiles + 0x1000); break;
    case TRANSFER_PALETTES: screen_bytes(vram, 0x100, ram_palettes); break;
    case TRANSFER_ATTRIBUTES: {
        uint8_t data[0x100 * 16];
        screen_bytes(vram, 0xFE, data);
        std::memcpy(attribute_files, data, 0xFD2);
        break;
    }
    case TRANSFER_BORDER_DATA:
        screen_bytes(vram, 0x88, pending.raw);
        border = pending;   /* SameBoy funde el borde nuevo en unos 105 cuadros */
        version++;
        break;
    }
}

unsigned ps2_sgb_border_version(void) { return version; }
unsigned ps2_sgb_mask(void) { return mask_mode; }

uint16_t ps2_sgb_color(unsigned x, unsigned y, unsigned shade) {
    if (mask_mode == PS2_SGB_MASK_BLACK) return 1;
    if (mask_mode == PS2_SGB_MASK_COLOR0) return rgba(palettes[0]);
    return rgba(palettes[(attribute_map[x / 8 + y / 8 * 20] & 3) * 4 + (shade & 3)]);
}

void ps2_sgb_draw_border(void (*put)(void *user, unsigned x, unsigned y, uint16_t color), void *user) {
    /* El color 0 del borde es el fondo de la pantalla: con el juego en GBC,
     * blanco, como en la torre (la paleta del Super Game Boy no se usa). */
    const uint16_t backdrop = rgba(enabled ? palettes[0] : 0x7FFF);
    for (unsigned ty = 0; ty < 28; ty++)
        for (unsigned tx = 0; tx < 32; tx++) {
            const bool gb_area = tx >= 6 && tx < 26 && ty >= 5 && ty < 23;
            const uint16_t tile = border.map(tx + ty * 32);
            if (tile & 0x300) continue;   /* tile sin usar */
            const unsigned flip_x = tile & 0x4000 ? 0 : 7, flip_y = tile & 0x8000 ? 7 : 0, pal = (tile >> 10) & 3;
            for (unsigned y = 0; y < 8; y++) {
                const unsigned base = (tile & 0xFF) * 32 + (y ^ flip_y) * 2;
                for (unsigned x = 0; x < 8; x++) {
                    const uint8_t bit = (uint8_t)(1 << (x ^ flip_x));
                    const unsigned color = (border.tiles[base] & bit ? 1 : 0) | (border.tiles[base + 1] & bit ? 2 : 0) |
                                           (border.tiles[base + 16] & bit ? 4 : 0) | (border.tiles[base + 17] & bit ? 8 : 0);
                    if (color == 0 && gb_area) continue;
                    put(user, tx * 8 + x, ty * 8 + y, color ? rgba(border.palette(color + pal * 16)) : backdrop);
                }
            }
        }
}
