/* Recoloreo de texturas del juego (func_80037A08 y las que llama), en C.
 *
 * Al preparar cada minijuego el juego tiñe las texturas de los Pokémon de
 * cada jugador píxel a píxel: RGBA5551 -> HSL en coma flotante, giro de tono,
 * saturación y luminosidad (una tabla del juego), -> RGBA5551. Recompilado
 * eran el 55-70 % del hilo del juego en los fundidos a negro al entrar y salir
 * de los minijuegos: el bucle iba más lento que el tiempo real y el audio se
 * cortaba. Mismo orden de operaciones y misma precisión (simple o doble) que
 * el MIPS original; tests/recolor_host.c lo compara con el código recompilado
 * en todos los píxeles. */
#include <string.h>
#include "recomp.h"

static float word_float(uint32_t w) { float f; memcpy(&f, &w, 4); return f; }

/* func_800372D0: RGB (0..1) -> H (grados), S, L (-1..1). */
static void rgb_to_hsl(float r, float g, float b, float out[3]) {
    float mx, mn;
    char which;
    if (g <= r) { mx = r; which = 'R'; } else { mx = g; which = 'G'; }
    if (mx < b) { mx = b; which = 'B'; }
    mn = r <= g ? r : g;
    if (b < mn) mn = b;
    const float sum = mx + mn;
    out[2] = sum - 1.0f;
    if (mx == mn) { out[1] = 0.0f; out[0] = 0.0f; return; }
    const float d = mx - mn;
    if (out[2] <= 0.0f) out[1] = d / sum;
    else out[1] = (float)((double)d / (2.0 - (double)sum));
    float h;
    if (which == 'R') h = (g - b) / d;
    else if (which == 'G') h = (float)((double)((b - r) / d) + 2.0);
    else h = (float)((double)((r - g) / d) + 4.0);
    h = h * 60.0f;
    if (h < 0.0f) h = h + 360.0f;
    out[0] = h;
}

/* func_80037550: one channel of HSL -> RGB. */
static float hue_channel(float h, float m1, float m2) {
    if (h < 0.0f) h = h + 360.0f;
    else if (360.0f <= h) { h = h - 360.0f; while (360.0f <= h) h = h - 360.0f; }
    if (h < 60.0f) return (m2 - m1) * h / 60.0f + m1;
    if (60.0f <= h && h < 180.0f) return m2;
    if (180.0f <= h && h < 240.0f)
        return (float)((double)m1 + (double)(m2 - m1) * (240.0 - (double)h) / 60.0);
    return m1;
}

/* func_80037690: HSL (clamped in place) -> RGB. */
static void hsl_to_rgb(float hsl[3], float *r, float *g, float *b) {
    if (hsl[2] < -1.0f) hsl[2] = -1.0f;
    else if (1.0f < hsl[2]) hsl[2] = 1.0f;
    if (hsl[1] < 0.0f) hsl[1] = 0.0f;
    else if (1.0f < hsl[1]) hsl[1] = 1.0f;
    if (hsl[0] < 0.0f) hsl[0] = hsl[0] + 360.0f;
    else if (360.0f <= hsl[0]) { do hsl[0] = hsl[0] - 360.0f; while (360.0f <= hsl[0]); }
    const float l = hsl[2], s = hsl[1], h = hsl[0];
    const float l1 = l + 1.0f;
    float m1, m2;
    if (l <= 0.0f) {
        m1 = l1 * 0.5f * (1.0f - s);
        m2 = l1 - m1;
    } else {
        m2 = (float)((double)l1 * 0.5 * (double)(1.0f - s) + (double)s);
        m1 = l1 - m2;
    }
    *r = hue_channel(h + 120.0f, m1, m2);
    *g = hue_channel(h, m1, m2);
    *b = hue_channel(h - 120.0f, m1, m2);
}

static uint32_t channel5(float v) {
    int32_t c = (int32_t)(v * 31.0f + 0.5f);
    return (uint32_t)(c < 32 ? c : 31);
}

/* func_80037A08(pixel, adjust): adjust = hue << 16 | saturation << 8 | lightness. */
static uint32_t recolor_pixel(uint8_t *rdram, uint32_t pixel, uint32_t adjust) {
    pixel &= 0xFFFFu;
    if (!(pixel & 1u)) return pixel;
    float hsl[3];
    rgb_to_hsl((float)(int32_t)((pixel & 0xF800u) >> 11) / 31.0f, (float)(int32_t)((pixel & 0x7C0u) >> 6) / 31.0f,
               (float)(int32_t)((pixel & 0x3Eu) >> 1) / 31.0f, hsl);
    const int32_t hue = (int16_t)(adjust >> 16), sat = (int8_t)(adjust >> 8), light = (int8_t)adjust;
    if (hue) hsl[0] = hsl[0] + (float)hue * 0.015625f;
    if (sat) {
        if (sat > 0) hsl[1] = hsl[1] + (1.0f - hsl[1]) * (float)sat * 0.125f;
        else hsl[1] = hsl[1] + hsl[1] * (float)sat * 0.125f;
    }
    if (light) {
        const int32_t level = (int32_t)((hsl[2] + 1.0f) * 0.5f * 255.0f);
        const int32_t row = light > 0 ? light + 7 : light + 8;
        const uint32_t entry = MEM_HU((int32_t)(0x5120 + row * 512 + level * 2), 0x80090000u);
        const float v = (float)(int32_t)entry / word_float((uint32_t)MEM_W(0x42B0, 0x800A0000u));
        hsl[2] = v + v - 1.0f;
    }
    float r, g, b;
    hsl_to_rgb(hsl, &r, &g, &b);
    return (channel5(r) << 11 | channel5(g) << 6 | channel5(b) << 1 | 1u) & 0xFFFFu;
}

uint32_t ps2_recolor_pixel(uint8_t *rdram, uint32_t pixel, uint32_t adjust) { return recolor_pixel(rdram, pixel, adjust); }

/* Las texturas de un Pokémon repiten pocos colores y cada uno se tiñe con el
 * mismo ajuste: los resultados se guardan en una caché directa. Con
 * luminosidad, el resultado depende además de una entrada de la tabla del
 * juego y de su divisor; se guardan y se comprueban en cada acierto (el nivel
 * sale de las mismas operaciones que rgb_to_hsl), así que es exacto aunque la
 * tabla cambie. Al entrar en los minijuegos el recoloreo era el ~14 % del hilo
 * del juego en los fundidos. */
typedef struct { uint32_t adjust, divisor; uint16_t pixel, result, entry, valid; } RecolorSlot;
static RecolorSlot recolor_cache[4096];
static int light_inputs(uint8_t *rdram, uint32_t pixel, int32_t light, uint16_t *entry, uint32_t *divisor) {
    const float r = (float)(int32_t)((pixel & 0xF800u) >> 11) / 31.0f, g = (float)(int32_t)((pixel & 0x7C0u) >> 6) / 31.0f,
                b = (float)(int32_t)((pixel & 0x3Eu) >> 1) / 31.0f;
    float mx = g <= r ? r : g, mn;
    if (mx < b) mx = b;
    mn = r <= g ? r : g;
    if (b < mn) mn = b;
    const float l = (mx + mn) - 1.0f;
    const int32_t level = (int32_t)((l + 1.0f) * 0.5f * 255.0f);
    const int32_t row = light > 0 ? light + 7 : light + 8;
    *entry = (uint16_t)MEM_HU((int32_t)(0x5120 + row * 512 + level * 2), 0x80090000u);
    *divisor = (uint32_t)MEM_W(0x42B0, 0x800A0000u);
    return 1;
}
static uint32_t recolor_cached(uint8_t *rdram, uint32_t pixel, uint32_t adjust) {
    pixel &= 0xFFFFu;
    if (!(pixel & 1u)) return pixel;
    RecolorSlot *s = &recolor_cache[(pixel * 0x9E3779B1u ^ adjust * 0x85EBCA77u) >> 20];
    const int32_t light = (int8_t)adjust;
    uint16_t entry = 0; uint32_t divisor = 0;
    if (light) light_inputs(rdram, pixel, light, &entry, &divisor);
    if (s->valid && s->pixel == pixel && s->adjust == adjust && s->entry == entry && s->divisor == divisor) return s->result;
    const uint32_t result = recolor_pixel(rdram, pixel, adjust);
    s->valid = 1; s->pixel = (uint16_t)pixel; s->adjust = adjust; s->entry = entry; s->divisor = divisor; s->result = (uint16_t)result;
    return result;
}
uint32_t ps2_recolor_pixel_cached(uint8_t *rdram, uint32_t pixel, uint32_t adjust) { return recolor_cached(rdram, pixel, adjust); }

#ifndef PS2_RECOLOR_TEST
RECOMP_FUNC void func_80037A08(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x80037A08u);
    const uint32_t result = recolor_cached(rdram, (uint32_t)ctx->r4, (uint32_t)ctx->r5);
    ctx->r2 = result;
    ctx->r4 = result;
}
#endif
