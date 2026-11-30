#ifndef PS2_RECOMP_WRAPPER_H
#define PS2_RECOMP_WRAPPER_H
#include <stdint.h>
/* The ARMv6 build uses N64Recomp's portable 64-bit multiply implementation. */
#if !defined(__SIZEOF_INT128__)
#define __TINYC__ 1
#define PS2_PORTABLE_ABI 1
#endif
#include <assert.h>
/* Entry diagnostic accesses RDRAM only; hardware mappings remain pending. */
#ifdef PS2_MAIN_DIAGNOSTIC
void *ps2_entry_mem(uint8_t *,uint32_t,unsigned);
#else
static inline void *ps2_entry_mem(uint8_t *ram,uint32_t a,unsigned width) {
    uint32_t offset=a&0x1fffffffu;
    assert(offset<=0x800000u-width&&!(offset&(width-1u)));
    return ram+offset;
}
#endif
#define MEM_W(o,r) (*(int32_t*)ps2_entry_mem(rdram,(uint32_t)((r)+(o)),4))
#define MEM_WU(o,r) (*(uint32_t*)ps2_entry_mem(rdram,(uint32_t)((r)+(o)),4))
#define MEM_H(o,r) (*(int16_t*)ps2_entry_mem(rdram,(uint32_t)((r)+(o))^2u,2))
#define MEM_HU(o,r) (*(uint16_t*)ps2_entry_mem(rdram,(uint32_t)((r)+(o))^2u,2))
#define MEM_B(o,r) (*(int8_t*)ps2_entry_mem(rdram,(uint32_t)((r)+(o))^3u,1))
#define MEM_BU(o,r) (*(uint8_t*)ps2_entry_mem(rdram,(uint32_t)((r)+(o))^3u,1))
#ifdef PS2_MAIN_DIAGNOSTIC
void ps2_boot_checkpoint(uint32_t pc);
#define RECOMP_LOOP_CHECKPOINT_VRAM(pc) ps2_boot_checkpoint(pc);
#else
void ps2_entry_checkpoint(uint32_t pc);
#define RECOMP_LOOP_CHECKPOINT_VRAM(pc) ps2_entry_checkpoint(pc);
#endif
#include "../vendor/N64Recomp/recomp.h"
#ifdef PS2_PORTABLE_ABI
#undef __TINYC__
#undef PS2_PORTABLE_ABI
#endif
#endif