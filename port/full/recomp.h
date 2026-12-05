#ifndef PS2FULL_RECOMP_H
#define PS2FULL_RECOMP_H
/* recomp.h del juego completo: RDRAM de 8 MiB en palabras nativas de 32 bits.
 * Las direcciones fuera de RDRAM (registros, cartucho) van a ps2_mem_io. */
#include <stdint.h>
#include <stdbool.h>
#if !defined(__SIZEOF_INT128__)
#define __TINYC__ 1
#define PS2_PORTABLE_ABI 1
#endif
#include <assert.h>
#define PS2_RDRAM_BYTES 0x00800000u
#ifdef __cplusplus
extern "C"
#endif
void *ps2_mem_io(uint32_t physical, unsigned width);
static inline void *ps2_mem(uint8_t *ram, uint32_t address, unsigned width) {
    uint32_t offset = address & 0x1fffffffu;
    if (__builtin_expect(offset < PS2_RDRAM_BYTES, 1)) return ram + offset;
    return ps2_mem_io(offset, width);
}
#define MEM_W(o, r) (*(int32_t *)ps2_mem(rdram, (uint32_t)((r) + (o)), 4))
#define MEM_WU(o, r) (*(uint32_t *)ps2_mem(rdram, (uint32_t)((r) + (o)), 4))
#define MEM_H(o, r) (*(int16_t *)ps2_mem(rdram, (uint32_t)((r) + (o)) ^ 2u, 2))
#define MEM_HU(o, r) (*(uint16_t *)ps2_mem(rdram, (uint32_t)((r) + (o)) ^ 2u, 2))
#define MEM_B(o, r) (*(int8_t *)ps2_mem(rdram, (uint32_t)((r) + (o)) ^ 3u, 1))
#define MEM_BU(o, r) (*(uint8_t *)ps2_mem(rdram, (uint32_t)((r) + (o)) ^ 3u, 1))
#define RECOMP_MEM_MASK 0x007fffffu
/* PS2_GAME_PROF (3DS): every recompiled function stores its address on entry
 * and when a call returns to it; a sampler thread histograms that word
 * (main_3ds.c). prepare_full.py inserts the calls; without the flag they vanish. */
#ifdef PS2_GAME_PROF
#ifdef __cplusplus
extern "C" volatile uint32_t ps2_prof_pc;
#else
extern volatile uint32_t ps2_prof_pc;
#endif
#define PS2_PROF_FN(v) (ps2_prof_pc = (v))
#else
#define PS2_PROF_FN(v) ((void)0)
#endif
/* GB Tower: manejadores de opcode llamados directamente desde el bucle de la
 * CPU GB (prepare_full.py); cuenta el anidamiento (runtime.c). */
#ifdef __cplusplus
extern "C" uint32_t ps2_gbt_depth;
#else
extern uint32_t ps2_gbt_depth;
#endif
/* Tras un HALT o un salto atrás: pliega iteraciones idénticas de una espera
 * (runtime.c). */
/* Y sigue el bucle GB en C hasta el fin de línea o un hook (runtime.c). */
#ifdef __cplusplus
extern "C" void ps2_gbt_loop(void *ctx, uint32_t op, uint32_t pc0);
extern "C" int ps2_gbt_run(uint8_t *rdram, void *ctx);
#else
void ps2_gbt_loop(void *ctx, uint32_t op, uint32_t pc0);
int ps2_gbt_run(uint8_t *rdram, void *ctx);
#endif
/* GB Tower: su CPU GB en pausa (como con su menú abierto) mientras juega Gambatte. */
#ifdef __cplusplus
extern "C" bool ps2_gbt_cpu_paused;
#else
extern bool ps2_gbt_cpu_paused;
#endif
/* Pantalla de elegir cartucho del GB Tower: sin su modo de carga (Gambatte lee la ROM entera de la SD). */
#ifdef __cplusplus
extern "C" bool ps2_gbt_hide_load;
#else
extern bool ps2_gbt_hide_load;
#endif
/* Espera de SIG3 del GB Tower (0x8150B458): ociosa, no un checkpoint (runtime.c). */
#ifdef __cplusplus
extern "C" void ps2_gbt_spin_idle(uint32_t pc);
#else
void ps2_gbt_spin_idle(uint32_t pc);
#endif
/* PC (PS2FULL_GBT_STATS): estadística de opcodes y hooks del GB Tower. */
#ifndef __3DS__
#ifdef __cplusplus
extern "C" int ps2_gbt_stats_on;
extern "C" void ps2_gbt_stat(void *ctx);
#else
extern int ps2_gbt_stats_on;
void ps2_gbt_stat(void *ctx);
#endif
#define PS2_GBT_STAT(c) do { if (ps2_gbt_stats_on) ps2_gbt_stat(c); } while (0)
#else
#define PS2_GBT_STAT(c) ((void)0)
#endif
#include "../vendor/N64Recomp/recomp.h"
#ifdef PS2_PORTABLE_ABI
#undef __TINYC__
#undef PS2_PORTABLE_ABI
#endif
#endif
