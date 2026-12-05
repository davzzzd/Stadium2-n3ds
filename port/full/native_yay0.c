/* Descompresor Yay0 del juego (func_8000B5E0), en C.
 *
 * Las cargas de pantalla (minijuegos, menús) descomprimen sus gráficos con
 * él: recompilado, cada byte pasaba por las escrituras de registros de
 * recomp_context y los puntos de control de bucle, y en una ventana lenta de
 * carga era el 11 % del hilo del juego. Es ensamblador escrito a mano (bnel,
 * beql, add): mismas operaciones en el mismo orden, y al volver deja los
 * registros que tocaba con los valores del original. tests/yay0_host.c lo
 * compara con el código recompilado, memoria y registros.
 *
 * Formato: cabecera "Yay0", tamaño descomprimido (+4), desplazamiento de la
 * tabla de enlaces (+8) y de los bytes (+0xC), y desde +0x10 palabras de
 * máscara de 32 bits leídas desde el bit alto. Bit 1: un byte literal. Bit 0:
 * un enlace de 16 bits, 4 de longitud (0: un byte más + 0x12; si no, + 2) y
 * 12 de distancia (copia desde destino - distancia - 1, byte a byte). */
#include <stdbool.h>
#include "recomp.h"
#include "ps2full.h"
#include "audio_hle.h"

static inline int8_t yay0_lb(uint8_t *rdram, uint32_t a) { return MEM_B(0, a); }
/* Todo en RDRAM (siempre, en la práctica): bytes por índice directo, sin la
 * comprobación de E/S de MEM_B en cada uno. Las lecturas de los flujos de
 * entrada se pliegan a los 8 MiB; el destino se comprueba entero antes. */
#define YB(a) rdram[((a) & 0x7fffffu) ^ 3u]
static bool yay0_fast(uint8_t *rdram, recomp_context *ctx) {
    uint32_t a0 = (uint32_t)ctx->r4, a1 = (uint32_t)ctx->r5;
    if ((a0 & 0x1fffffffu) >= PS2_RDRAM_BYTES - 0x10u || (a0 & 3u)) return false;
    const uint32_t size = (uint32_t)MEM_W(0x4, a0);
    if ((a1 & 0x1fffffffu) >= PS2_RDRAM_BYTES || size == 0 || size > PS2_RDRAM_BYTES - (a1 & 0x1fffffffu)) return false;
    uint32_t a3 = (uint32_t)MEM_W(0x8, a0) + a0, t9 = (uint32_t)MEM_W(0xC, a0) + a0;
    const uint32_t t8 = size + a1;
    uint32_t a2 = 0, t1 = (uint32_t)ctx->r9, t2 = (uint32_t)ctx->r10, t3 = (uint32_t)ctx->r11;
    int32_t t0 = (int32_t)ctx->r8;
    a0 += 0x10;
    for (;;) {
        if (a2 != 0) t1 = t0 < 0;
        else {
            t0 = (int32_t)((uint32_t)YB(a0) << 24 | (uint32_t)YB(a0 + 1) << 16 | (uint32_t)YB(a0 + 2) << 8 | YB(a0 + 3));
            a2 = 0x20; a0 += 4; t1 = t0 < 0;
        }
        if (t1 != 0) {
            t2 = (uint32_t)(int32_t)(int8_t)YB(t9);
            t9 += 1;
            YB(a1) = (uint8_t)t2; a1 += 1;
        } else {
            t2 = (uint32_t)YB(a3) << 8 | YB(a3 + 1);
            a3 += 2;
            t3 = t2 >> 12; t2 &= 0xFFFu;
            t1 = a1 - t2;
            if (t3 == 0) { t3 = YB(t9); t9 += 1; t3 += 0x12; }
            else t3 += 2;
            do {
                t2 = (uint32_t)(int32_t)(int8_t)YB(t1 - 1);
                t3 -= 1; t1 += 1;
                YB(a1) = (uint8_t)t2; a1 += 1;
            } while (t3 != 0);
        }
        t0 = (int32_t)((uint32_t)t0 << 1);
        a2 -= 1;
        if (a1 == t8) break;
    }
    ctx->r4 = (gpr)(int32_t)a0; ctx->r5 = (gpr)(int32_t)a1; ctx->r6 = (gpr)(int32_t)a2; ctx->r7 = (gpr)(int32_t)a3;
    ctx->r8 = (gpr)t0; ctx->r9 = (gpr)(int32_t)t1; ctx->r10 = (gpr)(int32_t)t2; ctx->r11 = (gpr)(int32_t)t3;
    ctx->r24 = (gpr)(int32_t)t8; ctx->r25 = (gpr)(int32_t)t9;
    return true;
}
#undef YB

RECOMP_FUNC void func_8000B5E0(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x8000B5E0u);
    {   /* psr_gfx_on_garbage: quién pisó una lista de dibujo. */
        const uint32_t src = (uint32_t)ctx->r4;
        if ((src & 0x1fffffffu) < PS2_RDRAM_BYTES - 8u) {
            const uint32_t size = (uint32_t)MEM_W(0x4, src);
            if (ps2full_before_write && size) ps2full_before_write((uint32_t)ctx->r5, size, PS2_WRITE_YAY0);
            audio_hle_before_write((uint32_t)ctx->r5, size);
            ps2full_note_write((uint32_t)ctx->r5, size, PS2_WRITE_YAY0, src & 0x1fffffffu);
        }
    }
    if (yay0_fast(rdram, ctx)) return;
    uint32_t a0 = (uint32_t)ctx->r4, a1 = (uint32_t)ctx->r5;
    uint32_t a3 = (uint32_t)MEM_W(0x8, a0) + a0;     /* enlaces */
    uint32_t t9 = (uint32_t)MEM_W(0xC, a0) + a0;     /* bytes */
    const uint32_t t8 = (uint32_t)MEM_W(0x4, a0) + a1; /* fin del destino */
    uint32_t a2 = 0, t1 = (uint32_t)ctx->r9, t2 = (uint32_t)ctx->r10, t3 = (uint32_t)ctx->r11;
    int32_t t0 = (int32_t)ctx->r8;
    a0 += 0x10;
    for (;;) {
        if (a2 != 0) t1 = t0 < 0;
        else { t0 = MEM_W(0, a0); a2 = 0x20; a0 += 4; t1 = t0 < 0; }
        if (t1 != 0) {
            t2 = (uint32_t)(int32_t)yay0_lb(rdram, t9);
            t9 += 1; a1 += 1;
            MEM_B(-1, a1) = (int8_t)t2;
        } else {
            t2 = MEM_HU(0, a3);
            a3 += 2;
            t3 = t2 >> 12; t2 &= 0xFFFu;
            t1 = a1 - t2;
            if (t3 == 0) { t3 = MEM_BU(0, t9); t9 += 1; t3 += 0x12; }
            else t3 += 2;
            do {
                t2 = (uint32_t)(int32_t)yay0_lb(rdram, t1 - 1);
                t3 -= 1; t1 += 1; a1 += 1;
                MEM_B(-1, a1) = (int8_t)t2;
            } while (t3 != 0);
        }
        t0 = (int32_t)((uint32_t)t0 << 1);
        a2 -= 1;
        if (a1 == t8) break;
    }
    ctx->r4 = (gpr)(int32_t)a0; ctx->r5 = (gpr)(int32_t)a1; ctx->r6 = (gpr)(int32_t)a2; ctx->r7 = (gpr)(int32_t)a3;
    ctx->r8 = (gpr)t0; ctx->r9 = (gpr)(int32_t)t1; ctx->r10 = (gpr)(int32_t)t2; ctx->r11 = (gpr)(int32_t)t3;
    ctx->r24 = (gpr)(int32_t)t8; ctx->r25 = (gpr)(int32_t)t9;
}
