/* Reverse lookups of two byte tables in the main segment, in C.
 *
 * func_80062F68 maps a code 1..57 through the table at 0x80097E13 and
 * func_80063014 a code 1..55 through the one at 0x80097E4F (0 outside).
 * func_80062F98 and func_80063044 find the first code whose entry equals a
 * value by calling them in a loop: up to 57 recompiled calls per query. Their
 * callers (func_80063F4C, func_80064248) run them per item, and in battle,
 * when a Pokemon faints, that loop took a quarter to a third of the game
 * thread ("perfil caida"). Same result: the same range checks, the same first
 * match, the table read from RDRAM on every call, and a0 stored in its
 * argument slot as the original does. */
#include "recomp.h"

static unsigned reverse_code(uint8_t *rdram, uint32_t table, unsigned count, unsigned limit, unsigned value) {
    value &= 0xffu;
    if (value == 0u || value >= limit) return 0;
    for (unsigned code = 1; code < count; ++code)
        if (MEM_BU(code, table) == value) return code;
    return 0;
}
static uint32_t charmap_reverse(uint8_t *rdram, recomp_context *ctx, uint32_t table, unsigned count, unsigned limit) {
    MEM_W(0, ctx->r29) = (int32_t)ctx->r4;   /* sw a0, 0x28(sp) after addiu sp, -0x28 */
    return reverse_code(rdram, table, count, limit, (unsigned)ctx->r4);
}

RECOMP_FUNC void func_80062F98(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x80062F98u);
    ctx->r2 = (int32_t)charmap_reverse(rdram, ctx, 0x80097E13u, 0x3Au, 0xFCu);
}

RECOMP_FUNC void func_80063044(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x80063044u);
    ctx->r2 = (int32_t)charmap_reverse(rdram, ctx, 0x80097E4Fu, 0x38u, 0xA6u);
}

/* Whether a species can know a move (func_80064248, species/move/level/flags),
 * walking back through its pre-evolutions, with what it calls: the level-up
 * list (func_80063F4C), the TM bitmap (func_80063C90 over func_80063BF4), the
 * pre-evolution's evolution entry (func_80063A8C) and Smeargle's Sketch set
 * (func_800641CC). The species table: 12 bytes from 0x8009D284 - 12 per
 * species (+0 pre-evolution, +1 own index, +8 evolution list, +12 learnset). */
#define SPECIES(s) (0x8009D284u + 12u * (s))

/* func_80063BF4: bit code-1 of the species' 22-byte TM row at 0x80098318. */
static unsigned tm_bit(uint8_t *rdram, unsigned species, unsigned code) {
    species &= 0xffu; code &= 0xffu;
    if (species == 0u || species >= 0xFCu || code == 0u || code >= 0x3Au) return 0;
    code -= 1u;
    return (MEM_BU(22u * species + (code >> 3), 0x80098318u) >> (code & 7u)) & 1u;
}
/* func_80063C90: the move's TM code (func_80062F98), then its bit. */
static unsigned tm_check(uint8_t *rdram, unsigned species, unsigned move) {
    return tm_bit(rdram, species, reverse_code(rdram, 0x80097E13u, 0x3Au, 0xFCu, move));
}
/* func_80063F4C: the level-up list (level, move, flags) triplets ending in a
 * 0 level. Returns the level the move is learnt at, or 0. A species whose own
 * index matches and level >= 5 with `relearn` set counts as level 100. */
static unsigned learnset(uint8_t *rdram, unsigned species, unsigned move, unsigned level, unsigned flags, unsigned relearn) {
    species &= 0xffu; move &= 0xffu; level &= 0xffu; flags &= 0xffu;
    if (species == 0u || species >= 0xFCu || move == 0u || move >= 0xFCu || level == 0u || level >= 0x65u) return 0;
    const uint32_t entry = SPECIES(species);
    unsigned limit = level;
    if (MEM_BU(-0xB, entry) == species && level >= 5u && (relearn & 0xffu)) limit = 100u;
    uint32_t p = (uint32_t)MEM_W(-4, entry);
    unsigned at = MEM_BU(0, p);
    while (at) {
        if (limit < at) return 0;
        if (MEM_BU(1, p) == move) {
            const unsigned f = MEM_BU(2, p) & flags;
            if (f & 0x7Fu) return at;
            if ((f & 0x80u) && level >= at) return at;
        }
        at = MEM_BU(3, p); p += 3u;
    }
    return 0;
}
/* func_80063A8C: in `from`'s evolution list (kind, parameter, species), the
 * entry that evolves into `into`: its kind, or for a level evolution (kind 1)
 * 1 once `level` reaches the parameter. */
static unsigned evolution(uint8_t *rdram, unsigned from, unsigned into, unsigned level) {
    from &= 0xffu; into &= 0xffu; level &= 0xffu;
    if (from == 0u || from >= 0xFCu || into == 0u || into >= 0xFCu || level == 0u || level >= 0x65u) return 0;
    uint32_t p = (uint32_t)MEM_W(-8, SPECIES(from));
    if (!p) return 0;
    for (unsigned kind = MEM_BU(0, p); kind; p += 3u, kind = MEM_BU(0, p)) {
        if (MEM_BU(2, p) != into) continue;
        if (kind != 1u) return kind;
        if (level >= MEM_BU(1, p)) return 1;
    }
    return 0;
}
/* func_800641CC: the moves Sketch cannot copy. */
static unsigned sketchable(unsigned move) {
    move &= 0xffu;
    if (move >= 0xD7u) return move != 0xE2u;
    if (move >= 0xA7u) return move != 0xD6u;
    return !(move == 0x66u || move == 0x76u || move == 0x77u || move == 0x90u || move == 0xA5u || move == 0xA6u);
}

/* func_80063CC4: bit code-1 of the species' 9-byte tutor row at 0x800998AC. */
static unsigned tutor_bit(uint8_t *rdram, unsigned species, unsigned code) {
    species &= 0xffu; code &= 0xffu;
    if (species == 0u || species >= 0x98u || code == 0u || code >= 0x38u) return 0;
    code -= 1u;
    return (MEM_BU(9u * species + (code >> 3), 0x800998ACu) >> (code & 7u)) & 1u;
}
/* func_80063D54: the bit, with one tutor code always allowed for seven
 * species. func_80063F18: the move's code (func_80063044), then that. */
static unsigned tutor_species(uint8_t *rdram, unsigned species, unsigned code) {
    species &= 0xffu; code &= 0xffu;
    if (species == 0u || species >= 0x98u) return 0;
    unsigned always = 0;
    switch (species) {
    case 0x06: always = 0x34u; break;
    case 0x0C: case 0x30: case 0x31: always = 0x37u; break;
    case 0x32: case 0x33: case 0x8D: always = 0x33u; break;
    }
    if (always && code == always) return 1;
    return tutor_bit(rdram, species, code);
}
static unsigned tutor_check(uint8_t *rdram, unsigned species, unsigned move) {
    return tutor_species(rdram, species, reverse_code(rdram, 0x80097E4Fu, 0x38u, 0xA6u, move));
}

RECOMP_FUNC void func_80063F18(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x80063F18u);
    const uint32_t sp = (uint32_t)ctx->r29;
    MEM_W(0, sp) = (int32_t)ctx->r4; MEM_W(4, sp) = (int32_t)ctx->r5;
    ctx->r2 = (int32_t)tutor_check(rdram, (unsigned)ctx->r4, (unsigned)ctx->r5);
}

/* func_800632CC: type effectiveness. *a0 (the damage) and a x10 factor are
 * multiplied by each (attacking type, defending type, x10) triplet of the
 * 0xFF-terminated table at 0x80097E90 that matches the move's type (a1) and
 * either of the defender's (a2, a3), then divided by 10. Ghost (8) takes
 * nothing from Normal (0) or Fighting (1) unless the fifth argument is set.
 * With a non-zero damage on entry, reaching 0 returns 0, and a 0 left after
 * dividing moves a0 on to the next word, as the original does. Returns the
 * factor's low byte. */
RECOMP_FUNC void func_800632CC(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x800632CCu);
    const uint32_t sp = (uint32_t)ctx->r29;
    MEM_W(4, sp) = (int32_t)ctx->r5; MEM_W(8, sp) = (int32_t)ctx->r6; MEM_W(12, sp) = (int32_t)ctx->r7;
    uint32_t damage = (uint32_t)ctx->r4;
    const unsigned type = (unsigned)ctx->r5 & 0xffu, first = (unsigned)ctx->r6 & 0xffu, second = (unsigned)ctx->r7 & 0xffu;
    const int nonzero = MEM_W(0, damage) != 0;
    unsigned factor = 10u;
    if (MEM_W(0x10, sp) == 0 && type <= 1u && (first == 8u || second == 8u)) { MEM_W(0, damage) = 0; ctx->r2 = 0; return; }
    uint32_t e = 0x80097E90u;
    if (MEM_BU(0, e) != 0xFFu) do {
        if (MEM_BU(0, e) == type) {
            const unsigned against = MEM_BU(1, e);
            if (against == first || against == second) {
                const uint32_t m = MEM_BU(2, e);
                const uint32_t product = (uint32_t)MEM_W(0, damage) * m;
                MEM_W(0, damage) = (int32_t)product;
                factor = (factor * m) & 0xffffu;
                if (nonzero && product == 0u) { ctx->r2 = 0; return; }
                MEM_W(0, damage) = (int32_t)product / 10;
                factor = (factor / 10u) & 0xffffu;
                if (nonzero && MEM_W(0, damage) == 0) damage += 4u;
            }
        }
        e += 3u;
    } while (MEM_BU(0, e) != 0xFFu);
    ctx->r2 = (int32_t)(factor & 0xffu);
}

RECOMP_FUNC void func_80063F4C(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x80063F4Cu);
    const uint32_t sp = (uint32_t)ctx->r29;
    MEM_W(0, sp) = (int32_t)ctx->r4; MEM_W(4, sp) = (int32_t)ctx->r5;
    MEM_W(8, sp) = (int32_t)ctx->r6; MEM_W(12, sp) = (int32_t)ctx->r7;
    ctx->r2 = (int32_t)learnset(rdram, (unsigned)ctx->r4, (unsigned)ctx->r5, (unsigned)ctx->r6, (unsigned)ctx->r7,
                                MEM_BU(0x13, sp));
}

RECOMP_FUNC void func_80063C90(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x80063C90u);
    const uint32_t sp = (uint32_t)ctx->r29;
    MEM_W(0, sp) = (int32_t)ctx->r4; MEM_W(4, sp) = (int32_t)ctx->r5;
    ctx->r2 = (int32_t)tm_check(rdram, (unsigned)ctx->r4, (unsigned)ctx->r5);
}

RECOMP_FUNC void func_80064248(uint8_t *rdram, recomp_context *ctx) {
    PS2_PROF_FN(0x80064248u);
    const uint32_t sp = (uint32_t)ctx->r29;
    MEM_W(0, sp) = (int32_t)ctx->r4; MEM_W(4, sp) = (int32_t)ctx->r5;
    MEM_W(8, sp) = (int32_t)ctx->r6; MEM_W(12, sp) = (int32_t)ctx->r7;
    unsigned species = (unsigned)ctx->r4 & 0xffu, level = (unsigned)ctx->r6 & 0xffu;
    const unsigned move = (unsigned)ctx->r5 & 0xffu, flags = (unsigned)ctx->r7 & 0xffu;
    unsigned result = 0;
    if (species && species < 0xFCu) for (;;) {
        if (species == 0xEBu && sketchable(move)) { result = 1; break; }
        if (learnset(rdram, species, move, level, flags, 1u)) { result = 1; break; }
        if (tm_check(rdram, species, move)) { result = 1; break; }
        if ((flags & 2u) && tutor_check(rdram, species, move)) { result = 1; break; }
        const unsigned previous = MEM_BU(-0xC, SPECIES(species));
        if (!previous) break;
        const unsigned kind = evolution(rdram, previous, species, level);
        if (!kind) break;
        if (kind == 1u) level = (level - 1u) & 0xffu;
        species = previous;
    }
    ctx->r2 = (int32_t)result;
}
