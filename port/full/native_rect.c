/* Rectángulos texturizados del juego (func_80044170) y el efecto de combate
 * que los dibuja en bucle (func_82603D30, del overlay de combate), en C.
 *
 * func_80044170(x, y, ancho, alto, s, t, dsdx, dtdy, modo) recorta el
 * rectángulo al área de recorte del juego (func_80006D70 y func_80006DE0) y
 * escribe TEXRECT (E4, E1, F1) en la lista de dibujo. La usan los menús, los
 * textos y los efectos: recompilada, cada llamada pasaba por tres funciones
 * con su maquinaria de llamadas. func_82603D30 recorre una estela de puntos
 * (alfa y tamaño decrecientes) y dibuja cada uno con SETENVCOLOR,
 * SETPRIMCOLOR y un rectángulo.
 *
 * Mismas operaciones en el mismo orden (coma flotante simple, truncado como
 * trunc.w.s, desbordamientos de 16 bits) y las mismas escrituras en memoria,
 * incluidas las ranuras de argumentos de la pila del llamador. Al volver deja
 * v0 y v1 como el original. tests/rect_host.c lo compara con el código
 * recompilado. */
#include <string.h>
#include "recomp.h"

#define GFX_HEAD 0x800D1C70u   /* puntero a la lista de dibujo en curso */
#define CLIP_RECT 0x800D1C90u  /* izquierda, derecha, abajo, arriba */
#define CLIP_ON 0x80088B00u

typedef struct { int32_t v0, v1; } RectResult;
static float word_float(int32_t w) { float f; memcpy(&f, &w, 4); return f; }

/* func_80044170 sin la pila: a0..a3 y los cinco argumentos de la pila. */
static RectResult texrect(uint8_t *rdram, int32_t a0, int32_t a1, int32_t a2, int32_t a3,
                          int32_t arg5, int32_t arg6, int32_t arg7, int32_t arg8, int32_t arg9,
                          int32_t *s_out, int32_t *t_out) {
    const int16_t x0 = (int16_t)a0, y0 = (int16_t)a1;
    const int16_t x1 = (int16_t)(x0 + (int16_t)a2 - 1);
    const int16_t y1 = (int16_t)(y0 + (int16_t)a3 - 1);
    /* func_80006D70: r = {xmin, xmax, ymax, ymin}. */
    int16_t r0, r1, r2, r3;
    if (x1 < x0) { r0 = x1; r1 = x0; } else { r0 = x0; r1 = x1; }
    if (y1 < y0) { r3 = y1; r2 = y0; } else { r2 = y1; r3 = y0; }
    /* func_80006DE0: sin recorte activo no se dibuja nada. */
    if (!MEM_W(0, CLIP_ON)) return (RectResult){0, 0};
    const int16_t c0 = MEM_H(0, CLIP_RECT), c1 = MEM_H(2, CLIP_RECT);
    const int16_t c2 = MEM_H(4, CLIP_RECT), c3 = MEM_H(6, CLIP_RECT);
    if (r0 < c0) r0 = c0;
    if (c1 < r1) r1 = c1;
    if (r3 < c3) r3 = c3;
    if (c2 < r2) r2 = c2;
    if (r1 < r0 || r2 < r3) return (RectResult){0, 0};
    int16_t dsdx = (int16_t)arg7;
    const int16_t dtdy = (int16_t)arg8;
    int16_t s = (int16_t)arg5, t = (int16_t)arg6;
    if (dsdx) { s = (int16_t)(s + ((int32_t)((uint32_t)(r0 - x0) * (uint32_t)dsdx) >> 5)); *s_out = (uint16_t)s; }
    if (dtdy) { t = (int16_t)(t + ((int32_t)((uint32_t)(r3 - y0) * (uint32_t)dtdy) >> 5)); *t_out = (uint16_t)t; }
    if ((uint32_t)arg9 == 0x00200000u) dsdx = (int16_t)(dsdx << 2);   /* copia: 4 texeles por paso */
    else { r1 = (int16_t)(r1 + 1); r2 = (int16_t)(r2 + 1); }
    uint32_t p = (uint32_t)MEM_W(0, GFX_HEAD);
    MEM_W(0, GFX_HEAD) = (int32_t)(p + 8);
    MEM_W(0, p) = (int32_t)(0xE4000000u | ((uint32_t)(r1 * 4) & 0xFFFu) << 12 | ((uint32_t)(r2 * 4) & 0xFFFu));
    MEM_W(4, p) = (int32_t)(((uint32_t)(r0 * 4) & 0xFFFu) << 12 | ((uint32_t)(r3 * 4) & 0xFFFu));
    p = (uint32_t)MEM_W(0, GFX_HEAD);
    MEM_W(0, GFX_HEAD) = (int32_t)(p + 8);
    MEM_W(0, p) = (int32_t)0xE1000000u;
    MEM_W(4, p) = (int32_t)((uint32_t)(uint16_t)s << 16 | (uint16_t)t);
    p = (uint32_t)MEM_W(0, GFX_HEAD);
    MEM_W(0, GFX_HEAD) = (int32_t)(p + 8);
    MEM_W(4, p) = (int32_t)((uint32_t)(uint16_t)dsdx << 16 | (uint16_t)dtdy);
    MEM_W(0, p) = (int32_t)0xF1000000u;
    return (RectResult){(int32_t)p, (int32_t)GFX_HEAD};
}

/* round() del juego: suma ±0.5 según el signo y trunca. */
static inline int32_t round_half(float x) { return (int32_t)((0.0f < x ? 0.5f : -0.5f) + x); }

/* func_82603D30(estela, ancho, alto). */
static int32_t trail(uint8_t *rdram, uint32_t s3, int32_t a1, int32_t a2) {
    const int16_t last = MEM_H(0, s3);
    int32_t v1 = MEM_H(4, s3);
    int32_t v0 = (int32_t)last - v1 + 1;
    if (last == -1) return v0;
    if (v0 < 0) v0 += 0x100;
    if (v1 <= 0) return v0;
    int32_t s1 = 0, s2 = v0;
    do {
        const int32_t head = MEM_H(0, s3);
        int32_t a0 = s2 & 0xFF;
        if (s2 < 0 && a0 != 0) a0 -= 0x100;
        int32_t age = head - a0 + 1;
        if (age <= 0) age += 0x100;
        const float count = (float)v1, f2 = (float)age;
        const float f12 = f2 * 255.0f / count;
        const float f8 = f2 * 0.5f / count;
        const int32_t alpha = 0xFF - round_half(f12);
        const float f14 = 1.0f - f8;
        if (alpha > 0) {
            const float w = (float)a1, h = (float)a2;
            const int32_t t3 = round_half(w * f14), t1 = round_half(h * f14);
            const uint32_t at = s3 + (uint32_t)(a0 * 8) + 0x14u;
            const int32_t cx = round_half(word_float(MEM_W(0, at))), cy = round_half(word_float(MEM_W(4, at)));
            const int32_t x = cx - t3 / 2, y = cy - t1 / 2;
            const int32_t dsdx = round_half(1024.0f / ((float)t3 / w));
            const int32_t dtdy = round_half(1024.0f / ((float)t1 / h));
            uint32_t p = (uint32_t)MEM_W(0, GFX_HEAD);
            MEM_W(0, GFX_HEAD) = (int32_t)(p + 8);
            MEM_W(4, p) = (int32_t)(0xFFFFFF00u | (uint32_t)(alpha & 0xFF));
            MEM_W(0, p) = (int32_t)0xFB000000u;
            p = (uint32_t)MEM_W(0, GFX_HEAD);
            MEM_W(0, GFX_HEAD) = (int32_t)(p + 8);
            MEM_W(4, p) = 0xFFFF;
            MEM_W(0, p) = (int32_t)0xFA000000u;
            int32_t unused_s, unused_t;
            v0 = texrect(rdram, (int16_t)x, (int16_t)y, (int16_t)t3, (int16_t)t1, 0, 0, dsdx, dtdy, 0,
                         &unused_s, &unused_t).v0;
            v1 = MEM_H(4, s3);
        }
        ++s1; ++s2;
    } while (s1 < v1);
    return v0;
}

#ifndef PS2_RECT_TEST
RECOMP_FUNC void func_80044170(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x80044170u);
    const uint32_t sp = (uint32_t)ctx->r29;
    const int32_t a0 = (int32_t)ctx->r4, a1 = (int32_t)ctx->r5, a2 = (int32_t)ctx->r6, a3 = (int32_t)ctx->r7;
    /* El original guarda a0..a3 en las ranuras del llamador. */
    MEM_W(0x0, sp) = a0; MEM_W(0x4, sp) = a1; MEM_W(0x8, sp) = a2; MEM_W(0xC, sp) = a3;
    int32_t s = -1, t = -1;   /* -1: sin ajustar (los ajustados caben en 16 bits) */
    const RectResult r = texrect(rdram, a0, a1, a2, a3, MEM_W(0x10, sp), MEM_W(0x14, sp), MEM_W(0x18, sp),
                                 MEM_W(0x1C, sp), MEM_W(0x20, sp), &s, &t);
    /* Y reescribe s y t ajustados al recorte en las del quinto y sexto. */
    if (s != -1) MEM_H(0x12, sp) = (int16_t)s;
    if (t != -1) MEM_H(0x16, sp) = (int16_t)t;
    ctx->r2 = r.v0;
    ctx->r3 = r.v1;
}

RECOMP_FUNC void func_82603D30(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x82603D30u);
    const uint32_t sp = (uint32_t)ctx->r29;
    const int32_t a1 = (int32_t)ctx->r5, a2 = (int32_t)ctx->r6;
    MEM_W(0x4, sp) = a1; MEM_W(0x8, sp) = a2;
    ctx->r2 = trail(rdram, (uint32_t)ctx->r4, a1, a2);
}
#endif
