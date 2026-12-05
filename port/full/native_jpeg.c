/* Decodificación Huffman de un bloque 8x8 de los fondos JPEG (func_8000BEB8,
 * con func_8000C054 y func_8000C190 dentro), en C.
 *
 * Los fondos JPEG de los menús pasan por aquí en el hilo del juego: 300
 * bloques al entrar en la TORRE GB. Recompilado, cada bit pasaba por los
 * registros de recomp_context y los puntos de control de los bucles; en la
 * 3DS el hilo del juego se pasaba ~350 ms de su tiempo y la cola de audio se
 * vaciaba (un corte al entrar en el menú). tests/jpeg_host.c lo compara con
 * el código recompilado: misma memoria y mismo v0.
 *
 * Estado del lector de bits (globales del juego): D_800D1210 puntero a los
 * datos, D_800D1214 posición, D_800D1218 bits ya usados del acumulador
 * (byte), D_800D1219 «el último byte fue 0xFF» (el 0x00 que le sigue se
 * salta) y D_800D121C el acumulador de 32 bits.
 *
 * Tabla Huffman (a0/a1 del bloque): bytes [0,16) índice del primer valor de
 * cada longitud, u16 [0x10,0x30) primer código, u16 [0x30,0x50) último código
 * (0xFFFF: ninguno) y en 0x50 el puntero a los valores. */
#include "recomp.h"

enum { BITS_PTR = 0x800D1210u, BITS_POS = 0x800D1214u, BITS_USED = 0x800D1218u,
       BITS_FF = 0x800D1219u, BITS_ACC = 0x800D121Cu };

typedef struct { uint32_t data, pos, acc; uint8_t used, ff; } JpegBits;

/* func_8000C190: n bits (n < 32) del acumulador, cargando antes los bytes
 * enteros ya consumidos. */
static inline uint32_t jpeg_bits(uint8_t *rdram, JpegBits *b, unsigned n) {
    for (unsigned whole = b->used >> 3; whole; --whole) {
        uint32_t v = MEM_BU(0, b->data + b->pos); b->pos += 1;
        if (b->ff && v == 0) { v = MEM_BU(0, b->data + b->pos); b->pos += 1; }
        b->ff = v == 0xFFu;
        b->acc = (b->acc << 8) | v;
        b->used = (uint8_t)(b->used - 8);
    }
    uint32_t v = (b->acc << (b->used & 31u)) >> ((0u - n) & 31u);
    b->used = (uint8_t)(b->used + n);
    return v & 0xFFFFu;
}

/* func_8000C054: un símbolo (run << 4 | size) y su valor. 1 si ningún código
 * de 1-16 bits es válido. */
static inline int jpeg_symbol(uint8_t *rdram, JpegBits *b, uint32_t table, int16_t *value, int8_t *run) {
    const uint32_t code = jpeg_bits(rdram, b, 16);
    unsigned i = 0;
    uint32_t t1 = 0;
    for (; i < 16; ++i) {
        const uint32_t max = MEM_HU(0x30 + i * 2, table);
        if (max == 0xFFFFu) continue;
        t1 = (code >> (15 - i)) & 0xFFFFu;
        if (!((int32_t)max < (int32_t)t1)) break;
    }
    if (i >= 16) return 1;
    const uint32_t index = MEM_BU(i, table) + t1 - MEM_HU(0x10 + i * 2, table) + (uint32_t)MEM_W(0x50, table);
    const uint32_t symbol = MEM_BU(0, index);
    *run = (int8_t)(symbol >> 4);
    b->used = (uint8_t)(b->used + i - 15);
    const unsigned size = symbol & 0xFu;
    *value = 0;
    if (size == 0) return 0;
    const int16_t v = (int16_t)jpeg_bits(rdram, b, size);
    *value = v;
    if (v < (int32_t)(1u << (size - 1))) *value = (int16_t)(v + (int32_t)(0xFFFFFFFFu << size) + 1);
    return 0;
}

static inline void jpeg_coef(uint8_t *rdram, uint32_t block, int8_t k, int16_t v) {
    MEM_H(0, block + (uint32_t)((int32_t)k * 2)) = v;
}

RECOMP_FUNC void func_8000BEB8(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x8000BEB8u);
    const uint32_t dc_table = (uint32_t)ctx->r4, ac_table = (uint32_t)ctx->r5;
    const uint32_t block = (uint32_t)ctx->r6, predictor = (uint32_t)ctx->r7;
    JpegBits b = { (uint32_t)MEM_W(0, BITS_PTR), (uint32_t)MEM_W(0, BITS_POS), (uint32_t)MEM_W(0, BITS_ACC),
                   MEM_BU(0, BITS_USED), MEM_BU(0, BITS_FF) };
    int16_t value = 0; int8_t run = 0;
    int result = 1;
    if (jpeg_symbol(rdram, &b, dc_table, &value, &run)) goto done;
    MEM_H(0, predictor) = (int16_t)(MEM_H(0, predictor) + value);
    MEM_H(0, block) = MEM_H(0, predictor);
    result = 0;
    for (int8_t k = 1; k < 64;) {
        if (jpeg_symbol(rdram, &b, ac_table, &value, &run)) { result = 1; break; }
        if (value == 0) {
            if (run != 15) {   /* fin del bloque: ceros hasta el 64 */
                while (k < 64) { jpeg_coef(rdram, block, k, 0); k = (int8_t)(k + 1); }
                break;
            }
            for (int r = 15; r >= 0; --r) { jpeg_coef(rdram, block, k, 0); k = (int8_t)(k + 1); }   /* 16 ceros */
            continue;
        }
        for (int r = run; r > 0; --r) { jpeg_coef(rdram, block, k, 0); k = (int8_t)(k + 1); }
        jpeg_coef(rdram, block, k, value); k = (int8_t)(k + 1);
    }
done:
    MEM_W(0, BITS_POS) = (int32_t)b.pos; MEM_W(0, BITS_ACC) = (int32_t)b.acc;
    MEM_BU(0, BITS_USED) = b.used; MEM_BU(0, BITS_FF) = b.ff;
    ctx->r2 = result;
}
