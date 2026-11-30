#ifndef PS2FULL_SECTIONS_H
#define PS2FULL_SECTIONS_H
/* Tipos que espera recomp_overlays.inl generado por N64Recomp. */
#include <stddef.h>
#include <stdint.h>
#include "recomp.h"

#define ARRLEN(x) (sizeof(x) / sizeof((x)[0]))

typedef enum { R_MIPS_NONE = 0, R_MIPS_16 = 1, R_MIPS_32 = 2, R_MIPS_REL32 = 3, R_MIPS_26 = 4,
               R_MIPS_HI16 = 5, R_MIPS_LO16 = 6 } RelocType;

typedef struct {
    recomp_func_t *func;
    uint32_t offset;
    uint32_t rom_size;
} FuncEntry;

typedef struct {
    uint32_t offset;
    uint32_t target_section_offset;
    uint16_t target_section;
    RelocType type;
} RelocEntry;

typedef struct {
    uint32_t rom_addr;
    uint32_t ram_addr;
    uint32_t size;
    FuncEntry *funcs;
    size_t num_funcs;
    RelocEntry *relocs;
    size_t num_relocs;
    size_t index;
    uint64_t content_hash;
    uint32_t original_pattern_id;
} SectionTableEntry;
#endif
