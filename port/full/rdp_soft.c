/* RDP por software mínimo para listas F3DEX2 sin geometría: segmentos,
 * imagen de color, tijera, rectángulos de relleno y rectángulos texturizados
 * RGBA16. Basta para el logo inicial; los triángulos se ignoran por ahora. */
#include "rdp_soft.h"
#include <string.h>

typedef struct { uint32_t fmt, siz, line, tmem; } Tile;
static uint32_t seg[16], cimg, cimg_width, cimg_siz, timg, timg_siz, timg_width, fill_color, cycle;
static int32_t sc_ulx, sc_uly, sc_lrx, sc_lry;
static Tile tiles[8];
static uint8_t tmem[4096];
static uint32_t half1, half2;
static RdpStats stats;
static uint32_t fb_widths[8][2];

static uint32_t phys(uint32_t a) { return (seg[(a >> 24) & 15] + (a & 0x00ffffffu)) & 0x007fffffu; }
static uint32_t word(uint8_t *ram, uint32_t a) { return *(uint32_t *)(ram + (a & 0x7ffffcu)); }
static uint8_t byte(uint8_t *ram, uint32_t a) { return ram[(a & 0x7fffffu) ^ 3u]; }
static void put16(uint8_t *ram, uint32_t a, uint16_t v) { *(uint16_t *)(ram + ((a & 0x7ffffeu) ^ 2u)) = v; }

static void remember_width(uint32_t addr, uint32_t width) {
    for (unsigned i = 0; i < 8; i++) if (fb_widths[i][0] == addr || !fb_widths[i][0]) { fb_widths[i][0] = addr; fb_widths[i][1] = width; return; }
    memmove(fb_widths, fb_widths[1], sizeof(fb_widths) - sizeof(fb_widths[0]));
    fb_widths[7][0] = addr; fb_widths[7][1] = width;
}
uint32_t rdp_soft_width(uint32_t framebuffer) {
    for (unsigned i = 0; i < 8; i++) if (fb_widths[i][0] == (framebuffer & 0x7fffffu)) return fb_widths[i][1];
    return 320;
}

static void fill_rect(uint8_t *ram, int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    if (cimg_siz != 2) return;
    if (x0 < sc_ulx) x0 = sc_ulx;
    if (y0 < sc_uly) y0 = sc_uly;
    if (x1 > sc_lrx) x1 = sc_lrx;
    if (y1 > sc_lry) y1 = sc_lry;
    for (int32_t y = y0; y <= y1; y++)
        for (int32_t x = x0; x <= x1; x++)
            put16(ram, cimg + 2 * (uint32_t)(y * (int32_t)cimg_width + x), (uint16_t)(fill_color >> ((x & 1) ? 0 : 16)));
    stats.fills++;
}

static void tex_rect(uint8_t *ram, uint32_t w0, uint32_t w1) {
    int32_t lrx = (int32_t)((w0 >> 12) & 0xfff) >> 2, lry = (int32_t)(w0 & 0xfff) >> 2;
    int32_t ulx = (int32_t)((w1 >> 12) & 0xfff) >> 2, uly = (int32_t)(w1 & 0xfff) >> 2;
    Tile *t = &tiles[(w1 >> 24) & 7];
    int32_t s0 = (int16_t)(half1 >> 16), t0 = (int16_t)half1;
    int32_t dsdx = (int16_t)(half2 >> 16), dtdy = (int16_t)half2;
    if (cycle == 2) { dsdx /= 4; lrx += 1; lry += 1; } /* modo copia: 4 píxeles por paso */
    if (t->siz != 2 || cimg_siz != 2) return;
    for (int32_t y = uly; y < lry; y++) {
        if (y < sc_uly || y > sc_lry) continue;
        int32_t tt = (t0 * 32 + (y - uly) * dtdy) >> 10;
        for (int32_t x = ulx; x < lrx; x++) {
            if (x < sc_ulx || x > sc_lrx) continue;
            int32_t ss = (s0 * 32 + (x - ulx) * dsdx) >> 10;
            uint32_t a = (t->tmem * 8 + (uint32_t)tt * t->line * 8 + (uint32_t)ss * 2) & 0xffeu;
            if (tt & 1) a ^= 4u; /* filas impares: palabras intercambiadas en TMEM */
            uint16_t texel = (uint16_t)(tmem[a] << 8 | tmem[a + 1]);
            if (cycle != 2 || (texel & 1)) put16(ram, cimg + 2 * (uint32_t)(y * (int32_t)cimg_width + x), texel);
        }
    }
    stats.tex_rects++;
}

static void load_block(uint8_t *ram, uint32_t w0, uint32_t w1) {
    Tile *t = &tiles[(w1 >> 24) & 7];
    uint32_t uls = (w0 >> 12) & 0xfff, lrs = (w1 >> 12) & 0xfff;
    uint32_t bytes = ((lrs - uls + 1) << timg_siz) >> 1;
    uint32_t dst = t->tmem * 8, src = timg + ((uls << timg_siz) >> 1), dxt = w1 & 0xfff, line = 0;
    /* LOADBLOCK: cada palabra de 64 bits avanza el contador de línea en dxt;
     * en líneas impares el RDP escribe las dos mitades intercambiadas. */
    for (uint32_t i = 0; i < bytes && dst + i < sizeof(tmem); i += 8) {
        uint32_t swap = (line >> 11) & 1 ? 4u : 0u;
        for (uint32_t j = 0; j < 8 && i + j < bytes; j++) tmem[(dst + i + (j ^ swap)) & 0xfffu] = byte(ram, src + i + j);
        line += dxt;
    }
    stats.loads++;
}

static void run(uint8_t *ram, uint32_t dl, unsigned depth) {
    for (unsigned guard = 0; guard < 65536; guard++) {
        uint32_t w0 = word(ram, dl), w1 = word(ram, dl + 4);
        dl += 8;
        stats.commands++;
        switch (w0 >> 24) {
        case 0xde: /* G_DL */
            if (depth < 18 && !((w0 >> 16) & 1)) run(ram, phys(w1), depth + 1);
            else if ((w0 >> 16) & 1) { dl = phys(w1); continue; }
            break;
        case 0xdf: return; /* G_ENDDL */
        case 0xdb: /* G_MOVEWORD */
            if (((w0 >> 16) & 0xff) == 6) seg[((w0 & 0xffff) >> 2) & 15] = w1 & 0x00ffffffu;
            break;
        case 0xe3: /* G_SETOTHERMODE_H */ {
            uint32_t shift = 32 - ((w0 >> 8) & 0xff) - ((w0 & 0xff) + 1);
            uint32_t len = (w0 & 0xff) + 1;
            if (shift <= 20 && shift + len > 20) cycle = (w1 >> 20) & 3;
            break;
        }
        case 0xef: cycle = (w0 >> 20) & 3; break; /* G_RDPSETOTHERMODE */
        case 0xff: cimg = phys(w1); cimg_siz = (w0 >> 19) & 3; cimg_width = (w0 & 0xfff) + 1; remember_width(cimg, cimg_width); break;
        case 0xfd: timg = phys(w1); timg_siz = (w0 >> 19) & 3; timg_width = (w0 & 0xfff) + 1; break;
        case 0xf5: { Tile *t = &tiles[(w1 >> 24) & 7]; t->fmt = (w0 >> 21) & 7; t->siz = (w0 >> 19) & 3; t->line = (w0 >> 9) & 0x1ff; t->tmem = w0 & 0x1ff; break; }
        case 0xf3: load_block(ram, w0, w1); break;
        case 0xf7: fill_color = w1; break;
        case 0xf6: fill_rect(ram, (int32_t)((w1 >> 12) & 0xfff) >> 2, (int32_t)(w1 & 0xfff) >> 2,
                             (int32_t)((w0 >> 12) & 0xfff) >> 2, (int32_t)(w0 & 0xfff) >> 2); break;
        case 0xed: sc_ulx = (int32_t)((w0 >> 12) & 0xfff) >> 2; sc_uly = (int32_t)(w0 & 0xfff) >> 2;
                   sc_lrx = ((int32_t)((w1 >> 12) & 0xfff) >> 2) - 1; sc_lry = ((int32_t)(w1 & 0xfff) >> 2) - 1; break;
        case 0xe1: half1 = w1; break;
        case 0xf1: half2 = w1; break;
        case 0xe4: { /* G_TEXRECT: le siguen RDPHALF_1 y RDPHALF_2 */
            uint32_t a0 = word(ram, dl), a1 = word(ram, dl + 4), b0 = word(ram, dl + 8), b1 = word(ram, dl + 12);
            if ((a0 >> 24) == 0xe1 && (b0 >> 24) == 0xf1) { half1 = a1; half2 = b1; dl += 16; stats.commands += 2; }
            tex_rect(ram, w0, w1);
            break;
        }
        case 0x01: case 0x05: case 0x06: case 0x07: stats.geometry++; break;
        default: break;
        }
    }
    stats.overruns++;
}

void rdp_soft_task(uint8_t *ram, uint32_t dl) {
    memset(seg, 0, sizeof(seg));
    cycle = 0;
    stats.tasks++;
    run(ram, dl & 0x7fffffu, 0);
}
const RdpStats *rdp_soft_stats(void) { return &stats; }
