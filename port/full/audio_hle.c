/* Audio HLE de Stadium 2: los comandos de la ABI "nead" de libultra (la de
 * Zelda) que usa el juego, ejecutados en C sobre una DMEM propia. La referencia
 * es el propio microcódigo del juego recompilado (audio_rsp.cpp): en el arnés
 * de PC, PS2FULL_AUDIO=check ejecuta los dos y compara la RDRAM resultante.
 *
 * DMEM y RDRAM usan la disposición por palabras del runtime: el byte a está en
 * [a ^ 3] y el halfword a en [a ^ 2]. Las transferencias DMA (8 bytes de
 * alineación, longitud redondeada a 8) son copias directas. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "audio_hle.h"

static uint8_t dm[0x1000];
static uint8_t *ram;

static int16_t *s16(uint32_t a) { return (int16_t *)(dm + ((a & 0xffeu) ^ 2u)); }
static uint8_t u8(uint32_t a) { return dm[(a & 0xfffu) ^ 3u]; }
/* Dos muestras a la vez: la palabra de DMEM en a (alineada a 4) lleva la
 * muestra a en su mitad alta y la a+2 en la baja (disposición por palabras). */
static inline uint32_t *w32(uint32_t a) { return (uint32_t *)(dm + (a & 0xffcu)); }
static inline uint32_t pack16(int16_t hi, int16_t lo) { return ((uint32_t)(uint16_t)hi << 16) | (uint16_t)lo; }
#if defined(__ARM_FEATURE_SAT)
#include <arm_acle.h>
static inline int16_t clamp16(int32_t v) { return (int16_t)__ssat(v, 16); }   /* SSAT del ARM11 */
#else
static inline int16_t clamp16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }
#endif
/* Suma con saturación de las dos mitades de 16 bits (QADD16 del ARM11). */
#if defined(__ARM_FEATURE_SIMD32)
#include <arm_acle.h>
static inline uint32_t qadd16(uint32_t a, uint32_t b) { return (uint32_t)__qadd16((int16x2_t)a, (int16x2_t)b); }
#else
static inline uint32_t qadd16(uint32_t a, uint32_t b) {
    return pack16(clamp16((int16_t)(a >> 16) + (int16_t)(b >> 16)), clamp16((int16_t)a + (int16_t)b));
}
#endif
/* acc + x.alta·y.alta + x.baja·y.baja (SMLAD del ARM11), con la misma vuelta
 * de 32 bits que la suma en C. En PC, la misma cuenta en C: el arnés comprueba
 * el algoritmo que corre en la consola. */
#if defined(__ARM_FEATURE_SIMD32)
static inline int32_t smlad(uint32_t x, uint32_t y, int32_t acc) { return __smlad((int16x2_t)x, (int16x2_t)y, acc); }
#else
static inline int32_t smlad(uint32_t x, uint32_t y, int32_t acc) {
    return (int32_t)((uint32_t)acc + (uint32_t)((int32_t)(int16_t)(x >> 16) * (int16_t)(y >> 16)) +
                     (uint32_t)((int32_t)(int16_t)x * (int16_t)y));
}
#endif
static int16_t ram16(uint32_t a) { return *(int16_t *)(ram + ((a & 0x7ffffeu) ^ 2u)); }
static void dma_read(uint32_t dmem, uint32_t dram, uint32_t len) {
    dmem &= 0xff8u; dram &= 0x7ffff8u; len = (len + 7u) & ~7u;
    if (dmem + len > 0x1000u) len = 0x1000u - dmem;
    memcpy(dm + dmem, ram + dram, len);
}
static void dma_write(uint32_t dmem, uint32_t dram, uint32_t len) {
    dmem &= 0xff8u; dram &= 0x7ffff8u; len = (len + 7u) & ~7u;
    if (dmem + len > 0x1000u) len = 0x1000u - dmem;
    memcpy(ram + dram, dm + dmem, len);
}

/* Estado de la lista (lo que el microcódigo guarda en DMEM entre comandos). */
static uint16_t buf_in, buf_out, buf_count;
static uint32_t loop_addr, filter_count;
static uint16_t env_values[3], env_steps[3];
static int16_t codebook[0x100];
enum { RESAMPLE_LUT = 0x0E0 };

static void clearbuff(uint32_t w0, uint32_t w1) {
    uint32_t dmem = w0 & 0xffffu, count = w1 & 0xfffu;
    if (!count) return;
    count = (count + 15u) & ~15u;
    /* Alineado a 4 y sin dar la vuelta a la DMEM: palabras enteras, y el XOR
     * de los bytes solo los cambia de sitio dentro de cada una. */
    if (!(dmem & 3u) && dmem + count <= 0x1000u) { memset(dm + dmem, 0, count); return; }
    for (uint32_t i = 0; i < count; i++) dm[((dmem + i) & 0xfffu) ^ 3u] = 0;
}
/* ---------- Voces atascadas que una carga pisa antes de tiempo ----------
 * Al salir del Pop Quiz, una voz del juego sigue leyendo con LOADBUFF, cada
 * cuadro en las mismas direcciones y sin avanzar, unos 208 bytes casi a cero de
 * memoria de la escena del quiz: suena en silencio hasta que el cambio de
 * música la apaga. En la N64 la escena del parque tarda en cargar y llega
 * después; en el port la DMA es instantánea y sus datos (DMA, Yay0 y lo que la
 * CPU escribe entre medias) llegan dos cuadros antes: la voz los tocaba como
 * ruido. Una lectura en la misma dirección y con el mismo contenido en tareas
 * seguidas es una voz atascada; si una DMA de cartucho o un Yay0 escribe a menos
 * de 64 KiB, esa dirección sigue dando lo último que se leyó mientras cada
 * tarea la lea, como en la N64. El juego (DMA, Yay0) y la tarea de audio pueden
 * ir en hilos distintos (3DS): un cerrojo de giro protege estas tablas. */
enum { READS = 64, STUCK = 16, STUCK_BYTES = 0x200, STUCK_NEAR = 0x10000 };
static uint32_t reads_now[READS], reads_prev[READS];
static unsigned n_now, n_prev;
static struct { uint32_t dram, age; bool same, armed, used; uint8_t data[STUCK_BYTES]; } stuck[STUCK];
static unsigned n_stuck;
unsigned audio_hle_kept_reads, audio_hle_kept_tasks;
static volatile char stuck_lock;
static void lock(void) { while (__atomic_test_and_set(&stuck_lock, __ATOMIC_ACQUIRE)) { } }
static void unlock(void) { __atomic_clear(&stuck_lock, __ATOMIC_RELEASE); }
static uint32_t clip(uint32_t dram) { return dram + STUCK_BYTES > 0x800000u ? 0x800000u - dram : STUCK_BYTES; }
void audio_hle_before_write(uint32_t dram, uint32_t size) {
    dram &= 0x7fffffu;
    if (!size || !n_stuck) return;
    lock();
    for (unsigned k = 0; k < n_stuck; k++)
        if (stuck[k].same && !stuck[k].armed && stuck[k].dram + STUCK_NEAR > dram && stuck[k].dram < dram + size + STUCK_NEAR) {
            stuck[k].armed = true; stuck[k].age = 0; audio_hle_kept_reads++;
        }
    unlock();
}
static void loadbuff(uint32_t w0, uint32_t w1) {
    uint32_t dmem = w0 & 0xff8u, dram = w1 & 0x7ffff8u, len = (((w0 >> 12) & 0xfffu) + 7u) & ~7u;
    if (dmem + len > 0x1000u) len = 0x1000u - dmem;
    bool kept = false;
    if (n_stuck) {
        lock();
        for (unsigned k = 0; k < n_stuck; k++) {
            if (stuck[k].dram != dram) continue;
            stuck[k].used = true;
            const uint32_t n = clip(dram);
            if (stuck[k].armed && len <= n) {
                if (memcmp(stuck[k].data, ram + dram, len)) { memcpy(dm + dmem, stuck[k].data, len); kept = true; audio_hle_kept_tasks++; }
            } else if (!stuck[k].armed) {
                stuck[k].same = !memcmp(stuck[k].data, ram + dram, n);
                if (!stuck[k].same) memcpy(stuck[k].data, ram + dram, n);
            }
            break;
        }
        unlock();
    }
    if (!kept) memcpy(dm + dmem, ram + dram, len);
    if (n_now < READS) reads_now[n_now++] = dram;
}
/* Al acabar la tarea: se sueltan las que nadie leyó (o 2 s después de una
 * carga) y se siguen las direcciones leídas también en la tarea anterior. */
static void reads_end(void) {
    lock();
    unsigned m = 0;
    for (unsigned k = 0; k < n_stuck; k++) {
        if (!stuck[k].used || (stuck[k].armed && ++stuck[k].age > 120u)) continue;
        stuck[k].used = false;
        if (m != k) stuck[m] = stuck[k];
        m++;
    }
    n_stuck = m;
    for (unsigned i = 0; i < n_now && n_stuck < STUCK; i++) {
        bool again = false, have = false;
        for (unsigned j = 0; j < n_prev && !again; j++) again = reads_prev[j] == reads_now[i];
        for (unsigned k = 0; k < n_stuck && !have; k++) have = stuck[k].dram == reads_now[i];
        if (!again || have) continue;
        stuck[n_stuck].dram = reads_now[i]; stuck[n_stuck].age = 0;
        stuck[n_stuck].same = stuck[n_stuck].armed = stuck[n_stuck].used = false;
        memcpy(stuck[n_stuck].data, ram + reads_now[i], clip(reads_now[i]));
        n_stuck++;
    }
    unlock();
    memcpy(reads_prev, reads_now, n_now * sizeof(uint32_t)); n_prev = n_now; n_now = 0;
}
static void savebuff(uint32_t w0, uint32_t w1) { dma_write(w0 & 0xfffu, w1 & 0xffffffu, (w0 >> 12) & 0xfffu); }
static void setbuff(uint32_t w0, uint32_t w1) { buf_in = (uint16_t)w0; buf_out = (uint16_t)(w1 >> 16); buf_count = (uint16_t)w1; }
static void setloop(uint32_t w1) { loop_addr = w1 & 0xffffffu; }
static void loadadpcm(uint32_t w0, uint32_t w1) {
    uint32_t count = (w0 & 0xffffu) >> 1, a = w1 & 0xffffffu;
    if (count > 0x100u) count = 0x100u;
    for (uint32_t i = 0; i < count; i++) codebook[i] = ram16(a + 2 * i);
}
static void dmemmove(uint32_t w0, uint32_t w1) {
    uint32_t in = w0 & 0xffffu, out = w1 >> 16, count = w1 & 0xffffu;
    if (!count) return;
    count = (count + 3u) & ~3u;
    /* Origen y destino alineados a 4, sin dar la vuelta: palabra a palabra hacia
     * delante, lo mismo que byte a byte también si se pisan (la distancia es
     * múltiplo de 4, y cada palabra se lee después de escribirse la que la pisa). */
    if (!((in | out) & 3u) && in + count <= 0x1000u && out + count <= 0x1000u) {
        for (uint32_t i = 0; i < count; i += 4) *(uint32_t *)(dm + out + i) = *(uint32_t *)(dm + in + i);
        return;
    }
    for (uint32_t i = 0; i < count; i++) dm[((out + i) & 0xfffu) ^ 3u] = u8(in + i);
}
/* MIXER (0x1B6C): dst = dst·0x7FFF + src·gain en Q15 con un solo redondeo
 * (vmulf + vmacf), en bloques de 16 muestras. (2X + 0x8000) >> 16 es
 * (X + 0x4000) >> 15, y X = d·0x7FFF + s·gain cabe en 32 bits para cualquier
 * d, s, gain de 16 bits: sin aritmética de 64 bits en el ARM11. */
static void mixer(uint32_t w0, uint32_t w1) {
    int32_t count = (int32_t)((w0 >> 12) & 0xff0u);
    uint32_t in = w1 >> 16, out = w1 & 0xffffu;
    const int32_t gain = (int16_t)w0;
    if (!((in | out) & 3u)) {
        /* Las dos alineadas a 4: por parejas. Muestra i lee su destino y su
         * fuente antes de escribirse, y con desplazamientos múltiplos de 4 ninguna
         * fuente de la pareja es el destino de su compañera: igual que de una en una. */
        /* SMLAD: (d, s)·(0x7FFF, gain) + 0x4000 en una instrucción por muestra. */
        const uint32_t k = 0x7FFF0000u | (uint16_t)gain;
        do {
            for (int i = 0; i < 16; i += 2, in += 4, out += 4) {
                uint32_t *d = w32(out); const uint32_t sw = *w32(in), dw = *d;
                const int16_t r0 = clamp16(smlad((dw & 0xFFFF0000u) | (sw >> 16), k, 0x4000) >> 15);
                const int16_t r1 = clamp16(smlad((dw << 16) | (sw & 0xFFFFu), k, 0x4000) >> 15);
                *d = pack16(r0, r1);
            }
            count -= 0x20;
        } while (count > 0);
        return;
    }
    do {
        for (int i = 0; i < 16; i++, in += 2, out += 2) {
            int16_t *d = s16(out);
            *d = clamp16((0x7FFF * (int32_t)*d + gain * (int32_t)*s16(in) + 0x4000) >> 15);
        }
        count -= 0x20;
    } while (count > 0);
}
static void interleave(uint32_t w0, uint32_t w1) {
    uint32_t count = ((w0 >> 12) & 0xff0u) >> 1, out = w0 & 0xffffu, l = w1 >> 16, r = w1 & 0xffffu;
    int16_t tmp[0x400];
    if (count > 0x200u) count = 0x200u;
    for (uint32_t i = 0; i < count; i++) { tmp[2 * i] = *s16(l + 2 * i); tmp[2 * i + 1] = *s16(r + 2 * i); }
    for (uint32_t i = 0; i < 2 * count; i++) *s16(out + 2 * i) = tmp[i];
}
static void interl(uint32_t w0, uint32_t w1) {
    uint32_t count = w0 & 0xffffu, in = w1 >> 16, out = w1 & 0xffffu;
    for (uint32_t i = 0; i < count; i++) *s16(out + 2 * i) = *s16(in + 4 * i);
}

/* ADPCM: tramas de 9 bytes (o 5 en 2 bits) a 16 muestras. */
static void adpcm(uint32_t w0, uint32_t w1) {
    bool init = (w0 >> 16) & 1, loop = (w0 >> 16) & 2, two_bit = (w0 >> 16) & 4;
    uint32_t state = w1 & 0xffffff, out = buf_out, in = buf_in, count = (buf_count + 0x1fu) & ~0x1fu;
    int16_t last[16];
    if (init) memset(last, 0, sizeof(last));
    else for (int i = 0; i < 16; i++) last[i] = ram16((loop ? loop_addr : state) + 2 * i);
    for (int i = 0; i < 16; i++, out += 2) *s16(out) = last[i];
    while (count) {
        uint8_t code = u8(in++);
        int scale = code >> 4;
        const int16_t *book1 = codebook + ((code & 0xf) << 4), *book2 = book1 + 8;
        int16_t frame[16];
        if (two_bit) {
            int rshift = scale < 14 ? 14 - scale : 0;
            for (int i = 0; i < 4; i++) {
                uint8_t b = u8(in++);
                frame[4 * i] = (int16_t)((b & 0xc0) << 8) >> rshift;
                frame[4 * i + 1] = (int16_t)((b & 0x30) << 10) >> rshift;
                frame[4 * i + 2] = (int16_t)((b & 0x0c) << 12) >> rshift;
                frame[4 * i + 3] = (int16_t)((b & 0x03) << 14) >> rshift;
            }
        } else {
            int rshift = scale < 12 ? 12 - scale : 0;
            for (int i = 0; i < 8; i++) {
                uint8_t b = u8(in++);
                frame[2 * i] = (int16_t)((b & 0xf0) << 8) >> rshift;
                frame[2 * i + 1] = (int16_t)((b & 0x0f) << 12) >> rshift;
            }
        }
        /* Por parejas (SMLAD): bp[i] = (book1[i], book2[i]) contra (l1, l2), y
         * b2[k] = (book2[k], book2[k+1]) contra sp[j] = (src[j], src[j-1]):
         * book2[k]·src[i-1-k] + book2[k+1]·src[i-2-k]. Los mismos términos que
         * de uno en uno, sumados en 32 bits con la misma vuelta. */
        uint32_t bp[8], b2[8];
        for (int i = 0; i < 8; i++) bp[i] = pack16(book1[i], book2[i]);
        for (int k = 0; k < 7; k++) b2[k] = pack16(book2[k], book2[k + 1]);
        for (int half = 0; half < 2; half++) {
            const int16_t *src = frame + 8 * half;
            const uint32_t lp = pack16(last[half ? 6 : 14], last[half ? 7 : 15]);
            int16_t *dst = last + 8 * half;
            uint32_t sp[8];
            for (int j = 1; j < 8; j++) sp[j] = pack16(src[j], src[j - 1]);
            for (int i = 0; i < 8; i++) {
                int32_t acc = smlad(bp[i], lp, (int32_t)src[i] << 11);
                int k = 0;
                for (; k + 1 < i; k += 2) acc = smlad(b2[k], sp[i - 1 - k], acc);
                if (k < i) acc = (int32_t)((uint32_t)acc + (uint32_t)(book2[k] * src[i - 1 - k]));
                dst[i] = clamp16(acc >> 11);
            }
        }
        for (int i = 0; i < 16; i++, out += 2) *s16(out) = last[i];
        count -= 32;
    }
    for (int i = 0; i < 16; i++) *(int16_t *)(ram + (((state + 2 * i) & 0x7ffffeu) ^ 2u)) = last[i];
}

/* RESAMPLE (manejador 0x1514): 4 coeficientes de la tabla de DMEM 0x0E0 por
 * fase (64 fases). Cada producto se redondea como vmulf y se suman por parejas
 * con saturación (vadd). El estado son 32 bytes en DMEM 0xFB0 (4 muestras y la
 * fase en +8) que se leen y escriben enteros. Flags: 1 inicio, 2 y 4 colocan la
 * historia a la mitad o al doble de densidad. */
/* (2ab + 0x8000) >> 16 = (ab + 0x4000) >> 15; ab cabe en 32 bits. */
static inline int16_t vmulf(int16_t a, int16_t b) { return clamp16(((int32_t)a * b + 0x4000) >> 15); }
static void resample(uint32_t w0, uint32_t w1) {
    uint8_t flags = (uint8_t)(w0 >> 16);
    uint32_t pitch = (w0 & 0xffffu) << 1, state = w1 & 0xffffff;
    uint32_t count = ((buf_count + 0xfu) & ~0xfu) >> 1, opos = buf_out, ipos;
    if (flags & 1) { memset(dm + 0xFB0, 0, 8); *s16(0xFB8) = 0; }
    else dma_read(0xFB0, state, 32);
    int16_t h[4];
    for (int i = 0; i < 4; i++) h[i] = *s16(0xFB0 + 2 * i);
    if (flags & 2) { ipos = buf_in - 4; *s16(ipos) = h[0]; *s16(ipos + 2) = h[2]; }
    else if (flags & 4) { ipos = buf_in - 16; for (int i = 0; i < 8; i++) *s16(ipos + 2 * i) = h[i / 2]; }
    else { ipos = buf_in - 8; for (int i = 0; i < 4; i++) *s16(ipos + 2 * i) = h[i]; }
    uint32_t accu = (uint16_t)*s16(0xFB8);
    /* Entrada lineal: si las muestras que se van a leer (con la tabla) no se
     * pisan con la salida ni cruzan el final de la DMEM, se copian a un búfer
     * y el bucle no hace la máscara y el XOR de cada lectura; las salidas se
     * escriben luego en el mismo orden. Si se pisan, de una en una como el RSP. */
    {
        const uint32_t n_in = (uint32_t)(((uint64_t)accu + (uint64_t)pitch * count) >> 16) + 4u;
        const uint32_t in_lo = ipos & 0xffeu, in_hi = in_lo + 2u * n_in, out_lo = opos & 0xffeu, out_hi = out_lo + 2u * count;
        const bool apart = in_hi <= 0x1000u && out_hi <= 0x1000u && n_in <= 2048u && count <= 2048u &&
                           (out_hi <= in_lo || in_hi <= out_lo) &&
                           (out_hi <= RESAMPLE_LUT || RESAMPLE_LUT + 0x200u <= out_lo);
        if (apart) {
            static int16_t lin[2048 + 4], lout[2048];
            for (uint32_t i = 0; i < n_in; i++) lin[i] = *s16(in_lo + 2 * i);
            /* Los 4 coeficientes de una fase son dos palabras de la DMEM (0x0E0
             * alineada a 8): leídas en su sitio, sin copiar la tabla en cada
             * llamada. La palabra lleva el primero en la mitad alta. */
            const uint32_t *lutw = (const uint32_t *)(dm + RESAMPLE_LUT);
            uint32_t at = 0;
            for (uint32_t o = 0; o < count; o++) {
                const uint32_t *cw = lutw + ((accu & 0xfc00u) >> 9);
                const uint32_t c01 = cw[0], c23 = cw[1];
                const int16_t *x = lin + at;
                const int16_t p0 = vmulf(x[0], (int16_t)(c01 >> 16)), p1 = vmulf(x[1], (int16_t)c01),
                              p2 = vmulf(x[2], (int16_t)(c23 >> 16)), p3 = vmulf(x[3], (int16_t)c23);
                lout[o] = clamp16(clamp16(p0 + p1) + clamp16(p2 + p3));
                accu += pitch;
                at += accu >> 16;
                accu &= 0xffffu;
            }
            for (uint32_t o = 0; o < count; o++) *s16(out_lo + 2 * o) = lout[o];
            *s16(0xFB8) = (int16_t)accu;
            for (int i = 0; i < 4; i++) *s16(0xFB0 + 2 * i) = lin[at + i];
            dma_write(0xFB0, state, 32);
            return;
        }
    }
    while (count--) {
        uint32_t lut = RESAMPLE_LUT + ((accu & 0xfc00u) >> 7);
        int16_t p[4];
        for (int k = 0; k < 4; k++) p[k] = vmulf(*s16(ipos + 2 * k), *s16(lut + 2 * k));
        *s16(opos) = clamp16(clamp16(p[0] + p[1]) + clamp16(p[2] + p[3]));
        opos += 2;
        accu += pitch;
        ipos += (accu >> 16) * 2;
        accu &= 0xffffu;
    }
    *s16(0xFB8) = (int16_t)accu;
    for (int i = 0; i < 4; i++) *s16(0xFB0 + 2 * i) = *s16(ipos + 2 * i);
    dma_write(0xFB0, state, 32);
}

static void envsetup1(uint32_t w0, uint32_t w1) {
    env_values[2] = (uint16_t)((w0 >> 8) & 0xff00u);
    env_steps[2] = (uint16_t)w0;
    env_steps[0] = (uint16_t)(w1 >> 16);
    env_steps[1] = (uint16_t)w1;
}
static void envsetup2(uint32_t w1) { env_values[0] = (uint16_t)(w1 >> 16); env_values[1] = (uint16_t)w1; }
static void envmixer(uint32_t w0, uint32_t w1) {
    uint32_t in = (w0 >> 12) & 0xff0u, count = (w0 >> 8) & 0xffu;
    bool swap = (w0 >> 4) & 1;
    int16_t xors[4] = {(int16_t)-((w0 >> 1) & 1), (int16_t)-(w0 & 1), (int16_t)-((w0 >> 3) & 1), (int16_t)-((w0 >> 2) & 1)};
    uint32_t dl = (w1 >> 20) & 0xff0u, dr = (w1 >> 12) & 0xff0u, wl = (w1 >> 4) & 0xff0u, wr = (w1 << 4) & 0xff0u;
    if (swap) { uint32_t t = wl; wl = wr; wr = t; }
    count = (count + 7u) & ~7u;
    /* Todos los búferes van alineados a 16 (máscaras 0xFF0): por parejas de
     * muestras. Dos búferes que se pisan lo hacen en el mismo índice o a 8
     * muestras o más, así que el orden destino a destino dentro de la pareja da
     * lo mismo que muestra a muestra. */
    int32_t v0 = env_values[0], v1 = env_values[1], v2 = env_values[2];
    for (uint32_t base = 0; base < count; base += 8) {
        for (uint32_t i = base; i < base + 8; i += 2) {
            const uint32_t xw = *w32(in + 2 * i);
            const int32_t xa = (int16_t)(xw >> 16), xb = (int16_t)xw;
            const int16_t la = (int16_t)(((xa * v0) >> 16) ^ xors[0]), lb = (int16_t)(((xb * v0) >> 16) ^ xors[0]);
            const int16_t ra = (int16_t)(((xa * v1) >> 16) ^ xors[1]), rb = (int16_t)(((xb * v1) >> 16) ^ xors[1]);
            const int16_t l2a = (int16_t)(((la * v2) >> 16) ^ xors[2]), l2b = (int16_t)(((lb * v2) >> 16) ^ xors[2]);
            const int16_t r2a = (int16_t)(((ra * v2) >> 16) ^ xors[3]), r2b = (int16_t)(((rb * v2) >> 16) ^ xors[3]);
            uint32_t *p = w32(dl + 2 * i);
            *p = qadd16(*p, pack16(la, lb));
            p = w32(dr + 2 * i);
            *p = qadd16(*p, pack16(ra, rb));
            p = w32(wl + 2 * i);
            *p = qadd16(*p, pack16(l2a, l2b));
            p = w32(wr + 2 * i);
            *p = qadd16(*p, pack16(r2a, r2b));
        }
        v0 = (uint16_t)(v0 + env_steps[0]); v1 = (uint16_t)(v1 + env_steps[1]); v2 = (uint16_t)(v2 + env_steps[2]);
    }
    env_values[0] = (uint16_t)v0; env_values[1] = (uint16_t)v1; env_values[2] = (uint16_t)v2;
}
/* FILTER (manejador 0x1C90): FIR de 8 coeficientes. Con flags >= 2 carga los
 * coeficientes (16 bytes) en DMEM 0xFE0 y la longitud del bloque; con 1 o 0 lo
 * aplica en su sitio a w0 & 0xFFFF. El estado en RDRAM (32 bytes, DMEM 0xFB0)
 * guarda las 8 últimas entradas y los coeficientes usados: con flags 0 se
 * cargan y los coeficientes nuevos se promedian con los guardados (con 1, con
 * ceros), redondeando como vmulf/vmacf. */
static int16_t vclamp(int64_t acc) { return clamp16((int32_t)(acc >> 16)); }
/* sum(2·c·x) + 0x8000 >> 16 = (sum(c·x) + 0x4000) >> 15: productos de 32 bits. */
static inline int16_t vclamp_sum(int64_t sum) { int64_t v = (sum + 0x4000) >> 15; return clamp16(v > 32767 ? 32767 : v < -32768 ? -32768 : (int32_t)v); }
static void filter(uint32_t w0, uint32_t w1) {
    uint8_t flags = (uint8_t)(w0 >> 16);
    uint32_t addr = w1 & 0xffffffu;
    memset(dm + 0xFB0, 0, 32);
    if (flags > 1) {
        filter_count = w0 & 0xffffu;
        memset(dm + 0xFD0, 0, 16);
        memset(dm + 0xFF0, 0, 16);
        dma_read(0xFE0, addr, 16);
        return;
    }
    if (flags == 0) dma_read(0xFB0, addr, 32);
    int16_t c[8];
    for (int i = 0; i < 8; i++) {
        int16_t v = vclamp(0x8000 + 2 * 0x4000 * (int64_t)*s16(0xFE0 + 2 * i) + 2 * 0x4000 * (int64_t)*s16(0xFC0 + 2 * i));
        *s16(0xFE0 + 2 * i) = v;
        *s16(0xFC0 + 2 * i) = v;
        c[i] = v;
    }
    /* Un FIR directo: y[0..7] son las 8 entradas anteriores (hist) e y[8..15]
     * las del bloque; la salida i es sum(c[m]·y[8+i-m]), los mismos términos
     * que con hist y x por separado (hist[0] nunca entra). */
    int16_t y[16];
    for (int i = 0; i < 8; i++) y[i] = *s16(0xFB0 + 2 * i);
    uint32_t buf = w0 & 0xffffu;
    int32_t count = (int32_t)filter_count;
    do {
        for (int i = 0; i < 8; i++) y[8 + i] = *s16(buf + 2 * i);
        for (int i = 0; i < 8; i++) {
            const int16_t *w = y + 8 + i;
            /* Cada producto cabe en 32 bits; dos sumados, no siempre (-32768²·2). */
            int64_t sum = (int32_t)c[0] * w[0];
            sum += (int32_t)c[1] * w[-1]; sum += (int32_t)c[2] * w[-2]; sum += (int32_t)c[3] * w[-3];
            sum += (int32_t)c[4] * w[-4]; sum += (int32_t)c[5] * w[-5]; sum += (int32_t)c[6] * w[-6]; sum += (int32_t)c[7] * w[-7];
            *s16(buf + 2 * i) = vclamp_sum(sum);
        }
        memcpy(y, y + 8, 8 * sizeof(int16_t));
        buf += 16;
        count -= 16;
    } while (count > 0);
    for (int i = 0; i < 8; i++) *s16(0xFB0 + 2 * i) = y[i];
    dma_write(0xFB0, addr, 32);
}

unsigned audio_hle_unknown;
uint64_t (*audio_hle_ticks)(void);
uint64_t audio_hle_op_ticks[32];
uint32_t audio_hle_op_count[32];
bool audio_hle_task(uint8_t *rdram, uint32_t task_addr) {
    ram = rdram;
    uint32_t task[16];
    for (unsigned i = 0; i < 16; i++) task[i] = *(uint32_t *)(ram + ((task_addr + 4 * i) & 0x7ffffcu));
    uint32_t data = task[6] & 0x7fffffu, list = task[12] & 0x7fffffu, size = task[13];
    if (data & 3u || data > 0x800000u - 0xF80u || list + size > 0x800000u) return false;
    memcpy(dm, ram + data, 0xF80);
    memcpy(dm + 0xFC0, task, 64);
    for (uint32_t o = 0; o + 8 <= size; o += 8) {
        uint32_t w0 = *(uint32_t *)(ram + list + o), w1 = *(uint32_t *)(ram + list + o + 4);
        const uint64_t op_started = audio_hle_ticks ? audio_hle_ticks() : 0;
        switch (w0 >> 24) {
        case 0x00: break;
        case 0x01: adpcm(w0, w1); break;
        case 0x02: clearbuff(w0, w1); break;
        case 0x05: resample(w0, w1); break;
        case 0x07: filter(w0, w1); break;
        case 0x08: setbuff(w0, w1); break;
        case 0x0A: dmemmove(w0, w1); break;
        case 0x0B: loadadpcm(w0, w1); break;
        case 0x0C: mixer(w0, w1); break;
        case 0x0D: interleave(w0, w1); break;
        case 0x0F: setloop(w1); break;
        case 0x11: interl(w0, w1); break;
        case 0x12: envsetup1(w0, w1); break;
        case 0x13: envmixer(w0, w1); break;
        case 0x14: loadbuff(w0, w1); break;
        case 0x15: savebuff(w0, w1); break;
        case 0x16: envsetup2(w1); break;
        default: audio_hle_unknown++; break;
        }
        if (audio_hle_ticks) { audio_hle_op_ticks[(w0 >> 24) & 31] += audio_hle_ticks() - op_started; audio_hle_op_count[(w0 >> 24) & 31]++; }
    }
    reads_end();
    return true;
}
