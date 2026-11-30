/* Gráficos por software para el arnés de PC: el intérprete F3DEX2 de Stadium 1
 * (gfx/psr_gfx.c, copiado sin cambios de PokemonStadiumRecomp 071fde8) entrega
 * triángulos y rectángulos ya transformados; aquí se rasterizan en la imagen de
 * color del juego (RGBA16 en RDRAM), como haría el RDP. Basado en
 * tests/gfx_render_host.c de Stadium 1 (UV con perspectiva, z-buffer propio),
 * con el combinador de dos ciclos y el blender del RDP evaluados por píxel. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx/psr_gfx.c"
#include "gfx_soft.h"
#include "gfx/psr_font640.h"

enum { MAX_W = 640, MAX_H = 480 };
static uint8_t *guest;
static uint32_t target, target_w = 320, target_h = 240, target_size = 2;
static float zbuf[MAX_W * MAX_H];
static GfxSoftStats soft_stats;
static uint32_t widths[8][2]; /* imagen de color -> ancho */
/* PS2FULL_VIEW3DS=modo: además de la imagen del RDP, cada imagen de color de
 * 320 (o 640) de ancho se dibuja en una vista de 400x240 como la pinta la PICA
 * con el estirado: en una superficie de 800 columnas (x2,5 o x1,25) reducida
 * luego 2:1 (2x2 en 640), con el filtro de
 * psr_gpu.c (bilineal con sesgo de medio texel si el RDP filtra, vecino más
 * cercano con 1/16 si no). Modo 1: como hasta ahora; 2: texto nítido
 * (psr_text_prescale, texturas x2) en los rectángulos filtrados; 3: también
 * en los de muestreo puntual; 5: 2 y la fuente de 640 redibujada
 * (psr_font640.h). Se guarda en <volcado>.3ds.ppm. Aproximación:
 * sin mipmaps ni las demás reglas de psr_gpu. */
/* Como en la consola, la vista se pinta a 800 columnas (480 filas en 640x480,
 * 240 en 320x240) y la copia a la pantalla promedia 2:1 en x (y 2:1 en y en
 * 640, GX_TRANSFER_SCALE_XY). */
enum { VIEW_W = 800, VIEW_H = 480, VIEWS = 6 };
static int view_mode = -1;
static struct { uint32_t addr, w, h; uint8_t rgb[VIEW_W * VIEW_H * 3]; float z[VIEW_W * VIEW_H]; } views[VIEWS];
static int view_cur = -1, in_view, samp_mode; static float samp_bias;
static unsigned view_next;
enum { SAMP_RDP, SAMP_NEAREST, SAMP_LINEAR, SAMP_PRESCALE };
/* La fuente de 640 redibujada (psr_font640.h) en la vista: modos 5 (y 4 + 1). */
static const uint8_t *samp_glyph; static unsigned samp_gw, samp_gh;
/* Solo en la 3DS (psr_gpu.c): aquí la fase no se muestrea y el par de
 * triángulos de un rectángulo se dibuja como dos. */
volatile uint8_t psr_phase;
void psr_gpu_rect_pair(const PsrVertex v[6], const PsrDrawState *d) { psr_gpu_triangle(v, d, true); psr_gpu_triangle(v + 3, d, true); }

void psr_log(const char *f, ...) {
    if (!getenv("PS2FULL_GFX_LOG")) return;
    va_list a; va_start(a, f); vfprintf(stderr, f, a); fputc('\n', stderr); va_end(a);
}
void psr_gpu_target(uint32_t a, unsigned w, unsigned size, unsigned h) {
    target = a & 0x7fffffu;
    target_w = w ? (w > MAX_W ? MAX_W : w) : 320;
    target_h = h ? (h > MAX_H ? MAX_H : h) : (target_w == 640 ? 480 : 240);
    target_size = size;
    soft_stats.targets++;
    if (view_mode < 0) view_mode = getenv("PS2FULL_VIEW3DS") ? atoi(getenv("PS2FULL_VIEW3DS")) : 0;
    view_cur = -1;
    if (view_mode && target_size == 2 && (target_w == 320 || target_w == 640)) {
        for (unsigned i = 0; i < VIEWS; i++) if (views[i].addr == target && views[i].w == target_w) view_cur = (int)i;
        if (view_cur < 0) {
            view_cur = (int)(view_next++ % VIEWS);
            views[view_cur].addr = target; views[view_cur].w = target_w; views[view_cur].h = target_w >= 640 ? 480 : 240;
            memset(views[view_cur].rgb, 0, sizeof(views[view_cur].rgb));
            for (unsigned i = 0; i < VIEW_W * VIEW_H; i++) views[view_cur].z[i] = 1e30f;
        }
    }
    for (unsigned i = 0; i < 8; i++)
        if (widths[i][0] == target || i == 7) { widths[i][0] = target; widths[i][1] = target_w; break; }
        else if (!widths[i][0]) { widths[i][0] = target; widths[i][1] = target_w; break; }
}
uint32_t gfx_soft_last_target(void) { return target; }
uint32_t gfx_soft_width(uint32_t framebuffer) {
    for (unsigned i = 0; i < 8; i++) if (widths[i][0] == (framebuffer & 0x7fffffu)) return widths[i][1];
    return 320;
}
void psr_gpu_readback(uint8_t *r) { (void)r; }
void psr_gpu_sync_range(uint8_t *r, uint32_t a, uint32_t n) { (void)r; (void)a; (void)n; }
void psr_gpu_depth_clear(void) {
    for (unsigned i = 0; i < MAX_W * MAX_H; i++) zbuf[i] = 1e30f;
    if (view_cur >= 0) for (unsigned i = 0; i < VIEW_W * VIEW_H; i++) views[view_cur].z[i] = 1e30f;
}
bool gfx_soft_view(uint32_t framebuffer, uint8_t *rgb) {
    for (unsigned i = 0; i < VIEWS; i++)
        if (views[i].addr == (framebuffer & 0x7fffffu) && views[i].w) {
            const unsigned sy = views[i].h / 240u;
            for (unsigned y = 0; y < 240; y++)
                for (unsigned x = 0; x < 400; x++)
                    for (unsigned c = 0; c < 3; c++) {
                        unsigned acc = 0;
                        for (unsigned dy = 0; dy < sy; dy++)
                            acc += views[i].rgb[3u * ((y * sy + dy) * VIEW_W + 2 * x) + c] + views[i].rgb[3u * ((y * sy + dy) * VIEW_W + 2 * x + 1) + c];
                        rgb[3u * (y * 400 + x) + c] = (uint8_t)((acc + sy) / (2 * sy));
                    }
            return true;
        }
    return false;
}
static void put(unsigned x, unsigned y, unsigned r, unsigned g, unsigned b) {
    if (in_view) {
        uint8_t *o = views[view_cur].rgb + 3u * (y * VIEW_W + x);
        o[0] = (uint8_t)(r > 255 ? 255 : r); o[1] = (uint8_t)(g > 255 ? 255 : g); o[2] = (uint8_t)(b > 255 ? 255 : b);
        return;
    }
    uint32_t p = target + 2u * (y * target_w + x);
    if (target_size == 3) {
        p = target + 4u * (y * target_w + x);
        if (p + 4 > 0x800000u) return;
        *(uint32_t *)(guest + p) = (r << 24) | (g << 16) | (b << 8) | 0xffu;
        return;
    }
    if (p + 2 > 0x800000u) return;
    *(uint16_t *)(guest + (p ^ 2u)) = (uint16_t)(((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | 1u);
}
void psr_gpu_clear_color(uint32_t rgba) {
    if (view_cur >= 0) {
        in_view = 1;
        for (unsigned y = 0; y < VIEW_H; y++) for (unsigned x = 0; x < VIEW_W; x++) put(x, y, rgba >> 24, (rgba >> 16) & 255, (rgba >> 8) & 255);
        in_view = 0;
    }
    for (unsigned y = 0; y < target_h; y++)
        for (unsigned x = 0; x < target_w; x++) put(x, y, rgba >> 24, (rgba >> 16) & 255, (rgba >> 8) & 255);
}
/* ---------- combinador y blender del RDP ---------- */
static void unpack(uint32_t c, float o[4]) {
    o[0] = (c >> 24) / 255.0f; o[1] = ((c >> 16) & 255) / 255.0f; o[2] = ((c >> 8) & 255) / 255.0f; o[3] = (c & 255) / 255.0f;
}
static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static void mem_pixel(int x, int y, float o[4]) {
    o[3] = 1;
    if (in_view) {
        const uint8_t *m = views[view_cur].rgb + 3u * ((unsigned)y * VIEW_W + (unsigned)x);
        o[0] = m[0] / 255.0f; o[1] = m[1] / 255.0f; o[2] = m[2] / 255.0f;
        return;
    }
    if (target_size == 3) {
        uint32_t p = target + 4u * (y * target_w + x);
        if (p + 4 <= 0x800000u) { unpack(*(uint32_t *)(guest + p), o); o[3] = 1; }
        return;
    }
    uint32_t p = target + 2u * (y * target_w + x);
    if (p + 2 > 0x800000u) { o[0] = o[1] = o[2] = 0; return; }
    uint16_t c = *(uint16_t *)(guest + (p ^ 2u));
    o[0] = (c >> 11) / 31.0f; o[1] = ((c >> 6) & 31) / 31.0f; o[2] = ((c >> 1) & 31) / 31.0f;
}
typedef struct { float comb[4], tex0[4], tex1[4], prim[4], shade[4], env[4], noise, prim_lod; } CombIn;
/* Entradas del combinador de color (gbi.h G_CCMUX_*) por posición A, B, C, D. */
static float color_in(const CombIn *in, unsigned slot, unsigned sel, unsigned ch) {
    switch (sel) {
    case 0: return in->comb[ch];
    case 1: return in->tex0[ch];
    case 2: return in->tex1[ch];
    case 3: return in->prim[ch];
    case 4: return in->shade[ch];
    case 5: return in->env[ch];
    }
    if (slot == 0) return sel == 6 ? 1.0f : sel == 7 ? in->noise : 0.0f;
    if (slot == 1) return 0.0f;                         /* KEYCENTER, K4 */
    if (slot == 3) return sel == 6 ? 1.0f : 0.0f;
    switch (sel) {                                      /* C */
    case 7: return in->comb[3];
    case 8: return in->tex0[3];
    case 9: return in->tex1[3];
    case 10: return in->prim[3];
    case 11: return in->shade[3];
    case 12: return in->env[3];
    case 14: return in->prim_lod;
    default: return 0.0f;                               /* KEYSCALE, LOD_FRACTION, K5 */
    }
}
/* Entradas del combinador de alfa (G_ACMUX_*); C usa LOD en 0 y PRIM_LOD en 6. */
static float alpha_in(const CombIn *in, bool c, unsigned sel) {
    switch (sel) {
    case 0: return c ? 0.0f : in->comb[3];
    case 1: return in->tex0[3];
    case 2: return in->tex1[3];
    case 3: return in->prim[3];
    case 4: return in->shade[3];
    case 5: return in->env[3];
    case 6: return c ? in->prim_lod : 1.0f;
    default: return 0.0f;
    }
}
static void combine_cycle(CombIn *in, uint32_t h, uint32_t l, unsigned cycle) {
    unsigned a, b, c, dd, aa, ab, ac, ad;
    if (!cycle) { a = h >> 20 & 15; c = h >> 15 & 31; aa = h >> 12 & 7; ac = h >> 9 & 7;
                  b = l >> 28 & 15; dd = l >> 15 & 7; ab = l >> 12 & 7; ad = l >> 9 & 7; }
    else        { a = h >> 5 & 15; c = h & 31; aa = l >> 21 & 7; ac = l >> 18 & 7;
                  b = l >> 24 & 15; dd = l >> 6 & 7; ab = l >> 3 & 7; ad = l & 7; }
    float o[4];
    for (unsigned ch = 0; ch < 3; ch++)
        o[ch] = (color_in(in, 0, a, ch) - color_in(in, 1, b, ch)) * color_in(in, 2, c, ch) + color_in(in, 3, dd, ch);
    o[3] = (alpha_in(in, false, aa) - alpha_in(in, false, ab)) * alpha_in(in, true, ac) + alpha_in(in, false, ad);
    for (unsigned ch = 0; ch < 4; ch++) in->comb[ch] = clamp01(o[ch]);
}
/* Blender: (P*A + M*B) / (A+B). P/M: IN, MEM, BLEND, FOG; A: IN_A, FOG_A, SHADE_A, 0; B: 1-A, MEM_A, 1, 0. */
static void blend_cycle(const PsrDrawState *d, const float shade[4], const float mem[4], float io[4], unsigned cycle, bool force) {
    uint32_t ol = d->other_l;
    unsigned p = ol >> (30 - 2 * cycle) & 3, a = ol >> (26 - 2 * cycle) & 3, m = ol >> (22 - 2 * cycle) & 3, b = ol >> (18 - 2 * cycle) & 3;
    float blend[4], fog[4], pc[3], mc[3];
    unpack(d->blend, blend); unpack(d->fog, fog);
    const float *src[4] = {io, mem, blend, fog};
    for (unsigned ch = 0; ch < 3; ch++) { pc[ch] = src[p][ch]; mc[ch] = src[m][ch]; }
    if (!force) { for (unsigned ch = 0; ch < 3; ch++) io[ch] = pc[ch]; return; }
    float fa = a == 0 ? io[3] : a == 1 ? fog[3] : a == 2 ? shade[3] : 0.0f;
    float fb = b == 0 ? 1.0f - fa : b == 1 ? mem[3] : b == 2 ? 1.0f : 0.0f;
    float sum = fa + fb;
    if (sum <= 0) sum = 1;
    for (unsigned ch = 0; ch < 3; ch++) io[ch] = clamp01((pc[ch] * fa + mc[ch] * fb) / sum);
}
/* El RDP recorta la coordenada a la tesela si el eje tiene clamp (o máscara 0)
 * antes de aplicar la máscara; psr_texture_pixel solo envuelve. */
static unsigned rdp_coord(const PsrTile *t, float c, bool s_axis) {
    int v = (int)floorf(c);
    unsigned w, h; psr_texture_extent(t, &w, &h);
    unsigned mode = s_axis ? t->cms : t->cmt, mask = s_axis ? t->masks : t->maskt, n = s_axis ? w : h;
    if ((mode & 2) || !mask) v = v < 0 ? 0 : v >= (int)n ? (int)n - 1 : v;
    return (unsigned)v;
}
static uint32_t rdp_texel(const PsrDrawState *d, unsigned tile, float u, float t) {
#ifdef PS2_NATIVE_BATTLE
    if(ps2_native_texture_selection.model) {
        const NativeMesh *mesh=ps2_native_texture_selection.model->mesh;
        if(ps2_native_texture_selection.texture>=mesh->header->textures)return 0;
        const NativeTexture *n=&mesh->textures[ps2_native_texture_selection.texture];
        unsigned x=(unsigned)fmaxf(0,fminf(n->width-1,floorf(u))),y=(unsigned)fmaxf(0,fminf(n->height-1,floorf(t)));
        const uint8_t *p=mesh->pixels+n->offset+4*(y*n->width+x);
        return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
    }
#endif
    const PsrTile *tl = &d->tiles[tile & 7];
    return psr_texture_pixel(d, tile, rdp_coord(tl, u, true), rdp_coord(tl, t, false));
}
/* La vista 3DS: el texel como lo filtra la PICA (samp_mode, samp_bias). */
static uint32_t view_texel(const PsrDrawState *d, unsigned tile, float u, float t) {
    if (samp_glyph && tile == (d->tile & 7u)) {
        int x = (int)floorf(u), y = (int)floorf(t);
        x = x < 0 ? 0 : x >= (int)samp_gw ? (int)samp_gw - 1 : x; y = y < 0 ? 0 : y >= (int)samp_gh ? (int)samp_gh - 1 : y;
        const unsigned v = samp_glyph[y * samp_gw + x];
        return ((v >> 4) * 17u) * 0x01010100u + (v & 15u) * 17u;
    }
    return rdp_texel(d, tile, u, t);
}
#define rdp_texel view_texel
static void sample_texel(const PsrDrawState *d, unsigned tile, float u, float t, float o[4]) {
    if (samp_mode == SAMP_RDP) { unpack(rdp_texel(d, tile, u, t), o); return; }
    float cu = u + samp_bias, cv = t + samp_bias;
    if (samp_mode == SAMP_NEAREST) { unpack(rdp_texel(d, tile, floorf(cu), floorf(cv)), o); return; }
    const float k = samp_mode == SAMP_PRESCALE ? 2.0f : 1.0f;
    const float x = cu * k - 0.5f, y = cv * k - 0.5f, ix = floorf(x), iy = floorf(y), fx = x - ix, fy = y - iy;
    float c[4][4];
    for (unsigned j = 0; j < 4; j++) {
        float tx = ix + (float)(j & 1), ty = iy + (float)(j >> 1);
        if (k == 2.0f) { tx = floorf(tx * 0.5f); ty = floorf(ty * 0.5f); }
        unpack(rdp_texel(d, tile, tx, ty), c[j]);
    }
    for (unsigned ch = 0; ch < 4; ch++)
        o[ch] = (c[0][ch] * (1 - fx) + c[1][ch] * fx) * (1 - fy) + (c[2][ch] * (1 - fx) + c[3][ch] * fx) * fy;
}
static bool shade_pixel(const PsrDrawState *d, const float shade[4], float u, float t, int x, int y, float out[4]) {
    unsigned cycle = d->other_h >> 20 & 3;
    if (cycle == 3) { for (unsigned i = 0; i < 4; i++) out[i] = shade[i]; return true; }   /* relleno */
    CombIn in = {0};
    if (d->texture) {
        sample_texel(d, d->tile, u, t, in.tex0);
        /* TEXEL1 con su propio desplazamiento y origen, como psr_gpu.c (u1_scale,
         * u1_offset): el suelo de la Copa Primaria repite las baldosas x4. */
        static const float sh[16] = {1.0f, 0.5f, 0.25f, 0.125f, 0.0625f, 0.03125f, 0.015625f, 0.0078125f,
                                     0.00390625f, 0.001953125f, 0.0009765625f, 32.0f, 16.0f, 8.0f, 4.0f, 2.0f};
        const PsrTile *a = &d->tiles[d->tile & 7], *b = &d->tiles[(d->tile + 1) & 7];
        const float us = sh[b->shifts & 15] / sh[a->shifts & 15], vs = sh[b->shiftt & 15] / sh[a->shiftt & 15];
        sample_texel(d, (d->tile + 1) & 7, u * us + a->uls / 4.0f * us - b->uls / 4.0f,
                     t * vs + a->ult / 4.0f * vs - b->ult / 4.0f, in.tex1);
#undef rdp_texel
    }
    uint32_t ol = d->other_l;
    if (cycle == 2) {                                                                     /* copia */
        if ((ol & 3) && in.tex0[3] <= 0.0f) return false;
        for (unsigned i = 0; i < 4; i++) out[i] = in.tex0[i];
        return true;
    }
    unpack(d->primitive, in.prim); unpack(d->environment, in.env);
    memcpy(in.shade, shade, sizeof(in.shade));
    for (unsigned i = 0; i < 4; i++) in.shade[i] = clamp01(in.shade[i]);
    in.noise = (float)(rand() & 255) / 255.0f;
    in.prim_lod = d->prim_lod;
    combine_cycle(&in, d->combine_h, d->combine_l, 0);
    if (cycle == 1) combine_cycle(&in, d->combine_h, d->combine_l, 1);
    float alpha = in.comb[3];
    /* Comparación de alfa (umbral = alfa del color de mezcla) y cobertura por alfa. */
    if ((ol & 3) == 1 && alpha * 255.0f <= (float)(d->blend & 255)) return false;
    /* Solo CVG_X_ALPHA multiplica la cobertura por el alfa; ALPHA_CVG_SEL solo
     * lleva la cobertura al alfa del blender (los suelos de los estadios tienen
     * alfa 0 en el combinador y se dibujan). */
    if ((ol & 0x1000) && alpha <= 0.0f && !(ol & 0x4000)) return false;
    float mem[4];
    mem_pixel(x, y, mem);
    memcpy(out, in.comb, sizeof(in.comb));
    bool force = (ol & 0x4000) != 0;
    if (cycle == 1) {
        blend_cycle(d, in.shade, mem, out, 0, true);
        blend_cycle(d, in.shade, mem, out, 1, force);
    } else {
        blend_cycle(d, in.shade, mem, out, 0, force);
    }
    return true;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
/* PS2FULL_GFX_DUMP=n: estado de cada primitivo de la n-ésima tarea gráfica. */
static long dump_task = -1;
/* PS2FULL_TEX_DUMP=dir: cada textura distinta de la tarea volcada en dir/tex-n-WxH.ppm (alfa 0 en magenta). */
static void dump_texture(const PsrDrawState *d) {
    static uint64_t seen[256]; static unsigned nseen;
    const char *dir = getenv("PS2FULL_TEX_DUMP");
    if (!dir || !d->texture || nseen >= 256) return;
    unsigned w, h; psr_texture_extent(&d->tiles[d->tile & 7], &w, &h);
    if (w > 256 || h > 256) return;
    uint64_t hash = 0xcbf29ce484222325ull ^ (w << 16 | h);
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) hash = (hash ^ psr_texture_pixel(d, d->tile, x, y)) * 0x100000001b3ull;
    for (unsigned i = 0; i < nseen; i++) if (seen[i] == hash) return;
    seen[nseen] = hash;
    char name[512]; snprintf(name, sizeof name, "%s/tex-%03u-%ux%u.ppm", dir, nseen++, w, h);
    FILE *f = fopen(name, "wb"); if (!f) return;
    fprintf(f, "P6\n%u %u\n255\n", w, h);
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) {
        uint32_t p = psr_texture_pixel(d, d->tile, x, y);
        uint8_t rgb[3] = {(uint8_t)(p >> 24), (uint8_t)(p >> 16), (uint8_t)(p >> 8)};
        if (!(p & 255)) { rgb[0] = 255; rgb[1] = 0; rgb[2] = 255; }
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    fprintf(stderr, "[tex] %s\n", name);
}
/* La dirección de RDRAM de la que se cargó la TMEM del tile, o 0. */
static uint32_t tile_source(const PsrDrawState *d) {
    const unsigned dest = ((unsigned)d->tiles[d->tile & 7].tmem * 8u) & 4095u;
    for (unsigned i = 0; i < 8u; ++i) if (d->loads[i].bytes && d->loads[i].dest == dest) return d->loads[i].source;
    return 0;
}
static void dump_prim(const PsrDrawState *d, bool rect, const float *sx, const float *sy, const PsrVertex *v) {
    const PsrTile *t = &d->tiles[d->tile & 7];
    dump_texture(d);
    fprintf(stderr, "[prim] %s bbox %.0f,%.0f-%.0f,%.0f comb %08X %08X om %08X %08X prim %08X env %08X blend %08X fog %08X "
            "tex %d tile %u fmt %u siz %u %ux%u geo %08X ci %08X w %u | cms %u cmt %u mask %u,%u shift %u,%u ul %u,%u tmem %u line %u"
            " | uv %.1f,%.1f %.1f,%.1f %.1f,%.1f | x %.3f %.3f %.3f | src %08X\n", rect ? "rect" : "tri",
            fminf(sx[0], fminf(sx[1], sx[2])), fminf(sy[0], fminf(sy[1], sy[2])), fmaxf(sx[0], fmaxf(sx[1], sx[2])),
            fmaxf(sy[0], fmaxf(sy[1], sy[2])), d->combine_h, d->combine_l, d->other_h, d->other_l, d->primitive,
            d->environment, d->blend, d->fog, d->texture, d->tile, t->fmt, t->size, (t->lrs - t->uls) / 4 + 1, (t->lrt - t->ult) / 4 + 1,
            d->geometry, d->ci, d->width, t->cms, t->cmt, t->masks, t->maskt, t->shifts, t->shiftt, t->uls, t->ult, t->tmem, t->line,
            v[0].uv[0], v[0].uv[1], v[1].uv[0], v[1].uv[1], v[2].uv[0], v[2].uv[1], sx[0], sx[1], sx[2], tile_source(d));
    if (((d->other_h >> 20) & 3u) == 1u) {
        const PsrTile *u = &d->tiles[(d->tile + 1) & 7];
        fprintf(stderr, "[prim2] t1 fmt %u siz %u cms %u cmt %u mask %u,%u shift %u,%u ul %u,%u lr %u,%u tmem %u line %u | t0 lr %u,%u | prim_lod %.3f\n",
                u->fmt, u->size, u->cms, u->cmt, u->masks, u->maskt, u->shifts, u->shiftt, u->uls, u->ult, u->lrs, u->lrt, u->tmem, u->line,
                t->lrs, t->lrt, (double)d->prim_lod);
    }
}
static void raster(const PsrVertex *v, const PsrDrawState *d, bool rect, const float *sx, const float *sy, const float *sz, const float *iw, float det) {
    int x0 = clampi((int)floorf(fminf(sx[0], fminf(sx[1], sx[2]))), 0, target_w - 1), x1 = clampi((int)ceilf(fmaxf(sx[0], fmaxf(sx[1], sx[2]))), 0, target_w - 1);
    int y0 = clampi((int)floorf(fminf(sy[0], fminf(sy[1], sy[2]))), 0, target_h - 1), y1 = clampi((int)ceilf(fmaxf(sy[0], fmaxf(sy[1], sy[2]))), 0, target_h - 1);
    bool zb = !rect && (d->geometry & 1u), ztest = zb && (d->other_l & 0x10u), zupd = zb && (d->other_l & 0x20u);
    for (int py = y0; py <= y1; ++py)
        for (int px = x0; px <= x1; ++px) {
            float a = ((sy[1] - sy[2]) * (px + .5f - sx[2]) + (sx[2] - sx[1]) * (py + .5f - sy[2])) / det;
            float b = ((sy[2] - sy[0]) * (px + .5f - sx[2]) + (sx[0] - sx[2]) * (py + .5f - sy[2])) / det;
            float c = 1 - a - b;
            if (a < -1e-5f || b < -1e-5f || c < -1e-5f) continue;
            float z = a * sz[0] + b * sz[1] + c * sz[2];
            float *zp = &zbuf[py * MAX_W + px];
            if (ztest && z > *zp) continue;
            float q = a * iw[0] + b * iw[1] + c * iw[2]; if (fabsf(q) < 1e-12f) continue;
            float u = (a * v[0].uv[0] * iw[0] + b * v[1].uv[0] * iw[1] + c * v[2].uv[0] * iw[2]) / q;
            float t = (a * v[0].uv[1] * iw[0] + b * v[1].uv[1] * iw[1] + c * v[2].uv[1] * iw[2]) / q;
            float col[4];
            for (unsigned k = 0; k < 4; ++k) col[k] = (a * v[0].color[k] * iw[0] + b * v[1].color[k] * iw[1] + c * v[2].color[k] * iw[2]) / q;
            float out[4];
            if (!shade_pixel(d, col, u, t, px, py, out)) continue;
            put((unsigned)px, (unsigned)py, (unsigned)(out[0] * 255.0f + 0.5f), (unsigned)(out[1] * 255.0f + 0.5f),
                (unsigned)(out[2] * 255.0f + 0.5f));
            if (zupd) *zp = z;
        }
}
static void raster_view(const PsrVertex *v, const PsrDrawState *d, bool rect, const float *sx, const float *sy, const float *sz, const float *iw, float det, float kx, float ky, float ox, float oy) {
    int x0 = clampi((int)floorf(ox + kx * fminf(sx[0], fminf(sx[1], sx[2]))), 0, VIEW_W - 1), x1 = clampi((int)ceilf(ox + kx * fmaxf(sx[0], fmaxf(sx[1], sx[2]))), 0, VIEW_W - 1);
    int y0 = clampi((int)floorf(oy + ky * fminf(sy[0], fminf(sy[1], sy[2]))), 0, (int)views[view_cur].h - 1), y1 = clampi((int)ceilf(oy + ky * fmaxf(sy[0], fmaxf(sy[1], sy[2]))), 0, (int)views[view_cur].h - 1);
    bool zb = !rect && (d->geometry & 1u), ztest = zb && (d->other_l & 0x10u), zupd = zb && (d->other_l & 0x20u);
    for (int py = y0; py <= y1; ++py)
        for (int px = x0; px <= x1; ++px) {
            float a = ((sy[1] - sy[2]) * ((px + .5f - ox) / kx - sx[2]) + (sx[2] - sx[1]) * ((py + .5f - oy) / ky - sy[2])) / det;
            float b = ((sy[2] - sy[0]) * ((px + .5f - ox) / kx - sx[2]) + (sx[0] - sx[2]) * ((py + .5f - oy) / ky - sy[2])) / det;
            float c = 1 - a - b;
            if (a < -1e-5f || b < -1e-5f || c < -1e-5f) continue;
            float z = a * sz[0] + b * sz[1] + c * sz[2];
            float *zp = &views[view_cur].z[py * VIEW_W + px];
            if (ztest && z > *zp) continue;
            float q = a * iw[0] + b * iw[1] + c * iw[2]; if (fabsf(q) < 1e-12f) continue;
            float u = (a * v[0].uv[0] * iw[0] + b * v[1].uv[0] * iw[1] + c * v[2].uv[0] * iw[2]) / q;
            float t = (a * v[0].uv[1] * iw[0] + b * v[1].uv[1] * iw[1] + c * v[2].uv[1] * iw[2]) / q;
            float col[4];
            for (unsigned k = 0; k < 4; ++k) col[k] = (a * v[0].color[k] * iw[0] + b * v[1].color[k] * iw[1] + c * v[2].color[k] * iw[2]) / q;
            float out[4];
            if (!shade_pixel(d, col, u, t, px, py, out)) continue;
            put((unsigned)px, (unsigned)py, (unsigned)(out[0] * 255.0f + 0.5f), (unsigned)(out[1] * 255.0f + 0.5f),
                (unsigned)(out[2] * 255.0f + 0.5f));
            if (zupd) *zp = z;
        }
}
void psr_gpu_triangle(const PsrVertex v[3], const PsrDrawState *d, bool rect) {
    psr_gfx_tmem_sync();   /* este rasterizador lee TMEM en cada píxel: nada de cargas diferidas */
    if (rect) soft_stats.rects++; else soft_stats.triangles++;
    float sx[3], sy[3], sz[3], iw[3], hw = target_w * 0.5f, hh = target_h * 0.5f;
    for (unsigned i = 0; i < 3; ++i) {
        float w = v[i].p[3]; if (fabsf(w) < 1e-6f) w = 1.0f;
        iw[i] = 1.0f / w;
        sx[i] = (v[i].p[0] * iw[i] + 1.0f) * hw; sy[i] = (1.0f - v[i].p[1] * iw[i]) * hh; sz[i] = v[i].p[2] * iw[i];
    }
    if ((long)soft_stats.tasks == dump_task) dump_prim(d, rect, sx, sy, v);
    float det = (sy[1] - sy[2]) * (sx[0] - sx[2]) + (sx[2] - sx[1]) * (sy[0] - sy[2]);
    if (fabsf(det) < 1e-9f) return;
    raster(v, d, rect, sx, sy, sz, iw, det);
    if (view_cur < 0) return;
    /* La vista 3DS: el filtro que elegiría psr_gpu.c para este primitivo. */
    const bool flat = rect && v[0].uv[0] == v[1].uv[0] && v[0].uv[0] == v[2].uv[0] && v[0].uv[1] == v[1].uv[1] && v[0].uv[1] == v[2].uv[1];
    /* Las imágenes de 640 se pintan a 800x480 (ss_active): sin reducción, el filtro es el del RDP. */
    const bool filtered = ((d->other_h >> 12) & 3u) || ((d->other_h & 0xC0u) == 0x80u);
    samp_mode = filtered ? SAMP_LINEAR : SAMP_NEAREST;
    samp_bias = filtered ? (rect && !flat ? 0.5f + 1.0f / 32.0f : 0.5f) : 1.0f / 16.0f;
    if (d->texture && view_mode >= 2 && (((d->other_h >> 12) & 3u) || view_mode == 3) && psr_text_prescale(d, &d->tiles[d->tile & 7], rect)) {
        samp_mode = SAMP_PRESCALE; samp_bias = rect && !flat ? 0.5f + 1.0f / 32.0f : 0.5f;
    }
    /* psr_gpu.c (estirado), en la superficie de 800: X = x*802/ancho - 1;
     * en 640, Y = y - 1/16 (set_projection). */
    const float kx = 802.0f / (float)target_w, ky = 1.0f;
    const float ox = -1.0f, oy = target_w >= 640u ? -1.0f / 16.0f : 0.0f;
    samp_glyph = d->texture && view_mode >= 5 && rect && target_w >= 640u ? psr_font640_find(d, d->tile, &samp_gw, &samp_gh) : NULL;
    in_view = 1;
    raster_view(v, d, rect, sx, sy, sz, iw, det, kx, ky, ox, oy);
    in_view = 0; samp_mode = SAMP_RDP; samp_glyph = NULL;
}

bool gfx_soft_task(uint8_t *ram, uint32_t task_addr) {
    if (dump_task < 0 && getenv("PS2FULL_GFX_DUMP")) dump_task = strtol(getenv("PS2FULL_GFX_DUMP"), NULL, 0);
    else if (dump_task < 0) dump_task = -2;
    uint32_t task[16];
    for (unsigned i = 0; i < 16; i++) task[i] = *(uint32_t *)(ram + ((task_addr + 4 * i) & 0x7ffffcu));
    guest = ram;
    PsrGfxStats st = {0};
    bool ok = psr_gfx_execute(ram, task, &st);
    soft_stats.tasks++;
    soft_stats.commands += st.commands;
    soft_stats.unknown += st.unknown;
    if (!ok) soft_stats.failed++;
    return ok;
}
bool gfx_soft_jpeg(uint8_t *ram, uint32_t task_addr) {
    uint32_t task[16];
    for (unsigned i = 0; i < 16; i++) task[i] = *(uint32_t *)(ram + ((task_addr + 4 * i) & 0x7ffffcu));
    bool ok = psr_jpeg_task(ram, task);
    if (ok) soft_stats.jpeg++; else soft_stats.failed++;
    return ok;
}
const GfxSoftStats *gfx_soft_stats(void) { return &soft_stats; }
